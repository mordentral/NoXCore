#include "noxcore/video/bc7_quick.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace nox::video {

namespace {

void writeWords(std::uint64_t low, std::uint64_t high, std::uint8_t* out)
{
    std::memcpy(out, &low, 8);
    std::memcpy(out + 8, &high, 8);
}

/// Mode 6: one line through RGBA, ends of 7 bits and one shared, 16 steps.
void writeMode6(const std::array<int, 4>& e0, const std::array<int, 4>& e1, std::array<std::uint8_t, 16>& index, std::uint8_t* out)
{
    std::array<int, 4> a = e0;
    std::array<int, 4> b = e1;
    if (index[0] & 8) { // (the first index has no top bit: the line turned round)
        std::swap(a, b);
        for (auto& i : index) {
            i = static_cast<std::uint8_t>(15 - i);
        }
    }
    // The mode's 7 bits, the ends' 7 each by channel, and the shared bits; the indexes, the first without its top bit.
    std::uint64_t low = 1u << 6;
    for (std::size_t c = 0; c < 4; ++c) {
        low |= static_cast<std::uint64_t>(a[c] >> 1) << (7 + 14 * c) | static_cast<std::uint64_t>(b[c] >> 1) << (14 + 14 * c);
    }
    low |= static_cast<std::uint64_t>(a[3] & 1) << 63;
    std::uint64_t high = static_cast<std::uint64_t>(b[3] & 1) | static_cast<std::uint64_t>(index[0]) << 1;
    for (std::size_t i = 1; i < 16; ++i) {
        high |= static_cast<std::uint64_t>(index[i]) << (4 * i);
    }
    writeWords(low, high, out);
}

/// The two ends of the colours of the pixels `use` marks: along the way they spread the most.
void colourEnds(const std::uint8_t* rgba, unsigned use, std::array<float, 3>& lo, std::array<float, 3>& hi)
{
    float mean[3] = {0, 0, 0};
    float n = 0;
    float low[3] = {255, 255, 255};
    float high[3] = {0, 0, 0};
    for (unsigned i = 0; i < 16; ++i) {
        if (use >> i & 1) {
            for (std::size_t c = 0; c < 3; ++c) {
                const float v = rgba[i * 4 + c];
                mean[c] += v;
                low[c] = std::min(low[c], v);
                high[c] = std::max(high[c], v);
            }
            ++n;
        }
    }
    for (float& m : mean) {
        m /= std::max(n, 1.0f);
    }
    float cov[6] = {0, 0, 0, 0, 0, 0};
    for (unsigned i = 0; i < 16; ++i) {
        if (use >> i & 1) {
            const float r = rgba[i * 4] - mean[0];
            const float g = rgba[i * 4 + 1] - mean[1];
            const float b = rgba[i * 4 + 2] - mean[2];
            cov[0] += r * r;
            cov[1] += r * g;
            cov[2] += r * b;
            cov[3] += g * g;
            cov[4] += g * b;
            cov[5] += b * b;
        }
    }
    float axis[3] = {high[0] - low[0], high[1] - low[1], high[2] - low[2]};
    for (int k = 0; k < 4; ++k) {
        const float x = cov[0] * axis[0] + cov[1] * axis[1] + cov[2] * axis[2];
        const float y = cov[1] * axis[0] + cov[3] * axis[1] + cov[4] * axis[2];
        const float z = cov[2] * axis[0] + cov[4] * axis[1] + cov[5] * axis[2];
        const float m = std::max({std::fabs(x), std::fabs(y), std::fabs(z)});
        if (m < 1e-6f) {
            break;
        }
        axis[0] = x / m;
        axis[1] = y / m;
        axis[2] = z / m;
    }
    const float len = axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2];
    float from = 0;
    float to = 0;
    if (len > 1e-9f) {
        from = 1e9f;
        to = -1e9f;
        for (unsigned i = 0; i < 16; ++i) {
            if (use >> i & 1) {
                const float t = ((rgba[i * 4] - mean[0]) * axis[0] + (rgba[i * 4 + 1] - mean[1]) * axis[1] +
                                 (rgba[i * 4 + 2] - mean[2]) * axis[2]) / len;
                from = std::min(from, t);
                to = std::max(to, t);
            }
        }
    }
    for (std::size_t c = 0; c < 3; ++c) {
        lo[c] = std::clamp(mean[c] + axis[c] * from, 0.0f, 255.0f);
        hi[c] = std::clamp(mean[c] + axis[c] * to, 0.0f, 255.0f);
    }
}

/// A solid block of greys: from its darkest to its brightest.
void encodeGrey(const std::uint8_t* rgba, std::uint8_t* out)
{
    int lo = 255;
    int hi = 0;
    for (std::size_t i = 0; i < 16; ++i) {
        lo = std::min<int>(lo, rgba[i * 4]);
        hi = std::max<int>(hi, rgba[i * 4]);
    }
    lo |= 1; // (alpha 255 has the shared bit set: odd values only)
    hi |= 1;
    std::array<std::uint8_t, 16> index{};
    if (hi > lo) {
        const int scale = (15 << 16) / (hi - lo);
        for (std::size_t i = 0; i < 16; ++i) {
            index[i] = static_cast<std::uint8_t>(std::clamp(((rgba[i * 4] - lo) * scale + 32768) >> 16, 0, 15));
        }
    }
    writeMode6({lo, lo, lo, 255}, {hi, hi, hi, 255}, index, out);
}

void encodeOpaque(const std::uint8_t* rgba, std::uint8_t* out)
{
    std::array<float, 3> lo{};
    std::array<float, 3> hi{};
    colourEnds(rgba, 0xFFFF, lo, hi);
    std::array<int, 4> a{255, 255, 255, 255};
    std::array<int, 4> b = a;
    int d[3];
    int length = 0;
    for (std::size_t c = 0; c < 3; ++c) { // (alpha 255 has the shared bit set: odd values only)
        a[c] = std::min(static_cast<int>(lo[c]) | 1, 255);
        b[c] = std::min(static_cast<int>(hi[c]) | 1, 255);
        d[c] = b[c] - a[c];
        length += d[c] * d[c];
    }
    std::array<std::uint8_t, 16> index{};
    if (length > 0) {
        const float scale = 15.0f / static_cast<float>(length);
        for (std::size_t i = 0; i < 16; ++i) {
            const int t = (rgba[i * 4] - a[0]) * d[0] + (rgba[i * 4 + 1] - a[1]) * d[1] + (rgba[i * 4 + 2] - a[2]) * d[2];
            index[i] = static_cast<std::uint8_t>(std::clamp(static_cast<int>(static_cast<float>(t) * scale + 0.5f), 0, 15));
        }
    }
    writeMode6(a, b, index, out);
}

int step2(int a, int b, int i)
{
    constexpr int kWeights[4] = {0, 21, 43, 64};
    return (a * (64 - kWeights[i]) + b * kWeights[i] + 32) >> 6;
}

/// Mode 5: colour and alpha each a line of its own, 4 steps.
void encodeMixed(const std::uint8_t* rgba, unsigned seen, bool grey, std::uint8_t* out)
{
    std::array<float, 3> lo{};
    std::array<float, 3> hi{};
    if (grey) {
        int l = 255;
        int m = 0;
        for (unsigned i = 0; i < 16; ++i) {
            if (seen >> i & 1) {
                l = std::min<int>(l, rgba[i * 4]);
                m = std::max<int>(m, rgba[i * 4]);
            }
        }
        lo.fill(static_cast<float>(l));
        hi.fill(static_cast<float>(m));
    } else {
        colourEnds(rgba, seen, lo, hi);
    }
    int a[3];
    int b[3];
    int ea[3];
    int eb[3];
    int length = 0;
    for (std::size_t c = 0; c < 3; ++c) {
        a[c] = static_cast<int>(lo[c] * (127.0f / 255.0f) + 0.5f);
        b[c] = static_cast<int>(hi[c] * (127.0f / 255.0f) + 0.5f);
        ea[c] = a[c] << 1 | a[c] >> 6;
        eb[c] = b[c] << 1 | b[c] >> 6;
        length += (eb[c] - ea[c]) * (eb[c] - ea[c]);
    }
    int a0 = 255;
    int a1 = 0;
    for (std::size_t i = 0; i < 16; ++i) {
        a0 = std::min<int>(a0, rgba[i * 4 + 3]);
        a1 = std::max<int>(a1, rgba[i * 4 + 3]);
    }
    std::array<std::uint32_t, 16> colour{};
    std::array<std::uint32_t, 16> alpha{};
    for (std::size_t i = 0; i < 16; ++i) {
        if (length > 0 && (seen >> i & 1)) {
            const int t = (rgba[i * 4] - ea[0]) * (eb[0] - ea[0]) + (rgba[i * 4 + 1] - ea[1]) * (eb[1] - ea[1]) +
                          (rgba[i * 4 + 2] - ea[2]) * (eb[2] - ea[2]);
            colour[i] = static_cast<std::uint32_t>(std::clamp((t * 6 + length) / (2 * length), 0, 3));
        }
        int best = 1 << 20;
        for (int k = 0; k < 4; ++k) {
            const int e = std::abs(step2(a0, a1, k) - rgba[i * 4 + 3]);
            if (e < best) {
                best = e;
                alpha[i] = static_cast<std::uint32_t>(k);
            }
        }
    }
    if (colour[0] & 2) {
        for (std::size_t c = 0; c < 3; ++c) {
            std::swap(a[c], b[c]);
        }
        for (auto& i : colour) {
            i = 3 - i;
        }
    }
    if (alpha[0] & 2) {
        std::swap(a0, a1);
        for (auto& i : alpha) {
            i = 3 - i;
        }
    }
    // The mode's 6 bits and 2 of rotation (none), the colour's ends, the alpha's; then both lots of indexes, the first
    // of each without its top bit.
    std::uint64_t low = 1u << 5;
    for (std::size_t c = 0; c < 3; ++c) {
        low |= static_cast<std::uint64_t>(a[c]) << (8 + 14 * c) | static_cast<std::uint64_t>(b[c]) << (15 + 14 * c);
    }
    low |= static_cast<std::uint64_t>(a0) << 50 | static_cast<std::uint64_t>(a1) << 58;
    std::uint64_t high = static_cast<std::uint64_t>(a1) >> 6 | static_cast<std::uint64_t>(colour[0]) << 2 | static_cast<std::uint64_t>(alpha[0]) << 33;
    for (std::size_t i = 1; i < 16; ++i) {
        high |= static_cast<std::uint64_t>(colour[i]) << (1 + 2 * i) | static_cast<std::uint64_t>(alpha[i]) << (32 + 2 * i);
    }
    writeWords(low, high, out);
}

/// A BC4 block's 8 values and its 16 indexes.
void bc4Values(const std::uint8_t* block, std::array<std::uint8_t, 8>& value, std::uint64_t& index)
{
    const int a = block[0];
    const int b = block[1];
    value[0] = static_cast<std::uint8_t>(a);
    value[1] = static_cast<std::uint8_t>(b);
    if (a > b) {
        for (int k = 1; k < 7; ++k) {
            value[static_cast<std::size_t>(k) + 1] = static_cast<std::uint8_t>(((7 - k) * a + k * b) / 7);
        }
    } else {
        for (int k = 1; k < 5; ++k) {
            value[static_cast<std::size_t>(k) + 1] = static_cast<std::uint8_t>(((5 - k) * a + k * b) / 5);
        }
        value[6] = 0;
        value[7] = 255;
    }
    index = 0;
    for (std::size_t i = 0; i < 6; ++i) {
        index |= std::uint64_t{block[2 + i]} << (8 * i);
    }
}

} // namespace

void encodeBc7Block(const std::uint8_t* rgba, std::uint8_t* out)
{
    unsigned seen = 0;
    unsigned solid = 255;
    unsigned coloured = 0;
    for (unsigned i = 0; i < 16; ++i) {
        const std::uint8_t* c = rgba + i * 4;
        solid &= c[3];
        if (c[3] != 0) {
            seen |= 1u << i;
            coloured |= static_cast<unsigned>((c[0] ^ c[1]) | (c[1] ^ c[2]));
        }
    }
    if (seen == 0) {
        std::memset(out, 0, 16);
        out[0] = 1 << 6; // (mode 6, both ends clear)
    } else if (solid != 255) {
        encodeMixed(rgba, seen, coloured == 0, out);
    } else if (coloured == 0) {
        encodeGrey(rgba, out);
    } else {
        encodeOpaque(rgba, out);
    }
}

std::vector<std::uint8_t> encodeBc7Quick(std::span<const std::uint8_t> rgba, std::uint32_t w, std::uint32_t h)
{
    const std::uint32_t bw = (w + 3) / 4;
    const std::uint32_t bh = (h + 3) / 4;
    std::vector<std::uint8_t> out(std::size_t{bw} * bh * 16);
    std::array<std::uint8_t, 64> block{};
    for (std::uint32_t y = 0; y < bh; ++y) {
        for (std::uint32_t x = 0; x < bw; ++x) {
            const std::uint32_t across = std::min(4u, w - x * 4);
            const std::uint32_t down = std::min(4u, h - y * 4);
            if (across < 4 || down < 4) {
                block.fill(0);
            }
            for (std::uint32_t j = 0; j < down; ++j) {
                std::memcpy(&block[std::size_t{j} * 16], &rgba[(std::size_t{y * 4 + j} * w + std::size_t{x} * 4) * 4], std::size_t{across} * 4);
            }
            encodeBc7Block(block.data(), &out[(std::size_t{y} * bw + x) * 16]);
        }
    }
    return out;
}

std::vector<std::uint8_t> halveRgba(std::span<const std::uint8_t> rgba, int w, int h, int& ow, int& oh)
{
    ow = (w + 1) / 2;
    oh = (h + 1) / 2;
    std::vector<std::uint8_t> out(static_cast<std::size_t>(ow) * static_cast<std::size_t>(oh) * 4);
    for (int y = 0; y < oh; ++y) {
        for (int x = 0; x < ow; ++x) {
            if (2 * x + 1 < w && 2 * y + 1 < h) { // (four pixels, all solid or all clear: most are)
                const std::uint8_t* p = &rgba[(static_cast<std::size_t>(2 * y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(2 * x)) * 4];
                const std::uint8_t* q = p + static_cast<std::size_t>(w) * 4;
                if ((p[3] | p[7] | q[3] | q[7]) == 0) {
                    continue;
                }
                if ((p[3] & p[7] & q[3] & q[7]) == 255) {
                    std::uint8_t* o = &out[(static_cast<std::size_t>(y) * static_cast<std::size_t>(ow) + static_cast<std::size_t>(x)) * 4];
                    for (int c = 0; c < 3; ++c) {
                        o[c] = static_cast<std::uint8_t>((p[c] + p[c + 4] + q[c] + q[c + 4] + 2) >> 2);
                    }
                    o[3] = 255;
                    continue;
                }
            }
            unsigned sum[3] = {0, 0, 0};
            unsigned alpha = 0;
            unsigned count = 0;
            for (int dy = 0; dy < 2; ++dy) {
                for (int dx = 0; dx < 2; ++dx) {
                    const int sx = 2 * x + dx;
                    const int sy = 2 * y + dy;
                    if (sx >= w || sy >= h) {
                        continue;
                    }
                    const auto* p = &rgba[(static_cast<std::size_t>(sy) * static_cast<std::size_t>(w) +
                                           static_cast<std::size_t>(sx)) * 4];
                    for (int c = 0; c < 3; ++c) {
                        sum[c] += p[c] * unsigned{p[3]};
                    }
                    alpha += p[3];
                    ++count;
                }
            }
            auto* o = &out[(static_cast<std::size_t>(y) * static_cast<std::size_t>(ow) + static_cast<std::size_t>(x)) * 4];
            for (int c = 0; c < 3; ++c) {
                o[c] = alpha ? static_cast<std::uint8_t>((sum[c] + alpha / 2) / alpha) : 0;
            }
            o[3] = static_cast<std::uint8_t>((alpha + count / 2) / count);
        }
    }
    return out;
}

void greyToBc7Block(const std::uint8_t* grey, const std::uint8_t* alpha, std::uint8_t* out)
{
    // Nothing there at all: a good part of most pictures.
    std::uint64_t whole = 0;
    std::memcpy(&whole, alpha, 8);
    if (whole == 0) {
        std::memset(out, 0, 16);
        out[0] = 1 << 6;
        return;
    }
    // Solid all over (its alpha both ends 255), and eight even steps of grey: the same line in mode 6, each step's
    // nearest of the sixteen.
    if (whole == 0xFFFF && grey[0] > grey[1]) {
        constexpr std::array<std::uint8_t, 8> kStep{0, 15, 2, 4, 6, 9, 11, 13};
        std::uint64_t index = 0;
        for (std::size_t i = 0; i < 6; ++i) {
            index |= std::uint64_t{grey[2 + i]} << (8 * i);
        }
        std::array<std::uint8_t, 16> steps{};
        for (std::size_t i = 0; i < 16; ++i) {
            steps[i] = kStep[index >> (3 * i) & 7];
        }
        const int a = grey[0] | 1;
        const int b = grey[1] | 1;
        writeMode6({a, a, a, 255}, {b, b, b, 255}, steps, out);
        return;
    }
    std::array<std::uint8_t, 8> g{};
    std::array<std::uint8_t, 8> l{};
    std::uint64_t gi = 0;
    std::uint64_t li = 0;
    bc4Values(grey, g, gi);
    bc4Values(alpha, l, li);
    std::array<std::uint8_t, 64> rgba{};
    for (std::size_t i = 0; i < 16; ++i) {
        const std::uint8_t v = g[gi >> (3 * i) & 7];
        rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = v;
        rgba[i * 4 + 3] = l[li >> (3 * i) & 7];
    }
    encodeBc7Block(rgba.data(), out);
}

} // namespace nox::video

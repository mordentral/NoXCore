#include "bc7_cut.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

namespace noxsdl {

namespace {

constexpr std::array<int, 4> kFourths{0, 21, 43, 64};
constexpr std::array<int, 16> kSixteenths{0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

using Four = std::array<float, 4>; // r, g, b, a

/// The block's bits, from the lowest of its first byte up.
class Bits {
public:
    explicit Bits(std::span<std::uint8_t, 16> out) : out_(out) { std::ranges::fill(out, std::uint8_t{0}); }
    void put(unsigned value, int count)
    {
        for (int i = 0; i < count; ++i, ++at_) {
            out_[at_ / 8] = static_cast<std::uint8_t>(out_[at_ / 8] | ((value >> i & 1u) << (at_ % 8)));
        }
    }

private:
    std::span<std::uint8_t, 16> out_;
    std::size_t at_ = 0;
};

/// Pixels in so many of the four numbers, from `First` on, as steps along a line between two ends.
template <std::size_t First, std::size_t Last, std::size_t Steps>
struct Line {
    std::array<std::array<int, 4>, 2> ends{}; ///< as they're stored
    std::array<std::array<int, 4>, 2> shown{}; ///< and what they stand for
    std::array<unsigned, 16> index{};
    float error = std::numeric_limits<float>::max();

    /// The nearest step for each pixel, and how far off they are together.
    void choose(const std::array<Four, 16>& px, const Four& weight, const std::array<int, Steps>& steps)
    {
        std::array<Four, Steps> palette{};
        for (std::size_t s = 0; s < Steps; ++s) {
            for (std::size_t c = First; c < Last; ++c) {
                palette[s][c] = static_cast<float>(((64 - steps[s]) * shown[0][c] + steps[s] * shown[1][c] + 32) >> 6);
            }
        }
        error = 0;
        for (std::size_t i = 0; i < 16; ++i) {
            float best = std::numeric_limits<float>::max();
            for (std::size_t s = 0; s < Steps; ++s) {
                float off = 0;
                for (std::size_t c = First; c < Last; ++c) {
                    const float d = (px[i][c] - palette[s][c]) * weight[c];
                    off += d * d * (c < 3 ? px[i][3] / 255 : 1.0f); // (a clear pixel's colour is no matter)
                }
                if (off < best) {
                    best = off;
                    index[i] = static_cast<unsigned>(s);
                }
            }
            error += best;
        }
        // (The first pixel's highest bit isn't stored: it's 0.)
        if (index[0] >= Steps / 2) {
            std::swap(ends[0], ends[1]);
            std::swap(shown[0], shown[1]);
            for (unsigned& i : index) {
                i = static_cast<unsigned>(Steps - 1) - i;
            }
        }
    }
};

/// The two ends of the line that goes best through the pixels.
template <std::size_t First, std::size_t Last>
std::array<Four, 2> endsOf(const std::array<Four, 16>& px)
{
    // (Colours by how much of them is seen.)
    const auto seen = [&](std::size_t i, std::size_t c) { return c < 3 ? px[i][3] / 255 : 1.0f; };
    Four middle{};
    for (std::size_t c = First; c < Last; ++c) {
        float sum = 0;
        for (std::size_t i = 0; i < 16; ++i) {
            middle[c] += px[i][c] * seen(i, c);
            sum += seen(i, c);
        }
        middle[c] = sum > 0 ? middle[c] / sum : 0;
    }
    std::array<Four, 4> spread{};
    for (std::size_t i = 0; i < 16; ++i) {
        for (std::size_t a = First; a < Last; ++a) {
            for (std::size_t b = First; b < Last; ++b) {
                spread[a][b] += (px[i][a] - middle[a]) * seen(i, a) * (px[i][b] - middle[b]) * seen(i, b);
            }
        }
    }
    Four way{};
    for (std::size_t c = First; c < Last; ++c) {
        way[c] = 1.0f + 0.01f * static_cast<float>(c); // (not square on to anything likely)
    }
    for (int turn = 0; turn < 6; ++turn) {
        Four next{};
        float most = 0;
        for (std::size_t a = First; a < Last; ++a) {
            for (std::size_t b = First; b < Last; ++b) {
                next[a] += spread[a][b] * way[b];
            }
            most = std::max(most, std::abs(next[a]));
        }
        if (!(most > 1e-3f)) {
            return {middle, middle}; // (all alike)
        }
        for (std::size_t c = First; c < Last; ++c) {
            way[c] = next[c] / most;
        }
    }
    float length2 = 0;
    for (std::size_t c = First; c < Last; ++c) {
        length2 += way[c] * way[c];
    }
    float from = 0;
    float to = 0;
    for (std::size_t i = 0; i < 16; ++i) {
        float along = 0;
        for (std::size_t c = First; c < Last; ++c) {
            along += (px[i][c] - middle[c]) * seen(i, c) * way[c];
        }
        from = std::min(from, along / length2);
        to = std::max(to, along / length2);
    }
    std::array<Four, 2> ends{middle, middle};
    for (std::size_t c = First; c < Last; ++c) {
        ends[0][c] = std::clamp(middle[c] + way[c] * from, 0.0f, 255.0f);
        ends[1][c] = std::clamp(middle[c] + way[c] * to, 0.0f, 255.0f);
    }
    return ends;
}

int seventh(float v) { return std::clamp(static_cast<int>(std::lround(v * 127 / 255)), 0, 127); }

} // namespace

void encodeBc7Block(std::span<const std::uint8_t, 64> pixels, std::span<std::uint8_t, 16> block)
{
    std::array<Four, 16> px{};
    for (std::size_t i = 0; i < 64; ++i) {
        px[i / 4][i % 4] = pixels[i];
    }
    const Four weight{1, 1, 1, 1.5f};
    // Mode 5: the colours in four steps, and the alpha in four of its own: a clean cut through something many-coloured.
    Line<0, 3, 4> colour;
    const auto colours = endsOf<0, 3>(px);
    Line<3, 4, 4> alpha;
    alpha.shown = {{{0, 0, 0, 255}, {0, 0, 0, 0}}};
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t e = 0; e < 2; ++e) {
            const int v = seventh(colours[e][c]);
            colour.ends[e][c] = v;
            colour.shown[e][c] = v << 1 | v >> 6;
        }
    }
    for (const Four& p : px) {
        const int a = static_cast<int>(p[3]);
        alpha.shown[0][3] = std::min(alpha.shown[0][3], a);
        alpha.shown[1][3] = std::max(alpha.shown[1][3], a);
    }
    alpha.ends = alpha.shown;
    colour.choose(px, weight, kFourths);
    alpha.choose(px, weight, kFourths);
    // Mode 6: both together in sixteen: what fades out softly.
    Line<0, 4, 16> both;
    const auto all = endsOf<0, 4>(px);
    std::array<int, 2> low{};
    for (std::size_t e = 0; e < 2; ++e) {
        float least = std::numeric_limits<float>::max();
        for (int p = 0; p < 2; ++p) { // (the lowest bit of all four at once)
            std::array<int, 4> stored{};
            float off = 0;
            for (std::size_t c = 0; c < 4; ++c) {
                stored[c] = std::clamp(static_cast<int>(std::lround((all[e][c] - static_cast<float>(p)) / 2)), 0, 127);
                const float d = static_cast<float>(stored[c] * 2 + p) - all[e][c];
                off += d * d * (c == 3 ? 4.0f : 1.0f);
            }
            if (off < least) {
                least = off;
                low[e] = p;
                both.ends[e] = stored;
            }
        }
        for (std::size_t c = 0; c < 4; ++c) {
            both.shown[e][c] = both.ends[e][c] * 2 + low[e];
        }
    }
    const auto first = both.ends[0];
    both.choose(px, weight, kSixteenths);
    if (both.ends[0] != first) {
        std::swap(low[0], low[1]);
    }
    Bits bits(block);
    if (both.error < colour.error + alpha.error) {
        bits.put(1u << 6, 7);
        for (std::size_t c = 0; c < 4; ++c) {
            bits.put(static_cast<unsigned>(both.ends[0][c]), 7);
            bits.put(static_cast<unsigned>(both.ends[1][c]), 7);
        }
        bits.put(static_cast<unsigned>(low[0]), 1);
        bits.put(static_cast<unsigned>(low[1]), 1);
        for (std::size_t i = 0; i < 16; ++i) {
            bits.put(both.index[i], i == 0 ? 3 : 4);
        }
        return;
    }
    bits.put(1u << 5, 6);
    bits.put(0, 2); // (nothing turned round)
    for (std::size_t c = 0; c < 3; ++c) {
        bits.put(static_cast<unsigned>(colour.ends[0][c]), 7);
        bits.put(static_cast<unsigned>(colour.ends[1][c]), 7);
    }
    bits.put(static_cast<unsigned>(alpha.ends[0][3]), 8);
    bits.put(static_cast<unsigned>(alpha.ends[1][3]), 8);
    for (std::size_t i = 0; i < 16; ++i) {
        bits.put(colour.index[i], i == 0 ? 1 : 2);
    }
    for (std::size_t i = 0; i < 16; ++i) {
        bits.put(alpha.index[i], i == 0 ? 1 : 2);
    }
}

void cutBc7(std::vector<std::uint8_t>& blocks, int width, int height, std::span<const std::uint8_t> cut, std::span<const std::uint8_t> rgba)
{
    const int across = (width + 3) / 4;
    const int down = (height + 3) / 4;
    const auto pixels = static_cast<std::size_t>(std::max(width, 0)) * static_cast<std::size_t>(std::max(height, 0));
    if (blocks.size() < static_cast<std::size_t>(across) * static_cast<std::size_t>(down) * 16 || cut.size() < pixels || rgba.size() < pixels * 4) {
        return;
    }
    for (int by = 0; by < down; ++by) {
        for (int bx = 0; bx < across; ++bx) {
            std::array<std::uint8_t, 64> px{}; // (the padding clear)
            bool touched = false;
            bool any = false;
            for (int y = 0; y < std::min(4, height - by * 4); ++y) {
                for (int x = 0; x < std::min(4, width - bx * 4); ++x) {
                    const std::size_t from = static_cast<std::size_t>(by * 4 + y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(bx * 4 + x);
                    std::copy_n(rgba.begin() + static_cast<std::ptrdiff_t>(from * 4), 4, px.begin() + (y * 4 + x) * 4);
                    touched = touched || cut[from] != 0;
                    any = any || rgba[from * 4 + 3] != 0;
                }
            }
            if (!touched) {
                continue;
            }
            const std::span<std::uint8_t, 16> block(blocks.data() + (static_cast<std::size_t>(by) * static_cast<std::size_t>(across) + static_cast<std::size_t>(bx)) * 16, 16);
            if (any) {
                encodeBc7Block(px, block);
            } else {
                std::ranges::fill(block, std::uint8_t{0});
                block[0] = 1u << 5; // (mode 5, and nothing but noughts)
            }
        }
    }
}

} // namespace noxsdl

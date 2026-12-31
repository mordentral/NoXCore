#include "noxcore/video/motion_map.hpp"

#include "noxcore/io/byte_reader.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace nox::video {

namespace {

constexpr std::uint8_t kBefore = 1;
constexpr std::uint8_t kAfter = 2;
constexpr std::uint8_t kThere = 4;
constexpr std::uint8_t kShadow = 8;

/// One of the two pictures, its pixels' place in the common canvas.
struct Side {
    const std::uint8_t* rgba = nullptr;
    const std::uint8_t* kind = nullptr;
    int w = 0;
    int h = 0;
    float x = 0;
    float y = 0;
};

Side sideOf(const MotionKey& k)
{
    const PackImage& p = k.image;
    Side s;
    s.rgba = p.rgba.data();
    s.kind = k.kind.data();
    s.w = p.pixelWidth;
    s.h = p.pixelHeight;
    const int scale = p.width > 0 ? p.pixelWidth / p.width : 1;
    s.x = static_cast<float>(p.offsetX * scale) + 0.5f;
    s.y = static_cast<float>(p.offsetY * scale) + 0.5f;
    return s;
}

struct Taken {
    int c[3] = {0, 0, 0};
    int a = 0;
    int material = -1; ///< -1: nothing of the kind asked for is there
};

/// Catmull-Rom's four weights at each 256th between two pixels, of 256: between pixels it keeps a picture crisp, where
/// the plain mix of the two softens it.
constexpr std::array<std::array<std::int16_t, 4>, 256> kCrisp = [] {
    std::array<std::array<std::int16_t, 4>, 256> t{};
    for (int i = 0; i < 256; ++i) {
        const double f = i / 256.0;
        const double w[4] = {-0.5 * f + f * f - 0.5 * f * f * f, 1 - 2.5 * f * f + 1.5 * f * f * f, 0.5 * f + 2 * f * f - 1.5 * f * f * f, 0};
        int left = 256;
        for (std::size_t k = 0; k < 3; ++k) {
            const double v = w[k] * 256;
            const int n = static_cast<int>(v < 0 ? v - 0.5 : v + 0.5);
            t[static_cast<std::size_t>(i)][k] = static_cast<std::int16_t>(n);
            left -= n;
        }
        t[static_cast<std::size_t>(i)][3] = static_cast<std::int16_t>(left);
    }
    return t;
}();

/// Whether the 4 x 4 pixels from `at` are all of the kind `k`.
bool allOf(const std::uint8_t* at, int w, int k)
{
    const std::uint32_t four = static_cast<std::uint32_t>(k) * 0x01010101u;
    for (int y = 0; y < 4; ++y) {
        std::uint32_t row = 0;
        std::memcpy(&row, at + static_cast<std::ptrdiff_t>(y) * w, 4);
        if (row != four) {
            return false;
        }
    }
    return true;
}

/// What a picture has at a point (between its pixels: mixed), of the painted shadow alone or of all but it.
inline Taken take(const Side& s, float x, float y, bool shadow)
{
    // (In 256ths of a pixel. A picture's place is never so far off that the sum turns: the packs' sides are bounded.)
    const int fx = static_cast<int>((x - s.x + 1024) * 256) - (1024 << 8);
    const int fy = static_cast<int>((y - s.y + 1024) * 256) - (1024 << 8);
    const int ix = fx >> 8;
    const int iy = fy >> 8;
    const int ax = fx & 255;
    const int ay = fy & 255;
    Taken t;
    if (ix < -1 || iy < -1 || ix >= s.w || iy >= s.h) {
        t.material = 0;
        return t;
    }
    const int weight[4] = {(256 - ax) * (256 - ay), ax * (256 - ay), (256 - ax) * ay, ax * ay};
    if (ix >= 0 && iy >= 0 && ix + 1 < s.w && iy + 1 < s.h) {
        // Four solid pixels of one material: most of any figure.
        const std::size_t at = static_cast<std::size_t>(iy) * static_cast<std::size_t>(s.w) + static_cast<std::size_t>(ix);
        const std::uint8_t* k0 = s.kind + at;
        const std::uint8_t* k1 = k0 + s.w;
        const int k = k0[0];
        if (k0[1] == k && k1[0] == k && k1[1] == k) {
            if (k >= 3 && (k & 1) && !shadow) {
                const std::uint8_t* p0 = s.rgba + at * 4;
                const std::uint8_t* p1 = p0 + static_cast<std::size_t>(s.w) * 4;
                if (ix >= 1 && iy >= 1 && ix + 2 < s.w && iy + 2 < s.h && allOf(k0 - s.w - 1, s.w, k)) {
                    const auto& u = kCrisp[static_cast<std::size_t>(ax)];
                    const auto& v = kCrisp[static_cast<std::size_t>(ay)];
                    int sum[3] = {32768, 32768, 32768};
                    const std::uint8_t* row = p0 - static_cast<std::size_t>(s.w) * 4 - 4;
                    for (std::size_t j = 0; j < 4; ++j, row += static_cast<std::size_t>(s.w) * 4) {
                        for (int c = 0; c < 3; ++c) {
                            sum[c] += v[j] * (u[0] * row[c] + u[1] * row[c + 4] + u[2] * row[c + 8] + u[3] * row[c + 12]);
                        }
                    }
                    for (int c = 0; c < 3; ++c) {
                        t.c[c] = std::clamp(sum[c] >> 16, 0, 255);
                    }
                } else {
                    for (int c = 0; c < 3; ++c) {
                        t.c[c] = (p0[c] * weight[0] + p0[c + 4] * weight[1] + p1[c] * weight[2] + p1[c + 4] * weight[3] + 32768) >> 16;
                    }
                }
                t.a = 255;
                t.material = (k - 2) >> 1;
                return t;
            }
            if (k == 0) {
                t.material = 0;
                return t;
            }
            if (k == 1 && shadow) {
                t.a = 255;
                t.material = 0;
                return t;
            }
        }
    }
    std::int64_t sum[3] = {0, 0, 0};
    std::int64_t alpha = 0;
    std::int64_t other = 0;
    int best = -1;
    for (int i = 0; i < 4; ++i) {
        const int px = ix + (i & 1);
        const int py = iy + (i >> 1);
        if (px < 0 || py < 0 || px >= s.w || py >= s.h) {
            continue;
        }
        const std::size_t at = static_cast<std::size_t>(py) * static_cast<std::size_t>(s.w) + static_cast<std::size_t>(px);
        const int k = s.kind[at];
        if (k == 0) {
            continue;
        }
        const std::uint8_t* c = s.rgba + at * 4;
        const std::int64_t a = std::int64_t{weight[i]} * c[3];
        if ((k == 1) != shadow) {
            other += a;
            continue;
        }
        for (int n = 0; n < 3; ++n) {
            sum[n] += a * c[n];
        }
        alpha += a;
        if (weight[i] > best) {
            best = weight[i];
            t.material = k == 1 ? 0 : (k - 2) >> 1;
        }
    }
    if (alpha <= 0) {
        t.a = shadow ? static_cast<int>((other + 32768) >> 16) : 0;
        t.material = other > 0 && !shadow ? -1 : 0;
        return t;
    }
    for (int n = 0; n < 3; ++n) {
        t.c[n] = static_cast<int>((sum[n] + alpha / 2) / alpha);
    }
    t.a = static_cast<int>(std::min<std::int64_t>((alpha + other + 32768) >> 16, 255));
    return t;
}

} // namespace

MotionMap parseMotionMap(std::span<const std::uint8_t> raw)
{
    ByteReader r(raw, "motion map");
    MotionMap m;
    m.from = r.u32();
    m.to = r.u32();
    m.at = static_cast<float>(r.u16()) / 65536.0f;
    m.cell = r.u8();
    const int unit = r.u8();
    for (auto& c : m.shadow) {
        c = r.u8();
    }
    r.skip(1);
    m.x = static_cast<std::int16_t>(r.u16());
    m.y = static_cast<std::int16_t>(r.u16());
    m.width = r.u16();
    m.height = r.u16();
    const std::size_t w = static_cast<std::size_t>(m.width);
    const std::size_t n = w * static_cast<std::size_t>(m.height);
    constexpr std::size_t kHeader = 24;
    if (m.cell == 0 || unit > 7 || raw.size() != kHeader + n * 5) {
        throw FormatError("motion map: bad sizes");
    }
    const auto flags = raw.subspan(kHeader, n);
    m.flags.assign(flags.begin(), flags.end());
    std::vector<std::array<int, 4>> q(n);
    for (std::size_t c = 0; c < 4; ++c) {
        const auto plane = raw.subspan(kHeader + n * (c + 1), n);
        for (std::size_t i = 0; i < n; ++i) {
            if (!(flags[i] & kThere)) {
                continue;
            }
            const auto like = [&](std::size_t o) { return (flags[o] & kThere) && ((flags[o] ^ flags[i]) & kShadow) == 0; };
            const bool left = i % w != 0 && like(i - 1);
            const bool up = i >= w && like(i - w);
            const bool corner = i % w != 0 && i >= w && like(i - w - 1);
            int p = 0;
            if (left && up && corner) {
                const int l = q[i - 1][c];
                const int u = q[i - w][c];
                const int d = q[i - w - 1][c];
                p = d >= std::max(l, u) ? std::min(l, u) : d <= std::min(l, u) ? std::max(l, u) : l + u - d;
            } else if (left) {
                p = q[i - 1][c];
            } else if (up) {
                p = q[i - w][c];
            }
            // (Kept to a byte: an offset is -128 to 127 of its unit, the two's sum -256 to 254.)
            const int v = p + static_cast<std::int8_t>(plane[i]);
            q[i][c] = c < 2 ? static_cast<std::int8_t>(v) : v;
        }
    }
    const float scale = 0.5f * static_cast<float>(1 << unit);
    m.offsets.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        m.offsets[i] = {static_cast<float>(q[i][0]) * scale, static_cast<float>(q[i][1]) * scale,
                        static_cast<float>(q[i][2] - q[i][0]) * scale, static_cast<float>(q[i][3] - q[i][1]) * scale};
    }
    return m;
}

MotionKey motionKey(PackImage image, const std::array<std::uint8_t, 3>& shadow)
{
    MotionKey k;
    k.image = std::move(image);
    const std::size_t n = k.image.rgba.size() / 4;
    k.kind.resize(n);
    const std::uint8_t* material = k.image.material.size() == n ? k.image.material.data() : nullptr;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint8_t* c = &k.image.rgba[i * 4];
        const int m = material ? material[i] : 0;
        if (c[3] == 0) {
            k.kind[i] = 0;
        } else if (m == 0 && std::abs(c[0] - shadow[0]) <= 3 && std::abs(c[1] - shadow[1]) <= 3 && std::abs(c[2] - shadow[2]) <= 3) {
            k.kind[i] = 1; // (the packs' BC7 keeps the shadow's even colour to a step or two)
        } else {
            k.kind[i] = static_cast<std::uint8_t>(2 + std::min(m, 63) * 2 + (c[3] == 255 ? 1 : 0));
        }
    }
    return k;
}

void composeBetween(const MotionKey& a, const MotionKey& b, const MotionMap& m, PackImage& out)
{
    const Side before = sideOf(a);
    const Side after = sideOf(b);
    const int w = out.pixelWidth;
    const int h = out.pixelHeight;
    const std::size_t n = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    out.rgba.assign(n * 4, 0);
    const bool materials = !a.image.material.empty() || !b.image.material.empty();
    out.material.assign(materials ? n : 0, 0);
    const int scale = out.width > 0 ? w / out.width : 1;
    const int left = out.offsetX * scale;
    const int top = out.offsetY * scale;
    const int cell = m.cell;
    const auto flagAt = [&](int x, int y) -> std::uint8_t {
        return x < 0 || y < 0 || x >= m.width || y >= m.height ? std::uint8_t{0}
                                                              : m.flags[static_cast<std::size_t>(y) * static_cast<std::size_t>(m.width) + static_cast<std::size_t>(x)];
    };
    const auto offsetAt = [&](int x, int y) -> const std::array<float, 4>& {
        return m.offsets[static_cast<std::size_t>(y) * static_cast<std::size_t>(m.width) + static_cast<std::size_t>(x)];
    };
    const auto together = [](const std::array<float, 4>& p, const std::array<float, 4>& q) { // (else another limb, moving its own way)
        return std::max({std::fabs(p[0] - q[0]), std::fabs(p[1] - q[1]), std::fabs(p[2] - q[2]), std::fabs(p[3] - q[3])}) <= 5;
    };
    // Between four cells' middles at a time: cell x cell pixels.
    for (int iy = -1; iy < m.height; ++iy) {
        const int y0 = (m.y + iy) * cell + cell / 2 - top;
        for (int ix = -1; ix < m.width; ++ix) {
            const std::uint8_t flag[4] = {flagAt(ix, iy), flagAt(ix + 1, iy), flagAt(ix, iy + 1), flagAt(ix + 1, iy + 1)};
            if (((flag[0] | flag[1] | flag[2] | flag[3]) & kThere) == 0) {
                continue;
            }
            const std::array<float, 4>* offset[4] = {};
            for (int k = 0; k < 4; ++k) {
                if (flag[k] & kThere) {
                    offset[k] = &offsetAt(ix + (k & 1), iy + (k >> 1));
                }
            }
            const bool even = flag[0] == flag[1] && flag[0] == flag[2] && flag[0] == flag[3] && together(*offset[0], *offset[1]) &&
                              together(*offset[0], *offset[2]) && together(*offset[0], *offset[3]) && together(*offset[1], *offset[2]);
            const int x0 = (m.x + ix) * cell + cell / 2 - left;
            for (int y = std::max(y0, 0); y < std::min(y0 + cell, h); ++y) {
                const float ay = (static_cast<float>(y - y0) + 0.5f) / static_cast<float>(cell);
                for (int x = std::max(x0, 0); x < std::min(x0 + cell, w); ++x) {
                    const float ax = (static_cast<float>(x - x0) + 0.5f) / static_cast<float>(cell);
                    const float weight[4] = {(1 - ax) * (1 - ay), ax * (1 - ay), (1 - ax) * ay, ax * ay};
                    std::array<float, 4> o{};
                    std::uint8_t is = flag[0];
                    float covered = 1;
                    if (even) {
                        for (std::size_t c = 0; c < 4; ++c) {
                            o[c] = weight[0] * (*offset[0])[c] + weight[1] * (*offset[1])[c] + weight[2] * (*offset[2])[c] + weight[3] * (*offset[3])[c];
                        }
                    } else {
                        // The nearest cell there's something in, and those of the others that go with it.
                        int nearest = -1;
                        covered = 0;
                        for (int k = 0; k < 4; ++k) {
                            if (offset[k]) {
                                covered += weight[k];
                                if (nearest < 0 || weight[k] > weight[nearest]) {
                                    nearest = k;
                                }
                            }
                        }
                        if (covered <= 0.2f) {
                            continue;
                        }
                        is = flag[nearest];
                        float total = 0;
                        for (int k = 0; k < 4; ++k) {
                            if (flag[k] == is && together(*offset[k], *offset[nearest])) {
                                total += weight[k];
                                for (std::size_t c = 0; c < 4; ++c) {
                                    o[c] += weight[k] * (*offset[k])[c];
                                }
                            }
                        }
                        for (float& v : o) {
                            v /= total;
                        }
                    }
                    const bool dark = (is & kShadow) != 0;
                    // (What only one of the two shows is taken from that one alone, and only that one is looked at.)
                    int wb = static_cast<int>(m.at * 256 + 0.5f);
                    int wa = 256 - wb;
                    if ((is & (kBefore | kAfter)) == kBefore) {
                        wb = 0;
                    } else if ((is & (kBefore | kAfter)) == kAfter) {
                        wa = 0;
                    }
                    const float cx = static_cast<float>(left + x) + 0.5f;
                    const float cy = static_cast<float>(top + y) + 0.5f;
                    Taken ta;
                    Taken tb;
                    if (wa > 0) {
                        ta = take(before, cx + o[0], cy + o[1], dark);
                        if (ta.material < 0) {
                            wa = 0;
                        }
                    }
                    if (wb > 0) {
                        tb = take(after, cx + o[2], cy + o[3], dark);
                        if (tb.material < 0) {
                            wb = 0;
                        }
                    }
                    const int sum = wa + wb;
                    if (sum <= 0) {
                        continue;
                    }
                    wa *= ta.a;
                    wb *= tb.a;
                    if (wa + wb <= 0) {
                        continue;
                    }
                    int alpha = (wa + wb + sum / 2) / sum;
                    if (covered < 0.45f) { // (the cells' own edge: nothing of the pictures reaches past it)
                        alpha = static_cast<int>(static_cast<float>(alpha) * (covered - 0.2f) * 4 + 0.5f);
                    }
                    const std::size_t at = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
                    std::uint8_t* c = &out.rgba[at * 4];
                    c[3] = static_cast<std::uint8_t>(alpha);
                    if (dark) {
                        std::copy(m.shadow.begin(), m.shadow.end(), c);
                        continue;
                    }
                    // (Two materials aren't mixed: the one there's more of, as it is.)
                    const int material = wa >= wb ? ta.material : tb.material;
                    if (ta.material != tb.material) {
                        (wa >= wb ? wb : wa) = 0;
                    }
                    const int both = wa + wb;
                    for (int k = 0; k < 3; ++k) {
                        c[k] = static_cast<std::uint8_t>((wa * ta.c[k] + wb * tb.c[k] + both / 2) / both);
                    }
                    if (materials) {
                        out.material[at] = static_cast<std::uint8_t>(material);
                    }
                }
            }
        }
    }
}

} // namespace nox::video

#include "noxcore/video/motion_map.hpp"

#include "noxcore/io/byte_reader.hpp"

#include <algorithm>
#include <cmath>

namespace nox::video {

namespace {

constexpr std::uint8_t kBefore = 1;
constexpr std::uint8_t kAfter = 2;
constexpr std::uint8_t kThere = 4;
constexpr std::uint8_t kShadow = 8;

/// One of the two pictures, its pixels' place in the common canvas.
struct Side {
    const std::uint8_t* rgba = nullptr;
    const std::uint8_t* material = nullptr;
    int w = 0;
    int h = 0;
    float x = 0;
    float y = 0;
};

Side sideOf(const PackImage& p)
{
    Side s;
    s.rgba = p.rgba.data();
    s.material = p.material.empty() ? nullptr : p.material.data();
    s.w = p.pixelWidth;
    s.h = p.pixelHeight;
    const int scale = p.width > 0 ? p.pixelWidth / p.width : 1;
    s.x = static_cast<float>(p.offsetX * scale);
    s.y = static_cast<float>(p.offsetY * scale);
    return s;
}

struct Taken {
    float r = 0;
    float g = 0;
    float b = 0;
    float a = 0;
    int material = 0; ///< -1: nothing of the kind asked for is there
};

/// What a picture has at a point (between its pixels: mixed), of the painted shadow alone or of all but it.
Taken take(const Side& s, float x, float y, bool shadow, const std::array<std::uint8_t, 3>& dark)
{
    const float fx = x - s.x - 0.5f;
    const float fy = y - s.y - 0.5f;
    const int ix = static_cast<int>(std::floor(fx));
    const int iy = static_cast<int>(std::floor(fy));
    Taken t;
    if (ix < -1 || iy < -1 || ix >= s.w || iy >= s.h) {
        return t;
    }
    const float ax = fx - static_cast<float>(ix);
    const float ay = fy - static_cast<float>(iy);
    float best = -1;
    float other = 0;
    t.material = -1;
    for (int j = 0; j < 2; ++j) {
        for (int i = 0; i < 2; ++i) {
            const int px = ix + i;
            const int py = iy + j;
            if (px < 0 || py < 0 || px >= s.w || py >= s.h) {
                continue;
            }
            const std::size_t at = static_cast<std::size_t>(py) * static_cast<std::size_t>(s.w) + static_cast<std::size_t>(px);
            const std::uint8_t* c = s.rgba + at * 4;
            if (c[3] == 0) {
                continue;
            }
            const float k = (i ? ax : 1 - ax) * (j ? ay : 1 - ay);
            const float a = k * static_cast<float>(c[3]);
            const int m = s.material ? s.material[at] : 0;
            // (The packs' BC7 keeps the shadow's even colour to a step or two.)
            const bool isDark = m == 0 && std::abs(c[0] - dark[0]) <= 3 && std::abs(c[1] - dark[1]) <= 3 && std::abs(c[2] - dark[2]) <= 3;
            if (isDark != shadow) {
                other += a;
                continue;
            }
            t.r += a * static_cast<float>(c[0]);
            t.g += a * static_cast<float>(c[1]);
            t.b += a * static_cast<float>(c[2]);
            t.a += a;
            if (k > best) {
                best = k;
                t.material = m;
            }
        }
    }
    if (t.a <= 0) {
        t = {};
        t.a = shadow ? other : 0;
        t.material = other > 0 && !shadow ? -1 : 0;
        return t;
    }
    t.r /= t.a;
    t.g /= t.a;
    t.b /= t.a;
    t.a = std::min(t.a + other, 255.0f);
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

void composeBetween(const PackImage& a, const PackImage& b, const MotionMap& m, PackImage& out)
{
    const Side before = sideOf(a);
    const Side after = sideOf(b);
    const int w = out.pixelWidth;
    const int h = out.pixelHeight;
    const std::size_t n = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    out.rgba.assign(n * 4, 0);
    const bool materials = before.material || after.material;
    out.material.assign(materials ? n : 0, 0);
    const int scale = out.width > 0 ? w / out.width : 1;
    const float cell = static_cast<float>(m.cell);
    const auto flagAt = [&](int x, int y) -> std::uint8_t {
        return x < 0 || y < 0 || x >= m.width || y >= m.height ? std::uint8_t{0}
                                                              : m.flags[static_cast<std::size_t>(y) * static_cast<std::size_t>(m.width) + static_cast<std::size_t>(x)];
    };
    for (int y = 0; y < h; ++y) {
        const float cy = static_cast<float>(out.offsetY * scale + y) + 0.5f;
        const float gy = cy / cell - 0.5f - static_cast<float>(m.y);
        const int iy = static_cast<int>(std::floor(gy));
        const float ay = gy - static_cast<float>(iy);
        for (int x = 0; x < w; ++x) {
            const float cx = static_cast<float>(out.offsetX * scale + x) + 0.5f;
            const float gx = cx / cell - 0.5f - static_cast<float>(m.x);
            const int ix = static_cast<int>(std::floor(gx));
            const float ax = gx - static_cast<float>(ix);
            const float weight[4] = {(1 - ax) * (1 - ay), ax * (1 - ay), (1 - ax) * ay, ax * ay};
            const std::uint8_t flag[4] = {flagAt(ix, iy), flagAt(ix + 1, iy), flagAt(ix, iy + 1), flagAt(ix + 1, iy + 1)};
            int nearest = -1;
            float covered = 0;
            for (int k = 0; k < 4; ++k) {
                if (flag[k] & kThere) {
                    covered += weight[k];
                    if (nearest < 0 || weight[k] > weight[nearest]) {
                        nearest = k;
                    }
                }
            }
            if (nearest < 0 || covered <= 0.2f) {
                continue;
            }
            // How far it moves: from the four cells round it, those that go with the nearest.
            const auto offsetAt = [&](int k) -> const std::array<float, 4>& {
                return m.offsets[static_cast<std::size_t>(iy + (k >> 1)) * static_cast<std::size_t>(m.width) + static_cast<std::size_t>(ix + (k & 1))];
            };
            const std::array<float, 4>& own = offsetAt(nearest);
            std::array<float, 4> o{};
            float total = 0;
            for (int k = 0; k < 4; ++k) {
                if (flag[k] != flag[nearest]) {
                    continue;
                }
                const std::array<float, 4>& q = offsetAt(k);
                if (std::max({std::fabs(q[0] - own[0]), std::fabs(q[1] - own[1]), std::fabs(q[2] - own[2]), std::fabs(q[3] - own[3])}) > 5) {
                    continue; // (another limb, moving its own way)
                }
                total += weight[k];
                for (std::size_t c = 0; c < 4; ++c) {
                    o[c] += weight[k] * q[c];
                }
            }
            for (float& v : o) {
                v /= total;
            }
            const bool dark = (flag[nearest] & kShadow) != 0;
            // (What only one of the two shows is taken from that one alone, and only that one is looked at.)
            float wa = (flag[nearest] & kBefore) ? 1 - m.at : 0;
            float wb = (flag[nearest] & kAfter) ? m.at : 0;
            if (wa + wb <= 0) {
                wa = 1 - m.at;
                wb = m.at;
            }
            Taken ta;
            Taken tb;
            ta.material = tb.material = -1;
            if (wa > 0) {
                ta = take(before, cx + o[0], cy + o[1], dark, m.shadow);
            }
            if (wb > 0) {
                tb = take(after, cx + o[2], cy + o[3], dark, m.shadow);
            }
            if (ta.material < 0) {
                wa = 0;
            }
            if (tb.material < 0) {
                wb = 0;
            }
            if (wa + wb <= 0) {
                continue;
            }
            const float sum = wa + wb;
            wa = wa / sum * ta.a;
            wb = wb / sum * tb.a;
            const float alpha = wa + wb;
            if (alpha <= 0) {
                continue;
            }
            const std::size_t at = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
            std::uint8_t* c = &out.rgba[at * 4];
            c[3] = static_cast<std::uint8_t>(alpha * std::min((covered - 0.2f) * 4, 1.0f) + 0.5f);
            if (dark) {
                std::copy(m.shadow.begin(), m.shadow.end(), c);
                continue;
            }
            // (Two materials aren't mixed: the one there's more of, as it is.)
            const int material = wa >= wb ? ta.material : tb.material;
            if (ta.material != tb.material) {
                (wa >= wb ? wb : wa) = 0;
            }
            const float inv = 1 / (wa + wb);
            c[0] = static_cast<std::uint8_t>((wa * ta.r + wb * tb.r) * inv + 0.5f);
            c[1] = static_cast<std::uint8_t>((wa * ta.g + wb * tb.g) * inv + 0.5f);
            c[2] = static_cast<std::uint8_t>((wa * ta.b + wb * tb.b) * inv + 0.5f);
            if (materials) {
                out.material[at] = static_cast<std::uint8_t>(material);
            }
        }
    }
}

} // namespace nox::video

// Finding the shadow painted on the ground in a picture (shadow_mask.hpp).
#include "noxcore/video/shadows/shadow_mask.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace nox::shadows {

namespace {

// From a shadow's pixel to the body's that throws it, for each pixel of height: right and up.
constexpr double kLightX = 0.35, kLightY = 0.55;

/// Where fn(x, y) says, of `of`'s pixels alone.
template <class Fn>
Bits those(const Bits& of, Fn&& fn)
{
    Bits out(of.w, of.h);
    for (int y = 0; y < of.h; ++y) {
        const std::uint64_t* row = of.row(y);
        for (int i = 0; i < of.across; ++i) {
            for (std::uint64_t left = row[i]; left != 0; left &= left - 1) {
                const int x = i * 64 + std::countr_zero(left);
                if (fn(x, y)) {
                    out.set(x, y);
                }
            }
        }
    }
    return out;
}

/// Pieces that hang together, corners counting, as the runs of pixels in each row: `piece` from 1, by where a
/// piece's first pixel comes.
struct Pieces {
    struct Run {
        int y = 0, x0 = 0, x1 = 0; ///< x1: past its last
        int piece = 0;
    };
    std::vector<Run> runs;
    int count = 0;
};

Pieces pieces(const Bits& m)
{
    Pieces p;
    auto& runs = p.runs;
    // (`piece` is the number of an earlier run it hangs on till the end, its own for a piece's first.)
    const auto first = [&](int i) {
        while (runs[static_cast<std::size_t>(i)].piece != i) {
            int& of = runs[static_cast<std::size_t>(i)].piece;
            of = runs[static_cast<std::size_t>(of)].piece;
            i = of;
        }
        return i;
    };
    std::size_t over = 0, overEnd = 0; // the row above's runs
    for (int y = 0; y < m.h; ++y) {
        const std::size_t start = runs.size();
        const std::uint64_t* row = m.row(y);
        for (int i = 0; i < m.across; ++i) {
            for (std::uint64_t left = row[i]; left != 0;) {
                const int from = std::countr_zero(left);
                const int size = std::countr_one(left >> from);
                left = from + size >= 64 ? 0 : left & ~std::uint64_t{0} << (from + size);
                const int x0 = i * 64 + from;
                if (runs.size() > start && runs.back().x1 == x0) {
                    runs.back().x1 = x0 + size; // (on from the word before)
                } else {
                    runs.push_back({y, x0, x0 + size, static_cast<int>(runs.size())});
                }
            }
        }
        std::size_t a = over;
        for (std::size_t b = start; b < runs.size(); ++b) {
            while (a < overEnd && runs[a].x1 < runs[b].x0) {
                ++a;
            }
            for (std::size_t k = a; k < overEnd && runs[k].x0 <= runs[b].x1; ++k) {
                const int one = first(static_cast<int>(k));
                const int two = first(static_cast<int>(b));
                runs[static_cast<std::size_t>(std::max(one, two))].piece = std::min(one, two);
            }
        }
        over = start;
        overEnd = runs.size();
    }
    // (Each run's `piece` is one before it, or itself: numbered in order, that one has its number by then.)
    for (std::size_t i = 0; i < runs.size(); ++i) {
        const auto of = static_cast<std::size_t>(runs[i].piece);
        runs[i].piece = of == i ? ++p.count : runs[of].piece;
    }
    return p;
}

/// How many of each piece's pixels `in` has.
std::vector<int> counts(const Pieces& p, const Bits& in)
{
    std::vector<int> n(static_cast<std::size_t>(p.count) + 1, 0);
    for (const auto& r : p.runs) {
        n[static_cast<std::size_t>(r.piece)] += in.countRun(r.y, r.x0, r.x1);
    }
    return n;
}

/// How many each has.
std::vector<int> sizes(const Pieces& p)
{
    std::vector<int> n(static_cast<std::size_t>(p.count) + 1, 0);
    for (const auto& r : p.runs) {
        n[static_cast<std::size_t>(r.piece)] += r.x1 - r.x0;
    }
    return n;
}

/// Takes the pieces fn(number) says out of a picture that has them.
template <class Fn>
void drop(Bits& from, const Pieces& p, Fn&& fn)
{
    for (const auto& r : p.runs) {
        if (fn(static_cast<std::size_t>(r.piece))) {
            from.clearRun(r.y, r.x0, r.x1);
        }
    }
}

/// Grown by a pixel: to the sides, and over the corners too.
Bits grown(const Bits& m, bool corners)
{
    Bits out(m.w, m.h);
    if (m.across == 0) {
        return out;
    }
    for (int y = 0; y < m.h; ++y) {
        const std::uint64_t* row = m.row(y);
        std::uint64_t* to = out.row(y);
        for (int i = 0; i < m.across; ++i) {
            to[i] = row[i] | movedWord(row, m.across, i, 1) | movedWord(row, m.across, i, -1);
        }
        to[m.across - 1] &= out.end();
    }
    if (!corners) {
        for (int y = 0; y < m.h; ++y) {
            for (int i = 0; i < m.across; ++i) {
                out.row(y)[i] |= (y > 0 ? m.row(y - 1)[i] : 0) | (y + 1 < m.h ? m.row(y + 1)[i] : 0);
            }
        }
        return out;
    }
    for (int i = 0; i < m.across; ++i) {
        std::uint64_t before = 0;
        for (int y = 0; y < m.h; ++y) {
            std::uint64_t& here = out.row(y)[i];
            const std::uint64_t was = here;
            here |= before | (y + 1 < m.h ? out.row(y + 1)[i] : 0);
            before = was;
        }
    }
    return out;
}

/// Shrunk by a pixel, all round and at the picture's edges: what has no other than its own beside it.
Bits shrunk(const Bits& m, bool corners)
{
    Bits out(m.w, m.h);
    if (m.across == 0) {
        return out;
    }
    Bits sides(m.w, m.h);
    for (int y = 0; y < m.h; ++y) {
        const std::uint64_t* row = m.row(y);
        for (int i = 0; i < m.across; ++i) {
            sides.row(y)[i] = row[i] & movedWord(row, m.across, i, 1) & movedWord(row, m.across, i, -1);
        }
    }
    const Bits& over = corners ? sides : m;
    for (int y = 1; y + 1 < m.h; ++y) {
        for (int i = 0; i < m.across; ++i) {
            out.row(y)[i] = sides.row(y)[i] & over.row(y - 1)[i] & over.row(y + 1)[i];
        }
    }
    return out;
}

/// What of it a block of side x side pixels fits into.
Bits opened(const Bits& m, int side)
{
    // Where such a block can have its first corner, then all of each.
    Bits at = m;
    for (int k = 1; k < side; ++k) {
        at &= moved(m, k, 0);
    }
    const Bits rows = at;
    for (int k = 1; k < side; ++k) {
        at &= moved(rows, 0, k);
    }
    Bits wide = at;
    for (int k = 1; k < side; ++k) {
        wide |= moved(at, -k, 0);
    }
    Bits out = wide;
    for (int k = 1; k < side; ++k) {
        out |= moved(wide, 0, -k);
    }
    return out;
}

/// Which of `of`'s pixels have some body up and to the right, along the painted light.
Bits underLight(const Bits& body, const Bits& of)
{
    struct Step {
        int x = 0, y = 0;
    };
    static const std::vector<Step> kSteps = [] {
        std::vector<Step> out;
        for (double t = 2; t < 150; t += 2.5) {
            out.push_back({static_cast<int>(std::lround(kLightX * t)), static_cast<int>(std::lround(kLightY * t))});
        }
        return out;
    }();
    const Bits fat = grown(body, true);
    Bits out(of.w, of.h);
    for (int y = 0; y < of.h; ++y) {
        const std::uint64_t* wanted = of.row(y);
        for (int i = 0; i < of.across; ++i) {
            if (wanted[i] == 0) {
                continue;
            }
            std::uint64_t found = 0;
            for (const Step& s : kSteps) {
                if (s.x >= of.w || s.y > y) {
                    break;
                }
                found |= movedWord(fat.row(y - s.y), fat.across, i, s.x);
                if ((wanted[i] & ~found) == 0) {
                    break;
                }
            }
            out.row(y)[i] = found & wanted[i];
        }
    }
    return out;
}

/// Solid things: gives back dark parts of the thing that have the shadow's colour.
Bits keepGaps(const Bits& seen, Bits mask)
{
    constexpr int kWidth = 3, kSmall = 40;
    if (!mask.any()) {
        return mask;
    }
    // Narrow gaps: up to kWidth pixels of the shadow's colour with the thing at both ends.
    const Bits body = seen - mask;
    Bits gap(mask.w, mask.h);
    for (const auto& d : {std::array{1, 0}, std::array{0, 1}, std::array{1, 1}, std::array{-1, 1}}) {
        // From which pixels it's so many steps through the mask to the thing, each way.
        std::array<std::array<Bits, kWidth>, 2> steps;
        for (const int way : {0, 1}) {
            const int sign = way == 0 ? -1 : 1;
            Bits through = mask;
            for (int i = 1; i <= kWidth; ++i) {
                steps[static_cast<std::size_t>(way)][static_cast<std::size_t>(i - 1)] = through & moved(body, sign * i * d[0], sign * i * d[1]);
                through &= moved(mask, sign * i * d[0], sign * i * d[1]);
            }
        }
        for (int one = 1; one <= kWidth; ++one) {
            for (int two = 1; two <= kWidth && one + two <= kWidth + 1; ++two) {
                gap |= steps[0][static_cast<std::size_t>(one - 1)] & steps[1][static_cast<std::size_t>(two - 1)];
            }
        }
    }
    mask -= gap;
    // Thin slivers along the right or the lower edge: the thing's own outline.
    if (const Pieces p = pieces(mask); p.count > 1) {
        const Bits rest = seen - mask;
        Bits open(seen.w, seen.h);
        for (int y = 0; y < open.h; ++y) {
            open.setRun(y, 0, open.w);
        }
        open -= seen;
        const auto size = sizes(p);
        const auto fat = counts(p, opened(mask, 2));
        const auto left = counts(p, moved(rest, -1, 0) | moved(rest, 0, -1) | moved(rest, -1, -1));
        const auto right = counts(p, moved(open, 1, 0) | moved(open, 0, 1) | moved(open, 1, 1));
        drop(mask, p, [&](std::size_t n) {
            return size[n] < kSmall && fat[n] <= 0.25 * size[n] && left[n] >= 0.7 * size[n] && right[n] >= 0.7 * size[n];
        });
    }
    // Openings: patches that barely meet the outside, such as the mouth of a pipe or a well.
    if (const Pieces p = pieces(mask); p.count > 0) {
        const auto size = sizes(p);
        const auto in8 = counts(p, shrunk(seen, true));
        const auto in4 = counts(p, shrunk(seen, false));
        drop(mask, p, [&](std::size_t n) {
            const int touch8 = size[n] - in8[n];
            const int touch4 = size[n] - in4[n];
            return !(touch8 > 0 && (size[n] < 24 || touch4 >= std::max(4.0, 0.05 * size[n])));
        });
    }
    return mask;
}

int brightest(const Picture& p, int x, int y)
{
    const std::uint8_t* q = &p.rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(p.w) + static_cast<std::size_t>(x)) * 4];
    return std::max({q[0], q[1], q[2]});
}

bool takesColour(const Picture& p, int x, int y)
{
    return !p.material.empty() && p.material[static_cast<std::size_t>(y) * static_cast<std::size_t>(p.w) + static_cast<std::size_t>(x)] != 0;
}

/// A bit a pixel, by fn of its four bytes as one word.
template <class Fn>
Bits byColour(const Picture& p, Fn&& fn)
{
    Bits out(p.w, p.h);
    const std::uint8_t* q = p.rgba.data();
    for (int y = 0; y < p.h; ++y) {
        std::uint64_t* row = out.row(y);
        for (int x = 0; x < p.w; x += 64) {
            const int n = std::min(p.w - x, 64);
            std::uint64_t word = 0;
            for (int b = 0; b < n; ++b) {
                std::uint32_t c;
                std::memcpy(&c, q + b * 4, 4);
                word |= static_cast<std::uint64_t>(fn(c)) << b;
            }
            row[x >> 6] = word;
            q += n * 4;
        }
    }
    return out;
}

std::uint32_t asWord(const Colour& c, std::uint8_t alpha)
{
    const std::array<std::uint8_t, 4> bytes{c[0], c[1], c[2], alpha};
    return std::bit_cast<std::uint32_t>(bytes);
}

} // namespace

Bits seenPixels(const Picture& p)
{
    const std::uint32_t alpha = asWord({0, 0, 0}, 0xFF);
    return byColour(p, [&](std::uint32_t c) { return (c & alpha) != 0; });
}

Bits recolourable(const Picture& p)
{
    Bits out(p.w, p.h);
    for (int y = 0; y < p.h && !p.material.empty(); ++y) {
        for (int x = 0; x < p.w; ++x) {
            out.set(x, y, takesColour(p, x, y));
        }
    }
    return out;
}

Bits keepOutline(const Bits& seen, const Bits& mask)
{
    constexpr int kSmall = 40;
    const Pieces p = pieces(mask);
    if (p.count < 2) {
        return mask;
    }
    const auto size = sizes(p);
    const auto fat = counts(p, opened(mask, 2));
    const auto hug = counts(p, grown(seen - mask, false));
    const auto largest = static_cast<std::size_t>(std::ranges::max_element(size) - size.begin());
    Bits out = mask;
    drop(out, p, [&](std::size_t n) { return n != largest && size[n] < kSmall && fat[n] <= 0.4 * size[n] && hug[n] >= 0.7 * size[n]; });
    return out;
}

Bits keepThin(const Bits& seenAt, const Bits& maskAt)
{
    constexpr int kLong = 9, kTip = 4, kEdge = 8;
    if (!maskAt.any()) {
        return maskAt;
    }
    const auto padded = [&](const Bits& m) { return moved(m, m.w + 2 * kEdge, m.h + 2 * kEdge, -kEdge, -kEdge); };
    const Bits seen = padded(seenAt);
    const Bits mask = padded(maskAt);
    const Bits body = seen - mask;
    // Long parts of the body that are at most two pixels thick.
    Bits thin = body - opened(body, 3);
    {
        const Pieces strips = pieces(thin);
        struct Span {
            int x0 = 1 << 20, y0 = 1 << 20, x1 = -1, y1 = -1;
        };
        std::vector<Span> spans(static_cast<std::size_t>(strips.count) + 1);
        for (const auto& r : strips.runs) {
            Span& s = spans[static_cast<std::size_t>(r.piece)];
            s = {std::min(s.x0, r.x0), std::min(s.y0, r.y), std::max(s.x1, r.x1 - 1), std::max(s.y1, r.y)};
        }
        drop(thin, strips, [&](std::size_t n) { return std::max(spans[n].x1 - spans[n].x0, spans[n].y1 - spans[n].y0) + 1 < kLong; });
    }
    if (!thin.any()) {
        return maskAt;
    }
    Bits open(seen.w, seen.h);
    for (int y = 0; y < open.h; ++y) {
        open.setRun(y, 0, open.w);
    }
    open -= seen;
    // The candidates: with neither neighbour the body's, on the one axis or the other. Which way the part runs there,
    // from its pixels in the 7 x 7 about each one: flatter than it's upright.
    const std::array<Bits, 2> alone{thin - moved(body, -1, 0) - moved(body, 1, 0), thin - moved(body, 0, -1) - moved(body, 0, 1)};
    const Bits flat = those(alone[0] | alone[1], [&](int x, int y) {
        // (Of seven pixels in a row, 3 to the left first: how many, their places' sum and that of the squares.)
        struct Sum {
            std::int8_t n = 0, x = 0, xx = 0;
        };
        static constexpr auto kSums = [] {
            std::array<Sum, 128> out{};
            for (int v = 0; v < 128; ++v) {
                for (int b = 0; b < 7; ++b) {
                    if ((v >> b & 1) != 0) {
                        Sum& s = out[static_cast<std::size_t>(v)];
                        s = {static_cast<std::int8_t>(s.n + 1), static_cast<std::int8_t>(s.x + b - 3),
                             static_cast<std::int8_t>(s.xx + (b - 3) * (b - 3))};
                    }
                }
            }
            return out;
        }();
        int n = 0, sx = 0, sy = 0, sxx = 0, syy = 0;
        for (int dy = -3; dy <= 3; ++dy) {
            if (y + dy < 0 || y + dy >= thin.h) {
                continue;
            }
            const Sum& s = kSums[movedWord(thin.row(y + dy), thin.across, 0, x - 3) & 127];
            n += s.n;
            sx += s.x;
            sxx += s.xx;
            sy += dy * s.n;
            syy += dy * dy * s.n;
        }
        return n * sxx - sx * sx > 3 * (n * syy - sy * sy);
    });
    Bits back(mask.w, mask.h);
    // The shaded side comes first: left of an upright part, below a flat one.
    for (const bool lying : {false, true}) {
        const int nx = lying ? 0 : -1;
        const int ny = lying ? 1 : 0;
        const Bits one = lying ? alone[1] & flat : alone[0] - flat;
        const Bits a = moved(one, -nx, -ny) & mask;
        Bits b = moved(one, nx, ny) & mask;
        // At most two pixels of the shadow's colour, then the outside: an edge, not a shadow.
        const auto narrow = [&](const Bits& m, int dx, int dy) {
            return m & (moved(open, dx, dy) | (moved(mask, dx, dy) & moved(open, 2 * dx, 2 * dy)));
        };
        // The other side is used only where it alone is a narrow edge.
        b = narrow(b, -nx, -ny) - moved(narrow(a, nx, ny), 2 * nx, 2 * ny);
        back |= b | (a - moved(b, -2 * nx, -2 * ny));
    }
    // One or two pixels on their own are only the shadow meeting a foot or a leg's tip.
    {
        const Pieces p = pieces(grown(back, true));
        const auto n = counts(p, back);
        drop(back, p, [&](std::size_t k) { return n[k] < 3; });
    }
    Bits out = mask - back;
    // The tip: a few pixels of the shadow's colour left over at the end.
    const Pieces p = pieces(out);
    const auto size = sizes(p);
    const auto beside = counts(p, grown(back, true));
    drop(out, p, [&](std::size_t n) { return size[n] <= kTip && beside[n] > 0; });
    return moved(out, maskAt.w, maskAt.h, kEdge, kEdge);
}

Bits dropCrumbs(const Picture& p, const Colour& key, const Bits& mask)
{
    if (!mask.any()) {
        return mask;
    }
    const Pieces parts = pieces(seenPixels(p) - mask);
    // (Whether it's beside the shadow and all dark.)
    const auto beside = counts(parts, grown(mask, true));
    // (As dark as the shadow, or two shades more: some have a rim of another near black.)
    const int darkest = std::max({key[0], key[1], key[2]}) + 16;
    std::vector<char> goes(beside.size(), 0);
    for (std::size_t n = 1; n < goes.size(); ++n) {
        goes[n] = beside[n] > 0 ? 1 : 0;
    }
    for (const auto& r : parts.runs) {
        char& dark = goes[static_cast<std::size_t>(r.piece)];
        for (int x = r.x0; x < r.x1 && dark != 0; ++x) {
            dark = brightest(p, x, r.y) <= darkest && !takesColour(p, x, r.y) ? 1 : 0;
        }
    }
    Bits out = mask;
    for (const auto& r : parts.runs) {
        if (goes[static_cast<std::size_t>(r.piece)] != 0) {
            out.setRun(r.y, r.x0, r.x1);
        }
    }
    return out;
}

Bits takeWhole(const Picture& p, const Colour& key, const Bits& mask)
{
    const std::uint32_t colour = asWord(key, 0);
    const std::uint32_t alpha = asWord({0, 0, 0}, 0xFF);
    Bits same = byColour(p, [&](std::uint32_t c) { return (c & ~alpha) == colour && (c & alpha) != 0; }) - mask;
    same = those(same, [&](int x, int y) { return !takesColour(p, x, y); });
    const auto parts = pieces(same);
    const auto size = sizes(parts);
    const auto fat = counts(parts, opened(same, 2));
    drop(same, parts, [&](std::size_t n) { return size[n] < 6 || fat[n] == 0; });
    return mask | same;
}

Bits keepSpeckles(const Bits& seen, const Bits& mask)
{
    constexpr int kReach = 2;
    Bits solid = opened(mask, 3);
    Bits inside = seen; // what's farther than that from the outside
    for (int i = 0; i < kReach; ++i) {
        solid = grown(solid, true) & mask;
        inside = shrunk(inside, true);
    }
    return mask & (solid | (mask - inside));
}

Bits shadowMask(const Picture& p, const Colour& key, const Bits* body, bool solid)
{
    const std::uint32_t colour = asWord(key, 0xFF);
    Bits same = byColour(p, [&](std::uint32_t c) { return c == colour; });
    if (!p.material.empty()) {
        same = those(same, [&](int x, int y) { return !takesColour(p, x, y); });
    }
    const Pieces patches = pieces(same);
    if (patches.count == 0) {
        return same;
    }
    const Bits seen = seenPixels(p);
    // 1. A patch counts if it touches the outside or is big: shut in specks are pupils, creases and gaps.
    const auto size = sizes(patches);
    const auto within = counts(patches, shrunk(seen, true));
    Bits out = same;
    drop(out, patches, [&](std::size_t n) { return within[n] == size[n] && size[n] < 24; });
    // 2. Most of it must have some body up and to the right: this drops black hair and helmets.
    Bits rest = seen - out;
    if (body) {
        rest |= *body;
    }
    const auto hits = counts(patches, underLight(rest, out));
    drop(out, patches, [&](std::size_t n) { return hits[n] < 0.6 * size[n]; });
    // 3. Tiny dark specks left hanging beside the shadow go with it.
    if (out.any()) {
        const Pieces bits = pieces(seen - out);
        const auto n = sizes(bits);
        const auto beside = counts(bits, grown(out, true));
        std::vector<int> bright(n.size(), 0);
        const auto speck = [&](int k) { return n[static_cast<std::size_t>(k)] <= 6 && beside[static_cast<std::size_t>(k)] > 0; };
        for (const auto& r : bits.runs) {
            for (int x = r.x0; x < r.x1 && speck(r.piece); ++x) {
                int& b = bright[static_cast<std::size_t>(r.piece)];
                b = std::max(b, brightest(p, x, r.y));
            }
        }
        for (const auto& r : bits.runs) {
            if (bits.count > 1 && speck(r.piece) && bright[static_cast<std::size_t>(r.piece)] <= 72) {
                out.setRun(r.y, r.x0, r.x1);
            }
        }
    }
    // 4. The dark parts of the figure or the thing itself given back.
    if (solid) {
        return keepGaps(seen, std::move(out));
    }
    return body ? out : keepThin(seen, keepOutline(seen, out));
}

} // namespace nox::shadows

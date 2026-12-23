// A picture's pixels as bits, 64 to a word: what the shadow masks are worked out with (shadow_mask.hpp). A step that looks
// at every pixel's neighbours moves whole rows over each other instead, so it takes a few operations for 64 pixels.
#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace nox::shadows {

/// Pixels that are set or not. Outside the picture none is.
struct Bits {
    int w = 0, h = 0;
    int across = 0; ///< words in a row
    std::vector<std::uint64_t> words; ///< row by row, a pixel's bit from the lowest up; those past w are 0

    Bits() = default;
    Bits(int width, int height)
        : w(width), h(height), across((width + 63) / 64), words(static_cast<std::size_t>(across) * static_cast<std::size_t>(height), 0)
    {
    }
    std::uint64_t* row(int y) { return words.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(across); }
    const std::uint64_t* row(int y) const { return words.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(across); }
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h; }
    bool get(int x, int y) const { return inside(x, y) && (row(y)[x >> 6] >> (x & 63) & 1) != 0; }
    void set(int x, int y, bool v = true)
    {
        const std::uint64_t bit = std::uint64_t{1} << (x & 63);
        std::uint64_t& word = row(y)[x >> 6];
        word = v ? word | bit : word & ~bit;
    }
    bool any() const
    {
        for (const std::uint64_t v : words) {
            if (v != 0) {
                return true;
            }
        }
        return false;
    }
    int count() const
    {
        int n = 0;
        for (const std::uint64_t v : words) {
            n += std::popcount(v);
        }
        return n;
    }
    bool operator==(const Bits&) const = default;

    /// The last word's bits that are pixels.
    std::uint64_t end() const { return (w & 63) == 0 ? ~std::uint64_t{0} : (std::uint64_t{1} << (w & 63)) - 1; }
    /// Pixels x0 up to x1 (not itself) of a row: how many are set, set them, or clear them.
    int countRun(int y, int x0, int x1) const
    {
        int n = 0;
        eachWord(x0, x1, [&](int i, std::uint64_t m) { n += std::popcount(row(y)[i] & m); });
        return n;
    }
    void setRun(int y, int x0, int x1)
    {
        eachWord(x0, x1, [&](int i, std::uint64_t m) { row(y)[i] |= m; });
    }
    void clearRun(int y, int x0, int x1)
    {
        eachWord(x0, x1, [&](int i, std::uint64_t m) { row(y)[i] &= ~m; });
    }

    Bits& operator|=(const Bits& o) { return with(o, [](std::uint64_t a, std::uint64_t b) { return a | b; }); }
    Bits& operator&=(const Bits& o) { return with(o, [](std::uint64_t a, std::uint64_t b) { return a & b; }); }
    /// Without o's.
    Bits& operator-=(const Bits& o) { return with(o, [](std::uint64_t a, std::uint64_t b) { return a & ~b; }); }
    friend Bits operator|(Bits a, const Bits& b) { return a |= b; }
    friend Bits operator&(Bits a, const Bits& b) { return a &= b; }
    friend Bits operator-(Bits a, const Bits& b) { return a -= b; }

private:
    template <class Fn>
    static void eachWord(int x0, int x1, Fn&& fn)
    {
        for (int x = x0; x < x1;) {
            const int next = (x | 63) + 1;
            std::uint64_t m = ~std::uint64_t{0} << (x & 63);
            if (next > x1) {
                m &= ~std::uint64_t{0} >> (next - x1);
            }
            fn(x >> 6, m);
            x = next;
        }
    }
    template <class Fn>
    Bits& with(const Bits& o, Fn&& fn)
    {
        for (std::size_t i = 0; i < words.size(); ++i) {
            words[i] = fn(words[i], o.words[i]);
        }
        return *this;
    }
};

/// The word at `i` of a row whose pixels have moved `dx` to the left (to the right if it's less than 0).
inline std::uint64_t movedWord(const std::uint64_t* row, int across, int i, int dx)
{
    const auto at = [&](int k) { return k >= 0 && k < across ? row[k] : std::uint64_t{0}; };
    const int from = i + (dx >> 6);
    const int by = dx & 63;
    return by == 0 ? at(from) : at(from) >> by | at(from + 1) << (64 - by);
}

/// A w x h picture whose pixel (x, y) is m's (x + dx, y + dy).
inline Bits moved(const Bits& m, int w, int h, int dx, int dy)
{
    Bits out(w, h);
    for (int y = 0; y < h; ++y) {
        if (y + dy < 0 || y + dy >= m.h || out.across == 0) {
            continue;
        }
        const std::uint64_t* from = m.row(y + dy);
        std::uint64_t* to = out.row(y);
        for (int i = 0; i < out.across; ++i) {
            to[i] = movedWord(from, m.across, i, dx);
        }
        to[out.across - 1] &= out.end();
    }
    return out;
}
inline Bits moved(const Bits& m, int dx, int dy) { return moved(m, m.w, m.h, dx, dy); }

} // namespace nox::shadows

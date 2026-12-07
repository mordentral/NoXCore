// Points on a map by where they stand (world units): a frame's draw, its sight and its sounds ask for
// the map's objects, lights, sound sources or floor tiles in and round the view without looking at
// every one the map has. No SDL: the tests use it too.
//
// The grid holds indices into the list it was built from, in square cells of kCell world units
// over a map (a point past the map's edges goes in the edge's cell; one that isn't a number, or is
// far past any map, is in every find). Whoever owns the list builds the grid again whenever its points move or the list
// changes (MapView: at a map's load, setObjects, and a changed floor before its next draw), so it
// never holds a stale index.
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace noxsdl {

class PointGrid {
public:
    static constexpr float kCell = 128; ///< world units a cell
    static constexpr int kCells = 48;   ///< cells a side (6144 units: past a map's 256 wall cells of 23)

    /// The grid of `count` points, point i at `at(i)` (a pair of floats, x then y), in place of
    /// what it held.
    template <class At>
    void build(std::size_t count, At&& at)
    {
        build(count, at, [](std::size_t) { return false; });
    }
    /// The same, with the points `always(i)` says are in every find, wherever they stand.
    template <class At, class Always>
    void build(std::size_t count, At&& at, Always&& always)
    {
        // A counting sort by cell: each cell's points stay in the list's order.
        start_.fill(0);
        cellOf_.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            const auto [x, y] = at(i);
            const int c = always(i) ? static_cast<int>(kNowhere) : cellIndex(x, y);
            cellOf_[i] = c;
            ++start_[static_cast<std::size_t>(c) + 1];
        }
        for (std::size_t c = 1; c < start_.size(); ++c) {
            start_[c] += start_[c - 1];
        }
        entries_.resize(count);
        std::array<std::uint32_t, kCells * kCells + 2> next = start_;
        for (std::size_t i = 0; i < count; ++i) {
            entries_[next[static_cast<std::size_t>(cellOf_[i])]++] = static_cast<std::uint32_t>(i);
        }
        count_ = count;
        marks_.assign((count + 63) / 64, 0);
    }

    /// How many points the grid was built from.
    std::size_t size() const { return count_; }

    /// The indices of the points that may be in the world rectangle [left, right] x [top, bottom]
    /// (those in the cells it touches: the caller's own test on each keeps exactly the points a
    /// walk of the whole list keeps), ascending: the list's order. `out` is replaced. (One
    /// thread at a time: it marks what it finds in the grid's own scratch.)
    void find(float left, float top, float right, float bottom, std::vector<std::uint32_t>& out) const
    {
        out.clear();
        if (count_ == 0) {
            return;
        }
        // (A side that isn't a number: the whole map.)
        const int x0 = left == left ? axis(left) : 0;
        const int y0 = top == top ? axis(top) : 0;
        const int x1 = right == right ? axis(right) : kCells - 1;
        const int y1 = bottom == bottom ? axis(bottom) : kCells - 1;
        std::uint32_t lo = ~0u;
        std::uint32_t hi = 0;
        const auto take = [&](std::size_t c) {
            for (std::uint32_t e = start_[c]; e < start_[c + 1]; ++e) {
                const std::uint32_t i = entries_[e];
                marks_[i >> 6] |= std::uint64_t{1} << (i & 63);
                lo = std::min(lo, i);
                hi = std::max(hi, i);
            }
        };
        for (int cy = y0; cy <= y1; ++cy) {
            for (int cx = x0; cx <= x1; ++cx) {
                take(static_cast<std::size_t>(cy) * kCells + static_cast<std::size_t>(cx));
            }
        }
        take(kNowhere); // (the points that aren't numbers or are far off: in every rectangle)
        if (lo > hi) {
            return;
        }
        for (std::uint32_t word = lo >> 6; word <= hi >> 6; ++word) {
            std::uint64_t m = std::exchange(marks_[word], 0);
            while (m != 0) {
                out.push_back(word * 64 + static_cast<std::uint32_t>(std::countr_zero(m)));
                m &= m - 1;
            }
        }
    }

private:
    /// The last slot: the points whose place isn't a number or is further than kFar from the
    /// map's corner (no map's: a caller's own test on one may do anything with it), and those
    /// built to be in every find.
    static constexpr std::size_t kNowhere = kCells * kCells;
    static constexpr float kFar = 1e6f;
    /// A coordinate's cell along one axis, kept to the grid (a point past an edge is in its cell).
    static int axis(float v)
    {
        return static_cast<int>(std::clamp(std::floor(v / kCell), 0.0f, static_cast<float>(kCells - 1)));
    }
    static int cellIndex(float x, float y)
    {
        if (!(std::abs(x) <= kFar && std::abs(y) <= kFar)) {
            return static_cast<int>(kNowhere);
        }
        return axis(y) * kCells + axis(x);
    }
    /// Cell c's points are entries_[start_[c], start_[c + 1]), each cell's in the list's order.
    std::array<std::uint32_t, kCells * kCells + 2> start_{};
    std::vector<std::uint32_t> entries_;
    std::vector<int> cellOf_; ///< build's scratch
    std::size_t count_ = 0;
    /// find()'s marks, a bit a point by its index: all clear between calls.
    mutable std::vector<std::uint64_t> marks_;
};

} // namespace noxsdl

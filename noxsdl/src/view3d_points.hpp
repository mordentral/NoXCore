// The 3D view's walls in reach, looked up by place while a frame builds them: one table, cleared by a stamp and used
// again each frame.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace nox::map {
struct Wall;
}

namespace noxsdl {

class WallPoints {
public:
    struct Entry {
        std::uint64_t key = 0;
        std::uint32_t stamp = 0;
        std::uint8_t ways = 0;                 ///< a point: the ways arms leave it, a bit per compass octant
        int ends = 0;                          ///< a point: how many arms end there
        const nox::map::Wall* wall = nullptr; ///< a cell: its wall
    };

    void clear()
    {
        if (slots_.empty()) {
            slots_.resize(4096);
        }
        ++stamp_;
        used_ = 0;
    }
    /// A place in the world (its whole unit); with `material`, that wall set's own count there.
    static std::uint64_t point(float x, float y, int material = -1)
    {
        return std::uint64_t{static_cast<std::uint16_t>(std::lround(x))} | std::uint64_t{static_cast<std::uint16_t>(std::lround(y))} << 16 |
               static_cast<std::uint64_t>(material + 1) << 32;
    }
    static std::uint64_t cell(std::uint16_t wallKey) { return std::uint64_t{1} << 48 | wallKey; }

    /// The key's, made if it isn't there. (Good till the next at().)
    Entry& at(std::uint64_t key)
    {
        if (used_ * 2 >= slots_.size()) {
            grow();
        }
        Entry& e = slots_[slot(key)];
        if (e.stamp != stamp_) {
            e = {key, stamp_};
            ++used_;
        }
        return e;
    }
    /// The key's, or an empty one.
    const Entry& find(std::uint64_t key) const
    {
        static constexpr Entry kNone{};
        if (slots_.empty()) {
            return kNone;
        }
        const Entry& e = slots_[slot(key)];
        return e.stamp == stamp_ ? e : kNone;
    }

private:
    std::size_t slot(std::uint64_t key) const
    {
        const std::size_t mask = slots_.size() - 1;
        std::size_t i = static_cast<std::size_t>((key * 0x9E3779B97F4A7C15ull) >> 40) & mask;
        while (slots_[i].stamp == stamp_ && slots_[i].key != key) {
            i = (i + 1) & mask;
        }
        return i;
    }
    void grow()
    {
        const std::vector<Entry> old = std::move(slots_);
        slots_.assign(old.size() * 2, {});
        for (const Entry& e : old) {
            if (e.stamp == stamp_) {
                slots_[slot(e.key)] = e;
            }
        }
    }

    std::vector<Entry> slots_; ///< a power of two
    std::uint32_t stamp_ = 0;
    std::size_t used_ = 0;
};

} // namespace noxsdl

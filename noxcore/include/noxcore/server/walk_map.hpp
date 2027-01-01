// Which parts of a map a player can walk between, by the walls' lines alone (noxcpp's own; the
// game has no such map: its path finder gives up after 1024 tiles). Used where the whole map
// matters: the editor's Play From Here, and the co-op campaign's look at who a shut door or wall
// has cut off from the party. Made when it's wanted, never each frame.
//
// Each cell is split by its two diagonals into four triangles (0 its top, 1 right, 2 bottom,
// 3 left); two triangles of a cell meet unless a wall's half diagonal lies between them, and a
// triangle meets the one across its cell side always (the game's walls lie only on the
// diagonals). Floors, water and solid things aren't looked at.
#pragma once

#include "noxcore/server/world.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace nox::server {

class WalkMap {
public:
    enum class Doors : std::uint8_t {
        Open,        ///< every door opens: walked through
        LockedStand, ///< one locked as by a script or a mechanism (lock 5: no key opens it) is a wall
    };
    explicit WalkMap(const World& w, Doors doors = Doors::Open);

    /// The ways a map leads on by its lifts and teleporters (each way) and its pits (down), for
    /// floodOn. `all`: those switched off too.
    void addTransits(const World& w, bool all);

    /// The triangle (x, y) is in; -1 off the grid.
    static int triangleAt(float x, float y);

    /// Floods from `start` what isn't labelled yet with `label`.
    void flood(int start, std::uint8_t label);
    /// The same, and on through the transits from wherever it comes.
    void floodOn(int start, std::uint8_t label);

    std::uint8_t label(int triangle) const { return triangle < 0 ? 0 : label_[static_cast<std::size_t>(triangle)]; }
    std::uint8_t labelAt(float x, float y) const { return label(triangleAt(x, y)); }
    /// A wall-free cell's label (its four triangles meet).
    std::uint8_t cellLabel(int cx, int cy) const { return label_[static_cast<std::size_t>((cy * kGrid + cx) * 4)]; }

private:
    static constexpr int kGrid = 256;
    static constexpr std::uint8_t kTopLeft = 1, kTopRight = 2, kBottomRight = 4, kBottomLeft = 8;
    std::vector<std::uint8_t> arms_;            ///< by cell: its half diagonals
    std::vector<std::uint8_t> label_;           ///< by triangle (0: not reached)
    std::vector<std::pair<int, int>> transits_; ///< from a triangle to another
};

} // namespace nox::server

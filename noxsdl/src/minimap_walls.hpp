// The in-game map's wall shapes (minimap.hpp): each wall direction's lines in its cell, and which
// way those lines are stepped.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace noxsdl {

/// One line of a wall's shape: from (x1, y1) to (x2, y2) in half cells from the cell's top left
/// (0 its edge, 1 its centre, 2 the far edge).
struct MinimapWallLine {
    std::uint8_t x1, y1, x2, y2;
};

/// A wall direction's shape: one or two lines.
struct MinimapWallShape {
    std::uint8_t count;
    std::array<MinimapWallLine, 2> lines;
};

/// The shapes by wall direction, as the game's minimap draws them (cell side a, centre a / 2):
/// 0 and 1 the two diagonals, 2 both (a cross), 3-6 a diagonal with half of the other (T joins),
/// 7-10 two halves meeting at the centre (corners).
inline constexpr std::array<MinimapWallShape, 11> kMinimapWallShapes{{
    {1, {{{0, 2, 2, 0}}}},
    {1, {{{0, 0, 2, 2}}}},
    {2, {{{0, 2, 2, 0}, {0, 0, 2, 2}}}},
    {2, {{{0, 0, 1, 1}, {0, 2, 2, 0}}}},
    {2, {{{0, 0, 2, 2}, {1, 1, 2, 0}}}},
    {2, {{{0, 2, 2, 0}, {1, 1, 2, 2}}}},
    {2, {{{0, 0, 2, 2}, {0, 2, 1, 1}}}},
    {2, {{{0, 0, 1, 1}, {1, 1, 2, 0}}}},
    {2, {{{1, 1, 2, 2}, {1, 1, 2, 0}}}},
    {2, {{{1, 1, 2, 2}, {1, 1, 0, 2}}}},
    {2, {{{0, 0, 1, 1}, {0, 2, 1, 1}}}},
}};

/// Whether a minimap line of these extents is stepped along x (its band below it) rather than y
/// (its band right of it): x only when it's clearly the longer, so every diagonal is stepped along
/// y. The wall lines are all diagonals, their ends worked out in floats: left to the exact
/// comparison, a rounding either way stepped some halves along x, a pixel out from the
/// diagonal or other half they meet (a gap and a stub at a corner's tip).
inline bool minimapLineFlat(float dx, float dy)
{
    const float x = std::abs(dx);
    const float y = std::abs(dy);
    return x > y + 1e-3f * std::max(1.0f, y);
}

} // namespace noxsdl

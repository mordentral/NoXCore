// The 3D view from above, its plain arithmetic: which piece of a wall is drawn where the 2D view draws a part of it.
#pragma once

#include "noxcore/client/sight.hpp"

#include <algorithm>
#include <cstdint>

namespace noxsdl::above {

/// A wall's piece as it's seen: the direction whose model it is, between which places from west to east.
struct WallPiece {
    std::uint8_t direction = 0;
    float left = -1e9f, right = 1e9f;
};

/// The model for what the sight makes of the wall in cell column `x` (SightRegion::wallDraw). The windowed pieces (11, 12)
/// are asked for by the walls' own directions (0, 1). The halves a corner has left when the sight only reaches its second
/// arm (13, 14) are the straight wall's half on that side of the cell's middle.
inline WallPiece wallPiece(const nox::client::SightRegion::WallDraw& d, int x)
{
    constexpr float kCell = 23;
    WallPiece out;
    if (d.clipLeft) {
        out.left = static_cast<float>(*d.clipLeft);
    }
    if (d.clipRight) {
        out.right = static_cast<float>(*d.clipRight);
    }
    const float middle = static_cast<float>(x) * kCell + kCell / 2;
    switch (d.image) {
    case 11:
    case 12:
        out.direction = static_cast<std::uint8_t>(d.image - 11);
        break;
    case 13:
        out.direction = 1;
        out.left = std::max(out.left, middle);
        break;
    case 14:
        out.direction = 0;
        out.right = std::min(out.right, middle);
        break;
    default:
        out.direction = static_cast<std::uint8_t>(d.image);
    }
    return out;
}

/// A rectangle cut to left..right and to above `bottom`, `u0`..`v1` (its part of its picture) with it; false: nothing's left.
struct Cut {
    float x0, y0, x1, y1;
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
};
inline bool cut(Cut& c, float left, float right, float bottom)
{
    const float wide = c.x1 - c.x0, high = c.y1 - c.y0;
    if (wide <= 0 || high <= 0 || left >= c.x1 || right <= c.x0 || bottom <= c.y0) {
        return false;
    }
    const float across = (c.u1 - c.u0) / wide, down = (c.v1 - c.v0) / high;
    if (left > c.x0) {
        c.u0 += (left - c.x0) * across;
        c.x0 = left;
    }
    if (right < c.x1) {
        c.u1 -= (c.x1 - right) * across;
        c.x1 = right;
    }
    if (bottom < c.y1) {
        c.v1 -= (c.y1 - bottom) * down;
        c.y1 = bottom;
    }
    return c.x1 > c.x0;
}

} // namespace noxsdl::above

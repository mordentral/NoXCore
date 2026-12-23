// Which of a creature's 8 facings something other than the 2D view sees: the 3D view's eye, a light.
#pragma once

#include <cmath>
#include <cstdint>
#include <numbers>

namespace noxsdl {

/// A facing (an AnimDir) as it's seen from elsewhere, and where between two of the 8 it is.
struct SeenFacing {
    std::uint8_t direction = 7;
    std::uint8_t next = 7; ///< the nearest one but it
    float towards = 0;     ///< how far it is towards that one: 0, not at all, to 0.5, halfway
};

/// `direction` (an AnimDir) seen along (dx, dy), world units with y down, from the eye to the creature. (The 2D
/// view looks north: along (0, -1) it's `direction` itself.) An unknown one is itself.
inline SeenFacing seenFacing(std::uint8_t direction, float dx, float dy)
{
    if (direction == 4 || direction > 8) {
        return {direction, direction, 0};
    }
    constexpr float kPi = std::numbers::pi_v<float>;
    // The AnimDir grid's column and row, each -1 to 1.
    const int column = direction % 3 - 1;
    const int row = direction / 3 - 1;
    // Turned so our line of sight to it is the 2D view's (north): its facing less that turn.
    const float facingAngle = std::atan2(static_cast<float>(row), static_cast<float>(column));
    const float sight = std::atan2(dy, dx);
    const float seen = facingAngle - (sight + kPi / 2);
    // Snapped to the nearest of the 8 directions.
    const float eighths = seen / (kPi / 4);
    const float nearest = std::round(eighths);
    const auto at = [](float eighth) {
        const int x = static_cast<int>(std::lround(std::cos(eighth * (kPi / 4))));
        const int y = static_cast<int>(std::lround(std::sin(eighth * (kPi / 4))));
        return static_cast<std::uint8_t>((y + 1) * 3 + (x + 1));
    };
    return {at(nearest), at(nearest + (eighths < nearest ? -1.0f : 1.0f)), std::abs(eighths - nearest)};
}

} // namespace noxsdl

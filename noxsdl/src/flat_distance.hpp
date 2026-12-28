// How far (x, y) is from (0, 0). It's std::hypot's sum for floats as Microsoft's C runtime and glibc do
// it, in doubles, so it's the same to the last bit; that one's a call with checks round it, and slower
// than the sum itself.
#pragma once

#include <cmath>

namespace noxsdl {

inline float flatDistance(float x, float y)
{
    return static_cast<float>(std::sqrt(static_cast<double>(x) * x + static_cast<double>(y) * y));
}
float flatDistance(double, double) = delete; // (that one would be rounded first)

} // namespace noxsdl

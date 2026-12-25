// The outline of something whose sides or foot its painted shadow used to hide (the standing stones): straight cuts
// and a hard edge in the grass, which show once the shadow's gone. Told by shadow_fixes.txt (shadow_tables.hpp), and
// done in the picture's own pixels, so an HD one gets a line as fine as it is.
#pragma once

#include "noxcore/video/shadows/shadow_mask.hpp"

#include <utility>
#include <vector>

namespace nox::shadows {

/// A side cut along a line, in the original's pixels.
struct Trim {
    enum class Side { Left, Right, Top } side = Side::Left;
    /// Going down (a side) or across (the top): there, and the first or last pixel that stays. At least two; between
    /// them the line is smooth, and past them nothing is cut.
    std::vector<std::pair<float, float>> line;
};

/// The dark ground between the blades of grass at a thing's foot: gone at its lower edge up to `dark` (the brightest
/// a channel may be), less and less of it further up, none from `depth` (the original's pixels) on.
struct Foot {
    float depth = 0;
    int dark = 0;
};

/// `mask`: the pixels taken away, of the picture's size. `scale`: the picture's pixels to one of the original's.
void trim(Bits& mask, const Trim& how, float scale);
void thinFoot(Bits& mask, const Picture& p, const Foot& how, float scale);

} // namespace nox::shadows

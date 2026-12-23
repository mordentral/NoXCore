// Dynamic shadows' mood (light_looks.hpp): fire is warm, shade is cool, and close to a strong light the floor gets
// brighter than its art, instead of stopping at it (what stands on it stops there, as ever).
//
// Every torch, sconce, lantern and brazier of the game's has one and the same pale light, so they're known by its
// colour; the plain white lights maps put by them to help go along with them. Magic keeps its own colours.
#pragma once

#include "lighting.hpp"

#include <vector>

namespace noxsdl::mood {

/// How far past the art's own brightness fire and white light go at the most (LightMap::setHot), in parts of it; magic's
/// blue and green hardly do.
inline constexpr float kHot = 0.45f;

/// The map's ambient light, a little bluer (if it isn't blue already), as bright.
Rgb cool(Rgb ambient);

/// The frame's lamps and fires warmer, and wavering a little. `time` in game frames.
void warm(std::vector<LightSource>& lights, double time);

} // namespace noxsdl::mood

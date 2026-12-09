// The 3D view's place in noxsdl's frame (view3d.hpp): what main.cpp's world draw calls in 3D,
// kept here so the frame's own code stays lean.
#pragma once

#include "map_view.hpp"

#include <cstdint>
#include <set>
#include <span>

namespace noxsdl {

struct App;
class LightMap;
class SightMap;

/// The world in first person, in the 2D view's place: the frame for app.view3d made from the
/// app (our player's height and animation, the ring, the light for a ride's old place) and drawn.
/// `light` and `sight` as the 2D world draw has them (null: off).
void drawWorld3D(App& app, LightMap* light, std::span<const MapView::SceneSprite> extra,
                 const std::set<std::uint32_t>& liveCodes, const SightMap* sight);

} // namespace noxsdl

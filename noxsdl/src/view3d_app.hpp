// The 3D view's place in noxsdl's frame (view3d.hpp): what main.cpp's world draw calls in 3D,
// kept here so the frame's own code stays lean.
#pragma once

#include "map_view.hpp"
#include "mod_hotkeys.hpp"
#include "view3d_keys.hpp"

#include <cstdint>
#include <set>
#include <span>
#include <vector>

namespace noxsdl {

struct App;
class LightMap;
class SightMap;
struct Camera;

/// The world in first person (or with models from above), in the 2D view's place: the frame for app.view3d made from the
/// app (our player's height and animation, the ring, the light for a ride's old place) and drawn.
/// `light` and `sight` as the 2D world draw has them (null: off).
void drawWorld3D(App& app, LightMap* light, std::span<const MapView::SceneSprite> extra,
                 const std::set<std::uint32_t>& liveCodes, SightMap* sight);

/// The frame's lights made ready for that (view3d_light.cpp): the walls in their way, and what bounces off the floor.
/// False: they're not dynamic shadows'.
bool light3D(App& app, const std::set<std::uint32_t>& liveCodes, const SightMap* sight);

/// What's in sight this frame is worked out for this camera's area: the view's own; in first person in a solo game wider
/// (the eye looks further than a screen, and nobody else is there to have less), and the host is told to send that much.
Camera sightCamera(App& app);

/// A key, mouse button or wheel step no binding has: turns the 3D view on or off when it's the one for that (none unless the
/// player gave it one), as the console's view3d does. False: not that.
bool view3dToggleKey(App& app, std::uint32_t code);

/// Input Config's "3D View" section: first person's own keys, a row each.
void view3dKeyRows(const view3dkeys::Keys& keys, std::vector<modkeys::Row>& rows);

} // namespace noxsdl

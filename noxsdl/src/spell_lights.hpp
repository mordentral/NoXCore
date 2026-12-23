// (noxcpp) Dynamic shadows: the lights of a live game's missiles, meteors, blasts and Force of Nature balls, as
// missile_lights.hpp has them in place of the game's. One frame's: frameLights (live_scene.cpp) hands it each drawable's
// light as it gathers them. With dynamic shadows off every one stays the game's.
#pragma once

#include "camera.hpp"
#include "lighting.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <vector>

namespace nox::client {
struct Drawable;
}

namespace noxsdl {

struct App;
class SightMap;
struct TypeArt;

/// The light of a meteor about to land or of a Force of Nature ball, which stays on for a little when it's gone. Times are
/// game frames (the interpolated clock).
struct HeldLight {
    std::uint16_t netCode = 0;
    LightSource light;
    double since = 0; ///< when it first gave it
    double at = 0;    ///< and last
    bool ball = false;
};

class SpellLights {
public:
    /// `view`: what's lit; `sight` null: all's seen.
    SpellLights(App& app, const Camera& view, const SightMap* sight);

    /// Those of `lights` that come in from the screen's edge (LightSource::fromEdge), by how far in they are.
    void fromEdge(std::vector<LightSource>& lights) const;

    /// `light`, drawable `netCode`'s as the game has it (below 0 still for one that darkens): as it is here. It's at
    /// (x, y), `z` up.
    void change(LightSource& light, std::uint16_t netCode, const nox::client::Drawable& d, const TypeArt& art, float x, float y, float z);
    /// Then, finished: whether it's one that finish() adds, now and for a little after it's gone.
    bool hold(const LightSource& light, std::uint16_t netCode, const nox::client::Drawable& d, const TypeArt& art);
    /// After the last drawable: those held.
    void finish(std::vector<LightSource>& lights);

private:
    /// Whether the player sees the drawable at (x, y, z).
    bool seen(std::uint16_t netCode, const nox::client::Drawable& d, const TypeArt& art, float x, float y, float z) const;
    float in(float x, float y) const; ///< how far in from the screen's edge, in LightSource::kFromEdge

    App& app_;
    const Camera& view_;
    const SightMap* sight_;
    bool on_;
    double time_ = 0;
    bool landing_ = false; ///< the last change()'s was a meteor's just over the ground
    std::vector<SDL_FPoint> blasts_;
};

} // namespace noxsdl

// Dynamic shadows' part of a frame: what the App keeps for it, and the steps drawWorld takes, in their order. With dynamic
// shadows off, or in the 3D view, a step does nothing but see that nothing of them is left on.
//
//   dynamicAmbient        the map's own light, as Options' Ambient Light or Auto Ambient have it
//   dynamicLights         the frame's lights made ready: the fires' and the mana's own, warm flames, the sun or moon, the
//                         weather's air
//   beginDynamicLighting  once LightMap has them: what's in their way, the shadows, and the looks the scene draws with
//   drawRelief            over the scene: it lit again, pixel by pixel
//   drawAir               over the effects: the mist, the weather's haze and the weather itself
#pragma once

#include "auto_ambient.hpp"
#include "fire_lights.hpp"
#include "light_looks.hpp"
#include "light_occluders.hpp"
#include "lighting.hpp"
#include "mana_glow.hpp"
#include "map_view.hpp"
#include "shadow_outlines.hpp"
#include "spell_lights.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <memory>
#include <set>
#include <vector>

namespace noxsdl {

class AirLight;
class BounceLight;
class ContactShade;
class GpuShaders;
class GroundMist;
class Relief;
class SightMap;
class Sun;
class WeatherFx;
struct App;

/// The App's.
struct DynamicLighting {
    DynamicLighting();
    ~DynamicLighting();

    // Options' and the console's:
    int ambientLight = 100;     ///< Ambient Light: how much of the map's own there is, percent
    bool autoAmbientOn = false; ///< Auto Ambient: autoAmbient's instead
    int shadowDarkness = lightshadow::kDefaultDarkness; ///< Shadows: how dark they are, percent (lightshadow::deep)
    LightLooks looks;           ///< the extra looks: which are on

    AutoAmbient autoAmbient;
    LightOccluders occluders; ///< what's in the lights' way (light_occluders.hpp)
    ShadowOutlines outlines;  ///< and the outlines creatures and trees throw (shadow_outlines.hpp)
    std::vector<HeldLight> heldLights; ///< of spells (spell_lights.hpp)
    FireLights fireLights;             ///< the fires' on the ground
    ManaLights manaLights;             ///< and those of what's full of mana

    // Each there only while it's drawn with (keepLooks): its textures are as big as the view. Null without the GPU
    // renderer's shaders too.
    std::unique_ptr<ContactShade> contactShade;
    std::unique_ptr<Relief> relief;
    std::unique_ptr<BounceLight> bounceLight;
    std::unique_ptr<GroundMist> groundMist;
    std::unique_ptr<Sun> sun;
    std::unique_ptr<AirLight> airLight; ///< (the weather's haze is drawn with it with dynamic shadows off too)

    /// What they're made with; `white`: a white pixel. Null shaders: none ever is.
    void setGpu(SDL_Renderer* renderer, GpuShaders* shaders, SDL_Texture* white);
    /// Those of `looks` that are on made, if they aren't yet, and the others let go; none with dynamic shadows off (`on`).
    void keepLooks(App& app, bool on);
    /// The light in the air made if it's `wanted` and let go if not.
    void keepAir(bool wanted);
    /// All of them let go.
    void releaseGpu(App& app);
    /// Another map, or another time in a replay: nothing of the last frames' lights goes on.
    void clear();

private:
    SDL_Renderer* renderer_ = nullptr;
    GpuShaders* shaders_ = nullptr;
    SDL_Texture* white_ = nullptr;
};

/// Whether the lights are dynamic shadows' now: stopped by walls, summed, with the looks' say in them; in the 3D view too.
bool dynamicLightOn(const App& app);
/// Whether the 2D scene is drawn with dynamic shadows now.
bool dynamicShadowsOn(const App& app);

/// The ambient light to draw by where the map's own is `map`: before the weather's say in it.
Rgb dynamicAmbient(App& app, Rgb map);
/// `lights`: the frame's (frameLights), for LightMap::build next, by `ambient`; the map's own light being `mapAmbient`.
void dynamicLights(App& app, std::vector<LightSource>& lights, Rgb mapAmbient, Rgb ambient, const WeatherFx* weather);
/// Once a frame, with the line of sight worked out (null: all's seen) and before the scene's sorted: the patches under
/// what casts a shadow go into it (`extra`).
void beginDynamicLighting(App& app, const std::set<std::uint32_t>& liveCodes, const SightMap* sight, std::vector<MapView::SceneSprite>& extra);
void drawRelief(App& app, const SightMap* sight);
/// `light` null: no lighting. `weather` null: none is ever drawn.
void drawAir(App& app, LightMap* light, const SightMap* sight, WeatherFx* weather);

} // namespace noxsdl

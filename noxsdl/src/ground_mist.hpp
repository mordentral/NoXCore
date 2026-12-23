// Dynamic shadows' light in the air (light_looks.hpp): a little mist low over the ground and dust that drifts in it, which
// show only where a light catches them. It's lit by the frame's lights with their shadows in them, summed up from the floor
// through the air in front of each pixel (shaders/mist.frag.hlsl), so a torch's light stands in the air as a glow, and what's
// in its way cuts a dark shaft through it. The darker the map, the more of it; none where nothing is seen, and it's the same
// for everyone: only decoration. Weather's haze (air_light.hpp) takes its place as that thickens.
#pragma once

#include "camera.hpp"

#include <SDL3/SDL.h>

namespace noxsdl {

class AirLight;
class GpuShaders;
class LightMap;

class GroundMist {
public:
    GroundMist(SDL_Renderer* renderer, GpuShaders& shaders);
    ~GroundMist();
    GroundMist(const GroundMist&) = delete;
    GroundMist& operator=(const GroundMist&) = delete;

    /// Over the scene, but for what `air` has as out of sight. `time`: game frames, 30 a second. `weather`: how thick the
    /// weather's own haze is, 0-1.
    void draw(SDL_Renderer* renderer, const Camera& camera, LightMap& light, AirLight& air, double time, float weather);

private:
    SDL_GPURenderState* state_ = nullptr;
    SDL_Texture* light_ = nullptr; ///< the lights over the view, small
    SDL_Texture* mist_ = nullptr;  ///< what the mist shows of them; alpha: how much light the dust gets
    SDL_Texture* over_ = nullptr;  ///< as it goes over the scene, the view's size
};

} // namespace noxsdl

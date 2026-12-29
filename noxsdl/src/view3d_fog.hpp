// The weather's haze in the 3D view's first person, and on the way up from it (from above the 2D view's lies over it:
// air_light.hpp): fog, with dynamic shadows also what snow and rain show of the lights, and the dust the wind drives over
// the ground. One pass over the view after the world's, with its depth to read (shaders/view3d_fog.frag.hlsl).
//
// How thick it is, its colour, its banks and their drift are the 2D view's own (WeatherFx::air). Nothing's drawn without.
#pragma once

#include "air_light.hpp"
#include "view3d_store.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cmath>
#include <memory>

namespace noxsdl {

class DepthPass;

namespace fog {

/// Over the ground it thins out to a third by so much, units.
constexpr float kHigh = 60;
/// The 2D view's thickness is reached so far off, looking over the ground.
constexpr float kReaches = 260;

/// How much of the light a unit's way through it takes on the ground. `thick`: the 2D view's, 0-1; `above`: 0 on the
/// ground, 1 seen from above, where the whole of it, looked down through at 45 degrees, is as thick as that.
inline float perUnit(float thick, float above)
{
    if (!(thick > 0.003f)) {
        return 0;
    }
    const float all = -std::log(1 - std::fmin(thick, 0.98f));
    // (On the way from the eye down to the ground there's so much of it, against the ground's own.)
    constexpr float kEye = 49;
    const float seen = kHigh / kEye * (1 - std::exp(-kEye / kHigh));
    const float ground = all / (kReaches * seen), down = all / (kHigh * 1.41421f);
    return ground * (1 - above) + down * above;
}

/// How much each unit of the way hides of what's drawn over it (flames, dust), about. None but fog hides anything: what
/// snow and rain have in the air only shines. The less the higher the eye is over it: from above the 2D view's lies over them.
inline float hides(const AirLight::Haze& haze, float above)
{
    return haze.ambient > 0.5f ? perUnit(haze.thick, 0) * 0.7f * (1 - above) * (1 - above) : 0.0f;
}

} // namespace fog

class FogPass {
public:
    struct Look {
        AirLight::Haze haze;
        float above = 0;
        std::array<float, 3> ambient{1, 1, 1};
        SDL_GPUTexture* light = nullptr;  ///< the lights on the floor (LightMap::drawn); null: none
        std::array<float, 4> floor{};     ///< its corner on the map, 1 over its sides
        std::array<float, 3> horizon{};   ///< what far things fade to
        bool hides = false;               ///< fog, not only what shines in the air
        std::array<float, 3> dust{};
        float dusty = 0;                  ///< how much dust, 0-1
        float windX = 1, windY = 0;       ///< (of length 1)
        double seconds = 0;
    };
    /// Null when the GPU can't.
    static std::unique_ptr<FogPass> create(DepthPass& pass);
    ~FogPass();
    FogPass(const FogPass&) = delete;
    FogPass& operator=(const FogPass&) = delete;

    void begin(const ModelStore::View& view, const Look& look);
    /// `depth`: the world's.
    void draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTexture* depth) const;

private:
    FogPass() = default;

    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUGraphicsPipeline* pipeline_ = nullptr;
    SDL_GPUSampler* nearest_ = nullptr;
    SDL_GPUSampler* smooth_ = nullptr;
    SDL_GPUTexture* light_ = nullptr;
    std::array<float, 40> params_{};
};

} // namespace noxsdl

// The 3D view's sky drawn (shaders/view3d_sky.frag.hlsl), by the numbers of view3d_sky.hpp: in the world's pass, after all
// that hides it, wherever nothing stands before it. No pictures, nothing kept but how far the clouds have drifted.
#pragma once

#include "view3d_sky.hpp"

#include <SDL3/SDL.h>

#include <memory>

namespace noxsdl {

class DepthPass;

class SkyPass {
public:
    /// Null when the GPU can't (then it's the horizon's colour all over).
    static std::unique_ptr<SkyPass> create(DepthPass& pass);
    ~SkyPass();
    SkyPass(const SkyPass&) = delete;
    SkyPass& operator=(const SkyPass&) = delete;

    /// The way the view looks: its turn, how much of the world a unit ahead it's wide and high, and where on it (-1 to 1,
    /// up) the horizon lies.
    struct View {
        float cos = 1, sin = 0;
        float wide = 1, high = 1;
        float horizon = 0;
        float pixel = 0.001f; ///< as an angle
    };
    /// `share`: how much of it there is, 0-1 (none seen from above); `drift`: how far the clouds have come.
    void set(const View& view, const sky::Look& look, const sky::Flash& flash, float driftX, float driftY, double seconds, float share);
    void draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass) const;

private:
    SkyPass() = default;
    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUGraphicsPipeline* pipeline_ = nullptr;
    float params_[11][4]{};
};

} // namespace noxsdl

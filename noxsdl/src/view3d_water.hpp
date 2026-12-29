// The 3D view's water has a bed. Where the floor is water its picture is cut out of it (View3D::cutWater), and through
// the hole one sees banks going down to the bed and what swims over that; then the floor's picture of the water, HD
// effects' or the game's own, is laid over the hole again, the thicker the more water is between
// (shaders/view3d_water*.hlsl). Things that walk or stand in water stay as high as they are. Lava has its own way
// (view3d_lava.cpp).
#pragma once

#include <SDL3/SDL.h>

#include <memory>

namespace noxsdl {

class DepthPass;
class ShadowMaps;

class WaterPass {
public:
    static constexpr float kDeep = 26;  ///< units, the bed's under the floor
    static constexpr float kSwims = 11; ///< and what swims

    struct Look {
        float params[20]{}; ///< (view3d_water_common.hlsli's, but the depth's)
    };
    /// Null when the GPU can't.
    static std::unique_ptr<WaterPass> create(DepthPass& pass);
    ~WaterPass();
    WaterPass(const WaterPass&) = delete;
    WaterPass& operator=(const WaterPass&) = delete;

    void set(const Look& look) { look_ = look; }
    /// The floor's `count` vertices from `first` (they're bound). `shadows`: bound too, or null. The bed, in the world's pass:
    void drawBed(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTexture* floor, bool shadows, int first, int count) const;
    /// ... and the surface: over the world, whose `depth` it reads; or without one, from above, bed and all in the world's pass.
    void drawSurface(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTexture* floor, SDL_GPUTexture* depth, bool shadows, int first,
                     int count) const;

private:
    WaterPass() = default;
    void draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUGraphicsPipeline* pipeline, SDL_GPUTexture* floor, SDL_GPUTexture* depth,
              int first, int count) const;

    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUGraphicsPipeline *bed_[2]{}, *surface_[2]{}, *both_[2]{}; ///< [with the shadows]
    SDL_GPUSampler* nearest_ = nullptr;
    SDL_GPUSampler* linear_ = nullptr;
    Look look_;
};

} // namespace noxsdl

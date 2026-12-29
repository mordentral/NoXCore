// The 3D view's rain and snow in first person, and the motes and streaks the wind carries low over the ground (from above
// the 2D view's lie over it: weather.hpp). They're drawn in the
// pass after the world, with its depth to read, and are all worked out in the vertex shader
// (shaders/view3d_weather.vert.hlsl): here is only how many there are, and how far they've fallen and been blown.
#pragma once

#include "view3d_sky.hpp"
#include "view3d_store.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <memory>

namespace noxsdl {

class DepthPass;

class WeatherPass {
public:
    /// What of the light falls on them.
    struct Light {
        std::array<float, 3> ambient{1, 1, 1};
        SDL_GPUTexture* sum = nullptr;     ///< the lights' sum on the floor (LightMap::summed); null: none
        std::array<float, 4> floor{};      ///< its corner on the map, 1 over its sides
        float fog = 0;                     ///< how much of what's far each unit of the way hides
    };
    /// Null when the GPU can't.
    static std::unique_ptr<WeatherPass> create(DepthPass& pass);
    ~WeatherPass();
    WeatherPass(const WeatherPass&) = delete;
    WeatherPass& operator=(const WeatherPass&) = delete;

    /// A frame's, `dt` seconds after the last. `share`: how much of it all there is, 0-1.
    void begin(const ModelStore::View& view, const sky::Weather& weather, const Light& light, float share, float dt);
    bool any() const { return share_ > 0 && (rain_ > 0 || snow_ > 0 || wind_ > 0.02f); }
    /// `depth`: the world's.
    void draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTexture* depth) const;

private:
    WeatherPass() = default;

    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUGraphicsPipeline* pipeline_ = nullptr;
    SDL_GPUSampler* nearest_ = nullptr;
    SDL_GPUSampler* smooth_ = nullptr;
    ModelStore::View view_;
    Light light_;
    float share_ = 0;
    float rain_ = 0, snow_ = 0, storm_ = 0; ///< how much, 0-1.6 the rain
    float wind_ = 0, gust_ = 1;             ///< its speed, and its waves now
    float few_ = 1;                         ///< the share of them drawn (fewer with the weather effects reduced)
    // How far they've fallen (times through their box, going round at 16), and been blown (units, not wrapped to a box yet).
    double clock_ = 0;
    double fallen_[7]{};
    double blownX_[4]{}, blownY_[4]{}; ///< by what they are (view3d_weather.cpp's What)
    float windX_ = 0, windY_ = 0;
};

} // namespace noxsdl

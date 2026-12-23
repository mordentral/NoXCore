#include "ground_mist.hpp"

#include "air_light.hpp"
#include "gpu_shaders.hpp"
#include "lighting.hpp"
#include "render_target.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

namespace {

constexpr int kDivisor = 3;         // the mist's part of the view's size
constexpr float kThick = 0.12f;    // on a map with no light of its own
constexpr float kLeast = 0.3f;      // the part of that on a bright one
constexpr float kDust = 1.1f;
constexpr float kDriftX = 0.22f;    // world units a game frame
constexpr float kDriftY = 0.09f;

} // namespace

GroundMist::GroundMist(SDL_Renderer* renderer, GpuShaders& shaders)
{
    SDL_GPURenderStateCreateInfo create{};
    create.fragment_shader = shaders.make("mist", ShaderId::mist, 1, 1);
    state_ = create.fragment_shader ? SDL_CreateGPURenderState(renderer, &create) : nullptr;
}

GroundMist::~GroundMist()
{
    SDL_DestroyGPURenderState(state_);
    for (SDL_Texture* t : {light_, mist_, over_}) {
        if (t) {
            SDL_DestroyTexture(t);
        }
    }
}

void GroundMist::draw(SDL_Renderer* renderer, const Camera& camera, LightMap& light, AirLight& air, double time, float weather)
{
    const Rgb ambient = light.ambient();
    const float dark = 1 - static_cast<float>(std::max({ambient[0], ambient[1], ambient[2]})) / 255;
    const float thick = kThick * (kLeast + (1 - kLeast) * dark * dark) * std::clamp(1 - 1.6f * weather, 0.0f, 1.0f);
    const int w = (camera.viewWidth + kDivisor - 1) / kDivisor;
    const int h = (camera.viewHeight + kDivisor - 1) / kDivisor;
    if (!state_ || !(thick > 0.003f) || !light.perPixel() || !renderTarget(renderer, light_, w, h, true) || !renderTarget(renderer, mist_, w, h, true) ||
        !renderTarget(renderer, over_, camera.viewWidth, camera.viewHeight, false)) {
        return;
    }
    SDL_Texture* previous = SDL_GetRenderTarget(renderer);
    SDL_SetRenderTarget(renderer, light_);
    if (!light.drawAsIs(renderer, w, h, air.seen())) {
        SDL_SetRenderTarget(renderer, previous);
        return;
    }
    // (Kept small, for the shader's floats: it drifts for hours.)
    const auto part = [&](double speed) { return static_cast<float>(std::fmod(time * speed, 65536.0)); };
    const auto pass = [&](SDL_Texture* from, SDL_Texture* to, bool over) {
        const float uniforms[16] = {
            camera.left(), camera.top(), static_cast<float>(camera.viewWidth) / camera.zoom, static_cast<float>(camera.viewHeight) / camera.zoom,
            static_cast<float>(ambient[0]) / 255, static_cast<float>(ambient[1]) / 255, static_cast<float>(ambient[2]) / 255, thick,
            part(kDriftX), part(kDriftY), part(1.0 / 30), over ? 1.0f : 0.0f,
            kDust * thick / kThick, camera.zoom, 0, 0};
        SDL_SetRenderTarget(renderer, to);
        SDL_SetGPURenderStateFragmentUniforms(state_, 0, uniforms, sizeof(uniforms));
        SDL_SetGPURenderState(renderer, state_);
        SDL_RenderTexture(renderer, from, nullptr, nullptr);
        SDL_SetGPURenderState(renderer, nullptr);
    };
    pass(light_, mist_, false);
    pass(mist_, over_, true);
    if (SDL_Texture* const mask = air.fadedMask(renderer, camera)) {
        SDL_SetRenderTarget(renderer, over_);
        drawOver(renderer, mask, SDL_BLENDMODE_MUL); // (none where nothing is seen)
    }
    SDL_SetRenderTarget(renderer, previous);
    drawOver(renderer, over_, screened()); // (as the weather's haze)
}

} // namespace noxsdl

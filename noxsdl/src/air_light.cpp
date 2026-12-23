// The light in the air (air_light.hpp).
#include "air_light.hpp"

#include "render_target.hpp"
#include "sight.hpp"

#include <algorithm>

namespace noxsdl {

namespace {

constexpr int kSoftDivisor = 4;
constexpr int kHazeDivisor = 2;
/// How far each blur's taps are apart, world units: about 55 units of softness altogether.
constexpr std::array<float, 3> kSpread{5, 10, 16};
/// And the sight mask's: it's gone at the edge of what's seen and whole some 20 units in from it.
constexpr std::array<float, 2> kEdge{3, 5};

} // namespace

AirLight::~AirLight()
{
    for (SDL_Texture* t : {a_, b_, maskA_, maskB_, over_}) {
        if (t) {
            SDL_DestroyTexture(t);
        }
    }
}

void AirLight::begin(const SightMap* sight)
{
    seen_ = sight ? sight->mask() : nullptr;
    faded_ = nullptr;
}

SDL_Texture* AirLight::soften(SDL_Renderer* renderer, const Camera& camera, LightMap& light)
{
    const int w = (camera.viewWidth + kSoftDivisor - 1) / kSoftDivisor;
    const int h = (camera.viewHeight + kSoftDivisor - 1) / kSoftDivisor;
    if (!blur_ || !light.perPixel() || !renderTarget(renderer, a_, w, h, true) || !renderTarget(renderer, b_, w, h, true)) {
        return nullptr;
    }
    SDL_Texture* previous = SDL_GetRenderTarget(renderer);
    SDL_SetRenderTarget(renderer, a_);
    const bool drawn = light.drawAsIs(renderer, w, h, seen_);
    if (drawn) {
        for (const float units : kSpread) {
            const float step = units * camera.zoom;
            blurPass(renderer, blur_, a_, b_, step / static_cast<float>(camera.viewWidth), 0);
            blurPass(renderer, blur_, b_, a_, 0, step / static_cast<float>(camera.viewHeight));
        }
    }
    SDL_SetRenderTarget(renderer, previous);
    return drawn ? a_ : nullptr;
}

SDL_Texture* AirLight::fadedMask(SDL_Renderer* renderer, const Camera& camera)
{
    if (faded_ || !seen_) {
        return faded_;
    }
    const int w = (camera.viewWidth + kSoftDivisor - 1) / kSoftDivisor;
    const int h = (camera.viewHeight + kSoftDivisor - 1) / kSoftDivisor;
    if (!blur_ || !renderTarget(renderer, maskA_, w, h, true) || !renderTarget(renderer, maskB_, w, h, true)) {
        return seen_;
    }
    SDL_Texture* previous = SDL_GetRenderTarget(renderer);
    SDL_SetRenderTarget(renderer, maskA_);
    drawOver(renderer, seen_, SDL_BLENDMODE_NONE);
    for (const float units : kEdge) {
        const float step = units * camera.zoom;
        blurPass(renderer, blur_, maskA_, maskB_, step / static_cast<float>(camera.viewWidth), 0);
        blurPass(renderer, blur_, maskB_, maskA_, 0, step / static_cast<float>(camera.viewHeight));
    }
    // Blurred, it's a half at the edge: twice it less 1. (Below 0 further out, where it leaves nothing.)
    SDL_SetRenderTarget(renderer, maskB_);
    SDL_SetRenderDrawColorFloat(renderer, -1, -1, -1, 1);
    SDL_RenderClear(renderer);
    drawOver(renderer, maskA_, added());
    drawOver(renderer, maskA_, added());
    SDL_SetRenderTarget(renderer, previous);
    return faded_ = maskB_;
}

void AirLight::draw(SDL_Renderer* renderer, const Camera& camera, const Haze& haze, SDL_Texture* softened, Rgb ambient)
{
    if (!haze_ || !(haze.thick > 0.003f) ||
        !renderTarget(renderer, over_, (camera.viewWidth + kHazeDivisor - 1) / kHazeDivisor, (camera.viewHeight + kHazeDivisor - 1) / kHazeDivisor, false)) {
        return;
    }
    const float uniforms[16] = {
        camera.left(), camera.top(), static_cast<float>(camera.viewWidth) / camera.zoom, static_cast<float>(camera.viewHeight) / camera.zoom,
        static_cast<float>(ambient[0]) / 255, static_cast<float>(ambient[1]) / 255, static_cast<float>(ambient[2]) / 255, haze.thick,
        haze.color[0], haze.color[1], haze.color[2], softened ? haze.lights : 0,
        haze.driftX, haze.driftY, haze.patchy, haze.ambient};
    SDL_Texture* const mask = fadedMask(renderer, camera);
    SDL_Texture* previous = SDL_GetRenderTarget(renderer);
    SDL_SetRenderTarget(renderer, over_);
    SDL_SetGPURenderStateFragmentUniforms(haze_, 0, uniforms, sizeof(uniforms));
    SDL_SetGPURenderState(renderer, haze_);
    drawOver(renderer, softened ? softened : white_, SDL_BLENDMODE_NONE);
    SDL_SetGPURenderState(renderer, nullptr);
    if (mask) {
        drawOver(renderer, mask, SDL_BLENDMODE_MUL); // (none where nothing is seen)
    }
    SDL_SetRenderTarget(renderer, previous);
    drawOver(renderer, over_, screened()); // (where it has no light it doesn't show)
}

} // namespace noxsdl

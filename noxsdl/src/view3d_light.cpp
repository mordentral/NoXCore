// The 3D view's light with Dynamic Shadows on: the 2D view's lights (LightMap), which only the walls stop here
// (light3D), summed on a texture of the floor for the world's shaders, and where they come from for the relief. What
// stands in their way is view3d_shadows.cpp's.
#include "view3d.hpp"
#include "view3d_app.hpp"

#include "app.hpp"
#include "bounce_light.hpp"
#include "contact_shade.hpp"
#include "dynamic_lighting.hpp"
#include "lighting.hpp"
#include "render_target.hpp"
#include "view3d_shadows.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

bool light3D(App& app, const std::set<std::uint32_t>& liveCodes, const SightMap* sight)
{
    if (!dynamicLightOn(app) || !app.view3d.drawsWorld()) {
        return false;
    }
    DynamicLighting& d = app.dynamic;
    // (Things matter where the floor's drawn alone, walls as far as the lights reach.)
    const Camera seen = app.view3d.worldCamera(app.camera);
    std::array<float, 4> area{app.camera.left(), app.camera.top(), app.camera.right(), app.camera.bottom()};
    if (const auto lit = app.light.pickShadowed()) {
        area = {std::max((*lit)[0], seen.left() - LightMap::kViewMargin), std::max((*lit)[1], seen.top() - LightMap::kViewMargin),
                std::min((*lit)[2], seen.right() + LightMap::kViewMargin), std::min((*lit)[3], seen.bottom() + LightMap::kViewMargin)};
        area = {std::min(area[0], app.camera.left()), std::min(area[1], app.camera.top()), std::max(area[2], app.camera.right()),
                std::max(area[3], app.camera.bottom())};
    }
    d.occluders.gather(app, liveCodes, sight, area);
    app.light.buildShadows(d.occluders.walls(), d.occluders.casters(), nullptr, {}, true);
    if (d.bounceLight) {
        d.bounceLight->begin(d.occluders.walls());
    }
    app.light.setBounce(d.bounceLight.get());
    return app.light.shadowed();
}

// How much of the floor from its corner is lit: one size whichever way we look, or scroll (the light's target is as big,
// and isn't made again as we turn).
SDL_FPoint View3D::floorLit() const
{
    if (above_ >= 1) {
        constexpr float kStep = 64;
        return {std::ceil(floorWide_ / kStep) * kStep, std::ceil(floorHigh_ / kStep) * kStep};
    }
    const float side = floorWide_ <= kFloorLit && floorHigh_ <= kFloorLit ? kFloorLit : 2 * kFloorRadius;
    return {side, side};
}

// The light over the floor's tiles; its sum, a texel a unit, stays with the light map for the shaders.
void View3D::drawFloorLight(const Frame& f)
{
    const SDL_FPoint lit = floorLit();
    Camera above;
    above.viewWidth = static_cast<int>(lit.x);
    above.viewHeight = static_cast<int>(lit.y);
    above.x = floorLeft_ + lit.x / 2;
    above.y = floorTop_ + lit.y / 2;
    const float texels = floorTexelsPerUnit_;
    if (f.bounce) {
        f.bounce->floor(floorTexture_, {0, 0, floorWide_ * texels, floorHigh_ * texels}, {floorLeft_, floorTop_, floorWide_, floorHigh_});
    }
    // (The scale's the floor texture's own: the sum's isn't touched.)
    float wasX = 1, wasY = 1;
    SDL_GetRenderScale(f.renderer, &wasX, &wasY);
    SDL_SetRenderScale(f.renderer, texels, texels);
    f.light->drawPerPixel(f.renderer, above);
    SDL_SetRenderScale(f.renderer, wasX, wasY);
    // (Where the 2D view's rectangle is in it, for the mist drawn over that.)
    f.light->setShownPart({(f.camera.left() - floorLeft_) / lit.x, (f.camera.top() - floorTop_) / lit.y,
                           (f.camera.right() - f.camera.left()) / lit.x, (f.camera.bottom() - f.camera.top()) / lit.y});
    if (f.shadows && f.shadows->relief) {
        drawLightWays(f, above);
    }
    if (f.shade) {
        above.zoom = texels;
        above.viewWidth = static_cast<int>(lit.x * texels);
        above.viewHeight = static_cast<int>(lit.y * texels);
        f.shade(above);
    }
}

void View3D::drawLightWays(const Frame& f, const Camera& above)
{
    SDL_GPUDevice* const device = SDL_GetGPURendererDevice(f.renderer);
    SDL_GPUTexture* const table = gpuTexture(f.light->shadowTable());
    if (!device || !table) {
        return;
    }
    if (!waysShader_) {
        waysShader_ = shadowShader(device, ShaderId::view3d_way, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0);
        SDL_GPUSamplerCreateInfo info{};
        info.address_mode_u = info.address_mode_v = info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        waysSampler_ = SDL_CreateGPUSampler(device, &info);
    }
    if (!waysShader_ || !waysSampler_) {
        return;
    }
    if (waysState_ && waysTable_ != f.light->shadowTableMade()) {
        SDL_DestroyGPURenderState(waysState_);
        waysState_ = nullptr;
    }
    if (!waysState_) {
        const SDL_GPUTextureSamplerBinding rows{table, waysSampler_};
        SDL_GPURenderStateCreateInfo create{};
        create.fragment_shader = waysShader_;
        create.num_sampler_bindings = 1;
        create.sampler_bindings = &rows;
        waysState_ = SDL_CreateGPURenderState(f.renderer, &create);
        waysTable_ = f.light->shadowTableMade();
    }
    Camera half = above;
    half.zoom = 0.5f;
    half.viewWidth /= 2;
    half.viewHeight /= 2;
    if (!waysState_ || !renderTarget(f.renderer, lightWays_, half.viewWidth, half.viewHeight, true)) {
        return;
    }
    SDL_Texture* const previous = SDL_GetRenderTarget(f.renderer);
    SDL_SetRenderTarget(f.renderer, lightWays_);
    SDL_SetRenderDrawColor(f.renderer, 0, 0, 0, 0);
    SDL_RenderClear(f.renderer);
    f.light->drawWays(f.renderer, half, waysState_, false);
    SDL_SetRenderTarget(f.renderer, previous);
}

void View3D::letLightGo()
{
    if (waysState_) {
        SDL_DestroyGPURenderState(waysState_);
        waysState_ = nullptr;
    }
    if (SDL_GPUDevice* const device = depth_ ? depth_->device() : nullptr) {
        if (waysShader_) {
            SDL_ReleaseGPUShader(device, waysShader_);
        }
        if (waysSampler_) {
            SDL_ReleaseGPUSampler(device, waysSampler_);
        }
    }
    waysShader_ = nullptr;
    waysSampler_ = nullptr;
    if (lightWays_) {
        SDL_DestroyTexture(lightWays_);
        lightWays_ = nullptr;
    }
}

} // namespace noxsdl

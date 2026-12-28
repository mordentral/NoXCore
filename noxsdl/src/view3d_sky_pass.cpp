// The 3D view's sky (view3d_sky_pass.hpp): its pipeline, and what a frame's is.
#include "view3d_sky_pass.hpp"

#include "gpu_shader_code.hpp"
#include "outdoors.hpp"
#include "view3d.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

std::unique_ptr<SkyPass> SkyPass::create(DepthPass& pass)
{
    std::unique_ptr<SkyPass> out(new SkyPass);
    out->device_ = pass.device();
    SDL_GPUShader* const vertex = shadowShader(out->device_, ShaderId::view3d_sky_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    SDL_GPUShader* const fragment = shadowShader(out->device_, ShaderId::view3d_sky, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 1);
    if (vertex && fragment) {
        SDL_GPUColorTargetDescription target{};
        target.format = pass.colourFormat();
        const SDL_GPUColorTargetDescription both[2] = {target, target};
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_shader = vertex;
        info.fragment_shader = fragment;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        info.target_info.color_target_descriptions = both;
        info.target_info.num_color_targets = 2;
        info.target_info.has_depth_stencil_target = true;
        info.target_info.depth_stencil_format = pass.depthFormat();
        out->pipeline_ = SDL_CreateGPUGraphicsPipeline(out->device_, &info);
    }
    for (SDL_GPUShader* s : {vertex, fragment}) {
        if (s) {
            SDL_ReleaseGPUShader(out->device_, s);
        }
    }
    if (!out->pipeline_) {
        SDL_Log("view3d: no sky: %s", SDL_GetError());
        return nullptr;
    }
    return out;
}

SkyPass::~SkyPass()
{
    if (pipeline_) {
        SDL_ReleaseGPUGraphicsPipeline(device_, pipeline_);
    }
}

void SkyPass::set(const View& view, const sky::Look& look, const sky::Flash& flash, float driftX, float driftY, double seconds, float share)
{
    const auto put = [&](int at, float x, float y, float z, float w) {
        params_[at][0] = x;
        params_[at][1] = y;
        params_[at][2] = z;
        params_[at][3] = w;
    };
    const auto colour = [&](int at, const sky::Colour& c, float w) { put(at, c[0], c[1], c[2], w); };
    put(0, view.cos, view.sin, view.wide, view.horizon);
    put(1, view.high, view.pixel, static_cast<float>(std::fmod(seconds, 3600.0)), share);
    colour(2, look.top, look.stars);
    colour(3, look.horizon, look.cover);
    const float length = std::sqrt(sky::kSunX * sky::kSunX + sky::kSunY * sky::kSunY + sky::kSunZ * sky::kSunZ);
    put(4, sky::kSunX / length, sky::kSunY / length, sky::kSunZ / length, look.sun > 0.5f ? 1.0f : 0.0f);
    colour(5, look.shine, look.shines);
    colour(6, look.lit, look.clouds);
    colour(7, look.dark, 0);
    colour(8, look.dusk, look.dusky);
    put(9, flash.x, flash.y, flash.bright * look.clouds, 0);
    put(10, driftX, driftY, 0, 0);
}

void SkyPass::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass) const
{
    SDL_BindGPUGraphicsPipeline(pass, pipeline_);
    SDL_PushGPUFragmentUniformData(cmd, 0, params_, sizeof(params_));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
}

// How much of what only the eye on the ground sees (the sky, the mist in the exits) there is: gone on the way up.
float View3D::fromGround() const
{
    return 1 - above_;
}

// The weather as it is just now: on its way from what it was to what it's told, over its fade.
void View3D::easeWeather(const Frame& f, float dt)
{
    if (!weatherKnown_ || weatherSerial_ != f.air.serial || weatherTo_ != f.air.weather) {
        weatherFrom_ = weatherKnown_ ? weather_ : f.air.weather;
        weatherTo_ = f.air.weather;
        weatherSerial_ = f.air.serial;
        weatherPast_ = 0;
        weatherFade_ = weatherKnown_ ? f.air.fade : 0.0f;
        weatherKnown_ = true;
    }
    weatherPast_ += dt;
    const float t = weatherFade_ > 0 ? std::clamp(weatherPast_ / weatherFade_, 0.0f, 1.0f) : 1.0f;
    weather_ = sky::between(weatherFrom_, weatherTo_, t * t * (3 - 2 * t));
    // The clouds: a slow drift of their own, faster with the wind. (Round again after so many that nobody sees it.)
    skyDriftX_ = std::fmod(skyDriftX_ - (0.006f + 0.05f * weather_.windX) * dt, 4096.0f);
    skyDriftY_ = std::fmod(skyDriftY_ - (0.002f + 0.05f * weather_.windY) * dt, 4096.0f);
}

// How much of the ground near the eye has the sky open over it, as the sun's shadows have it (outdoors.hpp).
float View3D::openShare(const Frame& f)
{
    const auto& open = f.view.openSky();
    const int x = static_cast<int>(eyeX_ / outdoors::kCell), y = static_cast<int>(eyeY_ / outdoors::kCell);
    int cells = 0, clear = 0;
    for (int j = std::max(y - 4, 0); j <= std::min(y + 4, outdoors::kCells - 1); ++j) {
        for (int i = std::max(x - 4, 0); i <= std::min(x + 4, outdoors::kCells - 1); ++i) {
            ++cells;
            clear += open[static_cast<std::size_t>(j) * outdoors::kCells + static_cast<std::size_t>(i)] != 0 ? 1 : 0;
        }
    }
    return cells > 0 ? static_cast<float>(clear) / static_cast<float>(cells) : 0.0f;
}

void View3D::updateSky(const Frame& f, float dt)
{
    // Outdoors or in, eased (about a second across); the ride's old eye (sideEye_) its own, not kept.
    // Both the floor's kinds and the walls around must have it so: a cave's floor is earth as a field's is.
    const float floors = outdoorShare(f), open = openShare(f);
    const float share = floors < 0 ? open : std::min(floors, open);
    const float target = std::clamp((share - 0.3f) / 0.4f, 0.0f, 1.0f);
    const float kept = skyOutdoor_;
    if (skyOutdoor_ < 0 || dt <= 0) {
        skyOutdoor_ = target;
    } else {
        skyOutdoor_ += std::clamp(target - skyOutdoor_, -dt, dt);
    }
    const float outdoor = skyOutdoor_;
    if (sideEye_) {
        skyOutdoor_ = kept;
    } else {
        easeWeather(f, dt);
    }
    sky::Look look = sky::look(f.air.fair ? *f.air.fair : f.light ? f.light->ambient() : Rgb{255, 255, 255}, weather_, outdoor);
    const double seconds = f.time / 30;
    const sky::Flash flash = f.air.flash.value_or(sky::flash(seconds, weather_));
    for (std::size_t i = 0; i < 3; ++i) {
        const float white = std::array{0.62f, 0.70f, 0.86f}[i], by = 0.3f * flash.bright * outdoor;
        look.top[i] += (white - look.top[i]) * by;
        look.horizon[i] += (white - look.horizon[i]) * by;
    }
    skyTop_ = {look.top[0], look.top[1], look.top[2], 1};
    skyHorizon_ = {look.horizon[0], look.horizon[1], look.horizon[2], 1};
    if (depth_) {
        depth_->setFogColour(skyHorizon_);
        if (!skyTried_) {
            skyTried_ = true;
            skyPass_ = SkyPass::create(*depth_);
        }
        depth_->setSky(skyPass_.get());
    }
    if (store_) {
        store_->setFog(skyHorizon_, skyTop_);
    }
    if (skyPass_) {
        const float halfW = static_cast<float>(viewW_) / 2, halfH = static_cast<float>(viewH_) / 2;
        skyPass_->set({cos_, sin_, halfW / focal_, halfH / focal_, 1 - horizon_ / halfH, 1 / focal_}, look, flash, skyDriftX_, skyDriftY_, seconds, fromGround());
    }
}

} // namespace noxsdl

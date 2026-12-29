// The 3D view's rain and snow, and what the wind carries (view3d_weather.hpp).
#include "view3d_weather.hpp"

#include "gpu_shader_code.hpp"
#include "lighting.hpp"
#include "render_target.hpp"
#include "view3d.hpp"
#include "view3d_gpu.hpp"
#include "view3d_shadows.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

namespace {

// Units a second: a drop's fall and a flake's, and a wind of 1's push on them (weather.cpp's, which is seen from further off).
constexpr float kRainFall = 920, kSnowFall = 62, kRainWind = 430, kSnowWind = 160;
// And its push on the motes of dust and the gusts' streaks (weather.cpp's).
constexpr float kMoteWind = 360 * 0.92f, kGustWind = 720 * 1.07f;
constexpr float kExposure = 0.026f; // (a streak: the way a drop goes in this long)
constexpr double kRound = 16;       // the shader's count of falls
constexpr double kClock = 64;       // and its clock's round, seconds

/// What's drawn at a time: a box round the eye full of one kind.
enum What { Rain, Snow, Motes, Gusts };
struct Box {
    float kind;           ///< the shader's
    float side, high;     ///< units
    float most;           ///< how many, in full rain or snow
    float wide;           ///< half a streak's width, or a flake's radius
    float solid;
    float beyond;         ///< none nearer than this
    What what;
};
// Those close by, and fewer, larger ones further off; the splashes only where they can be made out.
// (The wind's: as many on the same ground as weather.cpp has.)
constexpr float kWindy = 1100, kViews = kWindy * kWindy / (1024.0f * 768.0f);
constexpr std::array<Box, 7> kBoxes{{{0, 1500, 560, 7500, 0.6f, 0.3f, 210, Rain},
                                     {0, 560, 420, 3000, 0.22f, 0.42f, 0, Rain},
                                     {1, 760, 1, 2600, 0, 0.5f, 0, Rain},
                                     {2, 1300, 420, 9000, 1.3f, 0.7f, 190, Snow},
                                     {2, 480, 300, 4500, 0.7f, 0.85f, 0, Snow},
                                     {3, kWindy, 26, 600 * kViews, 1.5f, 0.8f, 0, Motes},
                                     {4, kWindy, 82, 48 * kViews, 0.9f, 0.5f, 0, Gusts}}};
constexpr float kSplashLife = 0.3f, kMoteLife = 2.3f, kGustLife = 0.8f;

/// What each is coloured, and how bright it is with no light at all and how much more in full light.
struct Tint {
    float r, g, b, least, more;
};
constexpr std::array<Tint, 4> kTints{{{0.84f, 0.9f, 1, 0.42f, 0.55f}, {0.94f, 0.96f, 1, 0.5f, 0.55f}, {0.95f, 0.88f, 0.72f, 0.62f, 0.4f}, {0.92f, 0.94f, 0.98f, 0.62f, 0.4f}}};

} // namespace

std::unique_ptr<WeatherPass> WeatherPass::create(DepthPass& pass)
{
    if (!pass.depthReadable()) {
        return nullptr;
    }
    std::unique_ptr<WeatherPass> out(new WeatherPass);
    SDL_GPUDevice* const device = out->device_ = pass.device();
    SDL_GPUShader* const vertex = shadowShader(device, ShaderId::view3d_weather_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader* const fragment = shadowShader(device, ShaderId::view3d_weather, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
    if (vertex && fragment) {
        // (Its colour is there by its own share already.)
        SDL_GPUColorTargetDescription target{};
        target.format = pass.colourFormat();
        target.blend_state.enable_blend = true;
        target.blend_state.src_color_blendfactor = target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        target.blend_state.dst_color_blendfactor = target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        target.blend_state.color_blend_op = target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        const SDL_GPUColorTargetDescription both[2] = {target, target};
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_shader = vertex;
        info.fragment_shader = fragment;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.target_info.color_target_descriptions = both;
        info.target_info.num_color_targets = 2;
        out->pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &info);
        SDL_GPUSamplerCreateInfo sampler{};
        sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        out->nearest_ = SDL_CreateGPUSampler(device, &sampler);
        sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_LINEAR;
        out->smooth_ = SDL_CreateGPUSampler(device, &sampler);
    }
    for (SDL_GPUShader* s : {vertex, fragment}) {
        if (s) {
            SDL_ReleaseGPUShader(device, s);
        }
    }
    if (!out->pipeline_ || !out->nearest_ || !out->smooth_) {
        SDL_Log("view3d: no rain or snow: %s", SDL_GetError());
        return nullptr;
    }
    return out;
}

WeatherPass::~WeatherPass()
{
    if (pipeline_) {
        SDL_ReleaseGPUGraphicsPipeline(device_, pipeline_);
    }
    for (SDL_GPUSampler* s : {nearest_, smooth_}) {
        if (s) {
            SDL_ReleaseGPUSampler(device_, s);
        }
    }
}

void WeatherPass::begin(const ModelStore::View& view, const sky::Weather& weather, const Light& light, float share, float dt)
{
    view_ = view;
    light_ = light;
    share_ = share;
    storm_ = std::clamp(weather.storm, 0.0f, 1.0f);
    rain_ = std::clamp(weather.rain + 0.6f * storm_, 0.0f, 1.6f);
    snow_ = std::clamp(weather.snow, 0.0f, 1.0f);
    few_ = weather.still ? 0.45f : 1.0f;
    wind_ = std::min(std::hypot(weather.windX, weather.windY), 1.0f);
    if (!any()) {
        return;
    }
    clock_ += dt;
    // The wind comes in waves (WeatherFx::update's).
    const auto t = static_cast<float>(std::fmod(clock_, 10000.0));
    gust_ = 0.9f + 0.22f * std::sin(t * 0.83f + 1.7f * std::sin(t * 0.29f)) + 0.13f * std::sin(t * 2.3f + 0.6f * std::sin(t * 0.71f));
    windX_ = weather.windX * gust_ * (1 + 0.35f * storm_);
    windY_ = weather.windY * gust_ * (1 + 0.35f * storm_);
    constexpr std::array<float, 4> kPushes{kRainWind, kSnowWind, kMoteWind, kGustWind};
    for (std::size_t i = 0; i < kPushes.size(); ++i) {
        const float push = kPushes[i] * dt;
        blownX_[i] += windX_ * push;
        blownY_[i] += windY_ * push;
    }
    for (std::size_t i = 0; i < kBoxes.size(); ++i) {
        const Box& b = kBoxes[i];
        const float through = b.what == Motes ? kMoteLife : b.what == Gusts ? kGustLife : b.kind == 1 ? kSplashLife : b.high / (b.what == Rain ? kRainFall * (1 + 0.2f * storm_) : kSnowFall);
        fallen_[i] = std::fmod(fallen_[i] + static_cast<double>(dt / through), kRound);
    }
}

void WeatherPass::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTexture* depth) const
{
    SDL_BindGPUGraphicsPipeline(pass, pipeline_);
    const SDL_GPUTextureSamplerBinding textures[2] = {{depth, nearest_}, {light_.sum ? light_.sum : depth, light_.sum ? smooth_ : nearest_}};
    SDL_BindGPUFragmentSamplers(pass, 0, textures, 2);
    // (weather.cpp's: fewer when it's wet.)
    const std::array<float, 4> much{rain_, snow_, std::pow(wind_, 1.3f) * (1 - 0.75f * std::min(1.0f, rain_ + snow_)), std::pow(wind_, 1.5f) * gust_ * gust_};
    for (std::size_t i = 0; i < kBoxes.size(); ++i) {
        const Box& b = kBoxes[i];
        const float many = much[b.what] * b.most * few_;
        if (many < 1) {
            continue;
        }
        const std::size_t kind = b.what;
        // (The splashes stay where they are.)
        const double blown = b.kind == 1 ? 0 : 1;
        const float fall = kRainFall * (1 + 0.2f * storm_);
        // (A streak: the way of its drop; a gust's of so long along the wind; a mote's own part of the wind.)
        std::array<float, 3> way{windX_ * kRainWind * kExposure, windY_ * kRainWind * kExposure, -fall * kExposure};
        if (b.what == Gusts || b.what == Motes) {
            const float by = (b.what == Gusts ? 165.0f : kMoteWind * 0.24f * kMoteLife * wind_) / std::max(std::hypot(windX_, windY_), 1e-4f);
            way = {windX_ * by, windY_ * by, 0};
        }
        const Tint& tint = kTints[b.what];
        const float corners[36] = {
            view_.eyeX, view_.eyeY, view_.eyeZ, view_.across,
            view_.cos, view_.sin, view_.yDepth, view_.yUp,
            view_.zDepth, view_.zNear, view_.fogEnd, view_.fogLength,
            b.side, b.high, static_cast<float>(std::fmod(blownX_[kind] * blown, b.side)), static_cast<float>(std::fmod(blownY_[kind] * blown, b.side)),
            b.kind, static_cast<float>(fallen_[i]), many, static_cast<float>(std::fmod(clock_, kClock)),
            way[0], way[1], way[2], b.wide,
            2 / (std::max(view_.high, 1.0f) * view_.yUp), share_, b.beyond, static_cast<float>(i),
            light_.floor[0], light_.floor[1], light_.floor[2], light_.floor[3],
            light_.fog, 0, 0, 0};
        SDL_PushGPUVertexUniformData(cmd, 0, corners, sizeof(corners));
        const float look[16] = {view_.zDepth, view_.zNear, 0, 0,
                                light_.ambient[0], light_.ambient[1], light_.ambient[2], light_.sum ? 1.0f : 0.0f,
                                tint.r, tint.g, tint.b, b.solid * (b.what == Gusts ? std::min(gust_, 1.2f) : 1.0f),
                                tint.least, tint.more, 0, 0};
        SDL_PushGPUFragmentUniformData(cmd, 0, look, sizeof(look));
        SDL_DrawGPUPrimitives(pass, static_cast<Uint32>(std::ceil(many)) * 6, 1, 0, 0);
    }
}

// This frame's rain and snow, in the weather as it is now (easeWeather).
void View3D::addWeather(const Frame& f)
{
    const float share = fromGround();
    const bool falls = share > 0 && (weather_.rain > 0 || weather_.storm > 0 || weather_.snow > 0 || weather_.windX != 0 || weather_.windY != 0);
    if (falls && !fallsTried_) {
        fallsTried_ = true;
        falls_ = WeatherPass::create(*depth_);
    }
    depth_->setFalls(falls ? falls_.get() : nullptr);
    if (!falls || !falls_) {
        return;
    }
    WeatherPass::Light light;
    light.fog = fog::hides(f.air.haze, above());
    if (f.light) {
        const Rgb ambient = f.light->ambient();
        for (std::size_t i = 0; i < 3; ++i) {
            light.ambient[i] = static_cast<float>(ambient[i]) / 255;
        }
        if (SDL_Texture* const sum = shadowsOn_ ? f.light->summed() : nullptr) {
            const SDL_FPoint lit = floorLit();
            light.sum = gpuTexture(sum);
            light.floor = {floorLeft_, floorTop_, 1 / lit.x, 1 / lit.y};
        }
    }
    falls_->begin(viewNumbers(f), weather_, light, share, sideEye_ ? 0.0f : frameDt_);
}

} // namespace noxsdl

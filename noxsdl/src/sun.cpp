#include "sun.hpp"

#include "gpu_shaders.hpp"
#include "outdoors.hpp"
#include "shadow_outlines.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

namespace {

// The way it throws shadows, one long, and how far for each unit of height.
constexpr float kDirX = -0.97f;
constexpr float kDirY = -0.243f;
constexpr float kDay = 1.3f;
// Times the map's light: in the sun, and in the shade.
constexpr std::array<float, 3> kSunny{1.2f, 1.15f, 1.03f};
constexpr std::array<float, 3> kShady{0.53f, 0.51f, 0.56f};
constexpr std::array<float, 3> kMoonlit{1.12f, 1.14f, 1.16f};
constexpr std::array<float, 3> kNight{0.7f, 0.72f, 0.76f};
constexpr std::array<float, 3> kMoon{0.05f, 0.062f, 0.078f}; // and this on top, once there's any light at all
constexpr float kClouds = 0.55f; // how much of it one keeps off
constexpr float kDriftX = 0.7f;  // world units a game frame
constexpr float kDriftY = 0.25f;

float smooth(float from, float to, float v)
{
    const float t = std::clamp((v - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

/// (sun.frag's: change both.) How much of a cloud there is over a place, 0-1.
float cloud(float x, float y)
{
    const float qx = x + 90 * std::sin(y / 310 + 1.3f);
    const float qy = y + 90 * std::sin(x / 270 + 4.1f);
    const float v = std::sin(qx / 290 + qy / 610) + 0.8f * std::sin(qy / 230 - qx / 530 + 2) + 0.5f * std::sin((qx + qy) / 140 + 5);
    return smooth(0.35f, 1.35f, v);
}

} // namespace

Sun::Sun(SDL_Renderer* renderer, GpuShaders& shaders)
    : renderer_(renderer)
{
    shader_ = shaders.make("sun", ShaderId::sun, 2, 1);
    if (!shader_) {
        return;
    }
    open_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, outdoors::kCells, outdoors::kCells);
    auto* device = static_cast<SDL_GPUDevice*>(SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_GPU_DEVICE_POINTER, nullptr));
    if (!open_ || !device) {
        return;
    }
    SDL_GPUSamplerCreateInfo how{};
    how.min_filter = how.mag_filter = SDL_GPU_FILTER_LINEAR;
    how.address_mode_u = how.address_mode_v = how.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler_ = SDL_CreateGPUSampler(device, &how);
    const SDL_GPUTextureSamplerBinding binding{
        static_cast<SDL_GPUTexture*>(SDL_GetPointerProperty(SDL_GetTextureProperties(open_), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr)), sampler_};
    if (!binding.texture || !sampler_) {
        return;
    }
    SDL_GPURenderStateCreateInfo create{};
    create.fragment_shader = shader_;
    create.num_sampler_bindings = 1;
    create.sampler_bindings = &binding;
    state_ = SDL_CreateGPURenderState(renderer, &create);
}

Sun::~Sun()
{
    SDL_DestroyGPURenderState(state_);
    if (sampler_) {
        SDL_ReleaseGPUSampler(static_cast<SDL_GPUDevice*>(SDL_GetPointerProperty(SDL_GetRendererProperties(renderer_), SDL_PROP_RENDERER_GPU_DEVICE_POINTER, nullptr)),
                              sampler_);
    }
    if (open_) {
        SDL_DestroyTexture(open_);
    }
}

void Sun::begin(Rgb map, Rgb ambient, float cover, double time, const std::vector<std::uint8_t>& open, std::uint64_t serial)
{
    shines_ = false;
    gathered_ = false;
    shadows_ = nullptr;
    casters_ = {};
    if (!state_ || open.size() != static_cast<std::size_t>(outdoors::kCells) * outdoors::kCells) {
        return;
    }
    if (serial != serial_ || cells_ != &open) {
        serial_ = serial;
        cells_ = &open;
        std::vector<std::uint8_t> pixels(open.size() * 4);
        for (std::size_t i = 0; i < open.size(); ++i) {
            std::fill_n(pixels.begin() + static_cast<std::ptrdiff_t>(i) * 4, 4, open[i]);
        }
        SDL_UpdateTexture(open_, nullptr, pixels.data(), outdoors::kCells * 4);
    }
    const float bright = static_cast<float>(std::max({map[0], map[1], map[2]}));
    const float day = smooth(60, 120, bright);
    const float shown = static_cast<float>(std::max({ambient[0], ambient[1], ambient[2]}));
    const float left = 1 - 0.85f * std::clamp(cover, 0.0f, 1.0f);
    for (std::size_t i = 0; i < 3; ++i) {
        const float own = static_cast<float>(ambient[i]) / 255;
        const float lit = own * std::lerp(kMoonlit[i], kSunny[i], day) + kMoon[i] * (1 - day) * std::min(shown / 25, 1.0f);
        const float shade = own * std::lerp(kNight[i], kShady[i], day);
        light_[i] = (lit - shade) * left;
        less_[i] = (own - shade) * left;
    }
    drift_ = {static_cast<float>(std::fmod(time * kDriftX, 1.0e6)), static_cast<float>(std::fmod(time * kDriftY, 1.0e6))};
    clouds_ = kClouds;
    shines_ = shown > 0;
}

void Sun::gather(std::span<const lightshadow::Segment> walls, std::span<const lightshadow::Caster> casters, ShadowOutlines* outlines)
{
    if (!shines_) {
        return;
    }
    casters_ = casters;
    sky_.gather({light_, kDirX, kDirY, kDay}, walls, casters, outlines);
    gathered_ = true;
}

void Sun::draw(SDL_Renderer* renderer, const Camera& camera, float which)
{
    const float level = 1 / std::sqrt(1 + kDay * kDay); // (its way: down the shadows and up)
    const float uniforms[20] = {
        camera.left(), camera.top(), static_cast<float>(camera.viewWidth) / camera.zoom, static_cast<float>(camera.viewHeight) / camera.zoom,
        light_[0], light_[1], light_[2], clouds_,
        less_[0], less_[1], less_[2], which,
        drift_[0], drift_[1], outdoors::kCell * outdoors::kCells, 0,
        -kDirX * kDay * level, -kDirY * kDay * level, level, 0};
    SDL_SetGPURenderStateFragmentUniforms(state_, 0, uniforms, sizeof(uniforms));
    SDL_SetGPURenderState(renderer, state_);
    SDL_RenderTexture(renderer, shadows_, nullptr, nullptr);
    SDL_SetGPURenderState(renderer, nullptr);
}

void Sun::add(SDL_Renderer* renderer, const Camera& camera, SDL_Texture* atlas, SDL_GPURenderState* blur)
{
    if (!gathered_) {
        return;
    }
    shadows_ = sky_.draw(renderer, camera, atlas, blur);
    if (!shadows_) {
        return;
    }
    static const SDL_BlendMode add = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
                                                                SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
    SDL_SetTextureBlendMode(shadows_, add);
    draw(renderer, camera, 0);
}

void Sun::addWay(SDL_Renderer* renderer, const Camera& camera, int which)
{
    if (shadows_) {
        draw(renderer, camera, static_cast<float>(which + 1));
    }
}

std::array<float, 3> Sun::at(float x, float y, float low, float high) const
{
    if (!gathered_) {
        return {};
    }
    // (The cells' values are for their middles, as the texture's.)
    const float gx = std::clamp(x / outdoors::kCell - 0.5f, 0.0f, outdoors::kCells - 1.001f);
    const float gy = std::clamp(y / outdoors::kCell - 0.5f, 0.0f, outdoors::kCells - 1.001f);
    const auto ix = static_cast<std::size_t>(gx);
    const auto iy = static_cast<std::size_t>(gy);
    const auto cell = [&](std::size_t cx, std::size_t cy) { return static_cast<float>((*cells_)[cy * outdoors::kCells + cx]) / 255; };
    const float fx = gx - static_cast<float>(ix);
    const float fy = gy - static_cast<float>(iy);
    const float open = std::lerp(std::lerp(cell(ix, iy), cell(ix + 1, iy), fx), std::lerp(cell(ix, iy + 1), cell(ix + 1, iy + 1), fx), fy);
    if (!(open > 0)) {
        return {};
    }
    float lit = sky_.share(x, y, low, high);
    // What things keep off it: each as wide as it is, or a tree's crown, softly at the sides.
    for (const lightshadow::Caster& c : casters_) {
        const float dx = x - c.x;
        const float dy = y - c.y;
        const float along = dx * kDirX + dy * kDirY;
        const float top = c.endless ? SkyLight::kHighest : std::min(c.top, SkyLight::kHighest); // (as sky_'s own)
        if (along <= c.radius + 3 || along > top * kDay || !(lit > 0)) {
            continue; // (itself, or none of its shadow)
        }
        const float across = std::abs(dx * kDirY - dy * kDirX);
        const float wide = std::max(c.radius, c.outline >= 0 ? top * 0.2f : 0.0f);
        if (across >= wide) {
            continue;
        }
        const float hidden = top - along / kDay;
        const float part = high > low ? std::clamp((hidden - low) / (high - low), 0.0f, 1.0f) : hidden > low ? 1.0f : 0.0f;
        lit *= 1 - 0.85f * part * (1 - smooth(0.5f, 1, across / wide));
    }
    lit *= 1 - clouds_ * cloud(x - drift_[0], y - drift_[1]);
    std::array<float, 3> out{};
    for (std::size_t i = 0; i < 3; ++i) {
        out[i] = (light_[i] * lit - less_[i]) * open * 255;
    }
    return out;
}

} // namespace noxsdl

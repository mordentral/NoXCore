// The weather's haze in the 3D view (view3d_fog.hpp).
#include "view3d_fog.hpp"

#include "gpu_shader_code.hpp"
#include "lighting.hpp"
#include "render_target.hpp"
#include "view3d.hpp"
#include "view3d_gpu.hpp"
#include "view3d_shadows.hpp"

#include <algorithm>

namespace noxsdl {

std::unique_ptr<FogPass> FogPass::create(DepthPass& pass)
{
    if (!pass.depthReadable()) {
        return nullptr;
    }
    std::unique_ptr<FogPass> out(new FogPass);
    SDL_GPUDevice* const device = out->device_ = pass.device();
    SDL_GPUShader* const vertex = shadowShader(device, ShaderId::view3d_sky_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0); // (all over the view)
    SDL_GPUShader* const fragment = shadowShader(device, ShaderId::view3d_fog, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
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
        SDL_Log("view3d: no fog: %s", SDL_GetError());
        return nullptr;
    }
    return out;
}

FogPass::~FogPass()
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

void FogPass::begin(const ModelStore::View& v, const Look& l)
{
    light_ = l.light;
    params_ = {v.eyeX, v.eyeY, v.eyeZ, fog::perUnit(l.haze.thick, l.above),
               v.cos, v.sin, v.across, v.yDepth,
               v.yUp, v.zDepth, v.zNear, l.hides ? 1.0f : 0.0f,
               l.haze.color[0], l.haze.color[1], l.haze.color[2], l.haze.patchy,
               l.haze.ambient, l.haze.lights, l.haze.driftX, l.haze.driftY,
               l.ambient[0], l.ambient[1], l.ambient[2], l.light ? 1.0f : 0.0f,
               l.floor[0], l.floor[1], l.floor[2], l.floor[3],
               l.horizon[0], l.horizon[1], l.horizon[2], fog::kHigh,
               l.dust[0], l.dust[1], l.dust[2], l.dusty,
               l.windX, l.windY, static_cast<float>(std::fmod(l.seconds, 3600.0)), 0};
}

void FogPass::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTexture* depth) const
{
    SDL_BindGPUGraphicsPipeline(pass, pipeline_);
    const SDL_GPUTextureSamplerBinding textures[2] = {{depth, nearest_}, {light_ ? light_ : depth, light_ ? smooth_ : nearest_}};
    SDL_BindGPUFragmentSamplers(pass, 0, textures, 2);
    SDL_PushGPUFragmentUniformData(cmd, 0, params_.data(), sizeof(params_));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
}

// This frame's haze and the dust over the ground, in the weather as the 2D view has it just now.
void View3D::addFog(const Frame& f)
{
    const AirLight::Haze& haze = f.air.haze;
    const float dusty = f.air.dust * fromGround();
    const bool any = haze.thick > 0.003f || dusty > 0.001f;
    if (any && !fogTried_) {
        fogTried_ = true;
        fog_ = FogPass::create(*depth_);
    }
    depth_->setFog(any ? fog_.get() : nullptr);
    if (!any || !fog_) {
        return;
    }
    FogPass::Look look;
    look.haze = haze;
    look.above = above();
    look.hides = fog::hides(haze, 0) > 0;
    look.horizon = {skyHorizon_.r, skyHorizon_.g, skyHorizon_.b};
    float bright = 1;
    if (f.light) {
        const Rgb ambient = f.light->ambient();
        for (std::size_t i = 0; i < 3; ++i) {
            look.ambient[i] = static_cast<float>(ambient[i]) / 255;
        }
        bright = std::max({look.ambient[0], look.ambient[1], look.ambient[2]});
        if (SDL_Texture* const on = f.light->drawn()) {
            const SDL_FPoint lit = floorLit();
            look.light = gpuTexture(on);
            look.floor = {floorLeft_, floorTop_, 1 / lit.x, 1 / lit.y};
        }
    }
    // (WeatherFx::draw's.)
    const float shines = 0.62f + 0.4f * std::min(bright, 1.2f);
    look.dust = {0.9f * shines, 0.82f * shines, 0.66f * shines};
    look.dusty = dusty * 0.08f;
    if (const float speed = std::hypot(weather_.windX, weather_.windY); speed > 1e-4f) {
        look.windX = weather_.windX / speed;
        look.windY = weather_.windY / speed;
    }
    look.seconds = f.time / 30;
    fog_->begin(viewNumbers(f), look);
}

} // namespace noxsdl

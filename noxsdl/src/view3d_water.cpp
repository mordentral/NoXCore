// The 3D view's water with its bed (view3d_water.hpp): the passes, and which of the floor it is.
#include "view3d_water.hpp"

#include "lighting.hpp"
#include "render_target.hpp"
#include "view3d.hpp"
#include "view3d_gpu.hpp"
#include "view3d_shadows.hpp"

#include <algorithm>
#include <cstddef>

namespace noxsdl {

std::unique_ptr<WaterPass> WaterPass::create(DepthPass& pass)
{
    if (!pass.depthReadable()) {
        return nullptr;
    }
    std::unique_ptr<WaterPass> out(new WaterPass);
    SDL_GPUDevice* const device = out->device_ = pass.device();
    SDL_GPUShader* const vertex = shadowShader(device, ShaderId::view3d_scene_shadowed_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    const SDL_GPUVertexBufferDescription buffer{0, sizeof(DepthPass::Vertex), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};
    const SDL_GPUVertexAttribute attributes[3] = {
        {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, static_cast<Uint32>(offsetof(DepthPass::Vertex, x))},
        {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, static_cast<Uint32>(offsetof(DepthPass::Vertex, u))},
        {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, static_cast<Uint32>(offsetof(DepthPass::Vertex, r))}};
    // (Their colour is there by its own share already.)
    SDL_GPUColorTargetDescription target{};
    target.format = pass.colourFormat();
    target.blend_state.enable_blend = true;
    target.blend_state.src_color_blendfactor = target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    target.blend_state.dst_color_blendfactor = target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    target.blend_state.color_blend_op = target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    const SDL_GPUColorTargetDescription both[2] = {target, target};
    const auto make = [&](SDL_GPUShader* fragment, bool inWorld) -> SDL_GPUGraphicsPipeline* {
        if (!vertex || !fragment) {
            return nullptr;
        }
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_shader = vertex;
        info.fragment_shader = fragment;
        info.vertex_input_state = {&buffer, 1, attributes, 3};
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.target_info.color_target_descriptions = both;
        info.target_info.num_color_targets = 2;
        if (inWorld) {
            info.depth_stencil_state.enable_depth_test = info.depth_stencil_state.enable_depth_write = true;
            info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
            info.target_info.has_depth_stencil_target = true;
            info.target_info.depth_stencil_format = pass.depthFormat();
        }
        return SDL_CreateGPUGraphicsPipeline(device, &info);
    };
    for (int shadowed = 0; shadowed < 2; ++shadowed) {
        const Uint32 samplers = shadowed ? ShadowMaps::kSlots : 2, uniforms = shadowed ? 2 : 1;
        SDL_GPUShader* const bed = shadowShader(device, shadowed ? ShaderId::view3d_water_bed_shadowed : ShaderId::view3d_water_bed,
                                                SDL_GPU_SHADERSTAGE_FRAGMENT, samplers, uniforms);
        SDL_GPUShader* const surface = shadowShader(device, shadowed ? ShaderId::view3d_water_shadowed : ShaderId::view3d_water,
                                                    SDL_GPU_SHADERSTAGE_FRAGMENT, samplers, uniforms);
        out->bed_[shadowed] = make(bed, true);
        out->surface_[shadowed] = make(surface, false);
        out->both_[shadowed] = make(surface, true);
        for (SDL_GPUShader* s : {bed, surface}) {
            if (s) {
                SDL_ReleaseGPUShader(device, s);
            }
        }
    }
    if (vertex) {
        SDL_ReleaseGPUShader(device, vertex);
    }
    SDL_GPUSamplerCreateInfo sampler{};
    sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    out->nearest_ = SDL_CreateGPUSampler(device, &sampler);
    sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_LINEAR;
    out->linear_ = SDL_CreateGPUSampler(device, &sampler);
    for (int i = 0; i < 2; ++i) {
        if (!out->bed_[i] || !out->surface_[i] || !out->both_[i] || !out->nearest_ || !out->linear_) {
            SDL_Log("view3d: water without a bed: %s", SDL_GetError());
            return nullptr;
        }
    }
    return out;
}

WaterPass::~WaterPass()
{
    for (SDL_GPUGraphicsPipeline* p : {bed_[0], bed_[1], surface_[0], surface_[1], both_[0], both_[1]}) {
        if (p) {
            SDL_ReleaseGPUGraphicsPipeline(device_, p);
        }
    }
    for (SDL_GPUSampler* s : {nearest_, linear_}) {
        if (s) {
            SDL_ReleaseGPUSampler(device_, s);
        }
    }
}

void WaterPass::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUGraphicsPipeline* pipeline, SDL_GPUTexture* floor,
                     SDL_GPUTexture* depth, int first, int count) const
{
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    const SDL_GPUTextureSamplerBinding textures[2] = {{floor, linear_}, {depth ? depth : floor, nearest_}};
    SDL_BindGPUFragmentSamplers(pass, 0, textures, 2);
    SDL_PushGPUFragmentUniformData(cmd, 0, look_.params, sizeof(look_.params));
    SDL_DrawGPUPrimitives(pass, static_cast<Uint32>(count), 1, static_cast<Uint32>(first), 0);
}

void WaterPass::drawBed(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTexture* floor, bool shadows, int first, int count) const
{
    draw(cmd, pass, bed_[shadows ? 1 : 0], floor, nullptr, first, count);
}

void WaterPass::drawSurface(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTexture* floor, SDL_GPUTexture* depth, bool shadows,
                            int first, int count) const
{
    draw(cmd, pass, (depth ? surface_ : both_)[shadows ? 1 : 0], floor, depth, first, count);
}

// The water's tiles, once a map (planLava's way).
void View3D::planWater(const Frame& f)
{
    const auto& floors = f.view.things_.floors;
    std::vector<bool> wet(floors.size());
    for (std::size_t i = 0; i < floors.size(); ++i) {
        wet[i] = floors[i].name.starts_with("Water"); // (the swamps' too: WaterSwamp...)
    }
    planShares(f, wet, waterTiles_, waterShares_);
}

// The water's picture cut out of the floor's (its alpha; the colour stays), as it's just been drawn with its light: what's
// drawn on the floor from here on stops the hole again.
void View3D::cutWater(const Frame& f)
{
    waterUp_ = false;
    if (!modelsUp() || waterTiles_.empty() || !depth_ || sideEye_) {
        return;
    }
    if (!waterTried_) {
        waterTried_ = true;
        water_ = WaterPass::create(*depth_);
    }
    if (!water_) {
        return;
    }
    lavaVerts_.clear();
    layShares(waterTiles_, floorLeft_, floorTop_, floorWide_, floorHigh_, floorTexelsPerUnit_);
    if (lavaVerts_.empty()) {
        return;
    }
    cutShares(f, waterShares_);
    waterUp_ = true;
}

// The bed and the surface over the floor's triangles (its batch).
void View3D::addWater(const Frame& f, const Batch& floor)
{
    depth_->setWater(nullptr);
    if (!waterUp_) {
        return;
    }
    const ModelStore::View v = viewNumbers(f);
    const float side = static_cast<float>(floorTextureSize_) / floorTexelsPerUnit_;
    WaterPass::Look look;
    const SDL_FColor fog = flat() ? SDL_FColor{0, 0, 0, 1} : skyHorizon_;
    const float params[20] = {v.eyeX, v.eyeY, v.eyeZ, WaterPass::kDeep, v.cos, v.sin, v.zDepth, v.zNear, floorLeft_, floorTop_, side, flat() ? 1.0f : 0.0f,
                              fog.r, fog.g, fog.b, 0, floor.foot[0], floor.foot[1], floor.foot[2], floor.foot[3]};
    std::ranges::copy(params, look.params);
    water_->set(look);
    depth_->setWater(water_.get());
    Batch batch = floor;
    batch.kind = DepthPass::Kind::Water;
    items_.push_back({0, false, static_cast<int>(batches_.size())});
    batches_.push_back(batch);
}

// Whether something is in the water there: how far under the floor it swims.
float View3D::swims(const TypeArt& art, float x, float y) const
{
    constexpr std::uint32_t kNoTarget = 0x4000; // (the MONSTER subclass: the fish)
    if (!waterUp_ || flat() || !(art.classes & nox::things::ObjectClass::Monster) || !(art.subclasses & kNoTarget)) {
        return 0;
    }
    const auto from = std::ranges::lower_bound(waterTiles_, y - 46, {}, &LavaTile::y);
    for (auto t = from; t != waterTiles_.end() && t->y <= y; ++t) {
        if (std::abs(x - t->x - 23) + std::abs(y - t->y - 23) <= 23) {
            return WaterPass::kSwims * fromGround();
        }
    }
    return 0;
}

void View3D::releaseWater()
{
    if (waterShares_) {
        SDL_DestroyTexture(waterShares_);
        waterShares_ = nullptr;
    }
    waterTiles_.clear();
    waterUp_ = false;
    water_.reset();
    waterTried_ = false;
}

} // namespace noxsdl

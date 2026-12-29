#include "view3d_far.hpp"

#include "gpu_shader_code.hpp"
#include "render_target.hpp"
#include "view3d_shadows.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace noxsdl {

namespace {

constexpr float kMostSide = 4096; // the picture's
constexpr int kSpokes = 96;       // the ground's ring (view3d_far.vert.hlsl's)

} // namespace

std::unique_ptr<FarFloor> FarFloor::create(DepthPass& pass)
{
    std::unique_ptr<FarFloor> out(new FarFloor);
    SDL_GPUDevice* const device = out->device_ = pass.device();
    out->colour_ = pass.colourFormat();
    out->depth_ = pass.depthFormat();
    out->vertex_ = shadowShader(device, ShaderId::view3d_far_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader* const fragment = shadowShader(device, ShaderId::view3d_far, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
    const bool made = out->vertex_ && fragment && out->makePipelines(fragment, out->pipelines_);
    if (fragment) {
        SDL_ReleaseGPUShader(device, fragment);
    }
    SDL_GPUSamplerCreateInfo info{};
    info.min_filter = info.mag_filter = SDL_GPU_FILTER_LINEAR;
    info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    info.address_mode_u = info.address_mode_v = info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.enable_anisotropy = true;
    info.max_anisotropy = 16;
    info.max_lod = 16;
    out->sampler_ = SDL_CreateGPUSampler(device, &info);
    if (!made || !out->sampler_) {
        SDL_Log("view3d: no ground further off: %s", SDL_GetError());
        return nullptr;
    }
    return out;
}

FarFloor::~FarFloor()
{
    letPictureGo();
    for (auto* all : {&pipelines_, &shadowed_}) {
        for (auto* p : *all) {
            if (p) {
                SDL_ReleaseGPUGraphicsPipeline(device_, p);
            }
        }
    }
    if (vertex_) {
        SDL_ReleaseGPUShader(device_, vertex_);
    }
    if (sampler_) {
        SDL_ReleaseGPUSampler(device_, sampler_);
    }
}

void FarFloor::letPictureGo()
{
    if (texture_) {
        SDL_ReleaseGPUTexture(device_, texture_);
        texture_ = nullptr;
    }
    if (canvas_) {
        SDL_DestroyTexture(canvas_);
        canvas_ = nullptr;
    }
    bytes_ = 0;
}

bool FarFloor::makePipelines(SDL_GPUShader* fragment, SDL_GPUGraphicsPipeline* (&out)[2]) const
{
    for (int over = 0; over < 2; ++over) {
        SDL_GPUColorTargetDescription target{};
        target.format = colour_;
        target.blend_state.enable_blend = over != 0;
        target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        target.blend_state.color_blend_op = target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        const SDL_GPUColorTargetDescription both[2] = {target, target};
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_shader = vertex_;
        info.fragment_shader = fragment;
        // (It takes none, but a buffer bound before it keeps the stride of what's drawn first after that.)
        const SDL_GPUVertexBufferDescription buffer{0, sizeof(DepthPass::Vertex), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};
        info.vertex_input_state.vertex_buffer_descriptions = &buffer;
        info.vertex_input_state.num_vertex_buffers = 1;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP;
        info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = over == 0;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        info.target_info.color_target_descriptions = both;
        info.target_info.num_color_targets = 2;
        info.target_info.has_depth_stencil_target = true;
        info.target_info.depth_stencil_format = depth_;
        out[over] = SDL_CreateGPUGraphicsPipeline(device_, &info);
    }
    return out[0] && out[1];
}

void FarFloor::begin(const std::array<float, 4>& area)
{
    const float wide = std::max(area[2] - area[0], 1.0f), high = std::max(area[3] - area[1], 1.0f);
    const float texels = std::min(1.0f, kMostSide / std::max(wide, high));
    const auto width = static_cast<std::uint32_t>(std::ceil(wide * texels)), height = static_cast<std::uint32_t>(std::ceil(high * texels));
    left_ = area[0];
    top_ = area[1];
    texels_ = texels;
    waiting_ = 0;
    fresh_ = 0;
    cleared_ = shown_ = false;
    pieces_.clear();
    if (texture_ && (width != width_ || height != height_)) {
        SDL_ReleaseGPUTexture(device_, texture_);
        texture_ = nullptr;
    }
    if (!texture_) {
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        info.width = width_ = width;
        info.height = height_ = height;
        info.layer_count_or_depth = 1;
        info.num_levels = 1 + static_cast<Uint32>(std::floor(std::log2(static_cast<float>(std::max(width, height)))));
        texture_ = SDL_CreateGPUTexture(device_, &info);
        bytes_ = texture_ ? std::uint64_t{width} * height * 16 / 3 : 0;
        if (!texture_) {
            SDL_Log("view3d: no ground further off (%ux%u): %s", width, height, SDL_GetError());
            return;
        }
    }
    for (float y = area[1]; y < area[3]; y += kPieceUnits) {
        for (float x = area[0]; x < area[2]; x += kPieceUnits) {
            pieces_.push_back({x, y});
        }
    }
    unpainted_ = pieces_.size();
}

bool FarFloor::next(float x, float y, SDL_FPoint& corner, SDL_Rect& on)
{
    if (!texture_ || unpainted_ == 0 || waiting_ == painting_.size()) {
        return false;
    }
    Piece* best = nullptr;
    float least = 1e18f;
    for (Piece& p : pieces_) {
        const float dx = p.x + kPieceUnits / 2 - x, dy = p.y + kPieceUnits / 2 - y;
        if (const float d = dx * dx + dy * dy; !p.painted && d < least) {
            least = d;
            best = &p;
        }
    }
    const int slot = static_cast<int>(waiting_);
    on = {slot % kPieces * kPieceSide, slot / kPieces * kPieceSide, kPieceSide, kPieceSide};
    painting_[waiting_++] = best;
    best->painted = true;
    --unpainted_;
    corner = {best->x, best->y};
    return true;
}

SDL_Texture* FarFloor::canvas(SDL_Renderer* renderer)
{
    if (!canvas_) {
        canvas_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, kPieceSide * kPieces, kPieceSide * kPieces);
    }
    return canvas_;
}

void FarFloor::upload(SDL_GPUCommandBuffer* cmd)
{
    SDL_GPUTexture* const from = waiting_ > 0 && texture_ ? gpuTexture(canvas_) : nullptr;
    const std::size_t count = std::exchange(waiting_, 0);
    if (!from) {
        return;
    }
    const auto place = [&](float at, float corner, std::uint32_t most) { return std::min(static_cast<Uint32>(std::lround((at - corner) * texels_)), most); };
    const float scale = kPieceSide / kPieceUnits / texels_;
    for (std::size_t i = 0; i < count; ++i) {
        const Piece& p = *painting_[i];
        const Uint32 x = place(p.x, left_, width_), right = place(p.x + kPieceUnits, left_, width_);
        const Uint32 y = place(p.y, top_, height_), bottom = place(p.y + kPieceUnits, top_, height_);
        if (right <= x || bottom <= y) {
            continue;
        }
        const auto wide = [&](Uint32 texels) { return std::min(static_cast<Uint32>(std::lround(static_cast<float>(texels) * scale)), static_cast<Uint32>(kPieceSide)); };
        SDL_GPUBlitInfo blit{};
        blit.source.texture = from;
        blit.source.x = static_cast<Uint32>(i) % kPieces * kPieceSide;
        blit.source.y = static_cast<Uint32>(i) / kPieces * kPieceSide;
        blit.source.w = wide(right - x);
        blit.source.h = wide(bottom - y);
        blit.destination.texture = texture_;
        blit.destination.x = x;
        blit.destination.y = y;
        blit.destination.w = right - x;
        blit.destination.h = bottom - y;
        blit.load_op = cleared_ ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
        blit.clear_color = {0, 0, 0, 1};
        blit.filter = SDL_GPU_FILTER_LINEAR;
        SDL_BlitGPUTexture(cmd, &blit);
        cleared_ = true;
        ++fresh_;
    }
    if (fresh_ >= 24 || unpainted_ == 0 || !shown_) {
        fresh_ = 0;
        shown_ = true;
        SDL_GenerateMipmapsForGPUTexture(cmd, texture_);
    }
}

void FarFloor::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, const Look& look, bool over)
{
    if (!texture_ || !shown_) {
        return;
    }
    if (look.shadows && !shadowedTried_) {
        shadowedTried_ = true;
        if (SDL_GPUShader* fragment = shadowShader(device_, ShaderId::view3d_far_shadowed, SDL_GPU_SHADERSTAGE_FRAGMENT, ShadowMaps::kSlots, 2)) {
            makePipelines(fragment, shadowed_);
            SDL_ReleaseGPUShader(device_, fragment);
        }
    }
    const bool shadowed = look.shadows && shadowed_[1];
    if (shadowed) {
        look.shadows->bind(cmd, pass);
    }
    SDL_BindGPUGraphicsPipeline(pass, (shadowed ? shadowed_ : pipelines_)[over ? 1 : 0]);
    const ModelStore::View& v = look.view;
    const float from = over ? far3d::kNearby - far3d::kOver : far3d::kNearby;
    const float to = over ? far3d::kNearby : far3d::kSeen + 40;
    const float where[16] = {v.eyeX, v.eyeY, v.eyeZ, v.aboutX, v.cos, v.sin, v.across, v.aboutY, v.yDepth, v.yUp, v.zDepth, v.zNear, from, to, static_cast<float>(kSpokes), 0};
    SDL_PushGPUVertexUniformData(cmd, 0, where, sizeof(where));
    const float params[20] = {look.fog.r, look.fog.g, look.fog.b, over ? 1.0f : 0.0f,
                              v.eyeX, v.eyeY, v.eyeZ, v.fogEnd,
                              static_cast<float>(FarLight::kLeft), 0, static_cast<float>(FarLight::kSide), v.fogLength,
                              left_, top_, texels_ / static_cast<float>(width_), texels_ / static_cast<float>(height_),
                              v.aboutX, v.aboutY, 0, 0};
    SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params));
    const SDL_GPUTextureSamplerBinding samplers[2] = {{texture_, sampler_}, {look.light, look.lightSampler}};
    SDL_BindGPUFragmentSamplers(pass, 0, samplers, 2);
    SDL_DrawGPUPrimitives(pass, (kSpokes + 1) * 2, 1, 0, 0);
}

} // namespace noxsdl

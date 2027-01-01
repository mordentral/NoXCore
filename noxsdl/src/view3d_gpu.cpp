// The 3D view's depth pass (view3d_gpu.hpp): pipelines and buffers on the SDL_Renderer's own GPU
// device, and each frame's triangles drawn into a texture the renderer then shows.
#include "view3d_gpu.hpp"

#include <algorithm>
#include <cstring>
#include <ranges>

// The shaders, compiled to DXIL / SPIR-V at build time and linked in as byte arrays.
#include "gpu_shader_code.hpp"
#include "render_target.hpp"
#include "view3d_fire.hpp"
#include "view3d_weather.hpp"
#include "view3d_laps.hpp"
#include "view3d_mist.hpp"
#include "view3d_fog.hpp"
#include "view3d_spells.hpp"
#include "view3d_water.hpp"
#include "view3d_shadows.hpp"
#include "view3d_sky_pass.hpp"

namespace noxsdl {

namespace {

constexpr SDL_PixelFormat kSceneFormat = SDL_PIXELFORMAT_RGBA32;
constexpr float kOpaqueCut = 0.5f; // alpha under this isn't drawn (and doesn't hide what's behind)
constexpr float kBlendCut = 0.004f;  // the translucent draws drop only the nearly clear pixels

} // namespace

SDL_GPUGraphicsPipeline* DepthPass::pipeline(SDL_GPUShader* vertex, SDL_GPUShader* fragment, bool writeDepth, bool added,
                                             const SDL_GPUColorTargetDescription* blending) const
{
    // One vertex buffer of Vertex: position (clip space, 4 floats), texture coordinates, colour.
    SDL_GPUVertexBufferDescription buffer{};
    buffer.slot = 0;
    buffer.pitch = sizeof(Vertex);
    buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUVertexAttribute attributes[3]{};
    // (The casts: MSVC's offsetof isn't a constant expression to clang-cl, which then refuses the
    // narrowing in the braces.)
    attributes[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, static_cast<Uint32>(offsetof(Vertex, x))};
    attributes[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, static_cast<Uint32>(offsetof(Vertex, u))}; // (u, v, fog)
    attributes[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, static_cast<Uint32>(offsetof(Vertex, r))};
    // Straight alpha blending into the scene texture (every pipeline; the added ones change it below).
    SDL_GPUColorTargetDescription target{};
    target.format = SDL_GetGPUTextureFormatFromPixelFormat(kSceneFormat);
    target.blend_state.enable_blend = true;
    target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    // A pipeline for a fragment shader: depth tested always, written only by the opaque ones; no
    // culling (View3D culls the faces itself).
    SDL_GPUColorTargetDescription mine = target;
    if (added) {
        mine.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE; // (light: added on)
        mine.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        mine.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    }
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vertex;
    info.fragment_shader = fragment;
    info.vertex_input_state.vertex_buffer_descriptions = &buffer;
    info.vertex_input_state.num_vertex_buffers = 1;
    info.vertex_input_state.vertex_attributes = attributes;
    info.vertex_input_state.num_vertex_attributes = 3;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    info.depth_stencil_state.enable_depth_test = true;
    info.depth_stencil_state.enable_depth_write = writeDepth;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    if (blending) {
        mine = *blending;
    }
    const SDL_GPUColorTargetDescription both[2] = {mine, mine}; // (the scene, and what shines in it)
    info.target_info.color_target_descriptions = both;
    info.target_info.num_color_targets = 2;
    info.target_info.has_depth_stencil_target = true;
    info.target_info.depth_stencil_format = depthFormat_;
    SDL_GPUGraphicsPipeline* p = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (!p) {
        SDL_Log("view3d: pipeline: %s", SDL_GetError());
    }
    return p;
}

// The scene's pipelines with the shadows on what they draw.
void DepthPass::makeShadowed()
{
    shadowedTried_ = true;
    SDL_GPUShader* const vertex = shadowShader(device_, ShaderId::view3d_scene_shadowed_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    for (int material = 0; material < 2; ++material) {
        SDL_GPUShader* const fragment = shadowShader(device_, material ? ShaderId::view3d_material_shadowed : ShaderId::view3d_scene_shadowed,
                                                     SDL_GPU_SHADERSTAGE_FRAGMENT, ShadowMaps::kSlots, 2);
        for (int blended = 0; vertex && fragment && blended < 2; ++blended) {
            shadowed_[material][blended] = pipeline(vertex, fragment, !blended);
        }
        if (fragment) {
            SDL_ReleaseGPUShader(device_, fragment);
        }
    }
    if (vertex) {
        SDL_ReleaseGPUShader(device_, vertex);
    }
}

// Null (the caller sorts back to front instead) without a GPU renderer that takes our shaders, a
// shader, a pipeline or a depth format.
std::unique_ptr<DepthPass> DepthPass::create(SDL_Renderer* renderer)
{
#if defined(NOXSDL_HAVE_DXIL) || defined(NOXSDL_HAVE_SPIRV)
    SDL_GPUDevice* device = SDL_GetGPURendererDevice(renderer);
    if (!device) {
        SDL_Log("view3d: no GPU renderer: the 3D view sorts back to front instead of a depth buffer");
        return nullptr;
    }
    const SDL_GPUShaderFormat format = embeddedShaderFormat(device);
    if (format == SDL_GPU_SHADERFORMAT_INVALID) {
        SDL_Log("view3d: %s takes none of our shaders' formats: the 3D view sorts back to front",
                SDL_GetGPUDeviceDriver(device));
        return nullptr;
    }
    std::unique_ptr<DepthPass> out(new DepthPass);
    out->device_ = device;
    const auto shader = [&](ShaderId id, SDL_GPUShaderStage stage, Uint32 samplers, Uint32 uniforms) {
        const ShaderCode code = embeddedShader(id, format);
        SDL_GPUShaderCreateInfo info{};
        info.code = code.code;
        info.code_size = code.size;
        info.entrypoint = code.entrypoint;
        info.format = format;
        info.stage = stage;
        info.num_samplers = samplers;
        info.num_uniform_buffers = uniforms;
        SDL_GPUShader* s = SDL_CreateGPUShader(device, &info);
        if (!s) {
            SDL_Log("view3d: shader: %s", SDL_GetError());
        }
        return s;
    };
    out->vertex_ = shader(ShaderId::view3d_scene_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    out->plain_ = shader(ShaderId::view3d_scene, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);       // (+ the mask atlas)
    out->material_ = shader(ShaderId::view3d_material, SDL_GPU_SHADERSTAGE_FRAGMENT, 3, 1);
    out->particle_ = shader(ShaderId::view3d_particle, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
    out->lavaShader_ = shader(ShaderId::view3d_lava, SDL_GPU_SHADERSTAGE_FRAGMENT, 3, 1);
    out->darkShader_ = shader(ShaderId::view3d_sight, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
    if (!out->vertex_ || !out->plain_ || !out->material_ || !out->particle_ || !out->lavaShader_ || !out->darkShader_) {
        return nullptr;
    }
    // 32-bit float depth if the device has it, else 24-bit.
    if (!SDL_GPUTextureSupportsFormat(device, out->depthFormat_, SDL_GPU_TEXTURETYPE_2D,
                                      SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) {
        out->depthFormat_ = SDL_GPU_TEXTUREFORMAT_D24_UNORM;
        if (!SDL_GPUTextureSupportsFormat(device, out->depthFormat_, SDL_GPU_TEXTURETYPE_2D,
                                          SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) {
            SDL_Log("view3d: no depth format");
            return nullptr;
        }
    }

    out->depthReadable_ = SDL_GPUTextureSupportsFormat(device, out->depthFormat_, SDL_GPU_TEXTURETYPE_2D,
                                                       SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    out->opaquePlain_ = out->pipeline(out->vertex_, out->plain_, true);
    out->opaqueMaterial_ = out->pipeline(out->vertex_, out->material_, true);
    out->blendPlain_ = out->pipeline(out->vertex_, out->plain_, false);
    out->blendMaterial_ = out->pipeline(out->vertex_, out->material_, false);
    out->particlesBlended_ = out->pipeline(out->vertex_, out->particle_, false);
    out->particlesAdded_ = out->pipeline(out->vertex_, out->particle_, false, true);
    out->lavaPipeline_ = out->pipeline(out->vertex_, out->lavaShader_, false);
    {
        // (What's there, times 1 less the dark.)
        SDL_GPUColorTargetDescription dark{};
        dark.format = out->colourFormat();
        dark.blend_state.enable_blend = true;
        dark.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        dark.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR;
        dark.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        dark.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        dark.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        dark.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        out->darkPipeline_ = out->pipeline(out->vertex_, out->darkShader_, false, false, &dark);
    }
    if (!out->opaquePlain_ || !out->opaqueMaterial_ || !out->blendPlain_ || !out->blendMaterial_ || !out->lavaPipeline_ || !out->darkPipeline_ ||
        !out->particlesBlended_ || !out->particlesAdded_) {
        return nullptr;
    }
    // Clamped at the edges; one mip level.
    const auto sampler = [&](SDL_GPUFilter filter) {
        SDL_GPUSamplerCreateInfo info{};
        info.min_filter = filter;
        info.mag_filter = filter;
        info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        return SDL_CreateGPUSampler(device, &info);
    };
    out->nearest_ = sampler(SDL_GPU_FILTER_NEAREST);
    out->linear_ = sampler(SDL_GPU_FILTER_LINEAR);
    if (!out->nearest_ || !out->linear_) {
        return nullptr;
    }
    // The mask atlas (4 MB): the sprites' baked shadows' pixels, not drawn.
    SDL_GPUTextureCreateInfo maskInfo{};
    maskInfo.type = SDL_GPU_TEXTURETYPE_2D;
    maskInfo.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    maskInfo.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    maskInfo.width = kMaskSide;
    maskInfo.height = kMaskSide;
    maskInfo.layer_count_or_depth = 1;
    maskInfo.num_levels = 1;
    out->masks_ = SDL_CreateGPUTexture(device, &maskInfo);
    if (!out->masks_) {
        SDL_Log("view3d: mask atlas: %s", SDL_GetError());
        return nullptr;
    }
    SDL_Log("view3d: the 3D view draws with a depth buffer (%s)", SDL_GetGPUDeviceDriver(device));
    return out;
#else
    (void)renderer;
    return nullptr;
#endif
}

DepthPass::~DepthPass()
{
    if (!device_) {
        return;
    }
    const auto release = [&](auto* p, auto fn) {
        if (p) {
            fn(device_, p);
        }
    };
    release(opaquePlain_, SDL_ReleaseGPUGraphicsPipeline);
    release(opaqueMaterial_, SDL_ReleaseGPUGraphicsPipeline);
    release(blendPlain_, SDL_ReleaseGPUGraphicsPipeline);
    release(blendMaterial_, SDL_ReleaseGPUGraphicsPipeline);
    release(particlesAdded_, SDL_ReleaseGPUGraphicsPipeline);
    release(particlesBlended_, SDL_ReleaseGPUGraphicsPipeline);
    release(lavaPipeline_, SDL_ReleaseGPUGraphicsPipeline);
    release(lavaShader_, SDL_ReleaseGPUShader);
    release(darkPipeline_, SDL_ReleaseGPUGraphicsPipeline);
    release(darkShader_, SDL_ReleaseGPUShader);
    for (auto& kind : shadowed_) {
        for (auto* p : kind) {
            release(p, SDL_ReleaseGPUGraphicsPipeline);
        }
    }
    release(particle_, SDL_ReleaseGPUShader);
    release(vertex_, SDL_ReleaseGPUShader);
    release(plain_, SDL_ReleaseGPUShader);
    release(material_, SDL_ReleaseGPUShader);
    release(nearest_, SDL_ReleaseGPUSampler);
    release(linear_, SDL_ReleaseGPUSampler);
    release(depth_, SDL_ReleaseGPUTexture);
    release(masks_, SDL_ReleaseGPUTexture);
    release(maskTransfer_, SDL_ReleaseGPUTransferBuffer);
    release(vertexBuffer_, SDL_ReleaseGPUBuffer);
    release(transfer_, SDL_ReleaseGPUTransferBuffer);
    if (scene_) {
        SDL_DestroyTexture(scene_);
    }
    if (glow_) {
        SDL_DestroyTexture(glow_);
    }
    if (front_) {
        SDL_DestroyTexture(front_);
    }
    if (sync_) {
        SDL_DestroyTexture(sync_);
    }
}

// The scene texture and depth buffer at the view's size, remade when it changes.
bool DepthPass::ensureTargets(SDL_Renderer* renderer, int width, int height)
{
    if (scene_ && width == width_ && height == height_) {
        return true;
    }
    width_ = height_ = 0; // A failed resize cannot satisfy a later request for the old size.
    if (scene_) {
        SDL_DestroyTexture(scene_);
        scene_ = nullptr;
    }
    if (glow_) {
        SDL_DestroyTexture(glow_);
        glow_ = nullptr;
    }
    if (front_) {
        SDL_DestroyTexture(front_);
        front_ = nullptr;
    }
    if (depth_) {
        SDL_ReleaseGPUTexture(device_, depth_);
        depth_ = nullptr;
    }
    scene_ = SDL_CreateTexture(renderer, kSceneFormat, SDL_TEXTUREACCESS_TARGET, width, height);
    glow_ = SDL_CreateTexture(renderer, kSceneFormat, SDL_TEXTUREACCESS_TARGET, width, height);
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = depthFormat_;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | (depthReadable_ ? SDL_GPU_TEXTUREUSAGE_SAMPLER : 0u);
    info.width = static_cast<Uint32>(width);
    info.height = static_cast<Uint32>(height);
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    depth_ = SDL_CreateGPUTexture(device_, &info);
    if (!scene_ || !glow_ || !depth_) {
        SDL_Log("view3d: depth pass targets %dx%d: %s", width, height, SDL_GetError());
        return false;
    }
    SDL_SetTextureBlendMode(scene_, SDL_BLENDMODE_NONE);
    width_ = width;
    height_ = height;
    return true;
}

// Vertex and upload buffers of at least `bytes`, grown by half again (1 MB at the least).
DepthPass::MaskRect DepthPass::mask(std::int32_t key, int w, int h, std::span<const std::uint8_t> bits)
{
    if (const auto it = maskPlaces_.find(key); it != maskPlaces_.end()) {
        return it->second;
    }
    if (w <= 0 || h <= 0 || w > kMaskSide || h > kMaskSide || bits.size() < static_cast<std::size_t>(w) * h) {
        return {};
    }
    if (shelfX_ + w > kMaskSide) {
        shelfX_ = 0;
        shelfY_ += shelfHeight_;
        shelfHeight_ = 0;
    }
    if (shelfY_ + h > kMaskSide) {
        masksFull_ = true; // (emptied after this frame's render; this one goes in next time)
        return {};
    }
    const MaskRect place{shelfX_, shelfY_, w, h};
    shelfX_ += w;
    shelfHeight_ = std::max(shelfHeight_, h);
    maskPlaces_.emplace(key, place);
    PendingMask pending{place, std::vector<std::uint8_t>(static_cast<std::size_t>(w) * h)};
    for (std::size_t i = 0; i < pending.bytes.size(); ++i) {
        pending.bytes[i] = bits[i] ? 255 : 0;
    }
    pendingMasks_.push_back(std::move(pending));
    return place;
}

void DepthPass::forgetMasks()
{
    masksFull_ = false;
    maskPlaces_.clear();
    pendingMasks_.clear();
    shelfX_ = shelfY_ = shelfHeight_ = 0;
}

bool DepthPass::ensureBuffers(std::uint32_t bytes)
{
    if (bytes <= bufferBytes_) {
        return true;
    }
    if (vertexBuffer_) {
        SDL_ReleaseGPUBuffer(device_, vertexBuffer_);
    }
    if (transfer_) {
        SDL_ReleaseGPUTransferBuffer(device_, transfer_);
    }
    bufferBytes_ = std::max<std::uint32_t>(bytes + bytes / 2, 1u << 20);
    SDL_GPUBufferCreateInfo b{};
    b.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    b.size = bufferBytes_;
    vertexBuffer_ = SDL_CreateGPUBuffer(device_, &b);
    SDL_GPUTransferBufferCreateInfo t{};
    t.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    t.size = bufferBytes_;
    transfer_ = SDL_CreateGPUTransferBuffer(device_, &t);
    if (!vertexBuffer_ || !transfer_) {
        bufferBytes_ = 0;
        return false;
    }
    return true;
}

SDL_GPUTextureFormat DepthPass::colourFormat() const
{
    return SDL_GetGPUTextureFormatFromPixelFormat(kSceneFormat);
}

// What the renderer has drawn so far, put to the GPU: what's submitted after it sees it.
bool DepthPass::submitRenderer(SDL_Renderer* renderer)
{
    // (Where it keeps the command buffer its draws go into: cmake/patches/sdl3_gpu_command_buffer.cmake.)
    auto** const commands = static_cast<SDL_GPUCommandBuffer**>(
        SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), "nox.renderer.gpu.command_buffer", nullptr));
    if (commands) {
        if (!SDL_FlushRenderer(renderer) || !*commands) {
            return false;
        }
        const bool sent = SDL_SubmitGPUCommandBuffer(*commands);
        *commands = SDL_AcquireGPUCommandBuffer(device_);
        return sent && *commands;
    }
    // An SDL without it (a system's own): reading a pixel back submits as well, but waits for the GPU to be done.
    if (!sync_) {
        sync_ = SDL_CreateTexture(renderer, kSceneFormat, SDL_TEXTUREACCESS_TARGET, 1, 1);
        SDL_Log("view3d: this SDL has the view wait for the GPU each frame");
    }
    SDL_Texture* const previous = SDL_GetRenderTarget(renderer);
    if (!sync_ || !SDL_SetRenderTarget(renderer, sync_)) {
        SDL_SetRenderTarget(renderer, previous); // (it may be set already, its viewport not queued)
        return false;
    }
    const SDL_Rect one{0, 0, 1, 1};
    SDL_Surface* pixel = SDL_RenderReadPixels(renderer, &one);
    SDL_DestroySurface(pixel);
    return SDL_SetRenderTarget(renderer, previous) && pixel;
}

SDL_Texture* DepthPass::render(SDL_Renderer* renderer, int width, int height, std::span<const Vertex> vertices,
                               std::vector<Draw>& draws, Layer* layer)
{
    if (width <= 0 || height <= 0 || !ensureTargets(renderer, width, height)) {
        return nullptr;
    }
    const auto bytes = static_cast<std::uint32_t>(vertices.size_bytes());
    if (bytes > 0 && !ensureBuffers(bytes)) {
        return nullptr;
    }
    // The renderer's work so far (the floor texture, the sprites' uploads) submitted first.
    if (!submitRenderer(renderer)) {
        return nullptr;
    }
    laps().lap("submit the renderer's");
    SDL_GPUTexture* const colour = gpuTexture(scene_);
    SDL_GPUTexture* const shining = gpuTexture(glow_);
    if (!colour || !shining) {
        return nullptr;
    }
    // Upload this frame's vertices, then one render pass that clears colour and depth.
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (!cmd) {
        return nullptr;
    }
    if (bytes > 0) {
        // Mapped with cycling (last frame's copy may still be in use on the GPU), then copied into the
        // vertex buffer.
        void* mapped = SDL_MapGPUTransferBuffer(device_, transfer_, true);
        if (!mapped) {
            SDL_CancelGPUCommandBuffer(cmd);
            return nullptr;
        }
        std::memcpy(mapped, vertices.data(), bytes);
        SDL_UnmapGPUTransferBuffer(device_, transfer_);
        SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
        if (!copy) {
            SDL_CancelGPUCommandBuffer(cmd);
            return nullptr;
        }
        SDL_GPUTransferBufferLocation from{transfer_, 0};
        SDL_GPUBufferRegion to{vertexBuffer_, 0, bytes};
        SDL_UploadToGPUBuffer(copy, &from, &to, true);
        SDL_EndGPUCopyPass(copy);
    }
    if (!pendingMasks_.empty()) {
        // The new masks onto the atlas: each at a 512-byte boundary in one transfer buffer.
        constexpr std::uint32_t kAlign = 512;
        std::uint32_t total = 0;
        for (const auto& m : pendingMasks_) {
            total += (static_cast<std::uint32_t>(m.bytes.size()) + kAlign - 1) / kAlign * kAlign;
        }
        if (total > maskTransferBytes_) {
            if (maskTransfer_) {
                SDL_ReleaseGPUTransferBuffer(device_, maskTransfer_);
            }
            SDL_GPUTransferBufferCreateInfo t{};
            t.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
            t.size = std::max<std::uint32_t>(total + total / 2, 1u << 20);
            maskTransfer_ = SDL_CreateGPUTransferBuffer(device_, &t);
            maskTransferBytes_ = maskTransfer_ ? t.size : 0;
        }
        auto* mapped = maskTransfer_ ? static_cast<std::uint8_t*>(SDL_MapGPUTransferBuffer(device_, maskTransfer_, true)) : nullptr;
        SDL_GPUCopyPass* copy = mapped ? SDL_BeginGPUCopyPass(cmd) : nullptr;
        if (copy) {
            std::uint32_t offset = 0;
            for (const auto& m : pendingMasks_) {
                std::memcpy(mapped + offset, m.bytes.data(), m.bytes.size());
                offset += (static_cast<std::uint32_t>(m.bytes.size()) + kAlign - 1) / kAlign * kAlign;
            }
            SDL_UnmapGPUTransferBuffer(device_, maskTransfer_);
            offset = 0;
            for (const auto& m : pendingMasks_) {
                SDL_GPUTextureTransferInfo from{};
                from.transfer_buffer = maskTransfer_;
                from.offset = offset;
                from.pixels_per_row = static_cast<Uint32>(m.place.w);
                from.rows_per_layer = static_cast<Uint32>(m.place.h);
                SDL_GPUTextureRegion to{};
                to.texture = masks_;
                to.x = static_cast<Uint32>(m.place.x);
                to.y = static_cast<Uint32>(m.place.y);
                to.w = static_cast<Uint32>(m.place.w);
                to.h = static_cast<Uint32>(m.place.h);
                to.d = 1;
                SDL_UploadToGPUTexture(copy, &from, &to, false);
                offset += (static_cast<std::uint32_t>(m.bytes.size()) + kAlign - 1) / kAlign * kAlign;
            }
            SDL_EndGPUCopyPass(copy);
            pendingMasks_.clear();
        } else {
            if (mapped) {
                SDL_UnmapGPUTransferBuffer(device_, maskTransfer_);
            }
            forgetMasks(); // (not uploaded: none of them used, tried again next frame)
            for (Draw& d : draws) {
                d.mask = {};
            }
        }
    }
    if (layer) {
        laps().lap("upload vertices");
        layer->upload(cmd);
        laps().lap("upload models");
    }
    if (shadows_) {
        if (!shadowedTried_) {
            makeShadowed();
        }
        shadows_->draw(cmd, shadowStore_, masks_);
        laps().lap("shadow maps");
    }
    if (fires_) {
        fires_->upload(cmd);
    }
    if (spells_) {
        spells_->upload(cmd);
    }
    const bool burning = fires_ && fires_->any(), misty = mist_ && mist_->any(), falling = falls_ && falls_->any();
    const bool wet = water_ && std::ranges::any_of(draws, [](const Draw& d) { return d.kind == Kind::Water && d.count > 0; });
    const bool cast = spells_ && spells_->any(), after = burning || misty || falling || haze_ || cast || (wet && !ordered_);
    const bool shadowed = shadows_ && shadowed_[0][0] && shadowed_[0][1] && shadowed_[1][0] && shadowed_[1][1];
    SDL_GPUColorTargetInfo targets[2]{};
    targets[0].texture = colour;
    targets[0].clear_color = {fog_.r, fog_.g, fog_.b, 1};
    targets[0].load_op = SDL_GPU_LOADOP_CLEAR;
    targets[0].store_op = SDL_GPU_STOREOP_STORE;
    targets[1] = targets[0];
    targets[1].texture = shining;
    targets[1].clear_color = {0, 0, 0, 1};
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = depth_;
    depth.clear_depth = 1;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = after ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE; // (after the pass only the mist, the flames and the weather ask)
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.cycle = true;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, targets, 2, &depth);
    if (!pass) {
        SDL_CancelGPUCommandBuffer(cmd);
        return nullptr;
    }
    const SDL_GPUBufferBinding binding{vertexBuffer_, 0};
    SDL_GPUGraphicsPipeline* bound = nullptr;
    const auto one = [&](const Draw& d) {
        if (d.count <= 0) {
            return;
        }
        if (d.kind == Kind::Lava) {
            SDL_GPUTexture* const mask = gpuTexture(d.texture);
            if (!mask || !lava_.picture || !lava_.light) {
                return;
            }
            SDL_BindGPUGraphicsPipeline(pass, lavaPipeline_);
            bound = lavaPipeline_;
            const SDL_GPUTextureSamplerBinding samplers[3] = {
                {mask, linear_}, {lava_.picture, lava_.repeated}, {lava_.light, lava_.smooth}};
            SDL_BindGPUFragmentSamplers(pass, 0, samplers, 3);
            SDL_PushGPUFragmentUniformData(cmd, 0, lava_.params, sizeof(lava_.params));
            SDL_DrawGPUPrimitives(pass, static_cast<Uint32>(d.count), 1, static_cast<Uint32>(d.first), 0);
            return;
        }
        if (d.kind == Kind::Water) {
            SDL_GPUTexture* const floor = wet ? gpuTexture(d.texture) : nullptr;
            if (floor && ordered_) {
                water_->drawSurface(cmd, pass, floor, nullptr, shadowed, d.first, d.count);
            } else if (floor) {
                water_->drawBed(cmd, pass, floor, shadowed, d.first, d.count);
            }
            bound = nullptr;
            return;
        }
        // Particles: no texture, their look comes from their coordinates (view3d_particle).
        if (d.kind != Kind::Scene) {
            SDL_GPUGraphicsPipeline* p = d.kind == Kind::ParticlesAdded ? particlesAdded_ : particlesBlended_;
            if (p != bound) {
                SDL_BindGPUGraphicsPipeline(pass, p);
                bound = p;
            }
            SDL_DrawGPUPrimitives(pass, static_cast<Uint32>(d.count), 1, static_cast<Uint32>(d.first), 0);
            return;
        }
        SDL_GPUTexture* texture = gpuTexture(d.texture);
        if (!texture) {
            return;
        }
        // A material sprite (tint) has its colours applied by the material shader.
        const bool material = d.sprite && d.sprite->tint;
        SDL_GPUGraphicsPipeline* p = shadowed   ? shadowed_[material ? 1 : 0][d.blend ? 1 : 0]
                                     : material ? (d.blend ? blendMaterial_ : opaqueMaterial_)
                                                : (d.blend ? blendPlain_ : opaquePlain_);
        if (p != bound) {
            SDL_BindGPUGraphicsPipeline(pass, p);
            bound = p;
        }
        // A material sprite's material bytes: beside its image in the same texture, or (a BC7
        // image) on a page of their own.
        // Then the mask atlas.
        const SDL_GPUTextureSamplerBinding samplers[3] = {
            {texture, d.linear && !material ? linear_ : nearest_},
            {material ? (d.sprite->labelTexture ? d.sprite->labelTexture : texture) : masks_, nearest_},
            {masks_, nearest_}};
        SDL_BindGPUFragmentSamplers(pass, 0, samplers, material ? 3 : 2);
        const float maskRect[4] = {static_cast<float>(d.mask.x), static_cast<float>(d.mask.y), static_cast<float>(d.mask.w),
                                   static_cast<float>(d.mask.h)};
        const float cut = d.blend ? kBlendCut : kOpaqueCut;
        if (material) {
            // The material shader's uniforms (view3d_material.frag.hlsl): the 7 material colours, the
            // image's width and height and the cut-off, its place in the texture and the texture's
            // size, and its material bytes' place.
            struct {
                float colour[7][4];
                float params[4];
                float place[4];
                float labels[4];
                float fog[4];
                float mask[4];
                float foot[4]; ///< (the shadowed one's)
                float through[8];
            } u{};
            std::ranges::copy(d.foot, u.foot);
            std::ranges::copy(through_, u.through);
            std::memcpy(u.mask, maskRect, sizeof(maskRect));
            u.fog[0] = fog_.r;
            u.fog[1] = fog_.g;
            u.fog[2] = fog_.b;
            u.fog[3] = d.sprite->hd ? 0.0f : 1.0f; // (the original art smoothed up close)
            for (std::size_t i = 0; i < 7; ++i) {
                for (std::size_t c = 0; c < 3; ++c) {
                    u.colour[i][c] = static_cast<float>((*d.sprite->tint)[i][c]);
                }
            }
            float tw = 0, th = 0;
            SDL_GetTextureSize(d.texture, &tw, &th);
            u.params[1] = d.sprite->imageWidth();
            u.params[2] = d.sprite->rect.h;
            u.params[3] = cut;
            u.place[0] = d.sprite->rect.x;
            u.place[1] = d.sprite->rect.y;
            u.place[2] = tw;
            u.place[3] = th;
            u.labels[0] = d.sprite->labelTexture ? d.sprite->labels.x : d.sprite->rect.x + d.sprite->imageWidth();
            u.labels[1] = d.sprite->labelTexture ? d.sprite->labels.y : d.sprite->rect.y;
            SDL_PushGPUFragmentUniformData(cmd, 0, &u, sizeof(u));
        } else {
            // (The original art, drawn nearest, smoothed up close: view3d_scene.frag.hlsl.)
            // The sprite's place in its texture (0-1), for its mask.
            float place[4] = {0, 0, 1, 1};
            if (d.sprite && d.mask.w > 0) {
                float tw = 0, th = 0;
                SDL_GetTextureSize(d.texture, &tw, &th);
                if (tw > 0 && th > 0) {
                    place[0] = d.sprite->rect.x / tw;
                    place[1] = d.sprite->rect.y / th;
                    place[2] = d.sprite->imageWidth() / tw;
                    place[3] = d.sprite->rect.h / th;
                }
            }
            const auto& h = through_; // (not through the ground, which has no sprite)
            const float params[28] = {cut,         fog_.r,      fog_.g,      fog_.b,      d.linear ? 0.0f : 1.0f, d.glows ? 1.0f : 0.0f, 0, 0,
                                      maskRect[0], maskRect[1], maskRect[2], maskRect[3], place[0], place[1], place[2],
                                      place[3],    d.foot[0],   d.foot[1],   d.foot[2],   d.foot[3],
                                      h[0],        h[1],        h[2],        h[3],        h[4],     h[5],     h[6],     d.sprite ? h[7] : 0.0f};
            SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params));
        }
        SDL_DrawGPUPrimitives(pass, static_cast<Uint32>(d.count), 1, static_cast<Uint32>(d.first), 0);
    };
    if (bytes > 0) {
        SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
        // Opaque first, and the lava over the floor; then the translucent, far to near; then the
        // particles, the blended far to near and the added (in any order) last.
        const auto rank = [](const Draw& d) {
            switch (d.kind) {
            case Kind::Lava:
            case Kind::Water:
                return 1;
            case Kind::ParticlesBlended:
                return 3;
            case Kind::ParticlesAdded:
                return 4;
            case Kind::Dark:
                return 5;
            case Kind::Scene:
                break;
            }
            return d.blend ? 2 : 0;
        };
        std::stable_sort(draws.begin(), draws.end(), [&](const Draw& a, const Draw& b) {
            const int ra = rank(a);
            const int rb = rank(b);
            if (ra != rb) {
                return ra < rb;
            }
            // Within a rank: the translucent and the blended particles far to near; the rest keep their order.
            return (ra == 2 || ra == 3) && a.depth > b.depth;
        });
        if (shadowed) {
            shadows_->bind(cmd, pass);
        }
        // The layer's opaque go first, its blended after everything opaque; it binds its own. The sky's between the two.
        int layerDrawn = 0;
        // The water's surface, over all that's solid and by its depth: in a pass between, that can read it.
        const auto waterOver = [&] {
            SDL_EndGPURenderPass(pass);
            SDL_GPUColorTargetInfo on[2] = {targets[0], targets[1]};
            on[0].load_op = on[1].load_op = SDL_GPU_LOADOP_LOAD;
            if ((pass = SDL_BeginGPURenderPass(cmd, on, 2, nullptr))) {
                if (shadowed) {
                    shadows_->bind(cmd, pass);
                }
                SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
                for (const Draw& d : draws) {
                    if (SDL_GPUTexture* const floor = d.kind == Kind::Water && d.count > 0 ? gpuTexture(d.texture) : nullptr) {
                        water_->drawSurface(cmd, pass, floor, depth_, shadowed, d.first, d.count);
                    }
                }
                SDL_EndGPURenderPass(pass);
            }
            SDL_GPUDepthStencilTargetInfo kept = depth;
            kept.load_op = SDL_GPU_LOADOP_LOAD;
            kept.cycle = false;
            pass = SDL_BeginGPURenderPass(cmd, on, 2, &kept);
            if (shadowed) {
                shadows_->bind(cmd, pass);
            }
            SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
            bound = nullptr;
        };
        const auto layerUpTo = [&](int stage) {
            for (; layerDrawn < stage; ++layerDrawn) {
                if (layerDrawn == 1 && sky_) {
                    sky_->draw(cmd, pass);
                }
                if (layerDrawn == 1 && wet) {
                    waterOver();
                }
                if (layer && layerDrawn == 2) {
                    layer->drawOnFloor(cmd, pass);
                } else if (layer) {
                    layer->draw(cmd, pass, layerDrawn == 1);
                }
                SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
                bound = nullptr;
            }
        };
        if (!ordered_) {
            for (const Draw& d : draws) {
                if (d.count > 0) {
                    layerUpTo(rank(d) < 0 ? 0 : rank(d) <= 1 ? 1 : rank(d) == 2 ? 2 : 3);
                }
                one(d);
            }
            layerUpTo(3);
        } else {
            // (The vertices are a frame's floor at the least: `bytes` is never 0 here.)
            const auto models = [&](Place place, bool blended) {
                if (layer) {
                    layer->drawPlace(cmd, pass, place, blended);
                    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
                    bound = nullptr;
                }
            };
            for (const Place place : {Place::Floor, Place::BackWalls, Place::Hangings, Place::Things}) {
                const auto [nearest, farthest] = depthRange(place);
                const SDL_GPUViewport whole{0, 0, static_cast<float>(width), static_cast<float>(height), nearest, farthest};
                SDL_SetGPUViewport(pass, &whole);
                models(place, false);
                for (const bool blended : {false, true}) {
                    for (const Draw& d : draws) {
                        if (d.place == place && d.kind != Kind::Dark && (rank(d) >= 2) == blended) {
                            one(d);
                        }
                    }
                    if (!blended) {
                        models(place, true);
                    }
                }
                if (place == Place::Floor) {
                    if (layer) {
                        layer->drawOnFloor(cmd, pass);
                    }
                    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
                    bound = nullptr;
                    for (const Draw& d : draws) {
                        if (d.kind == Kind::Dark && d.count > 0) {
                            if (SDL_GPUTexture* const dark = gpuTexture(d.texture)) {
                                SDL_BindGPUGraphicsPipeline(pass, darkPipeline_);
                                const SDL_GPUTextureSamplerBinding sampler{dark, linear_};
                                SDL_BindGPUFragmentSamplers(pass, 0, &sampler, 1);
                                SDL_DrawGPUPrimitives(pass, static_cast<Uint32>(d.count), 1, static_cast<Uint32>(d.first), 0);
                            }
                        }
                    }
                }
            }
        }
    }
    SDL_EndGPURenderPass(pass);
    if (after) {
        targets[0].load_op = targets[1].load_op = SDL_GPU_LOADOP_LOAD;
        if (SDL_GPURenderPass* const over = SDL_BeginGPURenderPass(cmd, targets, 2, nullptr)) {
            if (misty) {
                mist_->draw(cmd, over, depth_);
            }
            if (haze_) {
                haze_->draw(cmd, over, depth_);
            }
            if (burning) {
                fires_->draw(cmd, over, depth_, ordered_ ? depthRange(Place::Things) : std::array<float, 2>{0, 1});
            }
            if (cast) {
                spells_->draw(cmd, over, depth_, ordered_ ? depthRange(Place::Things) : std::array<float, 2>{0, 1});
            }
            if (falling) {
                falls_->draw(cmd, over, depth_);
            }
            SDL_EndGPURenderPass(over);
        }
    }
    frontDrawn_ = false;
    const auto inFront = [](const Draw& d) { return d.place == Place::FrontWalls && d.count > 0; };
    const bool pictured = ordered_ && std::ranges::any_of(draws, inFront);
    if (pictured || (ordered_ && layer && layer->has(Place::FrontWalls))) {
        // The walls in front by themselves, over nothing: laid over the rest as one see-through sheet.
        if (!front_) {
            front_ = SDL_CreateTexture(renderer, kSceneFormat, SDL_TEXTUREACCESS_TARGET, width, height);
        }
        SDL_GPUTexture* const front = gpuTexture(front_);
        targets[0].texture = front;
        targets[0].clear_color = {0, 0, 0, 0};
        targets[0].load_op = SDL_GPU_LOADOP_CLEAR;
        targets[1].load_op = SDL_GPU_LOADOP_LOAD;
        depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
        pass = front ? SDL_BeginGPURenderPass(cmd, targets, 2, &depth) : nullptr;
        if (pass) {
            if (shadowed) {
                shadows_->bind(cmd, pass);
            }
            if (layer) {
                layer->drawPlace(cmd, pass, Place::FrontWalls, false);
                layer->drawPlace(cmd, pass, Place::FrontWalls, true);
            }
            if (pictured) {
                SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
                bound = nullptr;
                std::ranges::for_each(draws | std::views::filter(inFront), one);
            }
            SDL_EndGPURenderPass(pass);
            frontDrawn_ = true;
        }
    }
    if (masksFull_) {
        forgetMasks(); // (the atlas full: emptied, its masks put again as they're next drawn)
    }
    return SDL_SubmitGPUCommandBuffer(cmd) ? scene_ : nullptr;
}

} // namespace noxsdl

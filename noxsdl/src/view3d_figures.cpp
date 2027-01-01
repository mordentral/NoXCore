// The 3D view's characters on the GPU (view3d_figures.hpp).
#include "view3d_figures.hpp"

#include "gpu_shader_code.hpp"
#include "view3d_shadows.hpp"

#include <algorithm>
#include <cstring>

namespace noxsdl {

namespace {

constexpr Uint32 kStride = sizeof(AssetPack::Vertex) + 8;

const SDL_GPUVertexInputState& layout()
{
    using Vertex = AssetPack::Vertex;
    static const SDL_GPUVertexBufferDescription buffer{0, kStride, SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};
    static const SDL_GPUVertexAttribute attributes[5] = {
        {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0},
        {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM, static_cast<Uint32>(offsetof(Vertex, normal))},
        {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, static_cast<Uint32>(offsetof(Vertex, u))},
        {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4, sizeof(Vertex)},
        {4, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, sizeof(Vertex) + 4}};
    static const SDL_GPUVertexInputState state{&buffer, 1, attributes, 5};
    return state;
}

SDL_GPUColorTargetDescription targetOf(SDL_GPUTextureFormat format, bool blended)
{
    SDL_GPUColorTargetDescription target{};
    target.format = format;
    if (blended) {
        target.blend_state.enable_blend = true;
        target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        target.blend_state.dst_color_blendfactor = target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        target.blend_state.color_blend_op = target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    }
    return target;
}

} // namespace

SDL_GPUShader* FigurePass::shader(int id, bool vertex, Uint32 samplers, Uint32 uniforms, Uint32 buffers) const
{
    const SDL_GPUShaderFormat format = embeddedShaderFormat(store_.device_);
    if (format == SDL_GPU_SHADERFORMAT_INVALID) {
        return nullptr;
    }
    const ShaderCode code = embeddedShader(static_cast<ShaderId>(id), format);
    SDL_GPUShaderCreateInfo info{};
    info.code = code.code;
    info.code_size = code.size;
    info.entrypoint = code.entrypoint;
    info.format = format;
    info.stage = vertex ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT;
    info.num_samplers = samplers;
    info.num_uniform_buffers = uniforms;
    info.num_storage_buffers = buffers;
    return SDL_CreateGPUShader(store_.device_, &info);
}

SDL_GPUGraphicsPipeline* FigurePass::pipeline(SDL_GPUGraphicsPipelineCreateInfo info, SDL_GPUCompareOp nearer) const
{
    info.vertex_input_state = layout();
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.depth_stencil_state.enable_depth_test = true;
    info.depth_stencil_state.enable_depth_write = true;
    info.depth_stencil_state.compare_op = nearer;
    info.target_info.has_depth_stencil_target = true;
    SDL_GPUGraphicsPipeline* const out = SDL_CreateGPUGraphicsPipeline(store_.device_, &info);
    if (!out) {
        SDL_Log("view3d: a figure pipeline: %s", SDL_GetError());
    }
    return out;
}

bool FigurePass::makePipelines(SDL_GPUShader* fragment, SDL_GPUGraphicsPipeline* (&out)[2]) const
{
    for (int blended = 0; blended < 2; ++blended) {
        const SDL_GPUColorTargetDescription target = targetOf(store_.colourFormat_, blended != 0);
        const SDL_GPUColorTargetDescription both[2] = {target, target};
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_shader = vertex_;
        info.fragment_shader = fragment;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE; // (cloth and straps are single sheets)
        info.target_info.color_target_descriptions = both;
        info.target_info.num_color_targets = 2;
        info.target_info.depth_stencil_format = store_.depthFormat_;
        out[blended] = pipeline(info);
        if (!out[blended]) {
            return false;
        }
    }
    return true;
}

std::unique_ptr<FigurePass> FigurePass::create(ModelStore& store)
{
    std::unique_ptr<FigurePass> out(new FigurePass(store));
    out->vertex_ = out->shader(static_cast<int>(ShaderId::view3d_figure_vert), true, 0, 2, 1);
    SDL_GPUShader* const fragment = out->shader(static_cast<int>(ShaderId::view3d_figure), false, 6, 3, 0);
    const bool made = out->vertex_ && fragment && out->makePipelines(fragment, out->pipelines_);
    if (fragment) {
        SDL_ReleaseGPUShader(store.device_, fragment);
    }
    if (!made) {
        SDL_Log("view3d: no figures: %s", SDL_GetError());
        return nullptr;
    }
    return out;
}

FigurePass::~FigurePass()
{
    SDL_GPUDevice* const device = store_.device_;
    for (SDL_GPUGraphicsPipeline* p : {pipelines_[0], pipelines_[1], shadowed_[0], shadowed_[1], cast_, flatPipeline_}) {
        if (p) {
            SDL_ReleaseGPUGraphicsPipeline(device, p);
        }
    }
    if (vertex_) {
        SDL_ReleaseGPUShader(device, vertex_);
    }
    if (buffer_) {
        SDL_ReleaseGPUBuffer(device, buffer_);
    }
    if (staging_) {
        SDL_ReleaseGPUTransferBuffer(device, staging_);
    }
}

void FigurePass::begin()
{
    rows_.clear();
    people_.clear();
    pieces_.clear();
    sent_ = false;
}

std::uint32_t FigurePass::addJoints(std::span<const ModelStore::Matrix> joints, std::span<const float> arms)
{
    const auto first = static_cast<std::uint32_t>(rows_.size());
    rows_.resize(rows_.size() + joints.size() * 4);
    auto* row = rows_.data() + first;
    for (std::size_t i = 0; i < joints.size(); ++i, row += 4) {
        std::memcpy(row, joints[i].m.data(), sizeof(float) * 12);
        row[3] = {arms.empty() ? 0.0f : arms[i], 0, 0, 0};
    }
    return first;
}

std::uint32_t FigurePass::add(Person person, std::span<const Piece> pieces)
{
    person.firstPiece = static_cast<std::uint32_t>(pieces_.size());
    person.pieces = static_cast<std::uint32_t>(pieces.size());
    pieces_.insert(pieces_.end(), pieces.begin(), pieces.end());
    people_.push_back(person);
    return static_cast<std::uint32_t>(people_.size() - 1);
}

void FigurePass::upload(SDL_GPUCommandBuffer* cmd)
{
    if (sent_ || rows_.empty()) {
        return;
    }
    SDL_GPUDevice* const device = store_.device_;
    const auto bytes = static_cast<std::uint32_t>(rows_.size() * sizeof(rows_[0]));
    if (bytes > room_) {
        if (buffer_) {
            SDL_ReleaseGPUBuffer(device, buffer_);
        }
        if (staging_) {
            SDL_ReleaseGPUTransferBuffer(device, staging_);
        }
        room_ = std::max(bytes * 2, 64u << 10);
        SDL_GPUBufferCreateInfo b{};
        b.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
        b.size = room_;
        buffer_ = SDL_CreateGPUBuffer(device, &b);
        SDL_GPUTransferBufferCreateInfo t{};
        t.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        t.size = room_;
        staging_ = SDL_CreateGPUTransferBuffer(device, &t);
        if (!buffer_ || !staging_) {
            room_ = 0;
            return;
        }
    }
    void* const mapped = SDL_MapGPUTransferBuffer(device, staging_, true);
    if (!mapped) {
        return;
    }
    std::memcpy(mapped, rows_.data(), bytes);
    SDL_UnmapGPUTransferBuffer(device, staging_);
    if (SDL_GPUCopyPass* const copy = SDL_BeginGPUCopyPass(cmd)) {
        const SDL_GPUTransferBufferLocation from{staging_, 0};
        const SDL_GPUBufferRegion to{buffer_, 0, bytes};
        SDL_UploadToGPUBuffer(copy, &from, &to, true);
        SDL_EndGPUCopyPass(copy);
        sent_ = true;
    }
}

void FigurePass::noteNeeds() const
{
    for (const Person& p : people_) {
        for (std::uint32_t i = 0; p.drawn && i < p.pieces; ++i) {
            if (const Piece& piece = pieces_[p.firstPiece + i]; piece.seen) {
                store_.noteNeed(piece.mesh, p.at, 20, p.own ? store_.view_.ownLens : 1.0f); // (an arm or a weapon held out nearer than its place)
            }
        }
    }
}

template <typename Fn>
void FigurePass::eachRun(const Piece& piece, std::uint64_t parts, Fn&& fn) const
{
    std::uint32_t first = 0, count = 0;
    const auto more = [&](std::uint32_t from, std::uint32_t many) {
        if (count && first + count == from) {
            count += many;
            return;
        }
        if (count) {
            fn(first, count);
        }
        first = from;
        count = many;
    };
    if (piece.cut) {
        for (const WornCuts::Run& run : piece.runs) {
            if (!(run.under & piece.cut) && (run.part >= 64 || (parts >> run.part & 1))) {
                more(run.first, run.count);
            }
        }
    } else {
        const auto& all = store_.pack_.meshes()[piece.mesh].submeshes;
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (i >= 64 || (parts >> i & 1)) {
                more(all[i].first, all[i].count);
            }
        }
    }
    if (count) {
        fn(first, count);
    }
}

void FigurePass::bindMesh(SDL_GPURenderPass* pass, std::uint32_t mesh) const
{
    const std::uint32_t geometry = store_.pack_.meshes()[mesh].geometry;
    const auto& a = store_.geometries_[geometry];
    const SDL_GPUBufferBinding vertices{a.vertices, 0}, indices{a.indices, 0};
    SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
    SDL_BindGPUIndexBuffer(pass, &indices,
                           store_.pack_.geometries()[geometry].indexBytes == 2 ? SDL_GPU_INDEXELEMENTSIZE_16BIT : SDL_GPU_INDEXELEMENTSIZE_32BIT);
}

void FigurePass::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, bool blended)
{
    if (!sent_ || std::ranges::none_of(people_, [&](const Person& p) { return p.drawn && (p.alpha < 1) == blended; })) {
        return;
    }
    const ShadowMaps* const shadows = store_.shadows_;
    if (shadows && !shadowedTried_) {
        shadowedTried_ = true;
        if (SDL_GPUShader* const f = shader(static_cast<int>(ShaderId::view3d_figure_shadowed), false, ShadowMaps::kSlots + 2, 3, 0)) {
            makePipelines(f, shadowed_);
            SDL_ReleaseGPUShader(store_.device_, f);
        }
    }
    const bool shadowed = shadows && shadowed_[1];
    if (shadowed) {
        shadows->bind(cmd, pass);
    }
    SDL_BindGPUGraphicsPipeline(pass, (shadowed ? shadowed_ : pipelines_)[blended ? 1 : 0]);
    SDL_BindGPUVertexStorageBuffers(pass, 0, &buffer_, 1);
    const auto& v = store_.view_;
    const float view[12] = {v.eyeX, v.eyeY, v.eyeZ, 0, v.cos, v.sin, v.across, v.ownLens, v.yDepth, v.yUp, v.zDepth, v.zNear};
    SDL_PushGPUVertexUniformData(cmd, 0, view, sizeof(view));
    for (const Person& p : people_) {
        if (!p.drawn || (p.alpha < 1) != blended) {
            continue;
        }
        const auto& h = v.through;
        const float params[32] = {store_.fog_.r, store_.fog_.g, store_.fog_.b, 0, v.eyeX, v.eyeY, v.eyeZ, v.fogEnd,
                                  static_cast<float>(ModelStore::kMapLeft), 0, static_cast<float>(ModelStore::kMapSide), v.fogLength,
                                  store_.sky_.r, store_.sky_.g, store_.sky_.b, 0, v.cos, v.sin, p.own ? 1.0f : 0.0f, above_,
                                  h[0], h[1], h[2], h[3], h[4], h[5], h[6], p.ours ? 0.0f : h[7], v.close[0], v.close[1], 0, 0};
        SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params));
        // (One that's seen through: the outermost first, which hides the rest of it by its depth.)
        for (std::uint32_t i = 0; i < p.pieces; ++i) {
            const Piece& piece = pieces_[p.firstPiece + (blended ? p.pieces - 1 - i : i)];
            const auto& s = store_.pack_.meshes()[piece.mesh].submeshes.front();
            if (!piece.seen) {
                continue;
            }
            float figure[16];
            std::ranges::copy(p.at.m, figure);
            figure[12] = static_cast<float>(p.joints);
            figure[13] = piece.pull;
            figure[14] = p.own ? 1.0f : 0.0f;
            figure[15] = p.own ? std::min(p.raised * 4, 1.0f) : p.limbs;
            SDL_PushGPUVertexUniformData(cmd, 1, figure, sizeof(figure));
            float worn[44]{};
            for (std::size_t d = 0; d < 8; ++d) {
                const auto& colour = p.mono ? *p.mono : piece.dyes[d];
                for (std::size_t k = 0; k < 3; ++k) {
                    worn[d * 4 + k] = static_cast<float>(colour[k]) / 255;
                }
            }
            worn[32] = p.alpha;
            worn[33] = -1;
            if (p.light) {
                for (std::size_t k = 0; k < 3; ++k) {
                    worn[33 + k] = static_cast<float>((*p.light)[k]) / 255;
                }
            }
            worn[36] = piece.highlight;
            worn[37] = piece.power;
            worn[38] = p.mono ? 1.0f : 0.0f;
            worn[39] = p.sunk ? 1.0f : 0.0f;
            std::ranges::copy(piece.tint, worn + 40);
            worn[43] = piece.gear ? 1.0f + piece.polish : 0.0f;
            SDL_PushGPUFragmentUniformData(cmd, 2, worn, sizeof(worn));
            const auto texture = [&](std::uint32_t id) { return store_.textures_[id].texture; };
            const SDL_GPUTextureSamplerBinding samplers[4] = {{texture(s.texture), store_.smooth_},
                                                              {store_.lightTexture_, store_.lightSampler_},
                                                              {texture(s.normals), store_.smooth_},
                                                              {texture(s.zones), store_.nearest_}};
            SDL_BindGPUFragmentSamplers(pass, 0, samplers, 4);
            const auto second = [&](std::uint32_t id) { // (white: it's whole)
                const std::uint32_t other = store_.pack_.secondOf(id);
                return SDL_GPUTextureSamplerBinding{other == AssetPack::kNone ? store_.white_ : texture(other), store_.smooth_};
            };
            const SDL_GPUTextureSamplerBinding seconds[2] = {second(s.texture), second(s.normals)};
            SDL_BindGPUFragmentSamplers(pass, shadowed ? ShadowMaps::kSlots : 4, seconds, 2);
            bindMesh(pass, piece.mesh);
            eachRun(piece, piece.parts, [&](std::uint32_t first, std::uint32_t count) { SDL_DrawGPUIndexedPrimitives(pass, count, 1, first, 0, 0); });
        }
    }
}

void FigurePass::drawFlat(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass)
{
    if (!sent_ || std::ranges::none_of(people_, [](const Person& p) { return p.flat.has_value(); })) {
        return;
    }
    if (!flatTried_) {
        flatTried_ = true;
        SDL_GPUShader* const vertex = shader(static_cast<int>(ShaderId::view3d_figure_flat_vert), true, 0, 2, 1);
        SDL_GPUShader* const fragment = shader(static_cast<int>(ShaderId::view3d_figure_flat), false, 0, 1, 0);
        if (vertex && fragment) {
            const SDL_GPUColorTargetDescription target = targetOf(store_.colourFormat_, true);
            const SDL_GPUColorTargetDescription both[2] = {target, target};
            SDL_GPUGraphicsPipelineCreateInfo info{};
            info.vertex_shader = vertex;
            info.fragment_shader = fragment;
            info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            info.target_info.color_target_descriptions = both;
            info.target_info.num_color_targets = 2;
            info.target_info.depth_stencil_format = store_.depthFormat_;
            flatPipeline_ = pipeline(info, SDL_GPU_COMPAREOP_LESS); // (each pixel once: view3d_figure_flat.frag)
        }
        for (SDL_GPUShader* s : {vertex, fragment}) {
            if (s) {
                SDL_ReleaseGPUShader(store_.device_, s);
            }
        }
    }
    if (!flatPipeline_) {
        return;
    }
    const auto& v = store_.view_;
    SDL_BindGPUGraphicsPipeline(pass, flatPipeline_);
    SDL_BindGPUVertexStorageBuffers(pass, 0, &buffer_, 1);
    const float view[12] = {v.eyeX, v.eyeY, v.eyeZ, 0, v.cos, v.sin, v.across, 0, v.yDepth, v.yUp, v.zDepth, v.zNear};
    SDL_PushGPUVertexUniformData(cmd, 0, view, sizeof(view));
    for (const Person& p : people_) {
        if (!p.flat || *p.flat >= v.eyeZ) {
            continue;
        }
        float figure[16]{};
        std::ranges::copy(p.at.m, figure);
        figure[12] = static_cast<float>(p.castJoints);
        figure[13] = *p.flat;
        figure[14] = p.fall[0];
        figure[15] = p.fall[1];
        SDL_PushGPUVertexUniformData(cmd, 1, figure, sizeof(figure));
        const float params[12] = {v.eyeX, v.eyeY, v.fogEnd, v.fogLength, v.yDepth, v.yUp, v.zDepth, v.zNear, *p.flat - v.eyeZ, v.high, flat_, 0};
        SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params));
        drawParts(pass, p);
    }
}

void FigurePass::drawParts(SDL_GPURenderPass* pass, const Person& p) const
{
    for (std::uint32_t i = 0; i < p.pieces; ++i) {
        const Piece& piece = pieces_[p.firstPiece + i];
        bindMesh(pass, piece.mesh);
        eachRun(piece, piece.castParts, [&](std::uint32_t first, std::uint32_t count) { SDL_DrawGPUIndexedPrimitives(pass, count, 1, first, 0, 0); });
    }
}

void FigurePass::drawCast(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, std::span<const std::uint32_t> people, SDL_GPUTextureFormat depth)
{
    if (people.empty() || !sent_) {
        return;
    }
    if (!castTried_) {
        castTried_ = true;
        SDL_GPUShader* const vertex = shader(static_cast<int>(ShaderId::view3d_shadow_figure_vert), true, 0, 2, 1);
        SDL_GPUShader* const fragment = shader(static_cast<int>(ShaderId::view3d_shadow_solid), false, 0, 0, 0);
        if (vertex && fragment) {
            SDL_GPUGraphicsPipelineCreateInfo info{};
            info.vertex_shader = vertex;
            info.fragment_shader = fragment;
            info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            info.rasterizer_state.enable_depth_bias = true; // (as the models': ShadowMaps::create)
            info.rasterizer_state.depth_bias_constant_factor = 2;
            info.rasterizer_state.depth_bias_slope_factor = 1.5f;
            info.target_info.depth_stencil_format = depth;
            cast_ = pipeline(info);
        }
        for (SDL_GPUShader* s : {vertex, fragment}) {
            if (s) {
                SDL_ReleaseGPUShader(store_.device_, s);
            }
        }
    }
    if (!cast_) {
        return;
    }
    SDL_BindGPUGraphicsPipeline(pass, cast_);
    SDL_BindGPUVertexStorageBuffers(pass, 0, &buffer_, 1);
    for (const std::uint32_t n : people) {
        const Person& p = people_[n];
        float figure[16]{};
        std::ranges::copy(p.at.m, figure);
        figure[12] = static_cast<float>(p.castJoints);
        SDL_PushGPUVertexUniformData(cmd, 1, figure, sizeof(figure));
        drawParts(pass, p);
    }
}

} // namespace noxsdl

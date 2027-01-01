// The 3D view's asset pack on the GPU (view3d_store.hpp): the reading thread, the copying up, the
// memory limit, and a frame's instances.
#include "view3d_store.hpp"

#include "view3d_far.hpp"
#include "view3d_farlight.hpp"
#include "view3d_figures.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <numbers>
#include <queue>
#include <utility>

#include "gpu_shader_code.hpp"
#include "view3d_shadows.hpp"

namespace noxsdl {

namespace {

constexpr std::uint64_t kLimit = 1536ull << 20;     // on the GPU at most (NOXSDL_VIEW3D_MODEL_MB: another)
constexpr std::uint64_t kReadAhead = 64ull << 20;   // read and not yet copied up, at most
constexpr double kStagingASecond = 256.0 * (1 << 20);
constexpr std::uint64_t kChanging = 96ull << 20;    // finer (or coarser) versions of textures on their way at a time
constexpr std::uint64_t kStale = 90;                // frames after which a texture's fineness isn't needed any more
constexpr float kCell = 23;                         // the wall grid: a light diamond's step
constexpr std::uint32_t kRowPitch = 256;            // what Direct3D 12 takes a copy's rows and starts at
constexpr std::uint32_t kStart = 512;
constexpr float kLavaShines = 0.85f;                // the lava's cracks, of their picture's own brightness
constexpr std::size_t kCopies = 256;                // a frame's copies, at most (tiny ones)

constexpr std::uint32_t up(std::uint32_t v, std::uint32_t to)
{
    return (v + to - 1) / to * to;
}

// A texture level: its rows (of blocks, or texels) and their bytes.
struct Level {
    std::uint32_t width, height, rows, rowBytes, rowTexels;
};

Level levelOf(const AssetPack::Texture& t, std::uint32_t mip)
{
    const std::uint32_t w = std::max(t.width >> mip, 1u);
    const std::uint32_t h = std::max(t.height >> mip, 1u);
    if (const std::uint32_t block = AssetPack::blockBytes(t.format)) {
        return {w, h, (h + 3) / 4, (w + 3) / 4 * block, 4};
    }
    return {w, h, h, w * (t.format == AssetPack::Format::R8 ? 1 : 4), 1};
}

// A zone picture (a byte 0-7 each) as BC4, half as large and the same: between the ends 7 and 0 lie just the other six.
// False (and as it was) with any other byte in it.
bool packZones(const AssetPack::Texture& t, std::uint32_t mip, std::uint32_t levels, std::vector<std::uint8_t>& bytes)
{
    if (std::ranges::any_of(bytes, [](std::uint8_t v) { return v > 7; })) {
        return false;
    }
    std::vector<std::uint8_t> out;
    out.reserve(bytes.size() / 2 + 64);
    std::size_t from = 0;
    for (std::uint32_t l = 0; l < levels; ++l) {
        const std::uint32_t w = std::max(t.width >> (mip + l), 1u), h = std::max(t.height >> (mip + l), 1u);
        for (std::uint32_t y = 0; y < h; y += 4) {
            for (std::uint32_t x = 0; x < w; x += 4) {
                std::uint64_t block = 7; // (the ends: 7, 0)
                for (std::uint32_t k = 0; k < 16; ++k) {
                    const std::uint8_t v = bytes[from + static_cast<std::size_t>(std::min(y + k / 4, h - 1)) * w + std::min(x + k % 4, w - 1)];
                    block |= static_cast<std::uint64_t>(v == 7 ? 0 : v == 0 ? 1 : 8 - v) << (16 + 3 * k);
                }
                for (int i = 0; i < 8; ++i) {
                    out.push_back(static_cast<std::uint8_t>(block >> (8 * i)));
                }
            }
        }
        from += static_cast<std::size_t>(w) * h;
    }
    bytes = std::move(out);
    return true;
}

} // namespace

ModelStore::Matrix ModelStore::Matrix::stood(float x, float y, float height, float yaw, float size, float tall, bool mirror)
{
    const float a = yaw * std::numbers::pi_v<float> / 180;
    const float c = std::cos(a) * size;
    const float s = std::sin(a) * size;
    const float flip = mirror ? -1.0f : 1.0f;
    Matrix out;
    out.m = {c * flip, 0, -s, x, s * flip, 0, c, y, 0, size * tall, 0, height};
    return out;
}

ModelStore::Matrix ModelStore::Matrix::after(const Matrix& inner) const
{
    Matrix out;
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 4; ++c) {
            float v = c == 3 ? m[r * 4 + 3] : 0.0f;
            for (std::size_t k = 0; k < 3; ++k) {
                v += m[r * 4 + k] * inner.m[k * 4 + c];
            }
            out.m[r * 4 + c] = v;
        }
    }
    return out;
}

// (Within the model's space: its vertices are where they stand at rest, so a turn is about `origin`.)
ModelStore::Matrix ModelStore::Matrix::posed(const AssetPack::Pose& pose, const float (&origin)[3])
{
    const auto [x, y, z, w] = std::to_array({pose.q[0], pose.q[1], pose.q[2], pose.q[3]});
    Matrix out;
    out.m = {1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), 0,
             2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), 0,
             2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y), 0};
    for (std::size_t r = 0; r < 3; ++r) {
        out.m[r * 4 + 3] = origin[r] + pose.move[r] - out.m[r * 4] * origin[0] - out.m[r * 4 + 1] * origin[1] - out.m[r * 4 + 2] * origin[2];
    }
    return out;
}

ModelStore::ModelStore(SDL_GPUDevice* device, AssetPack& pack) : device_(device), pack_(pack)
{
    geometries_.resize(pack.geometries().size());
    textures_.resize(pack.textures().size());
    submeshes_.reserve(pack.submeshes());
    partsOf_.resize(pack.geometries().size());
    for (const AssetPack::Mesh& m : pack.meshes()) {
        for (const AssetPack::Submesh& s : m.submeshes) {
            partsOf_[m.geometry].push_back(static_cast<std::uint32_t>(submeshes_.size()));
            submeshes_.emplace_back(&m, &s);
        }
    }
    fineness_.resize(submeshes_.size());
    starts_.resize(submeshes_.size() * 2 * (kFading + 1) + 1);
    lightWanted_.assign(static_cast<std::size_t>(kLightSide) * kLightSide, 0);
    limit_ = kLimit;
    if (const char* mb = SDL_getenv("NOXSDL_VIEW3D_MODEL_MB")) {
        limit_ = static_cast<std::uint64_t>(std::max(16, std::atoi(mb))) << 20;
    }
    stats_.limit = limit_;
}

// Every way a part is drawn, with this fragment shader.
bool ModelStore::makePipelines(SDL_GPUShader* fragment, SDL_GPUGraphicsPipeline* (&out)[2][3]) const
{
    using Vertex = AssetPack::Vertex;
    const SDL_GPUVertexBufferDescription buffers[2] = {{0, sizeof(Vertex), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0},
                                                       {1, sizeof(Instance), SDL_GPU_VERTEXINPUTRATE_INSTANCE, 0}};
    const auto at = [](std::size_t offset) { return static_cast<Uint32>(offset); };
    const SDL_GPUVertexAttribute attributes[11] = {
        {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, at(offsetof(Vertex, x))},
        {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM, at(offsetof(Vertex, normal))},
        {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, at(offsetof(Vertex, u))},
        {3, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 0},
        {4, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 16},
        {5, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 32},
        {6, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, at(offsetof(Instance, look))},
        {7, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, at(offsetof(Instance, shine))},
        {8, 1, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, at(offsetof(Instance, dyes))},
        {9, 1, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, at(offsetof(Instance, dyes)) + 4},
        {10, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, at(offsetof(Instance, columns))}};
    for (int blended = 0; blended < 2; ++blended) {
        for (int sides = 0; sides < 3; ++sides) {
            SDL_GPUColorTargetDescription target{};
            target.format = colourFormat_;
            if (blended) {
                target.blend_state.enable_blend = true;
                target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
                target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
                target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
                target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            }
            SDL_GPUGraphicsPipelineCreateInfo info{};
            info.vertex_shader = vertexShader_;
            info.fragment_shader = fragment;
            info.vertex_input_state.vertex_buffer_descriptions = buffers;
            info.vertex_input_state.num_vertex_buffers = 2;
            info.vertex_input_state.vertex_attributes = attributes;
            info.vertex_input_state.num_vertex_attributes = 11;
            info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            info.rasterizer_state.cull_mode = sides == 2 ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK;
            info.rasterizer_state.front_face = sides == 1 ? SDL_GPU_FRONTFACE_CLOCKWISE : SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
            info.depth_stencil_state.enable_depth_test = true;
            info.depth_stencil_state.enable_depth_write = !blended;
            info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
            const SDL_GPUColorTargetDescription both[2] = {target, target}; // (the scene, and what shines in it)
            info.target_info.color_target_descriptions = both;
            info.target_info.num_color_targets = 2;
            info.target_info.has_depth_stencil_target = true;
            info.target_info.depth_stencil_format = depthFormat_;
            out[blended][sides] = SDL_CreateGPUGraphicsPipeline(device_, &info);
            if (!out[blended][sides]) {
                SDL_Log("view3d: model pipeline: %s", SDL_GetError());
                return false;
            }
        }
    }
    return true;
}

std::unique_ptr<ModelStore> ModelStore::create(const DepthPass& pass, AssetPack& pack)
{
#if defined(NOXSDL_HAVE_DXIL) || defined(NOXSDL_HAVE_SPIRV)
    SDL_GPUDevice* device = pass.device();
    if (!SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM, SDL_GPU_TEXTURETYPE_2D,
                                      SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
        SDL_Log("view3d: the GPU takes no BC7 textures: no models");
        return nullptr;
    }
    std::unique_ptr<ModelStore> out(new ModelStore(device, pack));
    const SDL_GPUShaderFormat format = embeddedShaderFormat(device);
    const auto shader = [&](ShaderId id, SDL_GPUShaderStage stage, Uint32 samplers) {
        const ShaderCode code = embeddedShader(id, format);
        SDL_GPUShaderCreateInfo info{};
        info.code = code.code;
        info.code_size = code.size;
        info.entrypoint = code.entrypoint;
        info.format = format;
        info.stage = stage;
        info.num_samplers = samplers;
        info.num_uniform_buffers = 1;
        return SDL_CreateGPUShader(device, &info);
    };
    out->vertexShader_ = shader(ShaderId::view3d_model_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0);
    out->fragmentShader_ = shader(ShaderId::view3d_model, SDL_GPU_SHADERSTAGE_FRAGMENT, 5);
    if (!out->vertexShader_ || !out->fragmentShader_) {
        SDL_Log("view3d: model shaders: %s", SDL_GetError());
        return nullptr;
    }
    out->colourFormat_ = pass.colourFormat();
    out->depthFormat_ = pass.depthFormat();
    if (!out->makePipelines(out->fragmentShader_, out->pipelines_)) {
        return nullptr;
    }
    const auto sampler = [&](SDL_GPUFilter mag, bool mips, SDL_GPUSamplerAddressMode past = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE) {
        SDL_GPUSamplerCreateInfo info{};
        info.min_filter = SDL_GPU_FILTER_LINEAR;
        info.mag_filter = mag;
        info.mipmap_mode = mips ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        info.address_mode_u = info.address_mode_v = info.address_mode_w = past;
        info.enable_anisotropy = mips;
        info.max_anisotropy = 8;
        info.max_lod = 16;
        return SDL_CreateGPUSampler(device, &info);
    };
    out->smooth_ = sampler(SDL_GPU_FILTER_LINEAR, true);
    out->nearest_ = sampler(SDL_GPU_FILTER_NEAREST, false);
    out->lightSampler_ = sampler(SDL_GPU_FILTER_LINEAR, false);
    out->repeated_ = sampler(SDL_GPU_FILTER_LINEAR, true, SDL_GPU_SAMPLERADDRESSMODE_REPEAT);
    const auto texture = [&](Uint32 side) {
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width = info.height = side;
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        return SDL_CreateGPUTexture(device, &info);
    };
    out->white_ = texture(1);
    out->black_ = texture(1);
    out->lightTexture_ = texture(kMapSide);
    const auto staging = [&](Uint32 bytes) {
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = bytes;
        return SDL_CreateGPUTransferBuffer(device, &info);
    };
    out->staging_ = staging(kStaging);
    out->lightStaging_ = staging(up(kLightSide * 4, kRowPitch) * kLightSide + 2 * kStart);
    out->farStaging_ = staging(kMapSide * kMapSide * 4);
    if (!out->farStaging_ || !out->smooth_ || !out->nearest_ || !out->lightSampler_ || !out->repeated_ || !out->white_ || !out->black_ || !out->lightTexture_ || !out->staging_ ||
        !out->lightStaging_) {
        SDL_Log("view3d: model buffers: %s", SDL_GetError());
        return nullptr;
    }
    out->cuts_ = WornCuts::create(pack);
    ModelStore* self = out.get();
    out->thread_ = std::jthread([self](std::stop_token stop) { self->run(std::move(stop)); });
    return out;
#else
    (void)pass;
    (void)pack;
    return nullptr;
#endif
}

ModelStore::~ModelStore()
{
    if (thread_.joinable()) {
        thread_.request_stop();
        wake_.notify_all();
        thread_.join();
    }
    std::ranges::move(arriving_, std::back_inserter(done_));
    for (Load& load : done_) {
        if (load.job.change || (!load.surface && !load.vertices && !load.indices)) {
            if (load.surface) {
                SDL_ReleaseGPUTexture(device_, load.surface);
            }
            continue;
        }
        Asset& a = asset(load.job.texture, load.job.id);
        a.texture = load.surface;
        a.vertices = load.vertices;
        a.indices = load.indices;
    }
    for (Asset& a : geometries_) {
        release(a);
    }
    for (Asset& a : textures_) {
        release(a);
    }
    const auto let = [&](auto* p, auto fn) {
        if (p) {
            fn(device_, p);
        }
    };
    for (auto* all : {&pipelines_, &shadowed_}) {
        for (auto& kind : *all) {
            for (auto* p : kind) {
                let(p, SDL_ReleaseGPUGraphicsPipeline);
            }
        }
    }
    let(vertexShader_, SDL_ReleaseGPUShader);
    let(fragmentShader_, SDL_ReleaseGPUShader);
    let(smooth_, SDL_ReleaseGPUSampler);
    let(nearest_, SDL_ReleaseGPUSampler);
    let(lightSampler_, SDL_ReleaseGPUSampler);
    let(repeated_, SDL_ReleaseGPUSampler);
    let(white_, SDL_ReleaseGPUTexture);
    let(black_, SDL_ReleaseGPUTexture);
    let(lightTexture_, SDL_ReleaseGPUTexture);
    let(staging_, SDL_ReleaseGPUTransferBuffer);
    let(lightStaging_, SDL_ReleaseGPUTransferBuffer);
    let(farStaging_, SDL_ReleaseGPUTransferBuffer);
    let(instanceStaging_, SDL_ReleaseGPUTransferBuffer);
    let(instances_, SDL_ReleaseGPUBuffer);
}

void ModelStore::release(Asset& a)
{
    if (a.texture) {
        SDL_ReleaseGPUTexture(device_, a.texture);
    }
    if (a.vertices) {
        SDL_ReleaseGPUBuffer(device_, a.vertices);
    }
    if (a.indices) {
        SDL_ReleaseGPUBuffer(device_, a.indices);
    }
    a.texture = nullptr;
    a.vertices = a.indices = nullptr;
    bytes_ -= a.bytes;
    a.bytes = 0;
    a.state = State::None;
}

// (The zone pictures counted as they're there: packZones.)
std::uint32_t ModelStore::textureBytes(std::uint32_t id, std::uint8_t drop) const
{
    std::uint32_t bytes = 0;
    const auto& groups = pack_.textures()[id].groups;
    for (std::size_t g = drop; g < groups.size(); ++g) {
        bytes += groups[g].bytes;
    }
    return pack_.textures()[id].format == AssetPack::Format::R8 ? bytes / 2 : bytes;
}

void ModelStore::send(bool texture, std::uint32_t id, std::uint8_t drop, bool first)
{
    Asset& a = asset(texture, id);
    a.state = State::Queued;
    a.dropped = drop;
    a.bytes = texture ? textureBytes(id, drop) : pack_.geometries()[id].bytes;
    bytes_ += a.bytes;
    ++waiting_;
    const std::scoped_lock lock(mutex_);
    const Job job{texture, id, drop};
    first ? jobs_.push_front(job) : jobs_.push_back(job);
    wake_.notify_one();
}

bool ModelStore::makeRoom(std::uint64_t bytes)
{
    while (bytes_ + bytes > limit_) {
        Asset* oldest = nullptr;
        for (auto* all : {&textures_, &geometries_}) {
            for (Asset& a : *all) {
                if (a.state == State::Resident && !a.wanted && !a.changing && a.used + 2 < frame_ && (!oldest || a.used < oldest->used)) {
                    oldest = &a;
                }
            }
        }
        if (!oldest) {
            return false;
        }
        release(*oldest);
    }
    return true;
}

void ModelStore::wantForMap(std::span<const std::uint32_t> meshes, bool lava)
{
    // What hasn't been begun is taken back; it's asked for again below if it's still wanted.
    {
        const std::scoped_lock lock(mutex_);
        for (const Job& job : jobs_) {
            Asset& a = asset(job.texture, job.id);
            if (job.change) {
                bytes_ -= a.coming;
                changing_ -= a.coming;
                a.coming = 0;
                a.changing = false;
                continue;
            }
            bytes_ -= a.bytes;
            a.bytes = 0;
            a.state = State::None;
            --waiting_;
        }
        jobs_.clear();
    }
    for (auto* all : {&textures_, &geometries_}) {
        for (Asset& a : *all) {
            a.wanted = false;
            if (a.state == State::Failed) {
                a.state = State::None; // (tried again)
            }
        }
    }
    std::vector<std::pair<bool, std::uint32_t>> order; // texture, id: nearest first
    std::uint64_t total = 0;
    const auto want = [&](bool texture, std::uint32_t id) {
        Asset& a = asset(texture, id);
        if (!a.wanted) {
            a.wanted = true;
            order.emplace_back(texture, id);
            total += texture ? textureBytes(id, least(id)) : pack_.geometries()[id].bytes;
        }
    };
    if (lava && pack_.lava().texture != AssetPack::kNone) {
        want(true, pack_.lava().texture);
    }
    for (const std::uint32_t id : meshes) {
        const AssetPack::Mesh& m = pack_.meshes()[id];
        want(false, m.geometry);
        for (const auto& s : m.submeshes) {
            for (const std::uint32_t t : texturesOf(s)) {
                if (t != AssetPack::kNone) {
                    want(true, t);
                }
            }
        }
    }
    for (const auto& [texture, id] : order) {
        Asset& a = asset(texture, id);
        if (a.state == State::None) {
            const std::uint8_t drop = texture ? least(id) : std::uint8_t{0};
            makeRoom(texture ? textureBytes(id, drop) : pack_.geometries()[id].bytes);
            send(texture, id, drop, false);
        }
    }
    stats_.sentFor = total;
}

std::array<std::uint32_t, 7> ModelStore::texturesOf(const AssetPack::Submesh& s) const
{
    return {s.texture, s.glow, (s.flags & AssetPack::Molten) ? pack_.lava().texture : AssetPack::kNone, s.normals, s.zones,
            pack_.secondOf(s.texture), pack_.secondOf(s.normals)};
}

bool ModelStore::ready(std::uint32_t mesh)
{
    return ready(&pack_.meshes()[mesh]);
}

bool ModelStore::ready(const AssetPack::Mesh* mesh)
{
    bool all = true;
    const auto check = [&](bool texture, std::uint32_t id) {
        Asset& a = asset(texture, id);
        a.used = frame_;
        if (a.state == State::None) {
            const std::uint8_t drop = texture ? least(id) : std::uint8_t{0}; // (not the map's own)
            makeRoom(texture ? textureBytes(id, drop) : pack_.geometries()[id].bytes);
            send(texture, id, drop, true);
        }
        all = all && a.state == State::Resident;
    };
    if (!mesh) { // (the lava floor's picture)
        check(true, pack_.lava().texture);
        need(pack_.lava().texture, 0);
        return all;
    }
    check(false, mesh->geometry);
    for (const auto& s : mesh->submeshes) {
        for (const std::uint32_t t : texturesOf(s)) {
            if (t != AssetPack::kNone) {
                check(true, t);
            }
        }
    }
    return all;
}

void ModelStore::need(std::uint32_t texture, std::uint8_t drop)
{
    if (texture == AssetPack::kNone) {
        return;
    }
    Asset& a = textures_[texture];
    if (a.needAt != frame_) {
        a.needAt = frame_;
        a.need = drop;
        noted_.push_back(texture);
    } else {
        a.need = std::min(a.need, drop);
    }
}

void ModelStore::noteNeed(std::uint32_t mesh, const Matrix& at, float reach, float lens)
{
    const AssetPack::Mesh& m = pack_.meshes()[mesh];
    // From the eye to the nearest of the box it stands in; a pixel's part of a unit there.
    const float size = std::max(std::sqrt(at.m[0] * at.m[0] + at.m[4] * at.m[4] + at.m[8] * at.m[8]), 0.01f);
    const float foot = at.m[11] + m.lo[1] * size, top = at.m[11] + m.hi[1] * size;
    const float aside = std::max(std::hypot(at.m[3] - view_.eyeX, at.m[7] - view_.eyeY) - reach, 0.0f);
    const float over = std::max({foot - view_.eyeZ, view_.eyeZ - top, 0.0f});
    const float pixels = lens * std::hypot(view_.yDepth, view_.yUp) * view_.high / 2 / std::max(std::hypot(aside, over), 12.0f) * size;
    for (std::uint32_t i = 0; i < m.submeshes.size(); ++i) {
        const float fine = fineness_[m.firstSubmesh + i];
        for (const std::uint32_t t : texturesOf(m.submeshes[i])) {
            if (t == AssetPack::kNone || t == pack_.lava().texture) {
                continue;
            }
            const auto& texture = pack_.textures()[t];
            // The level a texel of which is a pixel large, and which groups lie wholly before it.
            const float texels = fine * static_cast<float>(std::max(texture.width, texture.height));
            const float level = fine > 0 ? std::log2(std::max(texels / pixels, 1.0f)) : 0.0f;
            std::uint8_t drop = 0;
            std::uint32_t levels = 0;
            while (drop < least(t) && static_cast<float>(levels += texture.groups[drop].levels) <= level) {
                ++drop;
            }
            need(t, drop);
        }
    }
}

void ModelStore::change(std::uint32_t id, std::uint8_t drop)
{
    Asset& a = textures_[id];
    a.changing = true;
    a.coming = textureBytes(id, drop);
    bytes_ += a.coming;
    changing_ += a.coming;
    const std::scoped_lock lock(mutex_);
    jobs_.push_back({true, id, drop, true});
    wake_.notify_one();
}

void ModelStore::refine()
{
    std::erase_if(noted_, [&](std::uint32_t id) {
        const Asset& a = textures_[id];
        return a.state != State::Resident || a.changing || a.need >= a.dropped;
    });
    // The coarsest for what they're on first.
    std::ranges::sort(noted_, [&](std::uint32_t l, std::uint32_t r) {
        const Asset &a = textures_[l], &b = textures_[r];
        const int by = a.dropped - a.need, than = b.dropped - b.need;
        return by != than ? by > than : l < r;
    });
    bool full = false;
    for (const std::uint32_t id : noted_) {
        const Asset& a = textures_[id];
        std::uint8_t drop = a.need;
        // (Whole if there's room, else as much finer as there is room for.)
        while (drop < a.dropped && bytes_ + textureBytes(id, drop) > limit_) {
            ++drop;
            full = true;
        }
        if (drop < a.dropped && (changing_ == 0 || changing_ + textureBytes(id, drop) <= kChanging)) {
            change(id, drop);
        }
    }
    noted_.clear();
    if (!full || frame_ < shortAt_ + 10) {
        return;
    }
    shortAt_ = frame_;
    // What was finer than it need be now, the largest first; then what no map uses.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> spare; // bytes, texture
    for (std::uint32_t id = 0; id < textures_.size(); ++id) {
        const Asset& a = textures_[id];
        if (a.state != State::Resident || a.changing) {
            continue;
        }
        const std::uint8_t enough = a.needAt + kStale < frame_ ? least(id) : a.need;
        if (enough > a.dropped) {
            spare.emplace_back(a.bytes - textureBytes(id, enough), id);
        }
    }
    std::ranges::sort(spare, std::greater{});
    std::uint64_t freed = 0;
    for (const auto& [bytes, id] : spare) {
        if (freed >= kChanging || changing_ >= kChanging) {
            break;
        }
        const Asset& a = textures_[id];
        change(id, a.needAt + kStale < frame_ ? least(id) : a.need);
        freed += bytes;
    }
    if (freed == 0) {
        makeRoom(kChanging);
    }
}

void ModelStore::measure(std::uint32_t geometry, const Load& load)
{
    const auto& g = pack_.geometries()[geometry];
    const std::uint32_t stride = g.stride();
    const auto vertex = [&](std::uint32_t i) {
        AssetPack::Vertex v;
        if (const std::size_t from = static_cast<std::size_t>(i) * stride; from + sizeof(v) <= load.parts[0].size()) {
            std::memcpy(&v, load.parts[0].data() + from, sizeof(v));
        }
        return v;
    };
    const auto index = [&](std::size_t i) -> std::uint32_t {
        const std::uint8_t* from = load.parts[1].data() + i * g.indexBytes;
        return g.indexBytes == 2 ? from[0] | from[1] << 8 : from[0] | from[1] << 8 | from[2] << 16 | static_cast<std::uint32_t>(from[3]) << 24;
    };
    for (const std::uint32_t part : partsOf_[geometry]) {
        const AssetPack::Submesh& s = *submeshes_[part].second;
        if ((static_cast<std::size_t>(s.first) + s.count) * g.indexBytes > load.parts[1].size()) {
            continue;
        }
        // Over its triangles, by their size (every so many of a large mesh); those with few texels count more, so that
        // they're fine enough too.
        double area = 0, sides = 0;
        const std::uint32_t step = std::max(s.count / 3 / 4000, 1u) * 3;
        for (std::uint32_t i = 0; i + 2 < s.count; i += step) {
            const AssetPack::Vertex a = vertex(s.vertex + index(s.first + i)), b = vertex(s.vertex + index(s.first + i + 1)),
                                    c = vertex(s.vertex + index(s.first + i + 2));
            const float p[3] = {b.x - a.x, b.y - a.y, b.z - a.z}, q[3] = {c.x - a.x, c.y - a.y, c.z - a.z};
            const double x = p[1] * q[2] - p[2] * q[1], y = p[2] * q[0] - p[0] * q[2], z = p[0] * q[1] - p[1] * q[0];
            const double own = std::sqrt(x * x + y * y + z * z) / 2;
            const double shown = std::abs((b.u - a.u) * (c.v - a.v) - (c.u - a.u) * (b.v - a.v)) / 2;
            if (own > 1e-9 && shown > 1e-14) {
                area += own;
                sides += own / std::sqrt(shown / own);
            }
        }
        fineness_[part] = sides > 0 ? static_cast<float>(area / sides) : 0.0f;
    }
}

void ModelStore::create(Load& load)
{
    if (!load.job.texture) {
        SDL_GPUBufferCreateInfo info{};
        info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
        info.size = std::max<Uint32>(static_cast<Uint32>(load.parts[0].size()), sizeof(AssetPack::Vertex));
        load.vertices = SDL_CreateGPUBuffer(device_, &info);
        info.usage = SDL_GPU_BUFFERUSAGE_INDEX;
        info.size = std::max<Uint32>(static_cast<Uint32>(load.parts[1].size()), pack_.geometries()[load.job.id].indexBytes);
        load.indices = SDL_CreateGPUBuffer(device_, &info);
        load.ok = load.vertices && load.indices;
        return;
    }
    const auto& t = pack_.textures()[load.job.id];
    std::uint32_t skipped = 0;
    for (std::size_t g = 0; g < load.job.drop; ++g) {
        skipped += t.groups[g].levels;
    }
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = t.format == AssetPack::Format::Bc7 ? SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM : t.format == AssetPack::Format::Bc5 ? SDL_GPU_TEXTUREFORMAT_BC5_RG_UNORM : load.packed || t.format == AssetPack::Format::Bc4 ? SDL_GPU_TEXTUREFORMAT_BC4_R_UNORM : t.format == AssetPack::Format::R8 ? SDL_GPU_TEXTUREFORMAT_R8_UNORM : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = std::max(t.width >> skipped, 1u);
    info.height = std::max(t.height >> skipped, 1u);
    info.layer_count_or_depth = 1;
    info.num_levels = t.levels - skipped;
    load.surface = SDL_CreateGPUTexture(device_, &info);
    load.ok = load.surface != nullptr;
}

void ModelStore::run(std::stop_token stop)
{
    for (;;) {
        Job job;
        {
            std::unique_lock lock(mutex_);
            if (!wake_.wait(lock, stop, [&] { return !jobs_.empty() && readAhead_ < kReadAhead; })) {
                return;
            }
            job = jobs_.front();
            jobs_.pop_front();
        }
        Load load;
        load.job = job;
        load.ok = true;
        const auto read = [&](std::uint32_t blob) {
            load.ok = load.ok && pack_.read(blob, load.parts.emplace_back());
        };
        if (job.texture) {
            const auto& t = pack_.textures()[job.id];
            std::uint32_t mip = 0;
            for (std::size_t g = 0; g < t.groups.size(); ++g) {
                if (g >= job.drop) {
                    read(t.groups[g].blob);
                    if (t.format == AssetPack::Format::R8 && load.ok) {
                        // (All of it or none: its first group says, and one with other bytes later isn't a zone picture.)
                        const bool packed = (g == job.drop || load.packed) && packZones(t, mip, t.groups[g].levels, load.parts.back());
                        load.ok = g == job.drop || packed == load.packed;
                        load.packed = packed;
                    }
                }
                mip += t.groups[g].levels;
            }
        } else {
            const auto& g = pack_.geometries()[job.id];
            read(g.vertexBlob);
            read(g.indexBlob);
            if (load.ok) {
                measure(job.id, load);
            }
            if (load.ok && cuts_) {
                cuts_->sort(job.id, load.parts[0], load.parts[1]);
            }
        }
        // (Made here too: the driver takes its time over a large one.)
        if (load.ok) {
            create(load);
        }
        const std::scoped_lock lock(mutex_);
        for (const auto& part : load.parts) {
            readAhead_ += part.size();
        }
        done_.push_back(std::move(load));
    }
}

void ModelStore::begin(const View& view)
{
    ++frame_;
    view_ = view;
    where_ = {};
    keys_.clear();
    list_.clear();
    noted_.clear();
    fading_ = false;
    // The corner of the light round the eye, which is in its middle, on whole diamonds of the map's.
    lightU_ = std::clamp(static_cast<int>(std::floor((view.aboutX - view.aboutY) / kCell)) - kLightSide / 2, kMapLeft, kMapLeft + kMapSide - kLightSide);
    lightV_ = std::clamp(static_cast<int>(std::floor((view.aboutX + view.aboutY) / kCell)) - kLightSide / 2, 0, kMapSide - kLightSide);
    std::ranges::fill(lightWanted_, std::uint8_t{0});
}

void ModelStore::place(std::vector<std::uint32_t>& keys, std::vector<Instance>& list, std::uint32_t mesh, const Matrix& at,
                       std::span<const AssetPack::Pose> poses, bool mirrored, const float (&look)[4], float shine,
                       const std::array<std::array<std::uint8_t, 3>, 2>& dyes)
{
    const AssetPack::Mesh& m = pack_.meshes()[mesh];
    nodeAt_.clear();
    if (!poses.empty()) {
        // Each node's place in the model: its parent's, then its own pose about its origin.
        nodeAt_.resize(m.nodes.size());
        origins_.assign(m.nodes.size(), {});
        for (std::size_t i = 0; i < m.nodes.size(); ++i) {
            const auto& n = m.nodes[i];
            const std::array<float, 3> from = n.parent >= 0 ? origins_[static_cast<std::size_t>(n.parent)] : std::array<float, 3>{};
            origins_[i] = {from[0] + n.origin[0], from[1] + n.origin[1], from[2] + n.origin[2]};
            const float origin[3] = {origins_[i][0], origins_[i][1], origins_[i][2]};
            Matrix own;
            own.m = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
            for (const auto& p : poses) {
                if (p.node == i) {
                    own = Matrix::posed(p, origin);
                }
            }
            nodeAt_[i] = n.parent >= 0 ? nodeAt_[static_cast<std::size_t>(n.parent)].after(own) : own;
        }
    }
    for (std::uint32_t i = 0; i < m.submeshes.size(); ++i) {
        keys.push_back((m.firstSubmesh + i) * 2 + (mirrored ? 1u : 0u));
        list.push_back({(nodeAt_.empty() ? at : at.after(nodeAt_[m.submeshes[i].node])).m, {look[0], look[1], look[2], look[3]}, shine,
                        {{dyes[0][0], dyes[0][1], dyes[0][2], 255}, {dyes[1][0], dyes[1][1], dyes[1][2], 255}}, {where_.left, where_.right}});
    }
}

void ModelStore::cast(Cast& to, std::uint32_t mesh, const Matrix& at, std::span<const AssetPack::Pose> poses)
{
    place(to.keys_, to.list_, mesh, at, poses, false, {1, -1, -1, -1});
}

void ModelStore::add(std::uint32_t mesh, const Matrix& at, std::span<const AssetPack::Pose> poses, bool mirrored, float x, float y,
                     float reach, float alpha, const std::optional<std::array<std::uint8_t, 3>>& light, float shine,
                     const std::array<std::array<std::uint8_t, 3>, 2>& dyes)
{
    std::array<float, 3> own{-1, -1, -1}; // (the map's)
    if (light) {
        for (std::size_t i = 0; i < 3; ++i) {
            own[i] = static_cast<float>((*light)[i]) / 255;
        }
    }
    const float look[4] = {alpha, own[0], own[1], own[2]};
    const std::size_t before = keys_.size();
    place(keys_, list_, mesh, at, poses, mirrored, look, shine, dyes);
    noteNeed(mesh, at, reach);
    const bool fades = where_.fades && alpha < 1;
    fading_ = fading_ || fades;
    if (ordered_ || fades) {
        const auto place = static_cast<std::uint32_t>(fades ? kFading : static_cast<std::uint8_t>(where_.place));
        for (std::size_t i = before; i < keys_.size(); ++i) {
            keys_[i] += place * static_cast<std::uint32_t>(submeshes_.size()) * 2;
        }
    }
    for (const auto& s : pack_.meshes()[mesh].submeshes) {
        stats_.triangles += s.count / 3;
    }
    if (!light && !fine_) {
        wantLight(x, y, reach);
    }
}

void ModelStore::addFar(std::uint32_t mesh, const Matrix& at, bool mirrored, bool selfLit, float shine,
                        const std::array<std::array<std::uint8_t, 3>, 2>& dyes)
{
    const float own = selfLit ? 1.0f : -1.0f;
    place(keys_, list_, mesh, at, {}, mirrored, {1, own, own, own}, shine, dyes);
    const AssetPack::Mesh& m = pack_.meshes()[mesh];
    noteNeed(mesh, at, std::hypot(std::max(-m.lo[0], m.hi[0]), std::max(-m.lo[2], m.hi[2])));
    for (const auto& s : pack_.meshes()[mesh].submeshes) {
        stats_.triangles += s.count / 3;
    }
}

void ModelStore::flow(double seconds)
{
    // (Each its own while for a picture's length, and back to its start there without a jump, the picture repeating.)
    const auto gone = [&](double each) { return static_cast<float>(seconds / each - std::floor(seconds / each)); };
    drift_ = {gone(60), gone(97), gone(-83), gone(71)};
    more_ = {1 / pack_.lava().units, kLavaShines, gone(113), gone(-131)};
}

bool ModelStore::lava(DepthPass::Lava& out, float x, float y, float side, float maskSide)
{
    if (pack_.lava().texture == AssetPack::kNone || !ready(nullptr)) {
        return false;
    }
    out.picture = textures_[pack_.lava().texture].texture;
    out.light = lightTexture_;
    out.repeated = repeated_;
    out.smooth = lightSampler_;
    const float params[20] = {fog_.r, fog_.g, fog_.b, 0, x, y, side, maskSide,
                              static_cast<float>(kMapLeft), 0, static_cast<float>(kMapSide), 0,
                              drift_[0], drift_[1], drift_[2], drift_[3], more_[0], more_[1], more_[2], more_[3]};
    std::ranges::copy(params, out.params);
    return true;
}

void ModelStore::wantLight(float x, float y, float reach)
{
    // The light where it stands: the diamonds its square touches, and one more for the blend.
    const float span = (reach * std::numbers::sqrt2_v<float>) / kCell;
    const float u = (x - y) / kCell - static_cast<float>(lightU_);
    const float v = (x + y) / kCell - static_cast<float>(lightV_);
    const int u0 = std::max(static_cast<int>(std::floor(u - span)) - 1, 0), u1 = std::min(static_cast<int>(u + span) + 1, kLightSide - 1);
    const int v0 = std::max(static_cast<int>(std::floor(v - span)) - 1, 0), v1 = std::min(static_cast<int>(v + span) + 1, kLightSide - 1);
    for (int b = v0; b <= v1; ++b) {
        for (int a = u0; a <= u1; ++a) {
            lightWanted_[static_cast<std::size_t>(b) * kLightSide + static_cast<std::size_t>(a)] = 1;
        }
    }
}

bool ModelStore::stage(Load& load, std::uint8_t* staging, std::uint32_t& used)
{
    Asset& a = asset(load.job.texture, load.job.id);
    if (!load.job.texture) {
        while (load.part < 2) {
            const auto& from = load.parts[load.part];
            if (load.at >= from.size()) {
                ++load.part;
                load.at = 0;
                continue;
            }
            if (used >= budget_ || copies_.size() >= kCopies) {
                return false;
            }
            const std::uint32_t n = static_cast<std::uint32_t>(std::min<std::size_t>(from.size() - load.at, budget_ - used));
            std::memcpy(staging + used, from.data() + load.at, n);
            Copy copy;
            copy.buffer = {load.part == 0 ? a.vertices : a.indices, static_cast<Uint32>(load.at), n};
            copy.offset = used;
            copies_.push_back(copy);
            load.at += n;
            used = up(used + n, kStart);
        }
        return true;
    }
    const auto& t = pack_.textures()[load.job.id];
    std::uint32_t skipped = 0;
    for (std::size_t g = 0; g < load.job.drop; ++g) {
        skipped += t.groups[g].levels;
    }
    while (load.part < load.parts.size()) {
        if (load.level == t.groups[load.job.drop + load.part].levels) {
            ++load.part;
            load.level = 0;
            load.at = 0;
            continue;
        }
        Level l = levelOf(t, skipped + load.mip);
        if (load.packed) {
            l = {l.width, l.height, (l.height + 3) / 4, (l.width + 3) / 4 * 8, 4};
        }
        const std::uint32_t pitch = up(l.rowBytes, kRowPitch);
        const std::uint32_t room = used < budget_ && copies_.size() < kCopies ? (budget_ - used) / pitch : 0;
        const std::uint32_t rows = std::min(l.rows - load.row, room);
        if (rows == 0) {
            return false;
        }
        const std::uint8_t* from = load.parts[load.part].data() + load.at;
        for (std::uint32_t r = 0; r < rows; ++r) {
            std::memcpy(staging + used + static_cast<std::size_t>(r) * pitch, from + static_cast<std::size_t>(r) * l.rowBytes, l.rowBytes);
        }
        const bool blocks = l.rowTexels == 4;
        Copy copy;
        copy.offset = used;
        copy.texels = load.packed ? pitch / 8 * 4 : blocks ? pitch / AssetPack::blockBytes(t.format) * 4 : t.format == AssetPack::Format::R8 ? pitch : pitch / 4;
        copy.texture.texture = load.job.change ? load.surface : a.texture;
        copy.texture.mip_level = load.mip;
        copy.texture.y = load.row * l.rowTexels;
        copy.texture.w = l.width;
        copy.texture.h = std::min(rows * l.rowTexels, l.height - copy.texture.y);
        copy.texture.d = 1;
        copies_.push_back(copy);
        used = up(used + rows * pitch, kStart);
        load.at += static_cast<std::size_t>(rows) * l.rowBytes;
        load.row += rows;
        if (load.row == l.rows) {
            load.row = 0;
            ++load.level;
            ++load.mip;
        }
    }
    return true;
}

std::uint32_t ModelStore::sortInstances(const std::vector<std::uint32_t>& keys, const std::vector<Instance>& list,
                                       std::vector<DrawCall>& calls, SDL_GPUBuffer*& instances, SDL_GPUTransferBuffer*& staging,
                                       std::uint32_t& room, bool ordered)
{
    // (A counting sort.)
    calls.clear();
    const auto parts = static_cast<std::uint32_t>(submeshes_.size());
    const std::size_t ends = ordered ? starts_.size() : std::size_t{parts} * 2 + 1;
    std::fill_n(starts_.begin(), ends, 0u);
    for (const std::uint32_t key : keys) {
        ++starts_[key + 1];
    }
    for (std::size_t k = 0; k + 1 < ends; ++k) {
        if (starts_[k + 1] > 0) {
            const auto part = static_cast<std::uint32_t>(k / 2);
            calls.push_back({part % parts, starts_[k], starts_[k + 1], (k & 1) != 0, static_cast<std::uint8_t>(part / parts)});
        }
        starts_[k + 1] += starts_[k];
    }
    const auto bytes = static_cast<std::uint32_t>(list.size() * sizeof(Instance));
    if (bytes > room) {
        if (instances) {
            SDL_ReleaseGPUBuffer(device_, instances);
        }
        if (staging) {
            SDL_ReleaseGPUTransferBuffer(device_, staging);
        }
        SDL_GPUBufferCreateInfo b{};
        b.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
        b.size = std::max(bytes + bytes / 2, 1u << 18);
        SDL_GPUTransferBufferCreateInfo t{};
        t.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        t.size = b.size;
        instances = SDL_CreateGPUBuffer(device_, &b);
        staging = SDL_CreateGPUTransferBuffer(device_, &t);
        room = instances && staging ? b.size : 0;
    }
    if (bytes > 0) {
        auto* mapped = room > 0 ? static_cast<Instance*>(SDL_MapGPUTransferBuffer(device_, staging, true)) : nullptr;
        if (mapped) {
            for (std::size_t i = 0; i < keys.size(); ++i) {
                mapped[starts_[keys[i]]++] = list[i];
            }
            SDL_UnmapGPUTransferBuffer(device_, staging);
        } else {
            calls.clear();
        }
    }
    return calls.empty() ? 0 : bytes;
}

SDL_GPUVertexInputState ModelStore::castLayout()
{
    using Vertex = AssetPack::Vertex;
    static const SDL_GPUVertexBufferDescription buffers[2] = {{0, sizeof(Vertex), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0},
                                                              {1, sizeof(Instance), SDL_GPU_VERTEXINPUTRATE_INSTANCE, 0}};
    static const SDL_GPUVertexAttribute attributes[6] = {
        {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, static_cast<Uint32>(offsetof(Vertex, x))},
        {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, static_cast<Uint32>(offsetof(Vertex, u))},
        {2, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 0},
        {3, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 16},
        {4, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 32},
        {5, 0, SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM, static_cast<Uint32>(offsetof(Vertex, normal))}};
    return {buffers, 2, attributes, 6};
}

void ModelStore::sendUp(Cast& cast, SDL_GPUCopyPass* copy)
{
    const std::uint32_t bytes = sortInstances(cast.keys_, cast.list_, cast.calls_, cast.instances_, cast.staging_, cast.room_);
    if (bytes > 0) {
        const SDL_GPUTransferBufferLocation from{cast.staging_, 0};
        const SDL_GPUBufferRegion to{cast.instances_, 0, bytes};
        SDL_UploadToGPUBuffer(copy, &from, &to, true);
    }
}

void ModelStore::release(Cast& cast)
{
    if (cast.instances_) {
        SDL_ReleaseGPUBuffer(device_, cast.instances_);
    }
    if (cast.staging_) {
        SDL_ReleaseGPUTransferBuffer(device_, cast.staging_);
    }
    cast = {};
}

void ModelStore::drawCast(const Cast& cast, SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUGraphicsPipeline* solid,
                          SDL_GPUGraphicsPipeline* cut)
{
    if (cast.calls_.empty()) {
        return;
    }
    const SDL_GPUBufferBinding instances{cast.instances_, 0};
    SDL_GPUGraphicsPipeline* bound = nullptr;
    std::uint32_t geometry = AssetPack::kNone;
    for (const DrawCall& c : cast.calls_) {
        const auto& [mesh, s] = submeshes_[c.submesh];
        // (What's seen through and the dark inside of an opening keep no light off.)
        if (s->count == 0 || (s->flags & (AssetPack::Blended | AssetPack::Unlit)) != 0) {
            continue;
        }
        const bool holes = (s->flags & AssetPack::CutOut) != 0 && s->texture != AssetPack::kNone;
        if (SDL_GPUGraphicsPipeline* p = holes ? cut : solid; p != bound) {
            SDL_BindGPUGraphicsPipeline(pass, p);
            if (!bound) {
                SDL_BindGPUVertexBuffers(pass, 1, &instances, 1);
            }
            bound = p;
        }
        if (mesh->geometry != geometry) {
            geometry = mesh->geometry;
            const Asset& a = geometries_[geometry];
            const SDL_GPUBufferBinding vertices{a.vertices, 0};
            const SDL_GPUBufferBinding indices{a.indices, 0};
            SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
            SDL_BindGPUIndexBuffer(pass, &indices,
                                   pack_.geometries()[geometry].indexBytes == 2 ? SDL_GPU_INDEXELEMENTSIZE_16BIT : SDL_GPU_INDEXELEMENTSIZE_32BIT);
        }
        if (holes) {
            const SDL_GPUTextureSamplerBinding samplers[2] = {{textures_[s->texture].texture, smooth_}, {white_, nearest_}};
            SDL_BindGPUFragmentSamplers(pass, 0, samplers, 2);
            const float params[12] = {s->cutoff};
            SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params));
        }
        SDL_DrawGPUIndexedPrimitives(pass, s->count, c.count, s->first, static_cast<Sint32>(s->vertex), c.first);
    }
}

void ModelStore::upload(SDL_GPUCommandBuffer* cmd)
{
    const std::uint64_t startNs = SDL_GetTicksNS();
    if (figures_) {
        figures_->upload(cmd);
        figures_->noteNeeds();
    }
    refine();
    {
        const std::scoped_lock lock(mutex_);
        std::ranges::move(done_, std::back_inserter(arriving_));
        done_.clear();
    }
    if (farFloor_) {
        farFloor_->upload(cmd);
    }
    // What the thread has read, as much of it as goes in the staging buffer.
    copies_.clear();
    std::uint64_t through = 0;
    // (As much a second whatever the frame rate, a slow frame's more.)
    const double since = uploadedNs_ == 0 ? 0 : static_cast<double>(startNs - uploadedNs_) / 1e9;
    uploadedNs_ = startNs;
    budget_ = static_cast<std::uint32_t>(std::clamp(since * kStagingASecond, 4.0 * (1 << 20), static_cast<double>(kStaging))) & ~(kStart - 1);
    if (!arriving_.empty()) {
        auto* mapped = static_cast<std::uint8_t*>(SDL_MapGPUTransferBuffer(device_, staging_, true));
        std::uint32_t used = 0;
        std::size_t gone = 0;
        for (; mapped && gone < arriving_.size(); ++gone) {
            Load& load = arriving_[gone];
            Asset& a = asset(load.job.texture, load.job.id);
            if (!load.job.change && (load.surface || load.vertices || load.indices)) {
                a.texture = std::exchange(load.surface, nullptr);
                a.vertices = std::exchange(load.vertices, nullptr);
                a.indices = std::exchange(load.indices, nullptr);
            }
            if (load.ok && !stage(load, mapped, used)) {
                break;
            }
            if (load.job.change) {
                changing_ -= a.coming;
                if (load.ok) { // (in the place of the one there, which the GPU keeps while it still draws with it)
                    SDL_ReleaseGPUTexture(device_, a.texture);
                    a.texture = std::exchange(load.surface, nullptr);
                    bytes_ -= a.bytes;
                    a.bytes = a.coming;
                    a.dropped = load.job.drop;
                } else {
                    if (load.surface) {
                        SDL_ReleaseGPUTexture(device_, load.surface);
                    }
                    bytes_ -= a.coming;
                    a.needAt = frame_;
                    a.need = a.dropped;
                }
                a.coming = 0;
                a.changing = false;
            } else if (--waiting_; load.ok) {
                a.state = State::Resident;
            } else {
                SDL_Log("view3d: a model's %s (%u) couldn't be read: %s", load.job.texture ? "texture" : "mesh", load.job.id, SDL_GetError());
                release(a);
                a.state = State::Failed;
            }
            for (const auto& part : load.parts) {
                through += part.size();
            }
        }
        if (mapped) {
            SDL_UnmapGPUTransferBuffer(device_, staging_);
        }
        arriving_.erase(arriving_.begin(), arriving_.begin() + static_cast<std::ptrdiff_t>(gone));
    }
    if (through > 0) {
        const std::scoped_lock lock(mutex_);
        readAhead_ -= through;
        wake_.notify_one();
    }

    const std::uint32_t bytes = sortInstances(keys_, list_, calls_, instances_, instanceStaging_, instanceRoom_, ordered_ || fading_);

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    if (!copy) {
        calls_.clear();
        return;
    }
    for (const Copy& c : copies_) {
        if (c.texture.texture) {
            SDL_GPUTextureTransferInfo from{};
            from.transfer_buffer = staging_;
            from.offset = c.offset;
            from.pixels_per_row = c.texels;
            from.rows_per_layer = c.texture.h;
            SDL_UploadToGPUTexture(copy, &from, &c.texture, false);
        } else {
            const SDL_GPUTransferBufferLocation from{staging_, c.offset};
            SDL_UploadToGPUBuffer(copy, &from, &c.buffer, false);
        }
    }
    if (!calls_.empty()) {
        const SDL_GPUTransferBufferLocation from{instanceStaging_, 0};
        const SDL_GPUBufferRegion to{instances_, 0, bytes};
        SDL_UploadToGPUBuffer(copy, &from, &to, true);
    }
    placeLight(copy);
    SDL_EndGPUCopyPass(copy);
    stats_.instances += static_cast<std::uint32_t>(list_.size());
    stats_.draws += static_cast<std::uint32_t>(calls_.size());
    stats_.bytes = bytes_;
    const double ms = static_cast<double>(SDL_GetTicksNS() - startNs) / 1e6;
    stats_.uploadMs += ms;
    stats_.longestMs = std::max(stats_.longestMs, ms);
}

// The map's light in the diamonds the models stand in (and the 1x1 white of a part with no texture, the black of one
// of which nothing shines).
void ModelStore::placeLight(SDL_GPUCopyPass* copy)
{
    // The whole map's own first, when it's another; and when the eye has gone too far for the frame's to cover what it lit
    // last of it.
    const std::uint32_t version = farLight_ ? farLight_->version() + 1 : 1;
    const bool jumped = std::abs(lightU_ - hadU_) + std::abs(lightV_ - hadV_) > 12;
    const std::array<std::uint8_t, 3> ambient = farLight_ ? farAmbient_ : std::array<std::uint8_t, 3>{255, 255, 255};
    if (version != farVersion_ || ambient != farHad_ || (jumped && !fine_)) {
        auto* all = static_cast<std::uint8_t*>(SDL_MapGPUTransferBuffer(device_, farStaging_, true));
        if (!all) {
            return;
        }
        if (farLight_) {
            farLight_->fill(ambient, all);
        } else {
            std::memset(all, 255, std::size_t{kMapSide} * kMapSide * 4);
        }
        SDL_UnmapGPUTransferBuffer(device_, farStaging_);
        const SDL_GPUTextureTransferInfo from{farStaging_, 0, kMapSide, kMapSide};
        SDL_GPUTextureRegion to{};
        to.texture = lightTexture_;
        to.w = to.h = kMapSide;
        to.d = 1;
        SDL_UploadToGPUTexture(copy, &from, &to, true);
        farVersion_ = version;
        farHad_ = ambient;
    }
    hadU_ = lightU_;
    hadV_ = lightV_;
    if (fine_ && whiteUp_) {
        return; // (nothing's lit by the frame's here)
    }
    auto* mapped = static_cast<std::uint8_t*>(SDL_MapGPUTransferBuffer(device_, lightStaging_, true));
    if (!mapped) {
        return;
    }
    constexpr std::uint32_t kPitch = kLightSide * 4;
    static_assert(kPitch % kRowPitch == 0);
    std::memset(mapped, 255, 4);
    std::memset(mapped + kStart, 0, 4);
    std::uint8_t* const light = mapped + 2 * kStart;
    for (int v = 0; v < kLightSide; ++v) {
        for (int u = 0; u < kLightSide; ++u) {
            const std::size_t i = static_cast<std::size_t>(v) * kLightSide + static_cast<std::size_t>(u);
            const std::size_t onMap = static_cast<std::size_t>(lightV_ + v) * kMapSide + static_cast<std::size_t>(lightU_ - kMapLeft + u);
            std::array<std::uint8_t, 3> c = farLight_ ? farLight_->at(onMap, ambient) : ambient;
            if (lightWanted_[i] && light_) {
                const float a = (static_cast<float>(lightU_ + u) + 0.5f) * kCell; // x - y
                const float b = (static_cast<float>(lightV_ + v) + 0.5f) * kCell; // x + y
                const float x = (a + b) / 2, y = (b - a) / 2;
                const float own = ordered_ ? 1.0f : std::clamp((kLit - std::hypot(x - view_.aboutX, y - view_.aboutY)) / kLitOver, 0.0f, 1.0f);
                if (own > 0) {
                    const std::array<std::uint8_t, 3> live = light_(x, y);
                    for (std::size_t k = 0; k < 3; ++k) {
                        c[k] = static_cast<std::uint8_t>(std::lround(static_cast<float>(c[k]) + (static_cast<float>(live[k]) - static_cast<float>(c[k])) * own));
                    }
                    ++stats_.lightSamples;
                }
            }
            light[i * 4] = c[0];
            light[i * 4 + 1] = c[1];
            light[i * 4 + 2] = c[2];
            light[i * 4 + 3] = 255;
        }
    }
    SDL_UnmapGPUTransferBuffer(device_, lightStaging_);
    if (!whiteUp_) {
        whiteUp_ = true;
        const SDL_GPUTextureTransferInfo from{lightStaging_, 0, 64, 1};
        SDL_GPUTextureRegion to{};
        to.texture = white_;
        to.w = to.h = to.d = 1;
        SDL_UploadToGPUTexture(copy, &from, &to, false);
        const SDL_GPUTextureTransferInfo dark{lightStaging_, kStart, 64, 1};
        to.texture = black_;
        SDL_UploadToGPUTexture(copy, &dark, &to, false);
    }
    const SDL_GPUTextureTransferInfo from{lightStaging_, 2 * kStart, kLightSide, kLightSide};
    SDL_GPUTextureRegion to{};
    to.texture = lightTexture_;
    to.x = static_cast<Uint32>(lightU_ - kMapLeft);
    to.y = static_cast<Uint32>(lightV_);
    to.w = to.h = kLightSide;
    to.d = 1;
    SDL_UploadToGPUTexture(copy, &from, &to, false);
}

void ModelStore::drawOnFloor(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass)
{
    if (figures_) {
        figures_->drawFlat(cmd, pass);
    }
}

bool ModelStore::has(DepthPass::Place place) const
{
    return std::ranges::any_of(calls_, [&](const DrawCall& c) { return c.place == static_cast<std::uint8_t>(place); });
}

void ModelStore::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, bool blended)
{
    if (figures_) {
        figures_->draw(cmd, pass, blended);
    }
    const FarFloor::Look ground{view_, fog_, lightTexture_, lightSampler_, shadows_};
    if (farFloor_ && blended) {
        farFloor_->draw(cmd, pass, ground, true);
    }
    if (blended && fading_) {
        drawCalls(cmd, pass, 1u << kFading, false);
        drawCalls(cmd, pass, 1u << kFading, true);
    }
    drawCalls(cmd, pass, ~(1u << kFading), blended);
    if (farFloor_ && !blended) {
        farFloor_->draw(cmd, pass, ground, false); // (behind the most of it)
    }
}

void ModelStore::drawPlace(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, DepthPass::Place place, bool blended)
{
    const bool things = place == DepthPass::Place::Things;
    if (figures_ && things) {
        figures_->draw(cmd, pass, blended);
    }
    if (blended && things) {
        drawCalls(cmd, pass, 1u << kFading, false);
        drawCalls(cmd, pass, 1u << kFading, true);
    }
    drawCalls(cmd, pass, 1u << static_cast<std::uint8_t>(place), blended);
}

void ModelStore::drawCalls(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, std::uint32_t places, bool blended)
{
    if (std::ranges::none_of(calls_, [&](const DrawCall& c) { return (places >> c.place & 1) != 0; })) {
        return;
    }
    const float view[12] = {view_.eyeX, view_.eyeY, view_.eyeZ, view_.clock, view_.cos, view_.sin, view_.across, 0,
                            view_.yDepth, view_.yUp, view_.zDepth, view_.zNear};
    if (shadows_ && !shadowedTried_) {
        shadowedTried_ = true;
        if (SDL_GPUShader* fragment = shadowShader(device_, ShaderId::view3d_model_shadowed, SDL_GPU_SHADERSTAGE_FRAGMENT, ShadowMaps::kSlots + 1, 2)) {
            if (!makePipelines(fragment, shadowed_)) {
                SDL_Log("view3d: the models have no shadows on them");
            }
            SDL_ReleaseGPUShader(device_, fragment);
        }
    }
    const bool shadowed = shadows_ && shadowed_[1][2]; // (the last one made)
    if (shadowed) {
        shadows_->bind(cmd, pass);
    }
    SDL_PushGPUVertexUniformData(cmd, 0, view, sizeof(view));
    const SDL_GPUBufferBinding instances{instances_, 0};
    SDL_BindGPUVertexBuffers(pass, 1, &instances, 1);
    SDL_GPUGraphicsPipeline* bound = nullptr;
    std::uint32_t geometry = AssetPack::kNone;
    std::uint32_t texture = AssetPack::kNone - 1, glow = AssetPack::kNone - 1;
    const std::uint32_t lava = pack_.lava().texture;
    SDL_GPUTexture* const molten = lava != AssetPack::kNone && textures_[lava].state == State::Resident ? textures_[lava].texture : black_;
    for (const DrawCall& c : calls_) {
        const auto& [mesh, s] = submeshes_[c.submesh];
        if (((s->flags & AssetPack::Blended) != 0) != blended || s->count == 0 || (places >> c.place & 1) == 0) {
            continue;
        }
        const bool fading = c.place == kFading; // (its solid parts blended too, by its alpha)
        const bool through = blended || fading;
        const bool both = (s->flags & AssetPack::TwoSided) != 0;
        SDL_GPUGraphicsPipeline* p = (shadowed ? shadowed_ : pipelines_)[through ? 1 : 0][both ? 2 : c.mirrored ? 1 : 0];
        if (p != bound) {
            SDL_BindGPUGraphicsPipeline(pass, p);
            bound = p;
        }
        if (mesh->geometry != geometry) {
            geometry = mesh->geometry;
            const Asset& a = geometries_[geometry];
            const SDL_GPUBufferBinding vertices{a.vertices, 0};
            const SDL_GPUBufferBinding indices{a.indices, 0};
            SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
            SDL_BindGPUIndexBuffer(pass, &indices,
                                   pack_.geometries()[geometry].indexBytes == 2 ? SDL_GPU_INDEXELEMENTSIZE_16BIT : SDL_GPU_INDEXELEMENTSIZE_32BIT);
        }
        if (s->texture != texture || s->glow != glow) {
            texture = s->texture;
            glow = s->glow;
            const bool none = texture == AssetPack::kNone;
            const SDL_GPUTextureSamplerBinding samplers[4] = {
                {none ? white_ : textures_[texture].texture, (s->flags & AssetPack::Sheet) ? repeated_ : !none && pack_.textures()[texture].nearest ? nearest_ : smooth_},
                {lightTexture_, lightSampler_},
                {glow == AssetPack::kNone ? black_ : textures_[glow].texture, smooth_},
                {molten, repeated_}};
            SDL_BindGPUFragmentSamplers(pass, 0, samplers, 4);
            // (A picture kept in two: white, which its colour never is, says it's whole.)
            const std::uint32_t second = pack_.secondOf(texture);
            const SDL_GPUTextureSamplerBinding colour{second == AssetPack::kNone ? white_ : textures_[second].texture, smooth_};
            SDL_BindGPUFragmentSamplers(pass, shadowed ? ShadowMaps::kSlots : 4, &colour, 1);
        }
        const float cut = blended ? 0.004f : (s->flags & AssetPack::CutOut) ? s->cutoff : 0.0f;
        const auto& h = view_.through;
        const auto index = static_cast<std::size_t>(mesh - pack_.meshes().data());
        const bool wall = index < whole_.size() && whole_[index] != 0;
        const float params[44] = {fog_.r, fog_.g, fog_.b, cut,
                                  s->colour[0], s->colour[1], s->colour[2], (s->flags & AssetPack::Unlit) ? 1.0f : 0.0f,
                                  view_.eyeX, view_.eyeY, view_.eyeZ, view_.fogEnd,
                                  static_cast<float>(kMapLeft), 0, static_cast<float>(kMapSide), view_.fogLength,
                                  both ? 1.0f : 0.0f, blended ? 1.0f : fading ? 2.0f : 0.0f, view_.cos, view_.sin,
                                  sky_.r, sky_.g, sky_.b, (s->flags & AssetPack::Molten) ? 1.0f : (s->flags & AssetPack::Sheet) ? -1 / AssetPack::kSheetUnits : 0.0f,
                                  drift_[0], drift_[1], drift_[2], drift_[3], more_[0], more_[1], more_[2], more_[3],
                                  h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7], wall ? 0.0f : view_.close[0], wall ? 0.0f : view_.close[1], 0, 0};
        SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params));
        SDL_DrawGPUIndexedPrimitives(pass, s->count, c.count, s->first, static_cast<Sint32>(s->vertex), c.first);
    }
}

} // namespace noxsdl

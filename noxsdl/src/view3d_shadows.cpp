// The 3D view's shadows (view3d_shadows.hpp): the maps and what draws them, then which of the view's
// things are put in each.
#include "view3d_shadows.hpp"
#include "view3d_figures.hpp"

#include "render_target.hpp"
#include "view3d.hpp"
#include "view3d_fire.hpp"

#include "noxcore/things/object_class.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <tuple>
#include <utility>

namespace noxsdl {

namespace {

namespace oc = nox::things::ObjectClass;

constexpr float kCell = 23;
constexpr Uint32 kOpenCells = 256; // (outdoors.hpp's, each way)

std::uint32_t grown(std::uint32_t bytes)
{
    return std::max(bytes + bytes / 2, 1u << 16);
}

void mix(std::uint64_t& h, std::uint64_t v)
{
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    h *= 0xD6E8FEB86659FD93ull;
}

void mix(std::uint64_t& h, float v)
{
    mix(h, static_cast<std::uint64_t>(static_cast<std::int64_t>(std::lround(v * 32))));
}

} // namespace

SDL_GPUShader* shadowShader(SDL_GPUDevice* device, ShaderId id, SDL_GPUShaderStage stage, Uint32 samplers, Uint32 uniforms)
{
    const SDL_GPUShaderFormat format = embeddedShaderFormat(device);
    if (format == SDL_GPU_SHADERFORMAT_INVALID) {
        return nullptr;
    }
    const ShaderCode code = embeddedShader(id, format);
    SDL_GPUShaderCreateInfo info{};
    info.code = code.code;
    info.code_size = code.size;
    info.entrypoint = code.entrypoint;
    info.format = format;
    info.stage = stage;
    info.num_samplers = samplers;
    info.num_uniform_buffers = uniforms;
    SDL_GPUShader* const s = SDL_CreateGPUShader(device, &info);
    if (!s) {
        SDL_Log("view3d: shadow shader: %s", SDL_GetError());
    }
    return s;
}

std::unique_ptr<ShadowMaps> ShadowMaps::create(DepthPass& pass)
{
    SDL_GPUDevice* const device = pass.device();
    std::unique_ptr<ShadowMaps> out(new ShadowMaps);
    out->device_ = device;
    constexpr SDL_GPUTextureUsageFlags kUse = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    SDL_GPUTextureFormat depth = SDL_GPU_TEXTUREFORMAT_D16_UNORM;
    if (!SDL_GPUTextureSupportsFormat(device, depth, SDL_GPU_TEXTURETYPE_2D_ARRAY, kUse)) {
        depth = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    }
    out->depthFormat_ = depth;
    const auto texture = [&](SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage, Uint32 w, Uint32 h, Uint32 layers) {
        SDL_GPUTextureCreateInfo info{};
        info.type = layers > 1 ? SDL_GPU_TEXTURETYPE_2D_ARRAY : SDL_GPU_TEXTURETYPE_2D;
        info.format = format;
        info.usage = usage;
        info.width = w;
        info.height = h;
        info.layer_count_or_depth = layers;
        info.num_levels = 1;
        return SDL_CreateGPUTexture(device, &info);
    };
    out->sunMap_ = texture(depth, kUse, kSunSide, kSunSide, 2);
    out->lampMaps_ = texture(depth, kUse, kFace * 3, kFace * 2, kLamps * 2);
    out->open_ = texture(SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, kOpenCells, kOpenCells, 1);
    out->white_ = texture(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, 1, 1, 1);
    const auto sampler = [&](SDL_GPUFilter filter, bool compare) {
        SDL_GPUSamplerCreateInfo info{};
        info.min_filter = info.mag_filter = filter;
        info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        info.address_mode_u = info.address_mode_v = info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        info.enable_compare = compare;
        info.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        return SDL_CreateGPUSampler(device, &info);
    };
    out->compare_ = sampler(SDL_GPU_FILTER_LINEAR, true);
    out->linear_ = sampler(SDL_GPU_FILTER_LINEAR, false);
    out->nearest_ = sampler(SDL_GPU_FILTER_NEAREST, false);

    // The pipelines: depth alone, both sides of everything (a wall's far side keeps the light off as well),
    // a little further off the steeper it's seen.
    SDL_GPUShader* const model = shadowShader(device, ShaderId::view3d_shadow_model_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader* const flat = shadowShader(device, ShaderId::view3d_shadow_flat_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader* const solid = shadowShader(device, ShaderId::view3d_shadow_solid, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
    SDL_GPUShader* const cut = shadowShader(device, ShaderId::view3d_shadow_cut, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
    const SDL_GPUVertexBufferDescription buffer{0, sizeof(Point), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};
    const SDL_GPUVertexAttribute attributes[2] = {{0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0},
                                                  {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 12}};
    const auto pipeline = [&](SDL_GPUShader* vertex, SDL_GPUShader* fragment, const SDL_GPUVertexInputState& layout) -> SDL_GPUGraphicsPipeline* {
        if (!vertex || !fragment) {
            return nullptr;
        }
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_shader = vertex;
        info.fragment_shader = fragment;
        info.vertex_input_state = layout;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.rasterizer_state.enable_depth_bias = true;
        info.rasterizer_state.depth_bias_constant_factor = 2;
        info.rasterizer_state.depth_bias_slope_factor = 1.5f;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = true;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        info.target_info.has_depth_stencil_target = true;
        info.target_info.depth_stencil_format = depth;
        return SDL_CreateGPUGraphicsPipeline(device, &info);
    };
    const SDL_GPUVertexInputState flatLayout{&buffer, 1, attributes, 2};
    out->solidModel_ = pipeline(model, solid, ModelStore::castLayout());
    out->cutModel_ = pipeline(model, cut, ModelStore::castLayout());
    out->solidFlat_ = pipeline(flat, solid, flatLayout);
    out->cutFlat_ = pipeline(flat, cut, flatLayout);
    for (SDL_GPUShader* s : {model, flat, solid, cut}) {
        if (s) {
            SDL_ReleaseGPUShader(device, s);
        }
    }
    if (!out->sunMap_ || !out->lampMaps_ || !out->open_ || !out->white_ || !out->compare_ || !out->linear_ || !out->nearest_ ||
        !out->solidModel_ || !out->cutModel_ || !out->solidFlat_ || !out->cutFlat_) {
        SDL_Log("view3d: no shadows: %s", SDL_GetError());
        return nullptr;
    }
    return out;
}

ShadowMaps::~ShadowMaps()
{
    const auto let = [&](auto* p, auto fn) {
        if (p) {
            fn(device_, p);
        }
    };
    for (SDL_GPUTexture* t : {sunMap_, lampMaps_, open_, white_}) {
        let(t, SDL_ReleaseGPUTexture);
    }
    for (SDL_GPUSampler* s : {compare_, linear_, nearest_}) {
        let(s, SDL_ReleaseGPUSampler);
    }
    for (SDL_GPUGraphicsPipeline* p : {solidModel_, cutModel_, solidFlat_, cutFlat_}) {
        let(p, SDL_ReleaseGPUGraphicsPipeline);
    }
    const auto scene = [&](Scene& s) {
        let(s.buffer, SDL_ReleaseGPUBuffer);
        let(s.staging, SDL_ReleaseGPUTransferBuffer);
    };
    scene(sunStill_);
    scene(sunMoving_);
    for (Slot& s : slots_) {
        scene(s.still);
        scene(s.moving);
    }
}

void ShadowMaps::forget(ModelStore* store)
{
    const auto scene = [&](Scene& s) {
        store->release(s.models);
        s.made = false;
    };
    scene(sunStill_);
    scene(sunMoving_);
    for (Slot& s : slots_) {
        scene(s.still);
        scene(s.moving);
    }
}

void ShadowMaps::Scene::clear()
{
    models.clear();
    people.clear();
    peopleFaces.clear();
    points.clear();
    cards.clear();
    solid = 0;
    others = faces = 0;
    on = {1e9f, 1e9f, -1e9f, -1e9f};
}

std::uint8_t ShadowMaps::Scene::puts(float x, float y, float r, float low, float high)
{
    on = {std::min(on[0], x - r), std::min(on[1], y - r), std::max(on[2], x + r), std::max(on[3], y + r)};
    if (!from) {
        return 0;
    }
    const std::array<float, 3> least{x - r - (*from)[0], y - r - (*from)[1], low - (*from)[2]};
    const std::array<float, 3> most{x + r - (*from)[0], y + r - (*from)[1], high - (*from)[2]};
    std::array<float, 3> nearest{}; // (how near the box comes to the lamp, each way)
    for (std::size_t i = 0; i < 3; ++i) {
        nearest[i] = std::max({least[i], -most[i], 0.0f});
    }
    std::uint8_t in = 0;
    for (std::size_t face = 0; face < 6; ++face) {
        const std::size_t ahead = face / 2;
        const float furthest = (face % 2 == 0 ? most[ahead] : -least[ahead]) * 1.03f + 1;
        if (furthest > 1 && furthest >= nearest[(ahead + 1) % 3] && furthest >= nearest[(ahead + 2) % 3]) {
            in |= static_cast<std::uint8_t>(1u << face);
        }
    }
    faces |= in;
    return in;
}

void ShadowMaps::Scene::box(float ax, float ay, float bx, float by, float half, float height)
{
    const float length = std::max(std::hypot(bx - ax, by - ay), 1e-3f);
    const float nx = -(by - ay) / length * half, ny = (bx - ax) / length * half;
    const SDL_FPoint c[4] = {{ax + nx, ay + ny}, {bx + nx, by + ny}, {bx - nx, by - ny}, {ax - nx, ay - ny}};
    const auto quad = [&](Point p, Point q, Point r, Point s) { points.insert(points.end(), {p, q, r, p, r, s}); };
    for (std::size_t i = 0; i < 4; ++i) {
        const SDL_FPoint& p = c[i];
        const SDL_FPoint& q = c[(i + 1) % 4];
        quad({p.x, p.y, 0, 0, 0}, {q.x, q.y, 0, 0, 0}, {q.x, q.y, height, 0, 0}, {p.x, p.y, height, 0, 0});
    }
    quad({c[0].x, c[0].y, height, 0, 0}, {c[1].x, c[1].y, height, 0, 0}, {c[2].x, c[2].y, height, 0, 0}, {c[3].x, c[3].y, height, 0, 0});
    solid = static_cast<std::uint32_t>(points.size());
}

void ShadowMaps::pick(std::vector<Lamp>& lamps, float far)
{
    // From so far off a lamp's shadows start to count, whole by so much nearer; and one is weaker the nearer the first
    // without a slot is to being nearer: at the change neither of the two has any.
    constexpr float kComes = 100, kNext = 40;
    std::erase_if(lamps, [&](const Lamp& l) { return l.distance >= far; });
    std::ranges::sort(lamps, {}, &Lamp::distance);
    const float next = lamps.size() > kLamps ? lamps[kLamps].distance : std::numeric_limits<float>::max();
    if (lamps.size() > kLamps) {
        lamps.resize(kLamps);
    }
    std::array<bool, kLamps> given{};
    std::array<bool, kLamps> taken{};
    const auto put = [&](std::size_t slot, std::size_t lamp) {
        Slot& s = slots_[slot];
        const Lamp& l = lamps[lamp];
        s.lamp = l;
        s.on = true;
        s.weight = std::min(std::clamp((far - l.distance) / kComes, 0.0f, 1.0f), std::clamp((next - l.distance) / kNext, 0.0f, 1.0f));
        given[lamp] = taken[slot] = true;
    };
    for (std::size_t i = 0; i < lamps.size(); ++i) {
        for (std::size_t k = 0; k < kLamps; ++k) {
            const Lamp& had = slots_[k].lamp;
            if (slots_[k].on && !taken[k] && had.homeX == lamps[i].homeX && had.homeY == lamps[i].homeY && had.z == lamps[i].z && had.owner == lamps[i].owner) {
                put(k, i);
                break;
            }
        }
    }
    // One that has moved on: the nearest of its owner's.
    for (std::size_t i = 0; i < lamps.size(); ++i) {
        float nearest = 40 * 40;
        std::size_t was = kLamps;
        for (std::size_t k = 0; k < kLamps && !given[i]; ++k) {
            const Lamp& had = slots_[k].lamp;
            const float dx = had.homeX - lamps[i].homeX, dy = had.homeY - lamps[i].homeY;
            if (slots_[k].on && !taken[k] && had.owner == lamps[i].owner && dx * dx + dy * dy < nearest) {
                nearest = dx * dx + dy * dy;
                was = k;
            }
        }
        if (was < kLamps) {
            put(was, i);
        }
    }
    for (std::size_t i = 0; i < lamps.size(); ++i) {
        for (std::size_t k = 0; k < kLamps && !given[i]; ++k) {
            if (!taken[k]) {
                slots_[k].still.made = slots_[k].moving.made = false;
                slots_[k].reach = 0;
                put(k, i);
            }
        }
    }
    for (std::size_t k = 0; k < kLamps; ++k) {
        slots_[k].on = taken[k];
    }
}

void ShadowMaps::placeSun(float x, float y)
{
    // Looking along the light: across is level, `up` the way that rises on the map; the ground seen aslant is less
    // high than wide, and what stands at its edges is let in.
    const auto [wx, wy, wz] = sun_.way;
    const float flat = std::max(std::hypot(wx, wy), 1e-3f);
    const std::array<float, 3> right{-wy / flat, wx / flat, 0};
    const std::array<float, 3> up{-wx * wz / flat, -wy * wz / flat, flat};
    const float wide = kSunReach, high = kSunReach * wz + 130;
    const auto row = [&](const std::array<float, 3>& axis, float half, float height) {
        // (Whole texels: standing things' edges fall on the same ones wherever the middle is.)
        const float texel = 2 * half / kSunSide;
        const float middle = std::floor((axis[0] * x + axis[1] * y + axis[2] * height) / texel) * texel;
        return std::array<float, 4>{axis[0] / half, axis[1] / half, axis[2] / half, -middle / half};
    };
    sunRows_[0] = row(right, wide, 0);
    sunRows_[1] = row(up, high, 100);
    const float middle = wx * x + wy * y;
    sunRows_[2] = {-wx / kSunDeep, -wy / kSunDeep, -wz / kSunDeep, 0.5f + middle / kSunDeep};
}

void ShadowMaps::setOpen(const std::vector<std::uint8_t>& open, std::uint64_t serial)
{
    if (serial != openSerial_ && open.size() >= std::size_t{kOpenCells} * kOpenCells) {
        openSerial_ = serial;
        openCells_ = open;
    }
}

void ShadowMaps::sendUp(Scene& scene, SDL_GPUCopyPass* copy, ModelStore* store)
{
    if (store) {
        store->sendUp(scene.models, copy);
    }
    const auto bytes = static_cast<std::uint32_t>(scene.points.size() * sizeof(Point));
    if (bytes == 0) {
        return;
    }
    if (bytes > scene.room) {
        if (scene.buffer) {
            SDL_ReleaseGPUBuffer(device_, scene.buffer);
        }
        if (scene.staging) {
            SDL_ReleaseGPUTransferBuffer(device_, scene.staging);
        }
        SDL_GPUBufferCreateInfo b{};
        b.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
        b.size = grown(bytes);
        SDL_GPUTransferBufferCreateInfo t{};
        t.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        t.size = b.size;
        scene.buffer = SDL_CreateGPUBuffer(device_, &b);
        scene.staging = SDL_CreateGPUTransferBuffer(device_, &t);
        scene.room = scene.buffer && scene.staging ? b.size : 0;
    }
    void* const mapped = scene.room > 0 ? SDL_MapGPUTransferBuffer(device_, scene.staging, true) : nullptr;
    if (!mapped) {
        scene.points.clear();
        scene.cards.clear();
        scene.solid = 0;
        return;
    }
    std::memcpy(mapped, scene.points.data(), bytes);
    SDL_UnmapGPUTransferBuffer(device_, scene.staging);
    const SDL_GPUTransferBufferLocation from{scene.staging, 0};
    const SDL_GPUBufferRegion to{scene.buffer, 0, bytes};
    SDL_UploadToGPUBuffer(copy, &from, &to, true);
}

void ShadowMaps::drawScene(const Scene& scene, SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, ModelStore* store, SDL_GPUTexture* masks, int face)
{
    const auto in = [face](std::uint8_t faces) { return face < 0 || (faces >> face & 1) != 0; };
    if (store) {
        if (in(scene.others)) {
            store->drawCast(scene.models, cmd, pass, solidModel_, cutModel_);
        }
        if (store->figures()) {
            peopleIn_.clear();
            for (std::size_t i = 0; i < scene.people.size(); ++i) {
                if (in(scene.peopleFaces[i])) {
                    peopleIn_.push_back(scene.people[i]);
                }
            }
            store->figures()->drawCast(cmd, pass, peopleIn_, depthFormat_);
        }
    }
    if (scene.points.empty() || !in(scene.others)) {
        return;
    }
    const SDL_GPUBufferBinding points{scene.buffer, 0};
    if (scene.solid > 0) {
        SDL_BindGPUGraphicsPipeline(pass, solidFlat_);
        SDL_BindGPUVertexBuffers(pass, 0, &points, 1);
        SDL_DrawGPUPrimitives(pass, scene.solid, 1, 0, 0);
    }
    bool bound = false;
    for (const Scene::Card& c : scene.cards) {
        SDL_GPUTexture* const texture = gpuTexture(c.texture);
        if (!texture) {
            continue;
        }
        if (!bound) {
            bound = true;
            SDL_BindGPUGraphicsPipeline(pass, cutFlat_);
            SDL_BindGPUVertexBuffers(pass, 0, &points, 1);
        }
        const SDL_GPUTextureSamplerBinding samplers[2] = {{texture, c.linear ? linear_ : nearest_}, {masks, nearest_}};
        SDL_BindGPUFragmentSamplers(pass, 0, samplers, 2);
        const float params[12] = {0.5f,      0,         0,         0,          c.mask[0],  c.mask[1],
                                  c.mask[2], c.mask[3], c.place[0], c.place[1], c.place[2], c.place[3]};
        SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params));
        SDL_DrawGPUPrimitives(pass, 6, 1, c.first, 0);
    }
}

namespace {

SDL_GPURenderPass* beginDepth(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* texture, Uint8 layer)
{
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = texture;
    depth.clear_depth = 1;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.layer = layer;
    return SDL_BeginGPURenderPass(cmd, nullptr, 0, &depth);
}

} // namespace

void ShadowMaps::drawSun(SDL_GPUCommandBuffer* cmd, Scene& scene, Uint8 layer, ModelStore* store, SDL_GPUTexture* masks)
{
    SDL_GPURenderPass* const pass = beginDepth(cmd, sunMap_, layer);
    if (!pass) {
        return;
    }
    float rows[20]{};
    for (std::size_t r = 0; r < 3; ++r) {
        std::ranges::copy(sunRows_[r], rows + r * 4);
    }
    rows[15] = 1;
    rows[16] = scene.clock;
    SDL_PushGPUVertexUniformData(cmd, 0, rows, sizeof(rows));
    drawScene(scene, cmd, pass, store, masks, -1);
    SDL_EndGPURenderPass(pass);
}

void ShadowMaps::drawLamp(SDL_GPUCommandBuffer* cmd, const Lamp& lamp, Scene& scene, Uint8 layer, ModelStore* store, SDL_GPUTexture* masks)
{
    SDL_GPURenderPass* const pass = beginDepth(cmd, lampMaps_, layer);
    if (!pass) {
        return;
    }
    const float at[3] = {lamp.x, lamp.y, lamp.z};
    const float far = lamp.reach;
    constexpr float kInside = 504.0f / 512.0f; // (view3d_shadows.hlsli's kLampInside)
    for (int face = 0; face < 6 && !scene.empty(); ++face) {
        if ((scene.faces >> face & 1) == 0) {
            continue;
        }
        // The way ahead an axis, either way along it; across and up the two that follow it.
        const auto ahead = static_cast<std::size_t>(face / 2);
        const std::size_t across = (ahead + 1) % 3, up = (ahead + 2) % 3;
        const float sign = face % 2 == 0 ? 1.0f : -1.0f;
        float rows[20]{};
        const auto row = [&](std::size_t r, std::size_t axis, float by, float add) {
            rows[r * 4 + axis] = by;
            rows[r * 4 + 3] = add - by * at[axis];
        };
        row(0, across, kInside, 0);
        row(1, up, kInside, 0);
        row(2, ahead, sign * far / (far - kNear), -kNear * far / (far - kNear));
        row(3, ahead, sign, 0);
        rows[16] = scene.clock;
        SDL_PushGPUVertexUniformData(cmd, 0, rows, sizeof(rows));
        const SDL_GPUViewport view{static_cast<float>(face % 3 * kFace), static_cast<float>(face / 3 * kFace), kFace, kFace, 0, 1};
        SDL_SetGPUViewport(pass, &view);
        const SDL_Rect inside{face % 3 * kFace, face / 3 * kFace, kFace, kFace};
        SDL_SetGPUScissor(pass, &inside);
        drawScene(scene, cmd, pass, store, masks, face);
    }
    SDL_EndGPURenderPass(pass);
}

void ShadowMaps::draw(SDL_GPUCommandBuffer* cmd, ModelStore* store, SDL_GPUTexture* masks)
{
    const bool cells = !openCells_.empty();
    bool any = cells || !whiteUp_;
    const auto wants = [&](const Scene& s) { any = any || s.dirty; };
    wants(sunStill_);
    wants(sunMoving_);
    for (const Slot& s : slots_) {
        wants(s.still);
        wants(s.moving);
    }
    if (!any) {
        return;
    }
    if (store && store->figures()) {
        store->figures()->upload(cmd);
    }
    SDL_GPUCopyPass* const copy = SDL_BeginGPUCopyPass(cmd);
    if (!copy) {
        return;
    }
    if (cells || !whiteUp_) {
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = kOpenCells * kOpenCells + 512;
        SDL_GPUTransferBuffer* const staging = SDL_CreateGPUTransferBuffer(device_, &info);
        if (auto* mapped = staging ? static_cast<std::uint8_t*>(SDL_MapGPUTransferBuffer(device_, staging, false)) : nullptr) {
            if (cells) {
                std::memcpy(mapped, openCells_.data(), std::size_t{kOpenCells} * kOpenCells);
            }
            std::memset(mapped + std::size_t{kOpenCells} * kOpenCells, 255, 4);
            SDL_UnmapGPUTransferBuffer(device_, staging);
            const auto up = [&](SDL_GPUTexture* to, Uint32 offset, Uint32 side, Uint32 row) {
                const SDL_GPUTextureTransferInfo from{staging, offset, row, side};
                SDL_GPUTextureRegion region{};
                region.texture = to;
                region.w = region.h = side;
                region.d = 1;
                SDL_UploadToGPUTexture(copy, &from, &region, false);
            };
            if (cells) {
                up(open_, 0, kOpenCells, kOpenCells);
            }
            up(white_, kOpenCells * kOpenCells, 1, 64);
            whiteUp_ = true;
            openCells_ = {};
        }
        if (staging) {
            SDL_ReleaseGPUTransferBuffer(device_, staging);
        }
    }
    const auto send = [&](Scene& s) {
        if (s.dirty) {
            sendUp(s, copy, store);
        }
    };
    send(sunStill_);
    send(sunMoving_);
    for (Slot& s : slots_) {
        send(s.still);
        send(s.moving);
    }
    SDL_EndGPUCopyPass(copy);
    if (std::exchange(sunStill_.dirty, false)) {
        drawSun(cmd, sunStill_, 0, store, masks);
        ++stats.sunStill;
    }
    if (std::exchange(sunMoving_.dirty, false) && !sunMoving_.empty()) {
        drawSun(cmd, sunMoving_, 1, store, masks);
        ++stats.sunMoving;
    }
    for (std::size_t i = 0; i < kLamps; ++i) {
        Slot& s = slots_[i];
        if (std::exchange(s.still.dirty, false)) {
            drawLamp(cmd, s.lamp, s.still, static_cast<Uint8>(i), store, masks);
            ++stats.lampStill;
        }
        if (std::exchange(s.moving.dirty, false) && !s.moving.empty()) {
            drawLamp(cmd, s.lamp, s.moving, static_cast<Uint8>(i + kLamps), store, masks);
            ++stats.lampMoving;
        }
    }
}

void ShadowMaps::bind(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass) const
{
    const auto own = [&](SDL_Texture* t) {
        SDL_GPUTexture* const on = t ? gpuTexture(t) : nullptr;
        return on ? on : white_;
    };
    const SDL_GPUTextureSamplerBinding samplers[10] = {
        {white_, nearest_}, {white_, nearest_}, {sunMap_, compare_}, {lampMaps_, compare_}, {open_, linear_},
        {own(view_.sum), linear_}, {own(view_.rows), nearest_}, {own(view_.ways), linear_}, {sunMap_, nearest_}, {lampMaps_, nearest_}};
    SDL_BindGPUFragmentSamplers(pass, kSlots - 10, samplers, 10);
    // (view3d_shadows.hlsli's.)
    struct {
        float eye[4], view[4], floor[4], more[4], sunX[4], sunY[4], sunZ[4], sunWay[4], sunLit[4], sunLess[4], sunMoves[4], ambient[4];
        float lampAt[kLamps][4], lampColour[kLamps][4], lampMap[kLamps][4], lampHome[kLamps][4], lampSway[kLamps][4];
    } u{};
    const auto set = [](float (&out)[4], float a, float b, float c, float d) {
        out[0] = a;
        out[1] = b;
        out[2] = c;
        out[3] = d;
    };
    set(u.eye, view_.eyeX, view_.eyeY, view_.eyeZ, view_.deep);
    set(u.view, view_.cos, view_.sin, view_.across, view_.yDepth);
    set(u.floor, view_.floorX, view_.floorY, 1 / view_.floorWide, 1 / view_.floorHigh);
    set(u.more, view_.yUp, view_.ways ? view_.relief : 0.0f, view_.hot, 0);
    // Clip space to the texture's.
    const auto& [x, y, z] = sunRows_;
    set(u.sunX, x[0] / 2, x[1] / 2, x[2] / 2, x[3] / 2 + 0.5f);
    set(u.sunY, -y[0] / 2, -y[1] / 2, -y[2] / 2, 0.5f - y[3] / 2);
    set(u.sunZ, z[0], z[1], z[2], z[3]);
    set(u.sunWay, sun_.way[0], sun_.way[1], sun_.way[2], !sun_.shines ? 0.0f : sunMoving_.empty() ? 1.0f : 2.0f);
    set(u.sunLit, sun_.lit[0], sun_.lit[1], sun_.lit[2], 2 * kSunReach);
    set(u.sunLess, sun_.less[0], sun_.less[1], sun_.less[2], kSunDeep);
    if (sun_.shines && !sunMoving_.empty()) {
        // (Where on its map what's moving is.)
        float left = 1, top = 1, right = 0, bottom = 0;
        for (int i = 0; i < 8; ++i) {
            const float wx = sunMoving_.on[i & 1 ? 2 : 0], wy = sunMoving_.on[i & 2 ? 3 : 1], wz = i & 4 ? kTall : 0;
            const float tx = u.sunX[0] * wx + u.sunX[1] * wy + u.sunX[2] * wz + u.sunX[3];
            const float ty = u.sunY[0] * wx + u.sunY[1] * wy + u.sunY[2] * wz + u.sunY[3];
            left = std::min(left, tx);
            top = std::min(top, ty);
            right = std::max(right, tx);
            bottom = std::max(bottom, ty);
        }
        constexpr float kEdge = 8.0f / kSunSide;
        set(u.sunMoves, left - kEdge, top - kEdge, right + kEdge, bottom + kEdge);
    }
    set(u.ambient, view_.ambient[0], view_.ambient[1], view_.ambient[2], 0);
    for (std::size_t i = 0; i < kLamps; ++i) {
        const Slot& s = slots_[i];
        if (!s.on) {
            continue;
        }
        set(u.lampAt[i], s.lamp.x, s.lamp.y, s.lamp.z, s.lamp.strength);
        set(u.lampColour[i], s.lamp.colour[0], s.lamp.colour[1], s.lamp.colour[2], s.lamp.falloff);
        set(u.lampMap[i], s.weight, static_cast<float>(s.still.faces | s.moving.faces << 6), s.lamp.reach, static_cast<float>(s.lamp.row));
        set(u.lampHome[i], s.lamp.homeX + s.lamp.swayX, s.lamp.homeY + s.lamp.swayY, s.lamp.lift, 1 / s.lamp.size);
        set(u.lampSway[i], s.lamp.swayX, s.lamp.swayY, std::hypot(s.lamp.swayX, s.lamp.swayY), 0);
    }
    SDL_PushGPUFragmentUniformData(cmd, 1, &u, sizeof(u));
}

// What the view has, put in the maps.

void View3D::beginShadows(const Frame& f)
{
    shadowsOn_ = false;
    if (depth_) {
        depth_->setShadows(nullptr, nullptr);
    }
    if (store_) {
        store_->setShadows(nullptr);
    }
    shadowWalls_.clear();
    shadowCards_.clear();
    if (!depth_ || !f.shadows || !f.light) {
        if (!sideEye_) {
            letShadowsGo();
            shadowsTried_ = false;
        }
        return;
    }
    if (sideEye_) {
        return; // (a ride's other end: the moment it's seen it goes without)
    }
    if (!shadowMaps_ && !shadowsTried_) {
        shadowsTried_ = true;
        shadowMaps_ = ShadowMaps::create(*depth_);
    }
    shadowsOn_ = shadowMaps_ != nullptr;
}

void View3D::letShadowsGo()
{
    if (shadowMaps_ && store_) {
        shadowMaps_->forget(store_.get());
    }
    if (store_) {
        store_->setShadows(nullptr);
    }
    if (depth_) {
        depth_->setShadows(nullptr, nullptr);
    }
    shadowMaps_.reset();
    sunAt_ = 0;
    letLightGo();
}

void View3D::castCard(const Sprite& s, std::int32_t image, float left, float foot, float top, float up, float x, bool still)
{
    if (shadowsOn_ && s.texture && foot - top > 1) {
        shadowCards_.push_back({&s, image, x, foot, up, left - x, foot - top, still});
    }
}

void View3D::castShadows(const Frame& f)
{
    if (!shadowsOn_) {
        return;
    }
    using Scene = ShadowMaps::Scene;
    ShadowMaps& maps = *shadowMaps_;
    // A thing that keeps to its place and its look goes in the maps that are kept.
    const auto near = [](float ax, float ay, float bx, float by, float reach) {
        const float dx = ax - bx, dy = ay - by;
        return dx * dx + dy * dy < reach * reach;
    };
    const auto keyOf = [&](std::uint64_t& h, const Stand& s) {
        // (By its shape: what only shines differently, a hearth or a generator, throws the same shadow.)
        if (!s.variant->poses.empty()) {
            mix(h, reinterpret_cast<std::uintptr_t>(s.variant));
        }
        const AssetPack::Mesh& mesh = assets_->meshes()[s.variant->mesh];
        mix(h, std::uint64_t{mesh.geometry});
        for (const AssetPack::Submesh& part : mesh.submeshes) {
            mix(h, (std::uint64_t{part.first} << 32) | part.count);
            mix(h, std::uint64_t{part.vertex});
        }
        for (const std::size_t i : {0u, 2u, 3u, 6u, 7u, 9u, 11u}) {
            mix(h, s.place.m[i]);
        }
        mix(h, s.next ? s.phase : 0.0f);
        if (!s.still && s.art->drawFn == DrawFn::Flag) {
            mix(h, static_cast<std::uint64_t>(std::max(f.time, 0.0))); // (it waves: drawn again 30 times a second)
        }
    };
    // Whether a stand stands in this light: not what the light is of.
    constexpr float kHouse = 70; // (what's bigger has room about a lamp)
    const auto stops = [&](const Stand& s, const ShadowMaps::Lamp* lamp) {
        if (s.alpha < 255 || !s.placed) {
            return false;
        }
        if (!lamp) {
            return true;
        }
        const std::uint32_t own = s.live ? LightSource::liveOwner(static_cast<std::uint16_t>(s.seed)) : LightSource::mapOwner(s.seed);
        const float dx = s.place.m[3] - lamp->x, dy = s.place.m[7] - lamp->y;
        if (own == lamp->owner || ((s.art->classes & oc::Light) && dx * dx + dy * dy < 14 * 14)) {
            return false;
        }
        // One it's in (a stove, a hearth) shines out of it.
        const AssetPack::Mesh& mesh = assets_->meshes()[s.variant->mesh];
        const auto& m = s.place.m;
        const float size = std::max(m[2] * m[2] + m[6] * m[6], 1e-6f);
        const float px = -(m[0] * dx + m[4] * dy) / size, pz = -(m[2] * dx + m[6] * dy) / size;
        const bool in = px > mesh.lo[0] && px < mesh.hi[0] && pz > mesh.lo[2] && pz < mesh.hi[2] && lamp->z < m[11] + m[9] * mesh.hi[1];
        return !in || s.reach > kHouse;
    };
    const auto models = [&](Scene& out, const Stand& s, bool far) {
        out.others |= out.puts(s.place.m[3], s.place.m[7], s.reach, -20, ShadowMaps::kTall);
        const AssetPack::Variant& v = *s.variant;
        far = far && v.farMesh != AssetPack::kNone && store_->ready(v.farMesh);
        posesOf(s);
        store_->cast(out.models, far ? v.farMesh : v.mesh, s.place, far ? std::span<const AssetPack::Pose>{} : std::span<const AssetPack::Pose>(standPoses_));
    };
    // A picture's card, square to the light's way (from `dx`, `dy` on the map).
    const auto card = [&](Scene& out, const ShadowCard& c, float dx, float dy) {
        const Sprite& s = *c.sprite;
        float tw = 0, th = 0;
        if (!SDL_GetTextureSize(s.texture, &tw, &th) || tw <= 0 || th <= 0 || s.width <= 0 || s.height <= 0) {
            return;
        }
        const float length = std::max(std::hypot(dx, dy), 1e-3f);
        float ax = -dy / length, ay = dx / length;
        if (ax < 0) {
            ax = -ax;
            ay = -ay;
        }
        out.others |= out.puts(c.x, c.y, std::max(std::abs(c.left), std::abs(c.left + s.width)), c.up - 1, c.up + c.high);
        Scene::Card d;
        d.texture = s.texture;
        d.first = static_cast<std::uint32_t>(out.points.size());
        d.linear = s.hd;
        d.place = {s.rect.x / tw, s.rect.y / th, s.imageWidth() / tw, s.rect.h / th};
        if (c.image >= 0) {
            if (const ShadowInfo& sh = shadowInfo(f, c.image); sh.any) {
                const auto m = depth_->mask(c.image, sh.width, sh.height, sh.mask);
                d.mask = {static_cast<float>(m.x), static_cast<float>(m.y), static_cast<float>(m.w), static_cast<float>(m.h)};
            }
        }
        const float share = std::min(c.high / s.height, 1.0f); // (of the picture: what's over its foot)
        const float high = share * s.height;
        const auto at = [&](float across, float u, float up, float v) {
            const float o = c.left + across;
            return ShadowMaps::Point{c.x + ax * o, c.y + ay * o, up, d.place[0] + d.place[2] * u, d.place[1] + d.place[3] * v};
        };
        const float top = c.up + c.high, low = top - high;
        const ShadowMaps::Point p[4] = {at(0, 0, top, 0), at(s.width, 1, top, 0), at(s.width, 1, low, share), at(0, 0, low, share)};
        out.points.insert(out.points.end(), {p[0], p[1], p[2], p[0], p[2], p[3]});
        out.cards.push_back(d);
    };
    const auto keyOfCard = [](std::uint64_t& h, const ShadowCard& c) {
        mix(h, c.x);
        mix(h, c.y);
        mix(h, c.up);
        if (!c.still) {
            mix(h, reinterpret_cast<std::uintptr_t>(c.sprite));
            mix(h, c.left);
        }
    };
    constexpr float kFarWall = 280, kFarThing = 380; // (view3d_assets.cpp's)
    const bool built = modelsUp();
    // Where a lamp's light is too weak for a figure's shadow to show.
    const auto weak = [&](const ShadowMaps::Lamp& lamp, float px, float py) {
        const float off = std::max(std::hypot(px - lamp.x, py - lamp.y) - 40, 0.0f);
        return lamp.strength / (1 + lamp.falloff * off * off) - 4 < 2;
    };
    // What's round a light, still or moving: its key, or itself into the map's scene. `clock`: the game's frames, for those that move.
    const auto gather = [&](Scene* out, bool still, float x, float y, float reach, const ShadowMaps::Lamp* lamp, double clock) {
        std::uint64_t h = still ? 1 : 2;
        const bool sun = !lamp;
        for (const Stand& s : stands_) {
            if (s.still == still && built && near(s.place.m[3], s.place.m[7], x, y, reach + s.reach) && stops(s, lamp)) {
                out ? models(*out, s, sun && !near(s.place.m[3], s.place.m[7], x, y, kFarThing)) : keyOf(h, s);
            }
        }
        for (const ShadowCard& c : shadowCards_) {
            if (c.still == still && near(c.x, c.y, x, y, reach) && (sun || !near(c.x, c.y, x, y, 10)) && c.sprite->ready()) {
                out ? card(*out, c, sun ? maps.sun().way[0] : c.x - x, sun ? maps.sun().way[1] : c.y - y) : keyOfCard(h, c);
            }
        }
        if (!still) {
            for (const PersonNote& p : people_) {
                if (p.figure < 0 || (lamp && lamp->owner == LightSource::liveOwner(p.netCode)) || !near(p.x, p.y, x, y, reach + 40) || (lamp && weak(*lamp, p.x, p.y)) || figures_->people()[static_cast<std::size_t>(p.figure)].alpha < 1) {
                    continue;
                }
                if (out) {
                    out->people.push_back(static_cast<std::uint32_t>(p.figure));
                    out->peopleFaces.push_back(out->puts(p.x, p.y, 40, -20, 130));
                } else {
                    // (Drawn again as often as the game goes on, at most 30 times a second.)
                    mix(h, (static_cast<std::uint64_t>(std::max(clock, 0.0)) << 16) | p.netCode);
                }
            }
            return h;
        }
        for (const ShadowWall& w : shadowWalls_) {
            const float wx = static_cast<float>(w.wall->x) * kCell + 11.5f, wy = static_cast<float>(w.wall->y) * kCell + 11.5f;
            if (near(wx, wy, x, y, reach + 16)) {
                if (out) {
                    out->others |= out->puts(wx, wy, 24, -10, 200);
                    castWall(out->models, w, sun && !near(wx, wy, x, y, kFarWall));
                } else {
                    mix(h, (std::uint64_t{w.wall->x} << 40) | (std::uint64_t{w.wall->y} << 32) | (std::uint64_t{w.wall->direction} << 24) | w.wall->variant);
                    mix(h, reinterpret_cast<std::uintptr_t>(w.asset) + (wallHigh(*w.asset) ? 1 : 0));
                }
            }
        }
        if (built) {
            for (const AssetPack::Placement* p : placed_) {
                const float size = placementReach(*p);
                if (near(p->x, p->y, x, y, reach + size) && store_->ready(p->mesh)) {
                    if (out) {
                        out->others |= out->puts(p->x, p->y, size, -20, ShadowMaps::kTall);
                        store_->cast(out->models, p->mesh, ModelStore::Matrix::stood(p->x, p->y, 0, p->yaw), {});
                    } else {
                        mix(h, reinterpret_cast<std::uintptr_t>(p));
                    }
                }
            }
        }
        return h;
    };
    // The plain walls and the boxes the pictures of solid things are on: before the cards (Scene::solid).
    const auto boxes = [&](Scene* out, float x, float y, float reach, bool lamp) {
        std::uint64_t h = 3;
        for (const WallLine& l : wallLines_) {
            if (!l.modelled && near((l.ax + l.bx) / 2, (l.ay + l.by) / 2, x, y, reach + 16)) {
                if (out) {
                    out->others |= out->puts((l.ax + l.bx) / 2, (l.ay + l.by) / 2, std::max(std::abs(l.bx - l.ax), std::abs(l.by - l.ay)) / 2 + l.half, 0, l.height);
                    out->box(l.ax, l.ay, l.bx, l.by, l.half, l.height);
                } else {
                    mix(h, l.ax + l.bx * 3);
                    mix(h, l.ay + l.by * 3);
                }
            }
        }
        for (const Caster& c : casters_) {
            const float cx = (c.corners[0].x + c.corners[2].x) / 2, cy = (c.corners[0].y + c.corners[2].y) / 2;
            if (!c.sprite && near(cx, cy, x, y, reach + 30) && !(lamp && near(cx, cy, x, y, 14))) {
                if (out) {
                    const auto middle = [&](int i, int k) {
                        return SDL_FPoint{(c.corners[i].x + c.corners[k].x) / 2, (c.corners[i].y + c.corners[k].y) / 2};
                    };
                    const SDL_FPoint a = middle(0, 3), b = middle(1, 2);
                    out->others |= out->puts(cx, cy, std::hypot(c.corners[0].x - cx, c.corners[0].y - cy), 0, c.height);
                    out->box(a.x, a.y, b.x, b.y, std::hypot(c.corners[0].x - c.corners[3].x, c.corners[0].y - c.corners[3].y) / 2, c.height);
                } else {
                    mix(h, cx);
                    mix(h, cy);
                    mix(h, c.height);
                }
            }
        }
        return h;
    };
    const auto update = [&](Scene& scene, bool still, float x, float y, float reach, const ShadowMaps::Lamp* lamp, std::uint64_t place, double clock) {
        std::uint64_t h = gather(nullptr, still, x, y, reach, lamp, clock);
        if (still) {
            mix(h, boxes(nullptr, x, y, reach, lamp != nullptr));
        }
        mix(h, place);
        if (scene.made && scene.key == h) {
            return;
        }
        scene.key = h;
        scene.made = scene.dirty = true;
        scene.clear();
        scene.from = lamp ? std::optional(std::array{lamp->x, lamp->y, lamp->z}) : std::nullopt;
        scene.clock = still ? -1.0f : static_cast<float>(std::fmod(f.time / 30, static_cast<double>(FirePass::kRound)));
        if (still) {
            boxes(&scene, x, y, reach, lamp != nullptr);
        }
        gather(&scene, still, x, y, reach, lamp, clock);
    };

    // The sun or moon: the 2D view's colours (sun.cpp) and way.
    ShadowMaps::Sun sun;
    if (f.shadows->sun) {
        constexpr float kStep = ShadowMaps::kStep;
        const int stepX = static_cast<int>(std::lround(eyeX_ / kStep)), stepY = static_cast<int>(std::lround(eyeY_ / kStep));
        const auto& open = f.view.openSky();
        const std::uint64_t serial = f.view.openSkySerial();
        const std::uint64_t place = (serial << 32) | (static_cast<std::uint64_t>(stepX) << 16) | static_cast<std::uint64_t>(stepY);
        if (sunPlace_ != place) {
            // Any of the open sky about here?
            sunPlace_ = place;
            sunNear_ = false;
            const int cx = static_cast<int>(static_cast<float>(stepX) * kStep / kCell), cy = static_cast<int>(static_cast<float>(stepY) * kStep / kCell);
            constexpr int kAbout = 34;
            for (int j = std::max(cy - kAbout, 0); j <= std::min(cy + kAbout, 255) && !sunNear_; ++j) {
                for (int i = std::max(cx - kAbout, 0); i <= std::min(cx + kAbout, 255) && !sunNear_; ++i) {
                    sunNear_ = open[static_cast<std::size_t>(j) * 256 + static_cast<std::size_t>(i)] != 0;
                }
            }
        }
        const Rgb ambient = f.light->ambient();
        const float shown = static_cast<float>(std::max({ambient[0], ambient[1], ambient[2]}));
        if (sunNear_ && shown > 0) {
            constexpr std::array<float, 3> kSunny{1.2f, 1.15f, 1.03f}, kShady{0.725f, 0.722f, 0.65f};
            constexpr std::array<float, 3> kMoonlit{1.12f, 1.14f, 1.16f}, kNight{0.554f, 0.544f, 0.509f}, kMoon{0.05f, 0.062f, 0.078f};
            constexpr float kNoMoon = 0.86f;
            const float bright = std::clamp((static_cast<float>(std::ranges::max(f.shadows->map)) - 60) / 60, 0.0f, 1.0f);
            const float day = bright * bright * (3 - 2 * bright);
            const float left = 1 - 0.85f * std::clamp(f.shadows->cover, 0.0f, 1.0f);
            for (std::size_t i = 0; i < 3; ++i) {
                const float own = static_cast<float>(ambient[i]) / 255;
                const float moon = kMoon[i] * (1 - day) * std::min(shown / 25, 1.0f);
                const float full = own * std::lerp(kMoonlit[i], kSunny[i], day);
                const float shade = full * (1 - std::lerp(kNight[i], kShady[i], day)) + moon * (1 - kNoMoon);
                sun.lit[i] = (full + moon - shade) * left;
                sun.less[i] = (own - shade) * left;
            }
            sun.shines = true;
            constexpr float kX = 0.97f * 1.3f, kY = 0.243f * 1.3f;
            const float length = std::sqrt(kX * kX + kY * kY + 1);
            sun.way = {kX / length, kY / length, 1 / length};
            maps.setOpen(open, serial);
            maps.setSun(sun);
            const float x = static_cast<float>(stepX) * kStep, y = static_cast<float>(stepY) * kStep;
            // (What's still, looked over now and then: a map's models come in one by one.)
            const std::uint64_t now = SDL_GetTicks();
            if (!maps.sunStill().made || sunAt_ != place || now - sunLookedMs_ > 300) {
                sunLookedMs_ = now;
                if (sunAt_ != place) {
                    sunAt_ = place;
                    maps.placeSun(x, y);
                }
                update(maps.sunStill(), true, x, y, 700, nullptr, place, f.time);
            }
            update(maps.sunMoving(), false, x, y, 560, nullptr, place, f.time);
        }
    }
    maps.setSun(sun);

    // The lamps: none of a creature's or an item's own glow, nor a spell's many. From above, all in view.
    const float lampsFar = std::lerp(ShadowMaps::kFar, std::hypot(seenRight_ - seenLeft_, seenBottom_ - seenTop_) / 2 + 200, above());
    shadowLamps_.clear();
    f.light->eachLight([&](const auto& l) {
        if (l.anti || l.coned || l.shadowless || l.glow || l.item || l.chained || l.row == 0 || l.numerator <= 4.5f || l.whole < 1) {
            return;
        }
        ShadowMaps::Lamp lamp;
        const float dx = l.stillX - eyeX_, dy = l.stillY - eyeY_;
        lamp.distance = std::hypot(dx, dy);
        if (lamp.distance >= lampsFar) {
            return;
        }
        constexpr float kFalloff = 961.0f * 66.0f / 65536.0f; // (lighting.cpp's)
        lamp.x = lamp.homeX = l.stillX;
        lamp.y = lamp.homeY = l.stillY;
        lamp.swayX = l.x - l.stillX;
        lamp.swayY = l.y - l.stillY;
        lamp.z = std::max(l.height, 8.0f);
        lamp.strength = l.numerator;
        lamp.falloff = kFalloff / (l.whole * l.whole);
        // (In first person.) Beside the view or behind it, with less and less of its light in it: it gives way to one that's seen.
        const float beside = (std::abs(dy * cos_ - dx * sin_) - (dx * cos_ + dy * sin_)) * 0.7071f * (1 - above());
        const float gone = std::clamp(beside / std::sqrt((l.numerator / 4 - 1) / lamp.falloff) * 2 - 1, 0.0f, 1.0f);
        lamp.distance = std::lerp(lamp.distance, std::max(lampsFar, lamp.distance), gone);
        if (gone >= 1) {
            return;
        }
        lamp.colour = {static_cast<float>(l.color[0]) / 255, static_cast<float>(l.color[1]) / 255, static_cast<float>(l.color[2]) / 255};
        lamp.owner = l.owner;
        lamp.lift = l.lift;
        lamp.size = l.whole;
        lamp.row = l.row;
        shadowLamps_.push_back(lamp);
    });
    maps.pick(shadowLamps_, lampsFar);
    ++shadowFrame_;
    // (In a fight with many moving lights: so many maps a frame, by turns. A lamp waiting for its turn keeps the place its
    // maps were drawn from.)
    constexpr int kDraws = 2;
    int drawn = 0;
    for (std::uint32_t turn = 0; turn < ShadowMaps::kLamps; ++turn) {
        const std::uint32_t at = (shadowFrame_ + turn) % ShadowMaps::kLamps;
        ShadowMaps::Slot& slot = maps.slots()[at];
        if (!slot.on) {
            continue;
        }
        const bool waits = drawn >= kDraws;
        ShadowMaps::Lamp& lamp = slot.lamp;
        slot.reach = std::max(slot.reach, std::clamp(std::ceil(std::sqrt((35.0f / 4 - 1) / lamp.falloff) / 40) * 40, 80.0f, 400.0f));
        lamp.reach = slot.reach;
        // One in a wall or at its foot is moved out of it, to the side it's on.
        for (const WallLine& l : wallLines_) {
            const float ex = l.bx - l.ax, ey = l.by - l.ay;
            const float length = std::max(std::hypot(ex, ey), 1e-3f);
            const float u = ((lamp.x - l.ax) * ex + (lamp.y - l.ay) * ey) / (length * length);
            const float nx = -ey / length, ny = ex / length;
            const float side = nx * (lamp.x - l.ax) + ny * (lamp.y - l.ay);
            const float clear = l.half + 7;
            if (u > -0.1f && u < 1.1f && std::abs(side) < clear) {
                const float by = (side < 0 ? -clear : clear) - side;
                lamp.x += nx * by;
                lamp.y += ny * by;
                break;
            }
        }
        // (One that stirs by no more than this keeps its maps.)
        const float kStirs = waits ? 24.0f : 2.0f;
        if (slot.still.from && near(lamp.x, lamp.y, (*slot.still.from)[0], (*slot.still.from)[1], kStirs) && std::abs(lamp.z - (*slot.still.from)[2]) < kStirs) {
            std::tie(lamp.x, lamp.y, lamp.z) = std::tuple_cat(*slot.still.from);
        }
        std::uint64_t place = 0;
        mix(place, lamp.x);
        mix(place, lamp.y);
        mix(place, lamp.z);
        mix(place, lamp.reach);
        // (What's still by one that is: each lamp's looked over every fourth frame.)
        const bool moved = !slot.still.made || slot.place != place;
        if (moved || (!waits && (shadowFrame_ + at) % 4 == 0)) {
            slot.place = place;
            update(slot.still, true, lamp.x, lamp.y, lamp.reach, &lamp, place, f.time);
        }
        // (Not all in one frame, and the far ones half as often.)
        const double part = static_cast<double>(at) / ShadowMaps::kLamps;
        if (!waits || moved || !slot.moving.made) {
            update(slot.moving, false, lamp.x, lamp.y, lamp.reach, &lamp, place, lamp.distance < 170 ? f.time + part : f.time / 2 + part);
        }
        drawn += (slot.still.dirty ? 1 : 0) + (slot.moving.dirty && !slot.moving.empty() ? 1 : 0);
    }

    ShadowMaps::View view;
    view.eyeX = camX_;
    view.eyeY = camY_;
    view.eyeZ = eyeZ_;
    view.cos = cos_;
    view.sin = sin_;
    view.across = focal_ / (static_cast<float>(viewW_) / 2);
    view.yDepth = 1 - 2 * horizon_ / static_cast<float>(viewH_);
    view.yUp = 2 * focal_ / static_cast<float>(viewH_);
    view.deep = f.shadows->deep;
    const Rgb ambient = f.light->ambient();
    view.ambient = {static_cast<float>(ambient[0]) / 255, static_cast<float>(ambient[1]) / 255, static_cast<float>(ambient[2]) / 255};
    view.sum = f.light->summed();
    view.floorX = floorLeft_;
    view.floorY = floorTop_;
    view.floorWide = floorLit().x;
    view.floorHigh = floorLit().y;
    view.rows = f.light->shadowTable();
    view.ways = f.shadows->relief ? lightWays_ : nullptr;
    view.relief = kRelief;
    view.hot = f.light->hot();
    maps.setView(view);
    depth_->setShadows(shadowMaps_.get(), built ? store_.get() : nullptr);
    if (store_) {
        store_->setShadows(built ? shadowMaps_.get() : nullptr);
    }
}

// NOXSDL_VIEW3D_DEBUG's line: the lamps with shadows, and how many maps the frames drew.
void View3D::logShadows()
{
    if (!shadowMaps_) {
        return;
    }
    std::string lamps;
    for (const ShadowMaps::Slot& s : shadowMaps_->slots()) {
        if (s.on) {
            char text[128];
            std::snprintf(text, sizeof text, "; a lamp at %.0f, %.0f, %.0f up, %.0f off, reaching %.0f, by %.2f", s.lamp.homeX, s.lamp.homeY, s.lamp.z,
                          s.lamp.distance, s.lamp.reach, s.weight);
            lamps += text;
        }
    }
    const ShadowMaps::Stats n = std::exchange(shadowMaps_->stats, {});
    SDL_Log("view3d: shadow maps drawn: the sun's %d and %d moving, lamps' %d and %d moving%s%s", n.sunStill, n.sunMoving, n.lampStill, n.lampMoving,
            shadowMaps_->sun().shines ? "; the sun shines" : "", lamps.c_str());
}

} // namespace noxsdl

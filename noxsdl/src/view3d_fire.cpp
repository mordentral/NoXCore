// The 3D view's flames (view3d_fire.hpp): the pass that draws them, and which there are in a frame.
#include "view3d_fire.hpp"

#include "lighting.hpp"
#include "view3d.hpp"
#include "view3d_gpu.hpp"
#include "view3d_shadows.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace noxsdl {

namespace {

// Particles a flame: these at the most, and all at once from far off. The vertex shader's sparks and smoke come on top.
constexpr float kMost = 22, kFew = 10, kLeast = 6;
constexpr std::uint32_t kExtra = 11;

} // namespace

std::unique_ptr<FirePass> FirePass::create(DepthPass& pass)
{
    SDL_GPUDevice* const device = pass.device();
    std::unique_ptr<FirePass> out(new FirePass);
    out->device_ = device;
    SDL_GPUShader* const vertex = shadowShader(device, ShaderId::view3d_fire_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader* const fragment = shadowShader(device, ShaderId::view3d_fire, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
    if (vertex && fragment && pass.depthReadable()) {
        const SDL_GPUVertexBufferDescription buffer{0, sizeof(Flame), SDL_GPU_VERTEXINPUTRATE_INSTANCE, 0};
        const auto at = [](Uint32 location, std::size_t offset) {
            return SDL_GPUVertexAttribute{location, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, static_cast<Uint32>(offset)};
        };
        const SDL_GPUVertexAttribute attributes[5] = {at(0, offsetof(Flame, x)), at(1, offsetof(Flame, height)), at(2, offsetof(Flame, core)),
                                                      at(3, offsetof(Flame, body)), at(4, offsetof(Flame, tip))};
        // Its colour is there by its own share already (what it covers and what it adds are two things).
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
        info.vertex_input_state = {&buffer, 1, attributes, 5};
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.target_info.color_target_descriptions = both;
        info.target_info.num_color_targets = 2;
        out->pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &info);
        SDL_GPUSamplerCreateInfo sampler{};
        sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        out->nearest_ = SDL_CreateGPUSampler(device, &sampler);
    }
    for (SDL_GPUShader* s : {vertex, fragment}) {
        if (s) {
            SDL_ReleaseGPUShader(device, s);
        }
    }
    if (!out->pipeline_ || !out->nearest_) {
        SDL_Log("view3d: flames stay pictures: %s", SDL_GetError());
        return nullptr;
    }
    return out;
}

FirePass::~FirePass()
{
    if (pipeline_) {
        SDL_ReleaseGPUGraphicsPipeline(device_, pipeline_);
    }
    if (nearest_) {
        SDL_ReleaseGPUSampler(device_, nearest_);
    }
    if (buffer_) {
        SDL_ReleaseGPUBuffer(device_, buffer_);
    }
    if (transfer_) {
        SDL_ReleaseGPUTransferBuffer(device_, transfer_);
    }
}

void FirePass::begin(const ModelStore::View& view, double seconds, float fogged)
{
    view_ = view;
    clock_ = static_cast<float>(seconds - std::floor(seconds / kRound) * kRound);
    fogged_ = fogged;
    flames_.clear();
    particles_ = 0;
}

void FirePass::add(Flame flame, float distance, float focal)
{
    const float pixels = flame.height * focal / std::max(distance, 1.0f);
    flame.particles = std::clamp(kLeast + pixels / 5, kLeast, kMost);
    flame.depth = distance;
    flames_.push_back(flame);
}

bool FirePass::ensureBuffer(std::uint32_t bytes)
{
    if (bytes <= bytes_) {
        return true;
    }
    if (buffer_) {
        SDL_ReleaseGPUBuffer(device_, buffer_);
    }
    if (transfer_) {
        SDL_ReleaseGPUTransferBuffer(device_, transfer_);
    }
    there_.clear();
    bytes_ = std::max<std::uint32_t>(bytes * 2, 256 * sizeof(Flame));
    const SDL_GPUBufferCreateInfo b{SDL_GPU_BUFFERUSAGE_VERTEX, bytes_, 0};
    buffer_ = SDL_CreateGPUBuffer(device_, &b);
    const SDL_GPUTransferBufferCreateInfo t{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, bytes_, 0};
    transfer_ = SDL_CreateGPUTransferBuffer(device_, &t);
    if (!buffer_ || !transfer_) {
        bytes_ = 0;
        return false;
    }
    return true;
}

void FirePass::upload(SDL_GPUCommandBuffer* cmd)
{
    if (flames_.empty()) {
        return;
    }
    // Far to near, so those with few particles come first (nearly: a candle has fewer than a hearth beside it).
    std::ranges::sort(flames_, [](const Flame& a, const Flame& b) { return a.depth > b.depth; });
    far_ = 0;
    while (far_ < flames_.size() && flames_[far_].particles <= kFew) {
        ++far_;
    }
    particles_ = 0;
    for (const Flame& f : flames_) {
        particles_ += static_cast<std::uint32_t>(std::ceil(f.particles));
    }
    const auto bytes = static_cast<std::uint32_t>(flames_.size() * sizeof(Flame));
    if (there_.size() == flames_.size() && std::memcmp(there_.data(), flames_.data(), bytes) == 0) {
        return;
    }
    if (!ensureBuffer(bytes)) {
        flames_.clear();
        return;
    }
    void* const mapped = SDL_MapGPUTransferBuffer(device_, transfer_, true);
    SDL_GPUCopyPass* const copy = mapped ? SDL_BeginGPUCopyPass(cmd) : nullptr;
    if (!copy) {
        flames_.clear();
        there_.clear();
        return;
    }
    std::memcpy(mapped, flames_.data(), bytes);
    SDL_UnmapGPUTransferBuffer(device_, transfer_);
    const SDL_GPUTransferBufferLocation from{transfer_, 0};
    const SDL_GPUBufferRegion to{buffer_, 0, bytes};
    SDL_UploadToGPUBuffer(copy, &from, &to, true);
    SDL_EndGPUCopyPass(copy);
    there_.assign(flames_.begin(), flames_.end());
}

void FirePass::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTexture* depth, const std::array<float, 2>& range)
{
    SDL_BindGPUGraphicsPipeline(pass, pipeline_);
    const SDL_GPUBufferBinding binding{buffer_, 0};
    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
    const SDL_GPUTextureSamplerBinding world{depth, nearest_};
    SDL_BindGPUFragmentSamplers(pass, 0, &world, 1);
    const float numbers[8] = {view_.zDepth, view_.zNear, clock_, 0, range[0], 1 / (range[1] - range[0]), 0, 0};
    SDL_PushGPUFragmentUniformData(cmd, 0, numbers, sizeof(numbers));
    const auto part = [&](std::uint32_t first, std::uint32_t count, std::uint32_t particles) {
        if (count == 0) {
            return;
        }
        const float params[16] = {view_.eyeX, view_.eyeY, view_.eyeZ, clock_,
                                  view_.cos, view_.sin, view_.across, view_.yDepth,
                                  view_.yUp, view_.zDepth, view_.zNear, view_.fogEnd,
                                  view_.fogLength, static_cast<float>(particles), fogged_, 0};
        SDL_PushGPUVertexUniformData(cmd, 0, params, sizeof(params));
        SDL_DrawGPUPrimitives(pass, particles * 6, count, 0, first);
    };
    part(0, far_, static_cast<std::uint32_t>(kFew));
    part(far_, count() - far_, static_cast<std::uint32_t>(kMost) + kExtra);
}

// How high each light burns just now, by whose it is: its brightness this frame over what that has been lately, eased,
// so a flame flickers with its own light.
void View3D::stirFires(const Frame& f)
{
    if (!f.light || f.time == firesAt_) {
        return;
    }
    const float frames = std::clamp(static_cast<float>(f.time - firesAt_), 0.0f, 30.0f);
    const bool again = f.time < firesAt_ || f.time - firesAt_ > 90; // (another map's, or out of view for long)
    firesAt_ = f.time;
    const float lately = 1 - std::exp(-frames / 25), now = 1 - std::exp(-frames / 2.5f);
    if (again) {
        fireStirs_.clear();
    }
    f.light->eachLight([&](const auto& l) {
        if (l.owner == 0 || l.whole < 1 || l.anti) {
            return;
        }
        const auto [it, fresh] = fireStirs_.try_emplace(l.owner, FireStir{l.whole, 1.0f});
        if (!fresh) {
            it->second.lately += (l.whole - it->second.lately) * lately;
            it->second.now += (l.whole / it->second.lately - it->second.now) * now;
        }
    });
}

void View3D::addFire(const AssetPack::Flame& look, std::uint32_t owner, std::uint32_t seed, float x, float y, float z, float width, float height)
{
    constexpr float kStirs = 1.4f; // (the light's an eighth up and down at the most)
    if (!inSight(x, y, std::max(width, height)) || hidden(x, y, width, z + height)) {
        return;
    }
    FirePass::Flame flame;
    flame.x = x;
    flame.y = y;
    flame.z = z;
    flame.width = width;
    flame.height = height;
    // (By its place on the map too: no two in step.)
    const float own = static_cast<float>(seed % 1009) * 0.6180340f + x * 0.137f + y * 0.0931f + z * 0.311f;
    flame.own = own - std::floor(own);
    if (const auto it = fireStirs_.find(owner); it != fireStirs_.end()) {
        flame.stir = std::clamp(1 + (it->second.now - 1) * kStirs, 0.75f, 1.25f);
    }
    // (`pale`: how much of its grey is taken out, as the pictures' see-through edges have what was behind them.)
    const auto colour = [](const std::array<std::uint8_t, 3>& c, bool more, float pale) {
        const auto most = static_cast<float>(std::max({c[0], c[1], c[2]})), grey = static_cast<float>(std::min({c[0], c[1], c[2]})) * pale;
        const auto part = [&](std::uint8_t v) { return most > grey ? (static_cast<float>(v) - grey) * most / (most - grey) / 255 : 0; };
        return std::array<float, 4>{part(c[0]), part(c[1]), part(c[2]), more ? 1.0f : 0.0f};
    };
    flame.core = colour(look.core, look.flags & AssetPack::Flame::Smokes, 0.2f);
    flame.body = colour(look.body, look.flags & AssetPack::Flame::Sparks, 0.8f);
    flame.tip = colour(look.tip, look.flags & AssetPack::Flame::Faint, 0.8f);
    fires_->add(flame, top_ > 0 ? toCam(x, y, 0).depth : std::hypot(x - eyeX_, y - eyeY_), focal_);
}

// The flames of a thing with a model, on it.
void View3D::addFires(const Stand& stand, const ModelStore::Matrix& at)
{
    if (!fires_) {
        return;
    }
    const AssetPack::Flame& look = flameOf(*stand.art);
    const std::uint32_t owner = stand.live ? LightSource::liveOwner(static_cast<std::uint16_t>(stand.seed)) : LightSource::mapOwner(stand.seed);
    const auto& m = at.m;
    const float size = stand.variant->size;
    // (Seen from above, a wall torch's flame comes out at its cup's rim: the foot is deep in the cup, which hides it from the side.)
    const float rim = (stand.thing->flags & AssetPack::Hung) ? 0.35f * above() : 0;
    for (const AssetPack::Fire& fire : stand.variant->fires) {
        addFire(look, owner, stand.seed, m[0] * fire.x + m[1] * fire.y + m[2] * fire.z + m[3], m[4] * fire.x + m[5] * fire.y + m[6] * fire.z + m[7],
                m[8] * fire.x + m[9] * fire.y + m[10] * fire.z + m[11] + rim * fire.height * size, fire.width * size, fire.height * size);
    }
}

// The flame a thing's is the same as, by name: a cleansing flame's is a plain one's, and burning powder's a small one.
static std::string_view sameFlame(std::string_view name)
{
    if (name.ends_with("Cleanse")) {
        name.remove_suffix(7);
    }
    return name == "BlackPowderBurning" ? "SmallFlame" : name;
}

const AssetPack::Flame& View3D::flameOf(const TypeArt& art)
{
    static const AssetPack::Flame plain; // (a pack that doesn't say)
    const auto it = flameOf_.find(&art);
    const AssetPack::Flame* const look = it != flameOf_.end() ? it->second : flameOf_.emplace(&art, assets_->flame(sameFlame(art.name))).first->second;
    return look ? *look : plain;
}

// One of the game's flames, that stand on the ground by themselves (or in a bowl of a building's). False: not one, or
// it has to stay a picture.
bool View3D::addFreeFire(const TypeArt& art, float x, float y, float z, std::uint32_t owner, std::uint32_t seed)
{
    if (!fires_ || !modelsUp()) {
        return false;
    }
    const AssetPack::Flame& look = flameOf(art);
    if (!(look.flags & AssetPack::Flame::Free)) {
        return false;
    }
    const Over on = overThing(x, y);
    // (Its picture's middle is so high; its foot's about half its height under that, but not in the floor.)
    const float foot = std::max(art.z - look.height / 2 - 1, 0.0f);
    addFire(look, owner, seed, x + on.x, y + on.y, z + foot + on.up, look.width, look.height);
    return true;
}

} // namespace noxsdl

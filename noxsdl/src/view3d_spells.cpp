// The 3D view's spells (view3d_spells.hpp): the pass that draws them, and which there are in a frame.
#include "view3d_spells.hpp"

#include "effects.hpp"
#include "lighting.hpp"
#include "view3d.hpp"
#include "view3d_gpu.hpp"
#include "view3d_shadows.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace noxsdl {

std::unique_ptr<SpellPass> SpellPass::create(DepthPass& pass)
{
    if (!pass.depthReadable()) {
        return nullptr;
    }
    SDL_GPUDevice* const device = pass.device();
    std::unique_ptr<SpellPass> out(new SpellPass);
    out->device_ = device;
    SDL_GPUShader* const vertex = shadowShader(device, ShaderId::view3d_spell_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader* const fragment = shadowShader(device, ShaderId::view3d_spell, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
    if (vertex && fragment) {
        const SDL_GPUVertexBufferDescription buffer{0, sizeof(One), SDL_GPU_VERTEXINPUTRATE_INSTANCE, 0};
        const auto at = [](Uint32 location, std::size_t offset) {
            return SDL_GPUVertexAttribute{location, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, static_cast<Uint32>(offset)};
        };
        const SDL_GPUVertexAttribute attributes[4] = {at(0, offsetof(One, x)), at(1, offsetof(One, age)), at(2, offsetof(One, light)), at(3, offsetof(One, way))};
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
        info.vertex_input_state = {&buffer, 1, attributes, 4};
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
        SDL_Log("view3d: spells stay pictures: %s", SDL_GetError());
        return nullptr;
    }
    return out;
}

SpellPass::~SpellPass()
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

void SpellPass::begin(const ModelStore::View& view, double seconds, float fogged)
{
    view_ = view;
    clock_ = static_cast<float>(seconds - std::floor(seconds / kRound) * kRound);
    fogged_ = fogged;
    ones_.clear();
}

void SpellPass::add(const looks::Look& look, One one)
{
    one.size *= look.size;
    one.way[3] = std::hypot(one.x - view_.eyeX, one.y - view_.eyeY);
    for (std::uint8_t i = 0; i < look.layers; ++i) {
        one.layer = static_cast<float>(look.first + i);
        ones_.push_back(one);
    }
}

bool SpellPass::ensureBuffer(std::uint32_t bytes)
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
    bytes_ = std::max<std::uint32_t>(bytes * 2, 128 * sizeof(One));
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

void SpellPass::upload(SDL_GPUCommandBuffer* cmd)
{
    if (ones_.empty()) {
        return;
    }
    // Far to near; of those as far off (one thing's), each layer over the one before it.
    std::ranges::stable_sort(ones_, [](const One& a, const One& b) { return a.way[3] > b.way[3]; });
    const auto bytes = static_cast<std::uint32_t>(ones_.size() * sizeof(One));
    void* const mapped = ensureBuffer(bytes) ? SDL_MapGPUTransferBuffer(device_, transfer_, true) : nullptr;
    SDL_GPUCopyPass* const copy = mapped ? SDL_BeginGPUCopyPass(cmd) : nullptr;
    if (!copy) {
        ones_.clear();
        return;
    }
    std::memcpy(mapped, ones_.data(), bytes);
    SDL_UnmapGPUTransferBuffer(device_, transfer_);
    const SDL_GPUTransferBufferLocation from{transfer_, 0};
    const SDL_GPUBufferRegion to{buffer_, 0, bytes};
    SDL_UploadToGPUBuffer(copy, &from, &to, true);
    SDL_EndGPUCopyPass(copy);
}

void SpellPass::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTexture* depth, const std::array<float, 2>& range) const
{
    SDL_BindGPUGraphicsPipeline(pass, pipeline_);
    const SDL_GPUBufferBinding binding{buffer_, 0};
    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
    const SDL_GPUTextureSamplerBinding world{depth, nearest_};
    SDL_BindGPUFragmentSamplers(pass, 0, &world, 1);
    const float span = range[1] - range[0];
    const float numbers[4] = {range[0] + view_.zDepth * span, view_.zNear * span, clock_, 0};
    SDL_PushGPUFragmentUniformData(cmd, 0, numbers, sizeof(numbers));
    struct {
        float view[16];
        looks::Layer layer;
    } u{{view_.eyeX, view_.eyeY, view_.eyeZ, clock_, view_.cos, view_.sin, view_.across, view_.yDepth, view_.yUp, view_.zDepth, view_.zNear, fogged_,
         view_.fogEnd, view_.fogLength, 0, 0},
        {}};
    static_assert(sizeof(u) == 48 * sizeof(float));
    // (Those after each other that are alike in one draw.)
    for (std::size_t i = 0; i < ones_.size();) {
        std::size_t end = i + 1;
        while (end < ones_.size() && ones_[end].layer == ones_[i].layer) {
            ++end;
        }
        u.layer = looks::all()[static_cast<std::size_t>(ones_[i].layer)];
        SDL_PushGPUVertexUniformData(cmd, 0, &u, sizeof(u));
        SDL_DrawGPUPrimitives(pass, static_cast<Uint32>(u.layer.many) * 6, static_cast<Uint32>(end - i), 0, static_cast<Uint32>(i));
        i = end;
    }
}

// Which there are.

namespace {

/// The way a thing with this direction faces (GridDirection's nine, the middle one none).
std::array<float, 4> wayOf(std::uint8_t direction)
{
    constexpr float k = 0.70710678f;
    constexpr std::array<std::array<float, 4>, 9> kWays{{{-k, -k}, {0, -1}, {k, -k}, {-1, 0}, {0, 0}, {1, 0}, {-k, k}, {0, 1}, {k, k}}};
    return kWays[std::min<std::size_t>(direction, 8)];
}

/// The way a shield's thing is named for.
std::array<float, 4> namedWay(std::string_view name)
{
    const std::string_view way = name.substr(name.rfind("Shield") + 6);
    constexpr std::array<std::string_view, 9> kNames{"NW", "N", "NE", "W", "", "E", "SW", "S", "SE"};
    const auto it = std::ranges::find(kNames, way);
    return wayOf(static_cast<std::uint8_t>(it != kNames.end() ? it - kNames.begin() : 4));
}

} // namespace

const looks::Look* View3D::spellLook(const TypeArt& art)
{
    if (!spellsOn_) {
        return nullptr;
    }
    const auto it = spellLooks_.find(&art);
    return it != spellLooks_.end() ? it->second : spellLooks_.emplace(&art, looks::of(art.name)).first->second;
}

// One of them at a place on the map, `z` over it. `age`: 0-1 of its picture's frames. False: it's none.
bool View3D::addSpell(const Frame& f, const TypeArt& art, float x, float y, float z, float age, std::uint32_t seed, float much,
                      const std::array<float, 4>& way, float size)
{
    const looks::Look* const look = spellLook(art);
    if (!look) {
        return false;
    }
    if (much <= 0 || !inSight(x, y, 60) || hidden(x, y, 40, z + 100)) {
        return true;
    }
    const Over on = overThing(x, y);
    SpellPass::One one;
    one.x = x + on.x;
    one.y = y + on.y;
    one.z = on.up + z + (look->grounded ? 0.0f : art.z);
    one.size = size;
    one.age = std::clamp(age, 0.0f, 1.0f);
    const float own = static_cast<float>(seed % 1009) * 0.6180340f + (look->looped ? 0.0f : x * 0.137f + y * 0.0931f);
    one.own = own - std::floor(own);
    one.much = much;
    if (above_ <= 0 && !outside_ && !look->looped) {
        // A blow struck on ourselves bursts at our own eyes: the small ones not there, a blast thinner.
        const float least = look->name == "FireBoom" ? 0.2f : 0.0f;
        one.much *= std::max(std::clamp((std::hypot(one.x - eyeX_, one.y - eyeY_) - 24) / 44, 0.0f, 1.0f), least);
    }
    if (look->lit && f.light) {
        const Rgb l = f.light->sample(x, y);
        one.light = {static_cast<float>(l[0]) / 255, static_cast<float>(l[1]) / 255, static_cast<float>(l[2]) / 255, 0};
    }
    if (look->name == "StormCloud") {
        // (It lights up for a moment, half through its round of 32 frames, one a game frame or two.)
        const double at = std::fmod(f.time / 2 + seed % 32, 32.0);
        if (at >= 14 && at < 18) {
            const auto flash = static_cast<float>(1 - std::abs(at - 16) / 2);
            for (std::size_t i = 0; i < 3; ++i) {
                one.light[i] = std::lerp(one.light[i], std::array{6.5f, 8.0f, 11.0f}[i], flash);
            }
        }
    }
    one.way = way;
    if (look->name == "Meteor" || look->name == "FireSprite") { // (their fire goes up)
        one.way = {0, 0, -1, 0};
    }
    spells_->add(*look, one);
    return true;
}

// Those the effects run: blasts, puffs, shields struck.
void View3D::addSpells(const Frame& f)
{
    const Effects& fx = *f.effects;
    if (spellsOn_) {
        for (const auto& a : fx.animations_) {
            if (!a.art || !spellLook(*a.art) || a.art->draw.animations.empty()) {
                continue;
            }
            float x = a.x, y = a.y, z = a.z;
            if (a.follow != 0 && fx.anchors_) {
                if (const auto on = fx.anchors_->find(a.follow); on != fx.anchors_->end()) {
                    if (!outside_ && std::hypot(on->second.x - mapX_, on->second.y - mapY_) < 12) {
                        continue; // (on ourselves: we're the eye)
                    }
                    x = on->second.x;
                    y = on->second.y;
                    z += on->second.z;
                }
            }
            if (unseen(x, y)) {
                continue;
            }
            const auto& pictures = a.art->draw.animations.front();
            const double length = static_cast<double>(pictures.frames.size()) * (pictures.frameDelay + 1);
            const double gone = std::max(fx.time_ - a.start, 0.0) / std::max(length, 1.0);
            Pose pose;
            pose.time = fx.time_;
            pose.animStart = a.start;
            const auto fades = fadeAlpha(*a.art, pose);
            // (A shield struck comes and goes.)
            const bool shield = a.art->name.find("Shield") != std::string::npos;
            const float much = fades ? static_cast<float>(*fades) / 255 : shield ? 0.35f + 0.65f * std::sin(std::min(static_cast<float>(gone), 1.0f) * 3.14159f) : 1.0f;
            addSpell(f, *a.art, x, y, z, static_cast<float>(fades ? std::fmod(gone, 1.0) : gone), a.seed, much, shield ? namedWay(a.art->name) : std::array<float, 4>{}, a.scale);
        }
    }
    // A creature being called: sparks where it comes, and round there.
    if (const TypeArt* const spark = fx.summons_.empty() || !spellsOn_ ? nullptr : fx.art_.get("SummonEffect"); spark && !spark->draw.animations.empty()) {
        const double frames = static_cast<double>(spark->draw.animations.front().frames.size()), each = spark->draw.animations.front().frameDelay + 1;
        for (const auto& m : fx.summons_) {
            const auto x = static_cast<float>(m.x), y = static_cast<float>(m.y);
            if (unseen(x, y)) {
                continue;
            }
            for (int i = -1; i < 26; ++i) {
                const float w = static_cast<float>(i) * 10 / 128 * 3.14159265f, out = i < 0 ? 0.0f : 32.0f;
                const double at = (fx.time_ + m.seed + std::max(i, 0)) / each;
                addSpell(f, *spark, x + std::cos(w) * out, y + std::sin(w) * out, 3, static_cast<float>(std::fmod(at, frames) / frames), static_cast<std::uint32_t>(m.seed + i));
            }
        }
    }
    const float t = fx.stepBlend();
    const auto intensity = [](int i) { return static_cast<float>(std::min(i, 255)) / 255.0f; };
    // A vortex's orbs, circling up: a glow, a dot and a line back to where it was.
    for (const auto& o : fx.vortexOrbs_) {
        const auto at = [&](float angle) {
            const float w = angle / 128 * 3.14159265f;
            return SDL_FPoint{static_cast<float>(o.cx) + std::cos(w) * static_cast<float>(o.radius), static_cast<float>(o.cy) + std::sin(w) * static_cast<float>(o.radius)};
        };
        const float angle = static_cast<float>(o.angle) + static_cast<float>(o.step) * t, z = static_cast<float>(o.z) + t;
        const SDL_FPoint p = at(angle), was = at(angle - 2 * static_cast<float>(o.step));
        addParticle(p.x, p.y, z, 7, {200, 200, 200, 255}, intensity(5 << 5), 0);
        addParticle(p.x, p.y, z, 1.5f, {255, 255, 255, 255}, 1, 1);
        addRibbon(p.x, p.y, z, was.x, was.y, z - 2, 0.5f, {255, 255, 255, 255}, 1);
    }
    // The rain of a level gained.
    for (const auto& o : fx.rainOrbs_) {
        const SDL_Color c = o.blue ? SDL_Color{0, 0, 255, 255} : SDL_Color{200, 200, 200, 255};
        const auto x = static_cast<float>(o.x), y = static_cast<float>(o.y);
        const float dz = static_cast<float>(o.z - o.prevZ), z = static_cast<float>(o.prevZ) + dz * t;
        addParticle(x, y, z, static_cast<float>(o.size + 4), c, intensity(5 << 5), 0);
        addParticle(x, y, z, std::max(0.75f, static_cast<float>(o.size) / 6), {255, 255, 255, 255}, 1, 1);
        addRibbon(x, y, z, x, y, z - dz, 0.5f, c, 1);
    }
    // The bubbles that rise off what's enchanted or poisoned.
    for (const auto& b : fx.bubbles_) {
        const auto x = static_cast<float>(b.x), y = static_cast<float>(b.y);
        const float z = static_cast<float>(b.prevZ) + static_cast<float>(b.z - b.prevZ) * t;
        addParticle(x, y, z, static_cast<float>(b.size + 4), b.palette.glow, intensity((b.size + 3) << 5), 0);
        addParticle(x, y, z, std::max(0.75f, static_cast<float>(b.size >> 1) * 0.5f), b.palette.core, 1, 1);
    }
    // A sentry's ray: on the ground faintly, and at its globe's height.
    for (const auto& s : fx.sentryRays_) {
        const auto ax = static_cast<float>(s.x1), ay = static_cast<float>(s.y1), bx = static_cast<float>(s.x2), by = static_cast<float>(s.y2);
        addRibbon(ax, ay, 1, bx, by, 1, 1, {100, 40, 100, 255}, 0.5f);
        addRibbon(ax, ay, 22, bx, by, 22, 3, {255, 0, 255, 255}, 0.55f);
        addRibbon(ax, ay, 22, bx, by, 22, 0.8f, {255, 200, 255, 255}, 1);
    }
    if (!fx.anchors_) {
        return;
    }
    // A harpoon's rope, from the hand to it.
    for (const auto& r : fx.rays_) {
        if (r.kind != Effects::Ray::Kind::HarpoonRope) {
            continue;
        }
        const auto from = fx.anchors_->find(r.netCode1), to = fx.anchors_->find(r.netCode2);
        if (from != fx.anchors_->end() && to != fx.anchors_->end()) {
            constexpr float kHand = 28;
            for (const auto& [wide, c] : {std::pair{1.5f, SDL_Color{0x18, 0x10, 0, 255}}, std::pair{0.7f, SDL_Color{0x90, 0x68, 0x40, 255}}}) {
                addRibbon(from->second.x, from->second.y, from->second.z + kHand, to->second.x, to->second.y, to->second.z + 8, wide, c, 1, false);
            }
        }
    }
    // A spider's spit.
    for (const auto& [netCode, d] : fx.drawableFx_) {
        const auto a = fx.anchors_->find(netCode);
        const TypeArt* const art = a != fx.anchors_->end() ? fx.art_.get(a->second.typeId) : nullptr;
        if (art && art->drawFn == DrawFn::SpiderSpit) {
            const float z = std::max(art->z + a->second.z, 20.0f);
            addRibbon(a->second.x, a->second.y, z, d.fromX, d.fromY, z, 1.5f, {0x73, 0x73, 0x73, 255}, 1, false);
            addRibbon(a->second.x, a->second.y, z, d.fromX, d.fromY, z, 0.6f, {255, 255, 255, 255}, 1, false);
        }
    }
}

// What fills the arch of an exit's model (its node "Portal", which the pack has as a still picture): a field, before that.
void View3D::addField(const Stand& stand, const ModelStore::Matrix& at)
{
    constexpr float kMiddle = 40.5f; // (the opening's: from 3 to 78 up)
    const std::string_view name = stand.art->name;
    if (!fieldsOn_ || !name.starts_with("Gauntlet")) {
        return;
    }
    // (None while it's shut: it shows its other animation's pictures then.)
    if (const auto& runs = stand.art->draw.animations; runs.size() > 1 && stand.image) {
        const auto& open = runs.front().frames;
        if (std::ranges::none_of(open, [&](const auto& i) { return i.index == stand.image->index && i.name == stand.image->name; })) {
            return;
        }
    }
    const looks::Look* const look = looks::of(name.starts_with("GauntletWarpExit") ? "GauntletWarpExit" : name.starts_with("GauntletExit") ? "GauntletExit" : "");
    if (!look) {
        return;
    }
    const auto& m = at.m;
    SpellPass::One one;
    one.x = m[1] * kMiddle + m[3];
    one.y = m[5] * kMiddle + m[7];
    one.z = m[9] * kMiddle + m[11];
    one.size = stand.variant->size;
    one.own = static_cast<float>(stand.seed % 97) / 97;
    const float length = std::max(std::hypot(m[2], m[6]), 1e-4f);
    one.way = {m[2] / length, m[6] / length, 0, 0};
    spells_->add(*look, one);
}

// Something the server sends, or the map has, that's one of them, or a flame the pack has under another name. False: a picture.
bool View3D::addLiveSpell(const Frame& f, const MapView::SceneSprite& e)
{
    const TypeArt& art = *e.sightArt;
    if (const looks::Look* const look = spellLook(art); !look) {
        return false;
    }
    if (f.effects) {
        // (The effects' own are drawn already: addSpells.)
        const auto& own = f.effects->animations_;
        if (std::ranges::any_of(own, [&](const auto& a) { return e.drawnImage == &a.drawn; })) {
            return true;
        }
        // (A summons' sparks, but not the ghost of who's called, which goes by the same thing.)
        if (std::ranges::any_of(f.effects->summons_, [&](const auto& m) { return e.drawnImage == &m.drawn; })) {
            return e.sprite->width <= 26;
        }
    }
    std::array<float, 4> way{};
    std::uint32_t seed = e.sightKey;
    if (f.client) {
        const auto& drawables = f.client->world().drawables();
        const auto netCode = static_cast<std::uint16_t>(e.sightKey);
        if (const auto it = drawables.find(netCode); it != drawables.end()) {
            way = art.name.find("Shield") != std::string::npos ? namedWay(art.name) : wayOf(it->second.direction);
        }
        seed = netCode;
    }
    return addSpell(f, art, e.lightX, e.lightY, e.sightZ, ageOf(f, art, e.image), seed, static_cast<float>(alphaOf(e)) / 255, way);
}

// How far through its pictures a thing is that shows this one.
float View3D::ageOf(const Frame& f, const TypeArt& art, std::int32_t image)
{
    if (image < 0 || art.draw.animations.empty() || spellLook(art)->looped) {
        return 0;
    }
    const auto& frames = art.draw.animations.front().frames;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        if (f.sprites.indexOf(frames[i]) == image) {
            return (static_cast<float>(i) + 0.5f) / static_cast<float>(frames.size());
        }
    }
    return 0;
}

void View3D::beginSpells(const Frame& f)
{
    if (!depth_) {
        return;
    }
    depth_->setSpells(nullptr);
    spellsOn_ = fieldsOn_ = false;
    if (!modelsUp()) {
        return;
    }
    if (!spellsTried_) {
        spellsTried_ = true;
        spells_ = SpellPass::create(*depth_);
    }
    if (spells_) {
        spells_->begin(viewNumbers(f), f.time / 30, fog::hides(f.air.haze, above()));
        depth_->setSpells(spells_.get());
        spellsOn_ = !flat(); // (from above the spells are the 2D view's pictures)
        fieldsOn_ = true;
    }
}

} // namespace noxsdl

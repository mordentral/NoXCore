#include "relief.hpp"

#include "draw_once.hpp"
#include "gpu_shaders.hpp"
#include "render_target.hpp"
#include "sprite_cache.hpp"
#include "thing_art.hpp"

#include "noxcore/things/object_class.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>
#include <utility>

namespace noxsdl {

namespace {

constexpr float kFoot = 2.0f; // how much a light on the floor (lava) lights a wall's foot more than its top
/// How strong coloured light's own colour is.
constexpr float kTint = 1.0f;

/// The ways are smooth: a third of the screen's size does.
constexpr int kWayDivisor = 3;
constexpr float kCell = 23; // a wall's cell, world units
constexpr float kLitFrom = 9; // a wall's lit from this far out of it (relief_shape.hlsli's kOut)
/// How much of a creature's glow comes from above.
constexpr float kGlowAbove = 0.25f;
/// How strong it is, for what stands, for walls, for the floor and for what lies on it.
constexpr std::array<float, 4> kStrength{1.5f, 1.15f, 1.1f, 1.0f};
/// How much of the light on an edge is put on it whatever it's like, so that what's black stands out from the dark too.
/// (The rest shows its own colours, brighter.)
constexpr float kPlainEdge = 0.3f;
constexpr float kOff = 0.5f; // relief.frag.hlsl's, in the corners' packed numbers

/// Whether two things' boxes meet, or as good as.
bool meet(const Relief::Stand& a, const Relief::Stand& b)
{
    constexpr float kGap = 3;
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    return std::abs(dx + dy) / std::numbers::sqrt2_v<float> <= a.halfWide + b.halfWide + kGap &&
           std::abs(dy - dx) / std::numbers::sqrt2_v<float> <= a.halfHigh + b.halfHigh + kGap;
}

} // namespace

Relief::Relief(SDL_Renderer* renderer, GpuShaders& shaders)
    : device_(SDL_GetGPURendererDevice(renderer))
    , shader_(shaders.make("relief", ShaderId::relief, 6, 1))
    , wayShader_(shaders.make("light_way", ShaderId::light_way, 2, 1))
    , whoShader_(shaders.make("relief_who", ShaderId::relief_who, 1, 0))
    , edgeShader_(shaders.make("relief_edge", ShaderId::relief_edge, 4, 1))
    , shineShader_(shaders.make("shine", ShaderId::shine, 8, 1))
{
    SDL_GPUSamplerCreateInfo sampler{};
    sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_NEAREST;
    tableSampler_ = device_ ? SDL_CreateGPUSampler(device_, &sampler) : nullptr;
    sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_LINEAR;
    sampler_ = device_ ? SDL_CreateGPUSampler(device_, &sampler) : nullptr;
    // (What coloured light and lava are drawn with, now and not when they first come into view: shine's shader takes
    // the longest of all.)
    drawOnce(renderer, wayShader_, sampler_, 1);
    drawOnce(renderer, whoShader_, sampler_, 0);
    drawOnce(renderer, shineShader_, sampler_, 7);
}

Relief::~Relief()
{
    for (SDL_GPURenderState* state : {state_, wayState_, whoState_, edgeState_, shineState_}) {
        SDL_DestroyGPURenderState(state);
    }
    for (SDL_GPUSampler* sampler : {sampler_, tableSampler_}) {
        if (sampler) {
            SDL_ReleaseGPUSampler(device_, sampler);
        }
    }
    for (SDL_Texture* t : {ways_[0], ways_[1], ways_[2], target_, who_, molten_, dyed_}) {
        if (t) {
            SDL_DestroyTexture(t);
        }
    }
}

std::pair<Relief::Stand, std::optional<Relief::Stand>> Relief::wallStand(int x, int y, std::size_t dir)
{
    const float left = static_cast<float>(x) * kCell;
    const float top = static_cast<float>(y) * kCell;
    const Stand rising{Kind::Rising, left, top + kCell, -1};
    const Stand falling{Kind::Falling, left, top, 1};
    switch (dir) {
    case 0: case 3: case 5: case 10: case 11: case 14:
        return {rising, std::nullopt};
    case 1: case 4: case 6: case 8: case 12: case 13:
        return {falling, std::nullopt};
    case 7:
        return {falling, rising};
    default:
        return {rising, falling};
    }
}

Relief::Stand Relief::standOf(const TypeArt* art, float x, float y, std::uint8_t doorAngle, bool lying)
{
    if (!art) {
        return {};
    }
    if (art->classes & nox::things::ObjectClass::Door) {
        const SDL_Point leaf = doorLeaf(doorAngle);
        if (std::abs(leaf.x) > 4) {
            // (The same line through the wall's cell its middle is in, not the hinge: it's lit as at its middle.)
            const float slope = static_cast<float>(leaf.y) / static_cast<float>(leaf.x);
            const float cell = std::floor((x + static_cast<float>(leaf.x) / 2) / kCell) * kCell;
            return {slope < -0.4f ? Kind::Rising : slope > 0.4f ? Kind::Falling : Kind::Facing, cell, y + (cell - x) * slope, slope};
        }
    }
    if (art->hanging) {
        // (Flat on its wall. A torch there is a light itself.)
        return {art->classes & (nox::things::ObjectClass::Light | nox::things::ObjectClass::Fire) ? Kind::Flat : Kind::Hangs, x, y};
    }
    Stand stand{lying || art->below ? Kind::Lies : Kind::Stands, x, y};
    if (art->extentBox && (art->classes & nox::things::ObjectClass::Immobile)) {
        stand.halfWide = art->extentWidth / 2;
        stand.halfHigh = art->extentHeight / 2;
    }
    return stand;
}

void Relief::begin()
{
    drawn_.clear();
    things_.clear();
    boxes_.clear();
    lava_.clear();
    pieces_ = false;
    floor_ = {};
}

void Relief::lava(float x, float y)
{
    lava_.push_back({x, y});
}

std::uint32_t Relief::firstPiece(std::uint32_t thing)
{
    while (things_[thing].partOf != thing) {
        thing = things_[thing].partOf = things_[things_[thing].partOf].partOf;
    }
    return thing;
}

void Relief::floor(SDL_Texture* texture, const SDL_FRect& src, const SDL_FRect& dst)
{
    floor_ = {texture, src, dst};
}

void Relief::add(const Sprite& sprite, const SDL_FRect& src, const SDL_FRect& dst, Rgb light, std::uint8_t alpha, const Stand& stand)
{
    if (alpha == 0) {
        return;
    }
    // (A thing's pictures come one after another.)
    if (stand.kind == Kind::Stands && (drawn_.empty() || drawn_.back().stand != stand)) {
        const auto thing = static_cast<std::uint32_t>(things_.size());
        things_.push_back({stand, thing});
        if (stand.halfWide > 0 && stand.halfHigh > 0) {
            for (const std::uint32_t other : boxes_) {
                if (meet(things_[other].stand, stand)) {
                    const std::uint32_t first = firstPiece(other);
                    things_[firstPiece(thing)].partOf = first;
                    things_[first].pieces = pieces_ = true;
                }
            }
            boxes_.push_back(thing);
        }
    }
    const auto bright = static_cast<std::uint8_t>((light[0] * 30 + light[1] * 59 + light[2] * 11) / 100);
    const auto thing = stand.kind == Kind::Stands ? static_cast<std::uint32_t>(things_.size() - 1) : 0;
    drawn_.push_back({&sprite, src, dst, static_cast<float>(alpha) / 255, bright, thing, stand});
}

void Relief::add(const Sprite& sprite, const SDL_FRect& src, const SDL_FRect& dst, Rgb light, std::uint8_t alpha, const Stand& left,
                 const Stand& right, float split, const Camera& camera)
{
    const float at = std::clamp((split - camera.left()) * camera.zoom, dst.x, dst.x + dst.w) - dst.x;
    const float part = dst.w > 0 ? at / dst.w : 0;
    if (part > 0) {
        add(sprite, {src.x, src.y, src.w * part, src.h}, {dst.x, dst.y, at, dst.h}, light, alpha, left);
    }
    if (part < 1) {
        add(sprite, {src.x + src.w * part, src.y, src.w * (1 - part), src.h}, {dst.x + at, dst.y, dst.w - at, dst.h}, light, alpha, right);
    }
}

bool Relief::targets(SDL_Renderer* renderer, const Camera& camera, const BounceLight* bounce)
{
    const std::uint64_t bounced = bounce ? bounce->made() : 0;
    const auto makeState = [&] {
        const std::array<SDL_Texture*, 5> textures{ways_[0], ways_[1], ways_[2], bounced ? bounce->light() : ways_[0], who_};
        std::array<SDL_GPUTextureSamplerBinding, 5> bindings{};
        for (std::size_t i = 0; i < bindings.size(); ++i) {
            bindings[i] = {gpuTexture(textures[i]), sampler_};
            if (!bindings[i].texture) {
                return false;
            }
        }
        SDL_GPURenderStateCreateInfo create{};
        create.fragment_shader = shader_;
        create.num_sampler_bindings = static_cast<Sint32>(bindings.size());
        create.sampler_bindings = bindings.data();
        SDL_DestroyGPURenderState(state_);
        state_ = SDL_CreateGPURenderState(renderer, &create);
        bounced_ = bounced;
        return state_ != nullptr;
    };
    if (state_ && edgeState_ && whoState_ && width_ == camera.viewWidth && height_ == camera.viewHeight) {
        return bounced_ == bounced || makeState();
    }
    for (SDL_GPURenderState** state : {&state_, &whoState_, &edgeState_, &shineState_}) {
        SDL_DestroyGPURenderState(*state);
        *state = nullptr;
    }
    width_ = camera.viewWidth;
    height_ = camera.viewHeight;
    if (!shader_ || !whoShader_ || !edgeShader_ || !sampler_) {
        return false;
    }
    std::array<SDL_GPUTextureSamplerBinding, 3> bindings{};
    for (std::size_t i = 0; i < ways_.size(); ++i) {
        if (!renderTarget(renderer, ways_[i], (width_ + kWayDivisor - 1) / kWayDivisor, (height_ + kWayDivisor - 1) / kWayDivisor, true)) {
            return false;
        }
        bindings[i] = {gpuTexture(ways_[i]), sampler_};
        if (!bindings[i].texture) {
            return false;
        }
    }
    if (!renderTarget(renderer, target_, width_, height_, true) || !renderTarget(renderer, who_, width_, height_, false) ||
        !renderTarget(renderer, molten_, ways_[0]->w, ways_[0]->h, false) || !renderTarget(renderer, dyed_, width_, height_, false)) {
        return false;
    }
    moltenBare_ = false;
    SDL_GPURenderStateCreateInfo create{};
    create.fragment_shader = edgeShader_;
    create.num_sampler_bindings = static_cast<Sint32>(bindings.size());
    create.sampler_bindings = bindings.data();
    edgeState_ = SDL_CreateGPURenderState(renderer, &create);
    SDL_GPURenderStateCreateInfo plain{};
    plain.fragment_shader = whoShader_;
    whoState_ = SDL_CreateGPURenderState(renderer, &plain);
    return makeState() && edgeState_ && whoState_;
}

// Where the light comes from, into ways_.
bool Relief::ways(SDL_Renderer* renderer, const Camera& camera, LightMap& light)
{
    if (!wayState_ || wayTable_ != light.shadowTableMade()) {
        SDL_DestroyGPURenderState(wayState_);
        wayTable_ = light.shadowTableMade();
        const SDL_GPUTextureSamplerBinding binding{gpuTexture(light.shadowTable()), tableSampler_};
        SDL_GPURenderStateCreateInfo create{};
        create.fragment_shader = wayShader_;
        create.num_sampler_bindings = 1;
        create.sampler_bindings = &binding;
        wayState_ = wayShader_ && binding.texture && tableSampler_ ? SDL_CreateGPURenderState(renderer, &create) : nullptr;
        if (!wayState_) {
            return false;
        }
    }
    Camera small = camera;
    small.zoom = camera.zoom / kWayDivisor;
    // (The same place in the middle: a view that isn't a whole number of thirds is a little over it.)
    small.viewWidth = (width_ + kWayDivisor - 1) / kWayDivisor;
    small.viewHeight = (height_ + kWayDivisor - 1) / kWayDivisor;
    small.x = camera.left() + static_cast<float>(small.viewWidth) / (2 * small.zoom);
    small.y = camera.top() + static_cast<float>(small.viewHeight) / (2 * small.zoom);
    small_ = small;
    for (std::size_t i = 0; i < ways_.size(); ++i) {
        SDL_SetRenderTarget(renderer, ways_[i]);
        SDL_SetRenderDrawColorFloat(renderer, 0, 0, 0, 0);
        SDL_RenderClear(renderer);
        clip(renderer, kWayDivisor);
        const float which[4] = {static_cast<float>(i), 0, 0, 0};
        SDL_SetGPURenderStateFragmentUniforms(wayState_, 0, which, sizeof(which));
        light.drawWays(renderer, small, wayState_, false);
        light.drawSunWay(renderer, small, static_cast<int>(i));
        if (i == 0) {
            // (What the game gives creatures to show them in the dark is no lamp: it comes from all round, or each
            // villager would light the benches near them from their side.)
            const float glow[4] = {0, kGlowAbove, 0, 0};
            SDL_SetGPURenderStateFragmentUniforms(wayState_, 0, glow, sizeof(glow));
            light.drawWays(renderer, small, wayState_, true);
        }
        SDL_SetRenderClipRect(renderer, nullptr);
    }
    return true;
}

void Relief::quad(const Camera& camera, float tw, float th, const SDL_FRect& whole, const SDL_FRect& from, const SDL_FRect& dst, const Drawn& drawn, bool who)
{
    if (!(tw > 0 && th > 0 && whole.w > 0 && whole.h > 0)) {
        return;
    }
    // Each corner has where it is in the picture (0-1) with the picture's size in its whole part, or which thing it's of;
    // how high over the floor it is; and what the picture's of with its alpha (relief.frag.hlsl, relief_who.frag.hlsl).
    // (The whole parts are even numbers, and what's added is kept off their ends: a corner's rounding changes none.)
    const Stand& stand = drawn.stand;
    const bool wall = stand.kind >= Kind::Rising && stand.kind != Kind::Hangs;
    const float extra = (wall ? std::max(std::floor(stand.x / kCell + 0.5f), 0.0f) : static_cast<float>(drawn.light)) +
                        (!who && drawn.sprite && drawn.sprite->tint ? 256.0f : 0.0f);
    const bool stands = stand.kind == Kind::Stands;
    const std::uint32_t first = stands ? firstPiece(drawn.thing) : 0;
    const bool piece = !who && (stands ? things_[first].pieces : stand.embers); // (a wall's: that it has embers)
    const float what = 2 * (static_cast<float>(stand.kind) + (piece ? 8.0f : 0.0f) + 16 * extra) + kOff + drawn.alpha;
    const float number = stands ? static_cast<float>(first % 255 + 1) / 255 : 0; // (0 is nothing that stands)
    const float wide = 2 * std::round(whole.w) + kOff;
    const float tall = 2 * std::round(whole.h) + kOff;
    const auto corner = [&](float u, float v) {
        const float x = dst.x + dst.w * u;
        const float y = dst.y + dst.h * v;
        const float tx = from.x + from.w * u;
        const float ty = from.y + from.h * v;
        const float worldX = camera.left() + x / camera.zoom;
        const float worldY = camera.top() + y / camera.zoom;
        const float high = stand.y + (worldX - stand.x) * stand.slope - worldY;
        const SDL_FColor place{wide + (tx - whole.x) / whole.w, tall + (ty - whole.y) / whole.h, high, what};
        const SDL_FColor thing{number, 0, high, what};
        return SDL_Vertex{{x, y}, who ? thing : place, {tx / tw, ty / th}};
    };
    const int at = static_cast<int>(vertices_.size());
    vertices_.insert(vertices_.end(), {corner(0, 0), corner(1, 0), corner(1, 1), corner(0, 1)});
    indices_.insert(indices_.end(), {at, at + 1, at + 2, at, at + 2, at + 3});
}

// The scene's pictures again, in its order, for relief or for which thing is where.
void Relief::pictures(SDL_Renderer* renderer, const Camera& camera, SDL_GPURenderState* state, Part part)
{
    const bool who = state == whoState_;
    SDL_SetGPURenderState(renderer, state);
    // (Those that come one after another from the same page in one go.)
    SDL_Texture* page = nullptr;
    float tw = 0;
    float th = 0;
    const auto drawPage = [&] {
        if (!vertices_.empty()) {
            SDL_ScaleMode scale = SDL_SCALEMODE_LINEAR;
            SDL_BlendMode blend = SDL_BLENDMODE_BLEND;
            SDL_GetTextureScaleMode(page, &scale);
            SDL_GetTextureBlendMode(page, &blend);
            SDL_SetTextureScaleMode(page, SDL_SCALEMODE_LINEAR);
            SDL_SetTextureBlendMode(page, who ? SDL_BLENDMODE_NONE : SDL_BLENDMODE_BLEND);
            SDL_RenderGeometry(renderer, page, vertices_.data(), static_cast<int>(vertices_.size()), indices_.data(), static_cast<int>(indices_.size()));
            SDL_SetTextureScaleMode(page, scale);
            SDL_SetTextureBlendMode(page, blend);
        }
        vertices_.clear();
        indices_.clear();
    };
    const auto put = [&](SDL_Texture* texture, const SDL_FRect& whole, const SDL_FRect& from, const SDL_FRect& dst, const Drawn& drawn) {
        if (texture != page) {
            drawPage();
            page = texture;
            if (!SDL_GetTextureSize(page, &tw, &th)) {
                tw = th = 0;
            }
        }
        quad(camera, tw, th, whole, from, dst, drawn, who);
    };
    if (floor_.texture && !who && part != Part::Things) {
        Drawn drawn;
        drawn.stand.kind = Kind::Floor;
        put(floor_.texture, floor_.src, floor_.src, floor_.dst, drawn);
    }
    const SDL_FRect area{static_cast<float>(area_.x), static_cast<float>(area_.y), static_cast<float>(area_.w), static_cast<float>(area_.h)};
    for (const Drawn& d : part == Part::Floor ? std::span<const Drawn>() : std::span<const Drawn>(drawn_)) {
        if ((whole_ || SDL_HasRectIntersectionFloat(&d.dst, &area)) && d.sprite->ready()) {
            const SpritePart picture = spritePart(renderer, *d.sprite, d.src, d.dst);
            put(picture.texture, picture.whole, picture.from, d.dst, d);
        }
    }
    drawPage();
    SDL_SetGPURenderState(renderer, nullptr);
}

SDL_Rect Relief::shining(const Camera& camera, const LightMap& light) const
{
    const SDL_FRect view{0, 0, static_cast<float>(camera.viewWidth), static_cast<float>(camera.viewHeight)};
    SDL_FRect all{};
    const auto also = [&](const SDL_FRect& r) {
        SDL_FRect in;
        if (SDL_GetRectIntersectionFloat(&r, &view, &in)) {
            all = all.w > 0 ? [&] { SDL_FRect both; SDL_GetRectUnionFloat(&all, &in, &both); return both; }() : in;
        }
    };
    const auto onScreen = [&](float x, float y, float w, float h, float out) {
        return SDL_FRect{(x - out - camera.left()) * camera.zoom, (y - out - camera.top()) * camera.zoom, (w + 2 * out) * camera.zoom, (h + 2 * out) * camera.zoom};
    };
    SDL_FRect lit{};
    if (const SDL_FRect world = light.colouredIn(camera); world.w > 0) {
        lit = onScreen(world.x, world.y, world.w, world.h, kLitFrom);
        also(lit);
    }
    for (const Drawn& d : drawn_) {
        // (What stands is lit as the floor at its foot is, all the way up.)
        if (d.stand.embers || (lit.w > 0 && d.stand.kind != Kind::Flat && d.stand.kind != Kind::Lies && SDL_HasRectIntersectionFloat(&d.dst, &lit))) {
            also(d.dst);
        }
    }
    for (const SDL_FPoint& t : lava_) {
        also(onScreen(t.x, t.y, 2 * kCell, 2 * kCell, 2 * kCell)); // (and its edges, on the tiles beside it)
    }
    if (!(all.w > 0)) {
        return {};
    }
    const int x = static_cast<int>(std::floor(all.x)), y = static_cast<int>(std::floor(all.y));
    return {x, y, static_cast<int>(std::ceil(all.x + all.w)) - x, static_cast<int>(std::ceil(all.y + all.h)) - y};
}

void Relief::clip(SDL_Renderer* renderer, int divisor) const
{
    if (whole_) {
        return;
    }
    // (A pixel more all round, for what's looked up between two.)
    const int x = area_.x / divisor - 1, y = area_.y / divisor - 1;
    const SDL_Rect r{x, y, (area_.x + area_.w + divisor - 1) / divisor + 1 - x, (area_.y + area_.h + divisor - 1) / divisor + 1 - y};
    SDL_SetRenderClipRect(renderer, divisor == 1 ? &area_ : &r);
}

void Relief::draw(SDL_Renderer* renderer, const Camera& camera, LightMap& light, const BounceLight* bounce, SDL_Texture* seen, SpriteCache& sprites)
{
    if ((drawn_.empty() && !floor_.texture) || !light.shadowed()) {
        return;
    }
    area_ = shining(camera, light);
    if ((!shapes_ && area_.w <= 0) || !targets(renderer, camera, bounce)) {
        return;
    }
    whole_ = shapes_;
    SDL_Texture* previous = SDL_GetRenderTarget(renderer);
    if (!ways(renderer, camera, light)) {
        SDL_SetRenderTarget(renderer, previous);
        return;
    }
    const Rgb ambient = light.ambient();
    const std::array<float, 3> own{static_cast<float>(ambient[0]) / 255, static_cast<float>(ambient[1]) / 255, static_cast<float>(ambient[2]) / 255};
    const float wide = static_cast<float>(ways_[0]->w * kWayDivisor) / camera.zoom;
    const float high = static_cast<float>(ways_[0]->h * kWayDivisor) / camera.zoom;
    const SDL_FRect given = bounced_ ? bounce->world() : SDL_FRect{0, 0, 0, 0};
    const float shapes[20] = {camera.left(), camera.top(), wide, high, own[0], own[1], own[2], camera.zoom, kStrength[0], kStrength[1], kStrength[2], kStrength[3],
                              given.x, given.y, given.w, given.h, kFoot, 0, 0, 0};
    const float edges[8] = {wide, high, 0, 0, own[0], own[1], own[2], camera.zoom};
    SDL_SetGPURenderStateFragmentUniforms(state_, 0, shapes, sizeof(shapes));
    SDL_SetGPURenderStateFragmentUniforms(edgeState_, 0, edges, sizeof(edges));
    // (Which thing is where first: the pieces of one are rounded as one. Without the edges only they look at it.)
    if (shapes_ || pieces_) {
        SDL_SetRenderTarget(renderer, who_);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
        SDL_RenderClear(renderer);
        clip(renderer);
        pictures(renderer, camera, whoState_);
        SDL_SetRenderClipRect(renderer, nullptr);
    }
    if (!shapes_) {
        shine(renderer, camera, light, previous, seen, sprites);
        return;
    }
    SDL_SetRenderTarget(renderer, target_);
    SDL_SetRenderDrawColorFloat(renderer, 0.5f, 0.5f, 0.5f, 1); // (as it is: the scene is multiplied by twice this)
    SDL_RenderClear(renderer);
    pictures(renderer, camera, state_);
    SDL_SetRenderTarget(renderer, previous);
    drawOver(renderer, target_, twiceMultiplied());
    // The edges, worked out once and put on twice: as light on the thing's own colours, and a little as it is (screened,
    // as the bloom is: what's bright already takes little of it).
    SDL_SetRenderTarget(renderer, target_);
    SDL_SetGPURenderState(renderer, edgeState_);
    drawOver(renderer, who_, SDL_BLENDMODE_NONE);
    SDL_SetGPURenderState(renderer, nullptr);
    SDL_SetRenderTarget(renderer, previous);
    static const SDL_BlendMode lit = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_DST_COLOR, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
                                                                SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
    drawOver(renderer, target_, lit);
    SDL_SetTextureColorModFloat(target_, kPlainEdge, kPlainEdge, kPlainEdge);
    drawOver(renderer, target_, screened());
    SDL_SetTextureColorModFloat(target_, 1, 1, 1);
    if (area_.w > 0) {
        shine(renderer, camera, light, previous, seen, sprites);
    }
}

void Relief::shine(SDL_Renderer* renderer, const Camera& camera, LightMap& light, SDL_Texture* scene, SDL_Texture* seen, SpriteCache& sprites)
{
    whole_ = false;
    const bool molten = !lava_.empty() || std::ranges::any_of(drawn_, [](const Drawn& d) { return d.stand.embers; });
    SDL_GPUTexture* const sum = gpuTexture(light.summed());
    if (shineShader_ && sum && (!shineState_ || shineSum_ != sum)) {
        const std::array<SDL_Texture*, 7> textures{ways_[0], ways_[1], ways_[2], molten_, who_, light.summed(), dyed_};
        std::array<SDL_GPUTextureSamplerBinding, 7> bindings{};
        for (std::size_t i = 0; i < bindings.size(); ++i) {
            bindings[i] = {gpuTexture(textures[i]), sampler_};
        }
        SDL_GPURenderStateCreateInfo create{};
        create.fragment_shader = shineShader_;
        create.num_sampler_bindings = static_cast<Sint32>(bindings.size());
        create.sampler_bindings = bindings.data();
        SDL_DestroyGPURenderState(shineState_);
        shineState_ = SDL_CreateGPURenderState(renderer, &create);
        shineSum_ = sum;
    }
    if (!shineState_ || !sum) {
        SDL_SetRenderTarget(renderer, scene);
        return;
    }
    if (!lava_.empty() || !moltenBare_) {
        moltenBare_ = lava_.empty();
        SDL_SetRenderTarget(renderer, molten_);
        SDL_SetRenderDrawColorFloat(renderer, 0, 0, 0, 0);
        SDL_RenderClear(renderer);
        vertices_.clear();
        indices_.clear();
        constexpr float kHalf = 23; // half a tile's diamond
        for (const SDL_FPoint& t : lava_) {
            const float x = (t.x + kHalf - small_.left()) * small_.zoom;
            const float y = (t.y + kHalf - small_.top()) * small_.zoom;
            const float r = kHalf * small_.zoom;
            const int first = static_cast<int>(vertices_.size());
            for (const SDL_FPoint& p : {SDL_FPoint{x, y - r}, SDL_FPoint{x + r, y}, SDL_FPoint{x, y + r}, SDL_FPoint{x - r, y}}) {
                vertices_.push_back({p, {1, 0, 0, 1}, {0, 0}});
            }
            for (const int i : {0, 1, 2, 0, 2, 3}) {
                indices_.push_back(first + i);
            }
        }
        if (!indices_.empty()) {
            SDL_RenderGeometry(renderer, nullptr, vertices_.data(), static_cast<int>(vertices_.size()), indices_.data(), static_cast<int>(indices_.size()));
        }
        vertices_.clear();
        indices_.clear();
    }
    bool dyed = false; // (nothing looks at it where there's none)
    const SDL_FRect area{static_cast<float>(area_.x), static_cast<float>(area_.y), static_cast<float>(area_.w), static_cast<float>(area_.h)};
    for (const Drawn& d : drawn_) {
        if (d.sprite->tint && d.stand.kind != Kind::Flat && SDL_HasRectIntersectionFloat(&d.dst, &area)) {
            if (!std::exchange(dyed, true)) {
                SDL_SetRenderTarget(renderer, dyed_);
                SDL_SetRenderDrawColorFloat(renderer, 0, 0, 0, 0);
                SDL_RenderClear(renderer);
            }
            SDL_SetTextureAlphaModFloat(d.sprite->texture, d.alpha);
            sprites.render(*d.sprite, &d.src, d.dst);
            SDL_SetTextureAlphaModFloat(d.sprite->texture, 1);
        }
    }
    const Rgb ambient = light.ambient();
    const float how[12] = {camera.left(), camera.top(), static_cast<float>(ways_[0]->w * kWayDivisor) / camera.zoom, static_cast<float>(ways_[0]->h * kWayDivisor) / camera.zoom,
                           static_cast<float>(ambient[0]) / 255, static_cast<float>(ambient[1]) / 255, static_cast<float>(ambient[2]) / 255, camera.zoom,
                           kTint, molten ? 1.0f : 0.0f, 0, 0};
    SDL_SetGPURenderStateFragmentUniforms(shineState_, 0, how, sizeof(how));
    SDL_SetRenderTarget(renderer, target_);
    SDL_SetRenderDrawColorFloat(renderer, 0, 0, 0, 1);
    SDL_RenderClear(renderer);
    clip(renderer);
    // The floor's first, and none of it where the floor isn't seen: what's added would show in the dark.
    pictures(renderer, camera, shineState_, Part::Floor);
    if (seen) {
        drawOver(renderer, seen, SDL_BLENDMODE_MUL);
    }
    pictures(renderer, camera, shineState_, Part::Things);
    SDL_SetRenderClipRect(renderer, nullptr);
    SDL_SetRenderTarget(renderer, scene);
    SDL_Rect before{};
    const bool clipped = SDL_RenderClipEnabled(renderer) && SDL_GetRenderClipRect(renderer, &before);
    SDL_Rect in = area_;
    if (!clipped || SDL_GetRectIntersection(&area_, &before, &in)) {
        SDL_SetRenderClipRect(renderer, &in);
        drawOver(renderer, target_, screened());
        SDL_SetRenderClipRect(renderer, clipped ? &before : nullptr);
    }
}

} // namespace noxsdl

// The 3D view from above (view3d.hpp): the 2D view's own camera, so what's drawn, where, and what goes over what are the
// 2D view's too. Its sorted scene (MapView::sortScene, with the line of sight and Fade Objects) says all of that; what has
// a model is drawn as it, the rest as its picture, each in its place in the order (DepthPass::Place).
#include "view3d.hpp"
#include "view3d_above.hpp"
#include "view3d_laps.hpp"

#include "draw_scale.hpp"
#include "wall_slot.hpp"

#include "noxcore/things/object_class.hpp"
#include "noxcore/video/image_pack.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

namespace {

namespace oc = nox::things::ObjectClass;

constexpr float kCell = 23;
constexpr float kEffectNear = 24; // a picture that isn't a thing's (an enchantment's) goes over the figure it's on: so much nearer

SDL_BlendMode composed(SDL_BlendFactor from, SDL_BlendFactor to)
{
    return SDL_ComposeCustomBlendMode(from, to, SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
}

} // namespace

// The scene as the 2D view sorts it: with the sight, the fades and the walls in front.
void View3D::sortAbove(const Frame& f)
{
    f.view.sortScene(f.camera, f.sprites, f.extra, f.liveCodes, f.sight);
    f.view.sceneSorted_ = false; // (a 2D frame after this one sorts its own)
    aboveGroups_ = scene::groups(std::span<const MapView::SceneItem>(f.view.sceneItems_), [](const MapView::SceneItem& i) { return i.sortY; });
    aboveStood_.assign(f.view.sceneItems_.size(), 0);
}

void View3D::gatherAbove(const Frame& f)
{
    const auto& items = f.view.sceneItems_;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        const auto alphaOf = [&](std::uint8_t own) { return item.alpha >= 0 ? static_cast<std::uint8_t>(item.alpha) : own; };
        Stand s;
        FrameBlend blend;
        const AssetPack::Thing* thing = nullptr;
        if (const auto* o = item.object) {
            if (!o->art || o->plate || !o->layers.empty() || (o->art->classes & (oc::Monster | oc::Player))) {
                continue;
            }
            thing = assetOf(*o->art);
            s.image = thing ? mapObjectImage(*o->art, o->extent, o->doorAngle, o->frame, o->enabled, o->xStatus, o->xStatusSince, f.time, &blend) : nullptr;
            if (!s.image) {
                continue;
            }
            s.art = o->art;
            const SDL_FPoint by = joinedBy(*o);
            s.x = o->x + by.x;
            s.y = o->y + by.y;
            s.seed = o->extent;
            s.lit = (o->art->classes & oc::Light) && o->enabled;
            s.alpha = alphaOf(255);
            if (s.lit) {
                s.light = Rgb{255, 255, 255}; // (as its picture)
            }
            if (o->doorAngle && (thing->flags & AssetPack::Door)) {
                s.door = *o->doorAngle;
            }
        } else if (const auto* e = item.extra) {
            if (!e->sightArt || !e->picture || (e->sightArt->classes & (oc::Monster | oc::Player)) || e->alpha == 0) {
                continue;
            }
            if (liesReady(*e)) {
                lying_.emplace_back(e, alphaOf(e->alpha));
                aboveStood_[i] = 1;
                continue;
            }
            thing = assetOf(*e->sightArt);
            if (!thing) {
                continue;
            }
            s.art = e->sightArt;
            s.image = e->picture;
            s.x = e->lightX;
            s.y = e->lightY;
            s.z = e->sightZ;
            s.seed = e->sightKey & 0xFFFF;
            s.lit = (s.art->classes & oc::Light) != 0;
            s.live = true;
            s.alpha = alphaOf(e->alpha);
            s.light = s.lit ? std::optional<Rgb>(Rgb{255, 255, 255}) : e->light;
            s.dyes = e->dyes;
            blend = e->blend;
            if (thing->flags & AssetPack::Door) {
                s.door = e->sightDoorAngle;
            }
        } else {
            continue;
        }
        if (pickStand(s, *thing, s.image, blend)) {
            // (A pit whose model doesn't say where the floor opens for it: its picture has all of it.)
            constexpr float kDeep = -5;
            if (const auto& mesh = assets_->meshes()[s.variant->mesh]; mesh.hole.empty() && mesh.lo[1] < kDeep && floorType(*s.art)) {
                continue;
            }
            s.still = !s.live && !s.door && (s.variant->poses.empty() || !movesItself(*s.art, *thing));
            const float shade = shadeOf(f, s);
            for (Rgb& dye : s.dyes) {
                for (std::uint8_t& c : dye) {
                    c = static_cast<std::uint8_t>(std::lround(static_cast<float>(c) * shade));
                }
            }
            stands_.push_back(s);
            aboveStood_[i] = 1;
        }
    }
}

float View3D::shadeOf(const Frame& f, const Stand& s)
{
    if (const auto it = shades_.find(s.variant); it != shades_.end()) {
        return it->second;
    }
    float& shade = shades_.emplace(s.variant, 1.0f).first->second;
    // Its leaves: cut out of a picture, seen from both sides.
    constexpr std::uint8_t kLeaves = AssetPack::CutOut | AssetPack::TwoSided;
    const AssetPack::Submesh* leaves = nullptr;
    std::uint32_t all = 0;
    for (const auto& part : assets_->meshes()[s.variant->mesh].submeshes) {
        all += part.count;
        if ((part.flags & kLeaves) == kLeaves && part.texture != AssetPack::kNone && (!leaves || part.count > leaves->count)) {
            leaves = &part;
        }
    }
    const std::int32_t image = f.sprites.indexOf(*s.image);
    const ShadowInfo& painted = shadowInfo(f, image);
    const auto* const d = image >= 0 ? f.sprites.decoded(image) : nullptr;
    if (!leaves || leaves->count < all * 2 / 5 || !d) {
        return shade;
    }
    // The model's texture small (the first of its smallest levels), and the picture but its painted shadow: each one's mean.
    const auto& t = assets_->textures()[leaves->texture];
    unsigned skipped = 0;
    for (std::size_t g = 0; g + 1 < t.groups.size(); ++g) {
        skipped += t.groups[g].levels;
    }
    const std::uint32_t w = std::max(t.width >> skipped, 1u), h = std::max(t.height >> skipped, 1u);
    const std::uint32_t pw = (w + 3) / 4 * 4, ph = (h + 3) / 4 * 4;
    std::vector<std::uint8_t> bytes;
    if (t.format != AssetPack::Format::Bc7 || t.groups.empty() || !assets_->read(t.groups.back().blob, bytes) || bytes.size() < std::size_t{pw} * ph) {
        return shade;
    }
    const auto small = nox::video::decodeBc7(std::span<const std::uint8_t>(bytes).first(std::size_t{pw} * ph), {w, h, pw, ph, 0, std::size_t{pw} * ph});
    const auto mean = [](std::span<const std::uint8_t> rgba, std::span<const std::uint8_t> but) {
        double sum = 0, weight = 0;
        for (std::size_t p = 0; p * 4 + 3 < rgba.size(); ++p) {
            if (rgba[p * 4 + 3] >= 64 && !(p < but.size() && but[p])) {
                sum += rgba[p * 4] + rgba[p * 4 + 1] + rgba[p * 4 + 2];
                weight += 1;
            }
        }
        return weight > 0 ? sum / weight : 0.0;
    };
    const double model = mean(small, {}), picture = mean(d->rgba, painted.any ? std::span<const std::uint8_t>(painted.mask) : std::span<const std::uint8_t>{});
    if (model > 0 && picture > 0) {
        shade = static_cast<float>(std::clamp(leaves->colour[1] > 0 ? picture / (model * leaves->colour[1]) : 1.0, 0.4, 1.0));
    }
    if (SDL_getenv("NOXSDL_VIEW3D_DEBUG")) {
        SDL_Log("view3d: %s: its leaves' mean %.0f (%ux%u), its picture's %.0f: %.2f", s.art->name.c_str(), model / 3, w, h, picture / 3, shade);
    }
    return shade;
}

// What the picture of an item of the scene is, as MapView::drawSceneThing has it. False: it has none.
bool View3D::cardOf(const Frame& f, std::size_t index, Card& c)
{
    const auto& item = f.view.sceneItems_[index];
    const auto lightAt = [&](float x, float y) { return f.light ? f.light->sample(x, y) : Rgb{255, 255, 255}; };
    c = {};
    c.order = static_cast<int>(index);
    if (const auto* e = item.extra) {
        if (!e->sprite) {
            return false;
        }
        c.sprite = e->sprite;
        c.x = e->x;
        c.y = e->y;
        c.footX = e->lightX;
        c.footY = e->lightY;
        c.lit = !e->light;
        c.light = e->light ? *e->light : lightAt(e->lightX, e->lightY);
        c.alpha = item.alpha >= 0 ? static_cast<std::uint8_t>(item.alpha) : e->alpha;
        c.bottom = e->clipBottom;
        c.scale = e->scale;
        c.pivotX = e->pivotX;
        c.pivotY = e->pivotY;
        c.glows = e->bloom;
        c.image = e->image;
        c.depthY = e->lightY + (e->image < 0 ? kEffectNear : 0.0f);
        return true;
    }
    if (!item.object) {
        return false;
    }
    const auto& o = *item.object;
    FrameBlend blend;
    const auto image = mapObjectImage(*o.art, o.extent, o.doorAngle, o.frame, o.enabled, o.xStatus, o.xStatusSince, f.time, &blend);
    if (!image) {
        return false;
    }
    constexpr std::uint32_t kFrozen = 1u << 25;
    const std::uint32_t buffs = o.art->floorDecal ? 0u : o.buffs;
    const std::int32_t picture = f.view.pictureOf(o, *image, f.sprites);
    const Sprite* frozen = (buffs & kFrozen) ? f.sprites.mono(picture, {0, 0xA0, 0xFF, 255}) : nullptr;
    const Sprite* s = frozen ? frozen : o.colours ? f.sprites.tinted(picture, *o.colours) : f.sprites.get(picture);
    if (s && !frozen) {
        s = f.sprites.between(*image, blend, s, o.colours ? &*o.colours : nullptr, false);
    }
    if (!s) {
        return false;
    }
    const bool selfLit = frozen || ((o.art->classes & oc::Light) && o.enabled);
    const auto status = frozen ? std::nullopt : MapView::statusLight(buffs, static_cast<std::uint32_t>(std::max(f.time, 0.0)), f.view.soloGame_);
    c.sprite = s;
    c.x = o.x - o.art->halfWidth;
    c.y = o.y - o.art->halfHeight - o.art->z;
    c.footX = o.x;
    c.footY = o.y;
    c.lit = !status && !selfLit;
    c.light = status ? *status : selfLit ? Rgb{255, 255, 255} : lightAt(o.x, o.y);
    c.alpha = item.alpha >= 0 ? static_cast<std::uint8_t>(item.alpha) : std::uint8_t{255};
    c.glows = (o.art->classes & oc::Light) != 0;
    c.image = picture;
    c.depthY = o.doorAngle ? item.sortY : o.y;
    return true;
}

// A picture where the 2D view draws it, upright at its foot's distance: its place in the order against the models.
void View3D::addCard(const Frame& f, const Card& c, DepthPass::Place place)
{
    const Sprite& s = *c.sprite;
    float tw = 0, th = 0;
    if (!depth_ || !SDL_GetTextureSize(s.texture, &tw, &th) || tw <= 0 || th <= 0 || c.alpha == 0) {
        return;
    }
    drawscale::Rect on{c.x + s.offsetX, c.y + s.offsetY, s.width, s.height};
    if (c.scale != 1) {
        const bool pivot = c.pivotX == c.pivotX && c.pivotY == c.pivotY;
        on = drawscale::scaledAbout(on, c.scale, pivot ? drawscale::Point{c.pivotX, c.pivotY} : drawscale::Point{on.x + on.w / 2, on.y + on.h / 2});
    }
    above::Cut cut{on.x, on.y, on.x + on.w, on.y + on.h};
    if (!above::cut(cut, c.left, c.right, c.bottom) || cut.x1 < seenLeft_ || cut.x0 > seenRight_ || cut.y1 < seenTop_ || cut.y0 > seenBottom_) {
        return;
    }
    Batch batch{s.texture, &s, static_cast<int>(tris_.size()), 0, c.alpha, s.hd};
    batch.place = place;
    batch.soft = place != DepthPass::Place::FrontWalls; // (its edges, and a shadow painted in it)
    batch.glows = c.glows;
    batch.foot = {c.footX, c.footY, 18, c.lit ? 2.0f : 0.0f};
    if (shadowsOn_ && c.image >= 0 && c.lit && c.alpha == 255 && place == DepthPass::Place::Things) {
        // (Its painted shadow makes way for the one it throws.)
        batch.shadowImage = castShadow(f, s, c.image, c.x + s.offsetX, c.y + s.offsetY, c.footY, 0);
        castCard(s, c.image, c.x + s.offsetX, c.footY, c.y + s.offsetY, 0, c.footX, false);
    }
    const SDL_FColor colour{c.light[0] / 255.0f, c.light[1] / 255.0f, c.light[2] / 255.0f, c.alpha / 255.0f};
    const auto corner = [&](float x, float y, float u, float v) {
        ClipVertex cv;
        cv.p = toCam(x, c.depthY, c.depthY - y);
        cv.u = (s.rect.x + u * s.imageWidth()) / tw;
        cv.v = (s.rect.y + v * s.rect.h) / th;
        cv.c = colour;
        return cv;
    };
    const ClipVertex quad[4] = {corner(cut.x0, cut.y0, cut.u0, cut.v0), corner(cut.x1, cut.y0, cut.u1, cut.v0),
                                corner(cut.x1, cut.y1, cut.u1, cut.v1), corner(cut.x0, cut.y1, cut.u0, cut.v1)};
    emit(batch, quad, 4);
    items_.push_back({-static_cast<float>(c.order), false, static_cast<int>(batches_.size())}); // (the see-through ones in the scene's order)
    batches_.push_back(batch);
}

// A wall as the sight has it: the piece its seen arms make, in the columns where its foot is seen.
void View3D::addWallAbove(const Frame& f, const nox::map::Wall& w, DepthPass::Place place, int order)
{
    const auto& walls = f.view.things_.walls;
    if (w.material >= walls.size()) {
        return;
    }
    const std::uint16_t key = MapView::wallKey(w.x, w.y);
    const bool window = f.view.windows_.contains(key);
    above::WallPiece piece{static_cast<std::uint8_t>(w.direction & 0x7F)};
    std::size_t image = piece.direction + (window && piece.direction <= 1 ? 11u : 0u);
    if (f.sight) {
        const auto d = f.sight->wallRegion().wallDraw(w.x, w.y, w.direction, window);
        if (!d) {
            return;
        }
        piece = above::wallPiece(*d, w.x);
        image = static_cast<std::size_t>(d->image);
    }
    const bool front = place == DepthPass::Place::FrontWalls;
    nox::map::Wall seen = w;
    seen.direction = piece.direction;
    const auto& directions = walls[w.material].directions;
    std::size_t variant = w.variant;
    if (image >= 11 && image <= 12 && image < directions.size() && variant >= directions[image].size()) {
        variant = 0;
    }
    const auto* const slots = image < directions.size() && variant < directions[image].size() ? &directions[image][variant] : nullptr;
    // (One that can be broken has cracks: in its picture alone, where the pack has no model with them.)
    const bool breakable = f.view.breakableStanding_.contains(key);
    const std::size_t slot = slots ? wallSlot(*slots, front, breakable) : 0;
    const bool cracked = slots && slot != wallSlot(*slots, front, false);
    const WallAsset* const model = wallAsset(f, seen);
    if (model && (!cracked || model->cracked) && store_->ready(model->piece->mesh)) {
        store_->setWhere({place, piece.left, piece.right});
        addWallAsset(seen, *model);
        store_->setWhere({});
        return;
    }
    const Sprite* const s = slots ? f.sprites.get((*slots)[slot].image) : nullptr;
    if (!s) {
        return;
    }
    Card c;
    c.sprite = s;
    c.x = static_cast<float>(w.x) * kCell - 50 + static_cast<float>((*slots)[slot].x);
    c.y = static_cast<float>(w.y) * kCell - 72 - static_cast<float>((*slots)[slot].y);
    c.footX = static_cast<float>(w.x) * kCell + 11;
    c.footY = c.depthY = static_cast<float>(w.y) * kCell + 11;
    c.light = f.light ? f.light->sample(c.footX, c.footY) : Rgb{255, 255, 255};
    c.lit = true;
    if (image < 13) {
        c.left = piece.left;
        c.right = piece.right;
    }
    c.order = order;
    addCard(f, c, place);
}

void View3D::addAbove(const Frame& f)
{
    using Place = DepthPass::Place;
    int order = 0;
    for (const nox::map::Wall* w : f.view.backWalls_) {
        addWallAbove(f, *w, Place::BackWalls, order++);
    }
    for (const nox::map::Wall* w : f.view.frontWalls_) {
        addWallAbove(f, *w, Place::FrontWalls, order++);
    }
    laps().lap("walls from above");
    // What stands: the models of the things among them, and the buildings (painted on the floor, in the 2D view).
    if (modelsUp()) {
        for (Stand& s : stands_) {
            const bool floor = floorType(*s.art) || !assets_->meshes()[s.variant->mesh].hole.empty();
            const bool hung = (s.thing->flags & AssetPack::Hung) != 0;
            store_->setWhere({floor ? Place::Floor : hung ? Place::Hangings : Place::Things, -1e9f, 1e9f, true});
            addStand(f, s);
        }
        for (const auto& [e, alpha] : lying_) {
            addLying(*e, alpha);
        }
        store_->setWhere({Place::Floor});
        addPlaced();
        store_->setWhere({});
    }
    const auto& items = f.view.sceneItems_;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        if (item.wall) {
            addWallAbove(f, *item.wall, Place::Things, static_cast<int>(i));
            continue;
        }
        if (aboveStood_[i] || (i >= aboveGroups_.hangingsEnd && i < aboveGroups_.floorEnd)) {
            continue; // (its model; in the floor: drawFloorAbove)
        }
        if (const auto* e = item.extra; e && e->person >= 0 && e->sprite && addPerson(f, *e, item.alpha)) {
            continue;
        }
        Card c;
        if (!cardOf(f, i, c)) {
            continue;
        }
        if (i < aboveGroups_.hangingsEnd) {
            addCard(f, c, Place::Hangings);
            continue;
        }
        const auto* const o = item.object;
        const TypeArt* const art = o ? o->art : item.extra->sightArt;
        if (art && (art->classes & oc::Light) && c.glows &&
            addFreeFire(*art, c.footX, c.footY, o ? 0.0f : item.extra->sightZ,
                        o ? LightSource::mapOwner(o->extent) : LightSource::liveOwner(static_cast<std::uint16_t>(item.extra->sightKey)),
                        o ? o->extent : item.extra->sightKey & 0xFFFF)) {
            continue;
        }
        addCard(f, c, Place::Things);
    }
    // The locks on a quest's doors, over them.
    if (f.view.questLocks_) {
        for (std::size_t i = aboveGroups_.floorEnd; i < items.size(); ++i) {
            const auto* const o = items[i].object;
            if (!o || !o->doorAngle || !o->lockMark) {
                continue;
            }
            const std::uint8_t angle = *o->doorAngle;
            const bool sw = angle == 0 || angle == 0x10;
            const auto* const image = f.view.lockImages_[(o->lock == 1 ? 0 : 2) + (sw ? 0 : 1)];
            Card c;
            c.sprite = image ? f.sprites.get(*image) : nullptr;
            if (!c.sprite) {
                continue;
            }
            c.x = o->x - 0x40 + static_cast<float>(angle == 0 ? -0xF : angle == 8 ? 0xF : angle == 0x10 ? 8 : -8);
            c.y = o->y - 0x4F + static_cast<float>(angle == 0 || angle == 8 ? -0x14 : 2);
            c.footX = o->x;
            c.footY = o->y;
            c.light = f.light ? f.light->sample(o->x, o->y) : Rgb{255, 255, 255};
            c.depthY = o->y + kEffectNear;
            c.order = static_cast<int>(i);
            addCard(f, c, Place::Things);
        }
    }
    // (Those out of sight that have figures: sent for, to be there when they come into it.)
    for (const auto& e : f.extra) {
        if (e.person >= 0 && unseen(e)) {
            expectPerson(e);
        }
    }
}

// What lies on the floor, into its texture as the 2D view draws it: the decals are lit with the floor, the rest each by itself.
void View3D::drawDecalsAbove(const Frame& f, const Camera& above)
{
    f.view.drawFloorDecals(f.renderer, above, f.sprites);
    for (std::size_t i = aboveGroups_.hangingsEnd; lavaUp_ && i < aboveGroups_.decalsEnd; ++i) {
        if (Card c; cardOf(f, i, c)) {
            coverLava(*c.sprite, {c.x, c.y, c.sprite->width, c.sprite->height}, c.alpha);
        }
    }
}

void View3D::drawFloorAbove(const Frame& f, const Camera& above)
{
    if (f.onFloor) {
        f.onFloor(above);
    }
    const auto& items = f.view.sceneItems_;
    for (std::size_t i = aboveGroups_.decalsEnd; i < aboveGroups_.floorEnd; ++i) {
        if (aboveStood_[i]) {
            continue;
        }
        const auto& item = items[i];
        if (item.object && item.object->plate) {
            f.view.drawPlate(f.renderer, above, *item.object);
        } else if (item.object && item.object->art->drawFn == DrawFn::BlackPowder) {
            drawBlackPowder(f.renderer, above, item.object->x, item.object->y);
        } else if (item.extra && item.extra->draw) {
            item.extra->draw(f.renderer, above);
        } else if (Card c; cardOf(f, i, c)) {
            f.view.drawSprite(f.renderer, f.sprites, above, *c.sprite, c.x, c.y, c.light, -1e9f, 1e9f, c.alpha, false, c.bottom, 0, -1, c.scale,
                              c.pivotX, c.pivotY);
            coverLava(*c.sprite, {c.x, c.y, c.sprite->width, c.sprite->height}, c.alpha);
        }
    }
}

// How much of the floor the sight leaves black, at the view's size: 1 where nothing's seen, with the 2D view's soft edge. A
// thing that lies there and is seen is seen whole, though its place is dark: none under its picture.
void View3D::makeDark(const Frame& f)
{
    darkOn_ = false;
    if (!f.mask) {
        return;
    }
    if (dark_ && (dark_->w != viewW_ || dark_->h != viewH_)) {
        SDL_DestroyTexture(dark_);
        dark_ = nullptr;
    }
    if (!dark_) {
        dark_ = SDL_CreateTexture(f.renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, viewW_, viewH_);
        if (!dark_) {
            SDL_Log("view3d: no dark %dx%d: %s", viewW_, viewH_, SDL_GetError());
            return;
        }
    }
    static const SDL_BlendMode kTurned = composed(SDL_BLENDFACTOR_ONE_MINUS_DST_COLOR, SDL_BLENDFACTOR_ZERO);
    static const SDL_BlendMode kLess = composed(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA);
    SDL_Texture* const previous = SDL_GetRenderTarget(f.renderer);
    SDL_BlendMode blend = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(f.renderer, &blend);
    SDL_SetRenderTarget(f.renderer, dark_);
    SDL_SetRenderDrawColor(f.renderer, 255, 255, 255, 255);
    SDL_RenderClear(f.renderer);
    f.mask->drawMask(f.renderer, f.camera);
    SDL_SetRenderDrawBlendMode(f.renderer, kTurned);
    SDL_SetRenderDrawColor(f.renderer, 255, 255, 255, 255);
    SDL_RenderFillRect(f.renderer, nullptr);
    for (std::size_t i = aboveGroups_.decalsEnd; i < aboveGroups_.floorEnd; ++i) {
        Card c;
        if (!cardOf(f, i, c) || !c.sprite->texture || !c.sprite->ready()) {
            continue;
        }
        const Sprite& s = *c.sprite;
        const SDL_FRect on = f.camera.toScreen(c.x + s.offsetX, c.y + s.offsetY, s.width, s.height);
        const SDL_FRect whole{0, 0, s.imageWidth(), s.rect.h};
        const SDL_FRect from = s.source(&whole);
        SDL_BlendMode own = SDL_BLENDMODE_BLEND;
        SDL_GetTextureBlendMode(s.texture, &own);
        SDL_SetTextureBlendMode(s.texture, kLess);
        SDL_SetTextureAlphaMod(s.texture, c.alpha);
        SDL_RenderTexture(f.renderer, s.texture, &from, &on);
        SDL_SetTextureAlphaMod(s.texture, 255);
        SDL_SetTextureBlendMode(s.texture, own);
    }
    SDL_SetRenderDrawBlendMode(f.renderer, blend);
    SDL_SetRenderTarget(f.renderer, previous);
    darkOn_ = true;
}

void View3D::paintShadows(const Frame& f)
{
    if (!floorTexture_ || !modelsUp()) {
        return;
    }
    SDL_Texture* const previous = SDL_GetRenderTarget(f.renderer);
    SDL_SetRenderTarget(f.renderer, floorTexture_);
    for (const Stand& s : stands_) {
        const Sprite* const picture = (s.thing->flags & AssetPack::Hung) || floorType(*s.art) ? nullptr : f.sprites.get(*s.image);
        if (!picture) {
            continue;
        }
        const std::int32_t image = f.sprites.indexOf(*s.image);
        const ShadowInfo& sh = shadowInfo(f, image);
        if (!sh.any) {
            continue;
        }
        auto it = painted_.find(image);
        if (it == painted_.end()) {
            // (Its own pixels, and round them the same colour, clear: smooth at any size.)
            SDL_Texture* made = nullptr;
            if (const auto* d = f.sprites.decoded(image); d && d->width == sh.width && d->height == sh.height) {
                std::vector<std::uint8_t> pixels(sh.mask.size() * 4);
                const auto one = static_cast<std::size_t>(std::ranges::find(sh.mask, std::uint8_t{1}) - sh.mask.begin());
                for (std::size_t p = 0; p < sh.mask.size(); ++p) {
                    std::copy_n(&d->rgba[(sh.mask[p] ? p : one) * 4], 3, &pixels[p * 4]);
                    pixels[p * 4 + 3] = sh.mask[p] ? 255 : 0;
                }
                made = SDL_CreateTexture(f.renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, sh.width, sh.height);
                if (made) {
                    SDL_UpdateTexture(made, nullptr, pixels.data(), sh.width * 4);
                    SDL_SetTextureBlendMode(made, SDL_BLENDMODE_BLEND);
                    SDL_SetTextureScaleMode(made, SDL_SCALEMODE_LINEAR);
                }
            }
            it = painted_.emplace(image, made).first;
        }
        if (!it->second) {
            continue;
        }
        const Rgb light = s.light ? *s.light : f.light ? f.light->sample(s.x, s.y) : Rgb{255, 255, 255};
        SDL_SetTextureColorMod(it->second, light[0], light[1], light[2]);
        SDL_SetTextureAlphaMod(it->second, s.alpha);
        const SDL_FRect on{(s.x - s.art->halfWidth + picture->offsetX - floorLeft_) * floorTexelsPerUnit_,
                           (s.y - s.art->halfHeight - s.art->z - s.z + picture->offsetY - floorTop_) * floorTexelsPerUnit_,
                           static_cast<float>(sh.width) * floorTexelsPerUnit_, static_cast<float>(sh.height) * floorTexelsPerUnit_};
        SDL_RenderTexture(f.renderer, it->second, nullptr, &on);
    }
    SDL_SetRenderTarget(f.renderer, previous);
}

// Over the models: what the 2D view draws with code of its own in the scene (glows, bars), then the walls in front, at its
// strength, then its particles and beams.
void View3D::drawOver(const Frame& f)
{
    for (std::size_t i = aboveGroups_.floorEnd; i < f.view.sceneItems_.size(); ++i) {
        const auto& item = f.view.sceneItems_[i];
        if (item.extra && item.extra->draw) {
            item.extra->draw(f.renderer, f.camera);
        }
    }
    if (SDL_Texture* const front = depth_->front()) {
        constexpr float kThrough = 0x80 / 255.0f;
        SDL_SetTextureBlendMode(front, SDL_BLENDMODE_BLEND);
        SDL_SetTextureAlphaModFloat(front, kThrough);
        const SDL_FRect all{0, 0, static_cast<float>(viewW_), static_cast<float>(viewH_)};
        SDL_RenderTexture(f.renderer, front, nullptr, &all);
        SDL_SetTextureAlphaModFloat(front, 1);
    }
    if (f.over) {
        f.over(false);
    }
}

} // namespace noxsdl

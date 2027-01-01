// The 3D view's models (view3d.hpp, the asset pack: view3d_pack.hpp, on the GPU: view3d_store.hpp):
// which of the map's things, doors, walls and buildings have one, which of its variants the thing's
// picture asks for, and where it stands. What has none, or whose model isn't there yet, is drawn
// from its picture as without a pack.
#include "view3d.hpp"

#include "noxcore/things/object_class.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <utility>

namespace noxsdl {

namespace {

namespace oc = nox::things::ObjectClass;

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kDrawDistance = far3d::kNearby;
constexpr float kNear = 2;
constexpr float kCell = 23;
constexpr float kFarThing = 380;       // past this a thing's cheap version, where it has one
constexpr float kOffFace = 0.4f;       // a hung thing stands this far off the wall's face

// A wall cell's arms from its centre to its corners (view3d.cpp's table): 1 NE, 2 NW, 4 SE, 8 SW.
constexpr std::uint8_t kEdgeFlags[] = {0x09, 0x06, 0x0F, 0x0B, 0x07, 0x0D, 0x0E, 0x03, 0x05, 0x0C, 0x0A};
struct Arm {
    std::uint8_t flag;
    int dx, dy;    ///< its corner from the centre, in halves of a cell
    char end;      ///< the end piece that closes it: by the way it goes in the piece's own space
};
constexpr Arm kArms[4] = {{1, 1, -1, 'N'}, {4, 1, 1, 'E'}, {8, -1, 1, 'S'}, {2, -1, -1, 'W'}};

using Variant = AssetPack::Variant;
using Picture = AssetPack::Picture;

// The pack's variant for the picture a type is drawn with now (one of its art's own).
const Variant* variantOf(const AssetPack::Thing& thing, const TypeArt& art, const nox::things::ImageRef* image)
{
    const auto in = [&](const std::vector<nox::things::ImageRef>& list) -> int {
        return !list.empty() && image >= list.data() && image < list.data() + list.size() ? static_cast<int>(image - list.data()) : -1;
    };
    const auto& draw = art.draw;
    if (const int i = in(draw.images); i >= 0) {
        return thing.find(Picture::Image, 0, static_cast<std::int16_t>(i));
    }
    for (std::size_t g = 0; g < draw.animations.size(); ++g) {
        if (const int i = in(draw.animations[g].frames); i >= 0) {
            return thing.find(Picture::Animation, static_cast<std::uint8_t>(g), static_cast<std::int16_t>(i));
        }
    }
    for (std::size_t g = 0; g < draw.stateAnimations.size(); ++g) {
        if (const int i = draw.stateAnimations[g] ? in(draw.stateAnimations[g]->frames) : -1; i >= 0) {
            return thing.find(Picture::State, static_cast<std::uint8_t>(g), static_cast<std::int16_t>(i));
        }
    }
    // The still: the first there is.
    return thing.find(!draw.images.empty() ? Picture::Image : !draw.animations.empty() ? Picture::Animation : Picture::State, 0, 0);
}

using Quaternion = std::array<float, 4>;

Quaternion times(const Quaternion& a, const Quaternion& b)
{
    return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
            a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}

// A part's pose `phase` of the way from one picture's to the next's.
void mix(std::vector<AssetPack::Pose>& out, const std::vector<AssetPack::Pose>& to, float phase)
{
    for (AssetPack::Pose& p : out) {
        const auto it = std::ranges::find(to, p.node, &AssetPack::Pose::node);
        const AssetPack::Pose rest{p.node, {0, 0, 0, 1}, {}};
        const AssetPack::Pose& q = it != to.end() ? *it : rest;
        const float sign = p.q[0] * q.q[0] + p.q[1] * q.q[1] + p.q[2] * q.q[2] + p.q[3] * q.q[3] < 0 ? -1.0f : 1.0f;
        float length = 0;
        for (std::size_t i = 0; i < 4; ++i) {
            p.q[i] += (q.q[i] * sign - p.q[i]) * phase;
            length += p.q[i] * p.q[i];
        }
        length = std::sqrt(std::max(length, 1e-9f));
        for (float& v : p.q) {
            v /= length;
        }
        for (std::size_t i = 0; i < 3; ++i) {
            p.move[i] += (q.move[i] - p.move[i]) * phase;
        }
    }
}

} // namespace

void View3D::openAssets()
{
    if (depth_ && !assetsTried_ && !modelPath_.empty()) {
        assetsTried_ = true;
        assets_ = AssetPack::open(modelPath_);
        storeTried_ = false;
    }
    if (depth_ && assets_ && !storeTried_) {
        storeTried_ = true; // (once a renderer)
        store_ = ModelStore::create(*depth_, *assets_);
        assetMap_.reset();
    }
}

const AssetPack::Thing* View3D::assetOf(const TypeArt& art)
{
    const auto it = assetOf_.find(&art);
    return it != assetOf_.end() ? it->second : assetOf_.emplace(&art, assets_->find(art.name)).first->second;
}

const View3D::WallAsset* View3D::wallAsset(const Frame& f, const nox::map::Wall& w)
{
    const auto& walls = f.view.things_.walls;
    if (!modelsUp() || w.material >= walls.size()) {
        return nullptr;
    }
    if (wallAssetSets_ != &walls) {
        wallAssets_.clear();
        wallAssetSets_ = &walls;
    }
    // As wallImage picks the picture: the windowed piece (11, 12) for a window in 0 or 1.
    const unsigned dir = w.direction & 0x7F;
    const bool window = dir <= 1 && f.view.windows_.contains(MapView::wallKey(w.x, w.y));
    const bool breakable = f.view.breakableStanding_.contains(MapView::wallKey(w.x, w.y));
    const std::uint32_t key = (breakable ? 1u << 24 : 0u) | (std::uint32_t{w.material} << 16) | ((dir + (window ? 11 : 0)) << 8) | w.variant;
    if (const auto it = wallAssets_.find(key); it != wallAssets_.end()) {
        return it->second.piece ? &it->second : nullptr;
    }
    const std::string& set = walls[w.material].name;
    WallAsset out;
    const auto named = [&](const std::string& name) -> const Variant* {
        const auto* thing = assets_->find(name);
        return thing ? thing->find(Picture::Any, 0, -1) : nullptr;
    };
    // Its own variant, else the set's first, each with the cracks of one that can be broken where there's such a picture; the
    // plain piece where there's no windowed one.
    const auto find = [&](const char* high) -> const Variant* {
        for (const unsigned d : {dir + (window ? 11u : 0u), dir}) {
            for (const unsigned variant : {static_cast<unsigned>(w.variant), 0u}) {
                char name[96];
                std::snprintf(name, sizeof name, "Wall_%s_%02u_v%u", set.c_str(), d, variant);
                if (const Variant* cracked = breakable ? named(std::string(name) + "_cracked" + high) : nullptr) {
                    out.cracked = true;
                    return cracked;
                }
                if (const Variant* whole = named(std::string(name) + high)) {
                    return whole;
                }
            }
        }
        return nullptr;
    };
    out.high = find("_tall");
    out.cracked = false; // (it's said of the piece)
    out.piece = find("");
    if (!out.piece) {
        out.high = nullptr;
    }
    for (std::size_t i = 0; i < 4; ++i) {
        const std::string end = "Wall_" + set + "_end_" + kArms[i].end;
        out.ends[i] = named(end);
        out.highEnds[i] = out.high ? named(end + "_tall") : nullptr;
    }
    out.half = assets_->wallHalf(set);
    if (out.piece) {
        // (Its picture's top is its back edge's: wallHeight's, with the units that leaves off.)
        const float high = assets_->meshes()[out.piece->mesh].hi[1] * out.piece->size;
        const float pictured = wallHeight(f, w.material) + 4 - out.half;
        out.fit = high > 0 ? std::clamp(pictured / high, 1.0f, 1.15f) : 1.0f;
        if (SDL_getenv("NOXSDL_VIEW3D_DEBUG")) {
            SDL_Log("view3d: wall %s %u: %.1f high, %.1f in its picture, half %.1f", set.c_str(), dir, high, pictured, out.half);
        }
    }
    const WallAsset& kept = wallAssets_.emplace(key, out).first->second;
    return kept.piece ? &kept : nullptr;
}

// What a map uses, as it starts: its things', walls' and buildings' models, nearest first.
void View3D::planAssets(const Frame& f)
{
    if (!modelsUp() || sideEye_ || assetMap_ == f.view.serial()) {
        return;
    }
    assetMap_ = f.view.serial();
    assetOf_.clear();
    bridges_.clear();
    joined_.clear();
    flameOf_.clear();
    std::vector<bridges::Piece> pieces;
    std::vector<const MapView::Object*> pieceOf;
    std::unordered_map<std::uint32_t, float> nearest; // mesh: how far its first is
    const auto want = [&](std::uint32_t mesh, float x, float y) {
        if (mesh != AssetPack::kNone) {
            const float d = std::hypot(x - eyeX_, y - eyeY_);
            const auto [it, fresh] = nearest.emplace(mesh, d);
            it->second = std::min(it->second, d);
        }
    };
    const std::span<const MapView::Object> objects = std::span(f.view.objects_).first(f.view.drawnObjects_);
    for (const auto& o : objects) {
        if (const auto* thing = o.art ? assetOf(*o.art) : nullptr) {
            for (const Variant& v : thing->variants) {
                want(v.mesh, o.x, o.y);
                want(v.farMesh, o.x, o.y);
            }
            if (o.art->nameShadowOrBridge && !thing->variants.empty()) {
                const Variant& v = thing->variants.front();
                pieces.push_back({o.art->name, o.x + v.dx, o.y + v.dy, std::cos(v.yaw * kPi / 180), std::sin(v.yaw * kPi / 180)});
                pieceOf.push_back(&o);
            }
        }
    }
    const std::vector<bridges::Piece> before = pieces;
    bridges::join(pieces);
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const bridges::Piece& p = pieces[i];
        if (p.x != before[i].x || p.y != before[i].y) {
            joined_[pieceOf[i]->extent] = {p.x - before[i].x, p.y - before[i].y};
        }
        if (const auto slope = bridges::slopeOf(p.name)) {
            bridges_.push_back({{p.x, p.y, p.cos, p.sin, *slope}, assetOf(*pieceOf[i]->art)->variants.front().mesh});
        }
    }
    for (const auto& w : f.view.walls()) {
        if (const auto* wall = wallAsset(f, w)) {
            const float x = static_cast<float>(w.x) * kCell + 11.5f;
            const float y = static_cast<float>(w.y) * kCell + 11.5f;
            // (The lower ones too where they're ever seen: from above, or where there are no higher.)
            const auto both = [&](const Variant* v) {
                if (v) {
                    want(v->mesh, x, y);
                }
            };
            both(wall->high);
            std::ranges::for_each(wall->highEnds, both);
            if (!wall->high || fromAbove_) {
                both(wall->piece);
                std::ranges::for_each(wall->ends, both);
            }
        }
    }
    // The buildings and bridges all of whose pieces the map has where the pack has them.
    placed_.clear();
    stairs_.clear();
    spotted_.clear();
    groundOf_.clear();
    ground_.clear();
    groundPoints_.clear();
    facadePlaced_ = false;
    const auto& floors = f.view.things_.floors;
    for (const auto& p : assets_->placements()) {
        const bool things = std::ranges::all_of(p.pieces, [&](const auto& piece) {
            return std::ranges::any_of(objects, [&](const MapView::Object& o) {
                return o.art && std::abs(o.x - piece.x) < 1 && std::abs(o.y - piece.y) < 1 && o.art->name == piece.name;
            });
        });
        const bool tiles = things && std::ranges::all_of(p.tiles, [&](const auto& piece) {
            return std::ranges::any_of(f.view.tiles_, [&](const auto& t) {
                return std::abs(t.x - piece.x) < 1 && std::abs(t.y - piece.y) < 1 && t.floor < floors.size() &&
                       floors[t.floor].name == piece.name;
            });
        });
        if (tiles) {
            placed_.push_back(&p);
            if (!p.stairs.over.empty()) {
                stairs_.push_back(&p);
            }
            if (!p.spots.empty()) {
                spotted_.push_back(&p);
            }
            facadePlaced_ = facadePlaced_ || p.facade;
            want(p.mesh, p.x, p.y);
            want(p.farMesh, p.x, p.y);
        }
    }
    planLava(f);
    planWater(f);
    std::vector<std::pair<float, std::uint32_t>> order;
    order.reserve(nearest.size());
    for (const auto& [mesh, d] : nearest) {
        order.emplace_back(d, mesh);
    }
    std::ranges::sort(order);
    std::vector<std::uint32_t> meshes;
    meshes.reserve(order.size());
    for (const auto& [d, mesh] : order) {
        meshes.push_back(mesh);
    }
    store_->wantForMap(meshes, !lavaTiles_.empty());
    assetsAskedMs_ = SDL_GetTicks();
    assetsThereMs_ = 0;
}

bool View3D::pickVariant(Stand& s, const AssetPack::Thing& thing, const nox::things::ImageRef* image) const
{
    s.thing = &thing;
    s.variant = variantOf(thing, *s.art, image);
    return s.variant && s.variant->mesh != AssetPack::kNone;
}

bool View3D::pickStand(Stand& s, const AssetPack::Thing& thing, const nox::things::ImageRef* image, const FrameBlend& blend)
{
    if (!pickVariant(s, thing, image) || !store_->ready(s.variant->mesh)) {
        return false;
    }
    s.laps = blend.laps;
    if (blend.next && blend.phase > 0 && !s.variant->poses.empty()) {
        const Variant* next = variantOf(thing, *s.art, blend.next);
        if (next && next != s.variant && next->mesh == s.variant->mesh) {
            s.next = next;
            s.phase = blend.phase;
        }
    }
    return true;
}

SDL_FPoint View3D::joinedBy(const MapView::Object& o) const
{
    const auto by = !joined_.empty() && o.art && o.art->nameShadowOrBridge ? joined_.find(o.extent) : joined_.end();
    return by != joined_.end() ? by->second : SDL_FPoint{};
}

// This frame's things drawn as models, picked before anything's drawn: those that lie in the floor
// aren't drawn into its texture then, and the server's copies aren't drawn beside the map's.
void View3D::gatherAssets(const Frame& f)
{
    stands_.clear();
    lying_.clear();
    stoodKeys_.clear();
    stoodExtra_.assign(f.extra.size(), 0);
    if (!modelsUp()) {
        return;
    }
    if (stoodObjects_.size() != f.view.objects_.size()) {
        stoodObjects_.assign(f.view.objects_.size(), 0);
        standFrame_ = 0;
    }
    ++standFrame_;
    if (flat()) {
        gatherAbove(f);
        return;
    }
    f.view.objectGrid_.find(eyeX_ - kDrawDistance - 1, eyeY_ - kDrawDistance - 1, eyeX_ + kDrawDistance + 1, eyeY_ + kDrawDistance + 1,
                            objectsNear_);
    for (const std::uint32_t index : objectsNear_) {
        const auto& o = f.view.objects_[index];
        if (!o.art || o.plate || (o.art->classes & (oc::Monster | oc::Player)) || hiddenWhileOff(*o.art, o.enabled) ||
            std::hypot(o.x - eyeX_, o.y - eyeY_) > kDrawDistance) {
            continue;
        }
        const AssetPack::Thing* thing = assetOf(*o.art);
        if (!thing) {
            continue;
        }
        FrameBlend blend;
        const auto* image = mapObjectImage(*o.art, o.extent, o.doorAngle, o.frame, o.enabled, o.xStatus, o.xStatusSince, f.time, &blend);
        if (!image) {
            continue;
        }
        Stand s;
        s.art = o.art;
        s.image = image;
        const SDL_FPoint by = joinedBy(o);
        s.x = o.x + by.x;
        s.y = o.y + by.y;
        s.seed = o.extent;
        s.lit = (o.art->classes & oc::Light) && o.enabled;
        if (o.doorAngle && (thing->flags & AssetPack::Door)) {
            s.door = *o.doorAngle;
        }
        if (pickStand(s, *thing, image, blend)) {
            s.still = !s.door && (s.variant->poses.empty() || !movesItself(*o.art, *thing));
            stands_.push_back(s);
            stoodObjects_[index] = standFrame_;
            stoodKeys_.push_back(SightMap::liveKey(static_cast<std::uint16_t>(o.extent)));
        }
    }
    std::ranges::sort(stoodKeys_);
    const std::size_t ofMap = stoodKeys_.size();
    for (std::size_t i = 0; i < f.extra.size(); ++i) {
        const auto& e = f.extra[i];
        if (!e.sightArt || !e.picture || (e.sightArt->classes & (oc::Monster | oc::Player))) {
            continue;
        }
        if (std::binary_search(stoodKeys_.begin(), stoodKeys_.begin() + static_cast<std::ptrdiff_t>(ofMap), e.sightKey)) {
            stoodExtra_[i] = 1; // (the server's copy of a thing of the map's)
            continue;
        }
        const bool lies = e.person >= 0 && people_[static_cast<std::size_t>(e.person)].lies >= 0;
        const AssetPack::Thing* thing = lies ? nullptr : assetOf(*e.sightArt);
        if ((!thing && !lies) || e.alpha == 0 || std::hypot(e.lightX - eyeX_, e.lightY - eyeY_) > kDrawDistance || unseen(e)) {
            continue;
        }
        if (lies) {
            if (liesReady(e)) {
                lying_.emplace_back(&e, alphaOf(e));
                stoodExtra_[i] = 1;
                stoodKeys_.push_back(e.sightKey);
            }
            continue;
        }
        Stand s;
        s.art = e.sightArt;
        s.image = e.picture;
        s.x = e.lightX;
        s.y = e.lightY;
        s.z = e.sightZ;
        s.seed = e.sightKey & 0xFFFF;
        s.lit = (s.art->classes & oc::Light) != 0;
        s.live = true;
        s.alpha = alphaOf(e);
        s.light = s.lit ? std::nullopt : e.light;
        s.dyes = e.dyes;
        if (thing->flags & AssetPack::Door) {
            s.door = e.sightDoorAngle;
        }
        if (pickStand(s, *thing, e.picture, e.blend)) {
            stands_.push_back(s);
            stoodExtra_[i] = 1;
            stoodKeys_.push_back(e.sightKey);
        }
    }
    std::ranges::sort(stoodKeys_);
}

bool View3D::inSight(float x, float y, float reach) const
{
    if (flat()) {
        constexpr float kTallest = 400; // (what stands south of the view's edge comes up into it)
        return x + reach > seenLeft_ && x - reach < seenRight_ && y + reach > seenTop_ && y - reach - kTallest < seenBottom_;
    }
    const float distance = std::hypot(x - eyeX_, y - eyeY_);
    if (distance - reach > seen()) {
        return false;
    }
    const Cam centre = toCam(x, y, 0);
    const float spread = static_cast<float>(viewW_) / 2 / focal_; // (the view's half width at depth 1)
    const float margin = reach * std::sqrt(1 + spread * spread);
    return centre.depth >= -margin && std::abs(centre.x) - margin <= std::max(centre.depth, 0.0f) * spread;
}

namespace {

// How far on the map a mesh gets from its origin.
// What glows swells and sinks a little, slowly, each thing in its own time (not so much that an obelisk's
// charge could be taken for another).
float shimmer(double time, std::uint32_t seed)
{
    constexpr double kFrames = 150; // (five seconds)
    const double at = time / kFrames + static_cast<double>(seed % 97) / 97;
    return 1 + 0.05f * static_cast<float>(std::sin((at - std::floor(at)) * 2 * std::numbers::pi));
}

float reachOf(const AssetPack::Mesh& m)
{
    const float x = std::max(std::abs(m.lo[0]), std::abs(m.hi[0]));
    const float z = std::max(std::abs(m.lo[2]), std::abs(m.hi[2]));
    return std::hypot(x, z);
}

} // namespace

void View3D::addAssets(const Frame& f)
{
    if (!modelsUp()) {
        return;
    }
    for (Stand& s : stands_) {
        addStand(f, s);
    }
    for (const auto& [e, alpha] : lying_) {
        addLying(*e, alpha);
    }
    addPlaced();
}

void View3D::addPlaced()
{
    for (const AssetPack::Placement* p : placed_) {
        const AssetPack::Mesh& m = assets_->meshes()[p->mesh];
        const float reach = reachOf(m);
        if (inSight(p->x, p->y, reach) && store_->ready(p->mesh) && !hidden(p->x, p->y, reach, m.hi[1])) {
            const bool far = p->farMesh != AssetPack::kNone && top_ == 0 && std::hypot(p->x - eyeX_, p->y - eyeY_) - reach > kDrawDistance &&
                             store_->ready(p->farMesh);
            store_->keepWhole(p->mesh);
            store_->add(far ? p->farMesh : p->mesh, ModelStore::Matrix::stood(p->x, p->y, 0, p->yaw), {}, false, p->x, p->y, reach);
        }
    }
}

void View3D::posesOf(const Stand& s)
{
    const Variant& v = *s.variant;
    standPoses_ = v.poses;
    if (s.next) {
        // Round again to its first picture: on the way it was going, not back.
        if (s.next->frame < v.frame && v.frame > 0) {
            const Variant* before = s.thing->find(v.picture, v.group, static_cast<std::int16_t>(v.frame - 1));
            std::vector<AssetPack::Pose>& turned = nextPoses_;
            turned = v.poses;
            for (AssetPack::Pose& p : turned) {
                const auto it = before ? std::ranges::find(before->poses, p.node, &AssetPack::Pose::node) : v.poses.end();
                if (before && it != before->poses.end()) {
                    const Quaternion now{p.q[0], p.q[1], p.q[2], p.q[3]};
                    const Quaternion back{-it->q[0], -it->q[1], -it->q[2], it->q[3]};
                    const Quaternion then = times(times(now, back), now);
                    std::ranges::copy(then, p.q);
                }
            }
            mix(standPoses_, turned, s.phase);
        } else {
            mix(standPoses_, s.next->poses, s.phase);
        }
    }
    if (s.laps > 0 && !v.poses.empty()) {
        // What has turned on a little by the end of its pictures (a wheel whose spokes look alike in them) goes on from
        // there: its model's spokes aren't alike, and it would jump back at every round.
        const Variant *first = nullptr, *last = nullptr, *before = nullptr;
        for (const Variant& at : s.thing->variants) {
            if (at.picture != v.picture || at.group != v.group || at.frame < 0) {
                continue;
            }
            if (!first || at.frame < first->frame) {
                first = &at;
            }
            if (!last || at.frame > last->frame) {
                before = std::exchange(last, &at);
            } else if (at.frame < last->frame && (!before || at.frame > before->frame)) {
                before = &at;
            }
        }
        if (!first || !before || before->frame + 1 != last->frame) {
            return;
        }
        for (AssetPack::Pose& p : standPoses_) {
            const auto of = [&](const Variant& w) -> std::optional<Quaternion> {
                const auto it = std::ranges::find(w.poses, p.node, &AssetPack::Pose::node);
                return it != w.poses.end() ? std::optional(Quaternion{it->q[0], it->q[1], it->q[2], it->q[3]}) : std::nullopt;
            };
            const auto a = of(*first), y = of(*before), z = of(*last);
            if (!a || !y || !z) {
                continue;
            }
            const auto back = [](const Quaternion& q) { return Quaternion{-q[0], -q[1], -q[2], q[3]}; };
            Quaternion round = times(times(times(*z, back(*y)), *z), back(*a)); // (one step past the last, from the first)
            if (round[3] < 0) {
                round = {-round[0], -round[1], -round[2], -round[3]};
            }
            const float sine = std::sqrt(round[0] * round[0] + round[1] * round[1] + round[2] * round[2]);
            if (sine < 0.01f) {
                continue; // (it comes round by itself)
            }
            const double turn = std::fmod(2 * std::atan2(static_cast<double>(sine), static_cast<double>(round[3])) * s.laps, 2 * std::numbers::pi);
            const auto k = static_cast<float>(std::sin(turn / 2)) / sine;
            const Quaternion on = times({round[0] * k, round[1] * k, round[2] * k, static_cast<float>(std::cos(turn / 2))}, {p.q[0], p.q[1], p.q[2], p.q[3]});
            std::ranges::copy(on, p.q);
        }
    }
}

// Whether a type's pictures go on by themselves, its model's parts or the whole of it with them.
bool View3D::movesItself(const TypeArt& art, const AssetPack::Thing& thing)
{
    const auto many = [](const nox::things::Animation& a) { return a.frames.size() > 1; };
    return thing.variants.size() > 1 && (std::ranges::any_of(art.draw.animations, many) ||
                                         std::ranges::any_of(art.draw.stateAnimations, [&](const auto& a) { return a && many(*a); }));
}

float View3D::placementReach(const AssetPack::Placement& p) const
{
    return reachOf(assets_->meshes()[p.mesh]);
}

float View3D::meshReach(const AssetPack::Mesh& mesh)
{
    return reachOf(mesh);
}

View3D::StandPlace View3D::placeOf(const Stand& s) const
{
    StandPlace out;
    const bool bridge = !bridges_.empty() && s.art->nameShadowOrBridge;
    out.over = s.door || bridge || (s.thing->flags & AssetPack::Hung) ? Over{} : over(s.x, s.y);
    const Variant& v = *s.variant;
    const float ownX = s.x + out.over.x, ownY = s.y + out.over.y;
    out.x = ownX + v.dx;
    out.y = ownY + v.dy;
    out.z = s.z + out.over.up + v.up;
    out.yaw = v.yaw;
    if (s.thing->flags & AssetPack::Hung) {
        SDL_FPoint foot[4];
        footprint(assets_->meshes()[v.mesh], v, out.x, out.y, v.yaw, 0, foot);
        hangOnWall({ownX, ownY}, out.x, out.y, out.z, foot); // (no wall by it: where the 2D view draws it)
        // Beside higher walls a torch looks hung too low where its picture has it: its cup at about the eyes' height.
        constexpr float kLampTop = 57;
        if (s.thing->wallLight && above_ < 1) {
            out.z += std::max(kLampTop - out.z - assets_->meshes()[v.mesh].hi[1] * v.size, 0.0f) * (1 - above_);
        }
    }
    if (s.door) {
        out.leaf = doorLeaf(*s.door);
        out.yaw += std::atan2(static_cast<float>(out.leaf.y), static_cast<float>(out.leaf.x)) * 180 / kPi;
        out.tall = 1 + raised(); // (as the walls about it)
    } else if (s.thing->barrel && above_ < 1) {
        // Seen from above a barrel's height is what the picture shows of it, which is squat from beside it: there it's a little taller than wide.
        constexpr float kUpright = 1.1f, kLying = 0.6f;
        const AssetPack::Mesh& mesh = assets_->meshes()[v.mesh];
        const float high = mesh.hi[1] - mesh.lo[1], wide = std::max(mesh.hi[0] - mesh.lo[0], mesh.hi[2] - mesh.lo[2]);
        if (high > kLying * wide && high < kUpright * wide) {
            out.tall = 1 + (kUpright * wide / high - 1) * (1 - above_);
        }
    }
    return out;
}

void View3D::addStand(const Frame& f, Stand& on)
{
    Stand s = on;
    const StandPlace at = placeOf(s);
    const Over o = at.over;
    s.x += o.x;
    s.y += o.y;
    s.z += o.up;
    const Variant& v = *s.variant;
    const AssetPack::Mesh& mesh = assets_->meshes()[v.mesh];
    const float reach = reachOf(mesh) * v.size;
    const float x = at.x, y = at.y, height = at.z, yaw = at.yaw, tall = at.tall;
    const SDL_Point leaf = at.leaf;
    if (shadowsOn_) {
        on.place = ModelStore::Matrix::stood(x, y, height, yaw, v.size, tall, v.mirror);
        on.reach = reach;
        on.placed = true;
    }
    const float distance = std::hypot(x - eyeX_, y - eyeY_);
    const bool drawn = inSight(x, y, reach + 40); // (with room for its shadow at the edge)
    if (!drawn || (distance > 150 && hidden(x, y, eyeZ_ > far3d::kLooks + 25 ? reach : reach + 40, height + mesh.hi[1] * v.size * tall))) {
        return;
    }
    if (inSight(x, y, reach)) {
        posesOf(s);
        const bool far = v.farMesh != AssetPack::kNone && distance > kFarThing && top_ == 0 && store_->ready(v.farMesh);
        if (!flat() && s.live && s.alpha < 255) {
            store_->setWhere({.fades = true}); // (coming in, or going)
        }
        store_->add(far ? v.farMesh : v.mesh, ModelStore::Matrix::stood(x, y, height, yaw, v.size, tall, v.mirror),
                    far ? std::span<const AssetPack::Pose>{} : std::span<const AssetPack::Pose>(standPoses_), v.mirror, x, y, reach,
                    static_cast<float>(s.alpha) / 255, (s.thing->flags & AssetPack::SelfLit) ? std::optional<Rgb>(Rgb{255, 255, 255}) : s.light,
                    v.shine * shimmer(f.time, s.seed), s.dyes);
        if (!flat()) {
            store_->setWhere({});
        }
        if (s.lit || !(s.thing->flags & AssetPack::FiresIfLit)) {
            addFires(s, ModelStore::Matrix::stood(x, y, height, yaw, v.size, tall, v.mirror));
        }
        addField(s, ModelStore::Matrix::stood(x, y, height, yaw, v.size, tall, v.mirror));
    }
    if (s.door) {
        // The crosshair on the leaf: like a wall, a ground point there, not a thing.
        const float bx = x + static_cast<float>(leaf.x);
        const float by = y + static_cast<float>(leaf.y);
        if (const auto hit = crosshairCross(x, y, bx, by)) {
            const auto [t, u] = *hit;
            const float z = eyeZ_ + t * std::tan(pitch_);
            if (t > std::max(kNear, pickFrom_) && t < pickDepth_ && u >= 0 && u <= 1 && z >= 0 && z <= mesh.hi[1] * tall) {
                pickDepth_ = t;
                pick_ = SDL_FPoint{x + (bx - x) * u, y + (by - y) * u};
                pickThing_ = false;
            }
        }
        return;
    }
    const bool lies = floorType(*s.art);
    // Its shadow on the floor: its picture's own, where the art has one painted in it, else its box's.
    if (!shadowsOn_ && !flat() && !lies && !(s.thing->flags & AssetPack::Hung) && height - o.up < 1 && distance < kDrawDistance && s.alpha == 255) {
        const Sprite* picture = f.sprites.get(*s.image);
        const std::size_t before = casters_.size();
        if (picture) {
            castShadow(f, *picture, f.sprites.indexOf(*s.image), s.x - s.art->halfWidth + picture->offsetX,
                       s.y - s.art->halfHeight - s.art->z + picture->offsetY, s.y, o.up);
            // (What lies low, a fern's leaves, is as high in its picture as it's deep: no shadow of that.)
            if (casters_.size() > before && casters_.back().base - casters_.back().top > 1.6f * (mesh.hi[1] * v.size + 4)) {
                casters_.pop_back();
            }
        }
        // (A lift's plate lies in its pit: a box round it would be a dark square on the ground.)
        if (casters_.size() == before && !o.raised() && solidType(*s.art) && !(s.art->classes & nox::things::ObjectClass::Elevator)) {
            Caster caster;
            footprint(mesh, v, x, y, yaw, 0, caster.corners);
            caster.height = mesh.hi[1] * v.size;
            casters_.push_back(caster);
        }
    }
    // The crosshair on it: its foot. What only stands about (a tree) by its trunk, as it's walked round.
    if (lies && !interactiveType(*s.art)) {
        return;
    }
    SDL_FPoint c[4];
    footprint(mesh, v, x, y, yaw, itemType(*s.art) ? 6.0f : 0.0f, c);
    const float trunk = s.art->extentBox ? std::hypot(s.art->extentWidth, s.art->extentHeight) / 2 : s.art->extentRadius;
    if (!interactiveType(*s.art) && trunk > 0 && trunk * 1.6f < reach) {
        c[0] = {x - trunk, y - trunk};
        c[1] = {x + trunk, y - trunk};
        c[2] = {x + trunk, y + trunk};
        c[3] = {x - trunk, y + trunk};
    }
    if (solidType(*s.art)) {
        keepOff(*s.art, x, y, height, height + mesh.hi[1] * v.size);
    }
    const float z0 = height + mesh.lo[1] * v.size;
    const float z1 = std::max(height + mesh.hi[1] * v.size, z0 + (itemType(*s.art) ? 12.0f : 2.0f));
    // (Not what we stand on or in: it's all round the eye, and what's looked at is past it.)
    if (const auto t = rayPrism(c, 4, z0, z1); t && *t > std::max(kNear, pickFrom_) && *t < pickDepth_) {
        pickDepth_ = *t;
        pick_ = SDL_FPoint{on.x, on.y};
        pickThing_ = true;
    }
}

void View3D::footprint(const AssetPack::Mesh& mesh, const AssetPack::Variant& v, float x, float y, float yaw, float pad,
                       SDL_FPoint (&out)[4]) const
{
    const float a = yaw * kPi / 180;
    const float c = std::cos(a);
    const float s = std::sin(a);
    const float flip = v.mirror ? -1.0f : 1.0f;
    const auto at = [&](float px, float pz) {
        px *= v.size * flip;
        pz *= v.size;
        return SDL_FPoint{x + px * c - pz * s, y + px * s + pz * c};
    };
    out[0] = at(mesh.lo[0] - pad, mesh.lo[2] - pad);
    out[1] = at(mesh.hi[0] + pad, mesh.lo[2] - pad);
    out[2] = at(mesh.hi[0] + pad, mesh.hi[2] + pad);
    out[3] = at(mesh.lo[0] - pad, mesh.hi[2] + pad);
}

// A hung thing's place: on the face of the wall it's by, straight below or above where the 2D view
// draws it, and as much higher as the face is nearer the bottom of the screen: so from above the
// same pixels.
bool View3D::hangOnWall(SDL_FPoint own, float& x, float& y, float& height, const SDL_FPoint (&foot)[4]) const
{
    constexpr float kReach = 30;
    const WallLine* best = nullptr;
    float bestDistance = kReach;
    for (const WallLine& l : wallLines_) {
        const float ex = l.bx - l.ax, ey = l.by - l.ay;
        const float u = std::clamp(((x - l.ax) * ex + (y - l.ay) * ey) / std::max(ex * ex + ey * ey, 1e-3f), 0.0f, 1.0f);
        if (const float d = std::hypot(x - (l.ax + ex * u), y - (l.ay + ey * u)); d < bestDistance) {
            bestDistance = d;
            best = &l;
        }
    }
    if (!best) {
        return false;
    }
    const float ex = best->bx - best->ax, ey = best->by - best->ay;
    const float length = std::hypot(ex, ey);
    float nx = -ey / length, ny = ex / length;
    // Its side by its own place: a picture high up the wall has the other over the wall's line.
    float side = nx * (own.x - best->ax) + ny * (own.y - best->ay);
    if (std::abs(side) < 1) {
        side = nx * (x - best->ax) + ny * (y - best->ay);
    }
    if (side < 0) {
        nx = -nx;
        ny = -ny;
    }
    // The face's line at the thing's x, as far out as the thing has behind its middle.
    float behind = 0;
    for (const SDL_FPoint& p : foot) {
        behind = std::max(behind, -(nx * (p.x - x) + ny * (p.y - y)));
    }
    const float off = best->half + kOffFace + std::min(behind, 8.0f);
    const float px = best->ax + nx * off, py = best->ay + ny * off;
    if (std::abs(ex) < 1e-3f) {
        x = px; // (a wall straight up the screen: across to it)
        return true;
    }
    const float faceY = py + (x - px) * ey / ex;
    height += faceY - y;
    y = faceY;
    return true;
}

template <class Fn>
void View3D::eachWallPiece(const nox::map::Wall& w, const WallAsset& wall, bool high, Fn&& fn) const
{
    const float x = static_cast<float>(w.x) * kCell + 11.5f;
    const float y = static_cast<float>(w.y) * kCell + 11.5f;
    const auto& ends = high ? wall.highEnds : wall.ends;
    fn(high ? *wall.high : *wall.piece);
    // Its arms no other wall of its kind meets, closed.
    const std::size_t dir = w.direction & 0x7F;
    for (std::size_t i = 0; dir < std::size(kEdgeFlags) && i < 4; ++i) {
        const Arm& arm = kArms[i];
        if (!(kEdgeFlags[dir] & arm.flag) || !ends[i]) {
            continue;
        }
        if (wallPoints_.find(WallPoints::point(x + static_cast<float>(arm.dx) * 11.5f, y + static_cast<float>(arm.dy) * 11.5f, w.material)).ends == 1) {
            fn(*ends[i]);
        }
    }
}

void View3D::castWall(ModelStore::Cast& out, const ShadowWall& w)
{
    const bool high = wallHigh(*w.asset);
    const float tall = wallScale(*w.asset, high, above_);
    const float x = static_cast<float>(w.wall->x) * kCell + 11.5f;
    const float y = static_cast<float>(w.wall->y) * kCell + 11.5f;
    eachWallPiece(*w.wall, *w.asset, high, [&](const Variant& v) {
        if (store_->ready(v.mesh)) {
            store_->cast(out, v.mesh, ModelStore::Matrix::stood(x, y, 0, v.yaw, v.size, tall, v.mirror), {});
        }
    });
}

float View3D::wallScale(const WallAsset& wall, bool high, float above) const
{
    if (high) {
        // (As it stands in first person; from the other's height on the way.)
        const float low = assets_->meshes()[wall.piece->mesh].hi[1] * wall.fit, top = assets_->meshes()[wall.high->mesh].hi[1];
        return 1 + (low / top - 1) * above;
    }
    // As tall as the walls drawn from their pictures are made (a version 1 pack's are as they should be).
    return (assets_->first() ? 1 : 1 + wallRaise_ * (1 - above)) * (1 + (wall.fit - 1) * above);
}

float View3D::addWallAsset(const nox::map::Wall& w, const WallAsset& wall)
{
    const bool high = wallHigh(wall);
    const float tall = wallScale(wall, high, above_);
    const float height = wallTop(wall, high, above_);
    const float x = static_cast<float>(w.x) * kCell + 11.5f;
    const float y = static_cast<float>(w.y) * kCell + 11.5f;
    constexpr float kReach = 30;
    if (!inSight(x, y, kReach) || hidden(x, y, kReach, height)) {
        return height;
    }
    const auto add = [&](const Variant& v) {
        if (store_->ready(v.mesh)) {
            store_->keepWhole(v.mesh);
            store_->add(v.mesh, ModelStore::Matrix::stood(x, y, 0, v.yaw, v.size, tall, v.mirror), {}, v.mirror, x, y, kReach);
        }
    };
    eachWallPiece(w, wall, high, add);
    return height;
}

View3D::Over View3D::over(float x, float y) const
{
    for (const AssetPack::Placement* p : stairs_) {
        const auto& s = p->stairs;
        const float u = (x - s.x) / s.cell, v = (y - s.y) / s.cell;
        if (u < 0 || v < 0 || u >= static_cast<float>(s.across - 1) || v >= static_cast<float>(s.down - 1) || !modelsUp() ||
            !store_->ready(p->mesh)) {
            continue;
        }
        const auto i = static_cast<std::size_t>(u), j = static_cast<std::size_t>(v);
        const float fu = u - static_cast<float>(i), fv = v - static_cast<float>(j);
        const auto* row = &s.over[j * s.across + i];
        const auto at = [&](std::size_t k) {
            const float a = static_cast<float>(row[0][k]) * (1 - fu) + static_cast<float>(row[1][k]) * fu;
            const float b = static_cast<float>(row[s.across][k]) * (1 - fu) + static_cast<float>(row[s.across + 1][k]) * fu;
            return (a * (1 - fv) + b * fv) / 32;
        };
        return {at(0), at(1), at(2)};
    }
    if (!bridges_.empty() && above_ < 1 && modelsUp()) {
        float high = 0;
        for (const Bridge& b : bridges_) {
            if (store_->ready(b.mesh)) {
                high = std::max(high, b.deck.under(x, y));
            }
        }
        high *= 1 - above_;
        return {0, high, high};
    }
    return {};
}

View3D::Over View3D::overThing(float x, float y) const
{
    for (const AssetPack::Placement* p : spotted_) {
        for (const auto& s : p->spots) {
            if (std::abs(x - s.x) < 4 && std::abs(y - s.y) < 4 && modelsUp() && store_->ready(p->mesh)) {
                return {s.east, s.south, s.up};
            }
        }
    }
    return over(x, y);
}

std::optional<float> View3D::stairsAhead() const
{
    if (stairs_.empty() && (bridges_.empty() || above_ >= 1)) {
        return std::nullopt;
    }
    const float tanPitch = std::tan(pitch_);
    for (float t = 4; t < kDrawDistance; t += 4) {
        const float x = (pickFrom_ > 0 ? eyeX_ : mapX_) + std::cos(yaw_) * t, y = (pickFrom_ > 0 ? eyeY_ : mapY_) + std::sin(yaw_) * t;
        const Over o = over(x, y);
        if (eyeZ_ - top_ + tanPitch * std::hypot(x + o.x - eyeX_, y + o.y - eyeY_) <= o.up) {
            return t;
        }
    }
    return std::nullopt;
}

// The painted building shows on the floor behind and beside its model: tiles near there that show
// only ground, in its place. Once for a map, as its models come in.
void View3D::planGround(const Frame& f)
{
    if (!modelsUp()) {
        return;
    }
    std::vector<const AssetPack::Placement*> now;
    for (const AssetPack::Placement* p : placed_) {
        if (!p->hidden.empty() && !p->floored && store_->ready(p->mesh)) {
            now.push_back(p);
        }
    }
    if (now == groundOf_) {
        return;
    }
    groundOf_ = std::move(now);
    ground_.clear();
    groundPoints_.clear();
    const auto& tiles = f.view.tiles_;
    constexpr float kHalf = 23; // (a tile: a diamond this far each way from its middle)
    struct Part {
        std::uint32_t tile;
        std::vector<SDL_FPoint> points;
    };
    const auto areaOf = [](std::span<const SDL_FPoint> p) {
        float a = 0;
        for (std::size_t i = 0; i < p.size(); ++i) {
            const SDL_FPoint& q = p[(i + 1) % p.size()];
            a += p[i].x * q.y - q.x * p[i].y;
        }
        return std::abs(a) / 2;
    };
    std::vector<SDL_FPoint> cut, next;
    std::vector<Part> parts;
    std::vector<std::pair<std::uint32_t, SDL_FPoint>> clear; // tiles that show none of it, and their middles
    for (const AssetPack::Placement* p : groundOf_) {
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (const auto& outline : p->hidden) {
            for (const SDL_FPoint& q : outline) {
                x0 = std::min(x0, q.x);
                y0 = std::min(y0, q.y);
                x1 = std::max(x1, q.x);
                y1 = std::max(y1, q.y);
            }
        }
        constexpr float kAround = 300;
        parts.clear();
        clear.clear();
        for (std::uint32_t t = 0; t < tiles.size(); ++t) {
            const float cx = tiles[t].x + kHalf, cy = tiles[t].y + kHalf;
            if (cx < x0 - kAround || cy < y0 - kAround || cx > x1 + kAround || cy > y1 + kAround) {
                continue;
            }
            const std::size_t before = parts.size();
            float covered = 0;
            for (const auto& outline : p->hidden) {
                cut.assign(outline.begin(), outline.end());
                // Within the tile's four sides.
                for (int side = 0; side < 4 && cut.size() > 2; ++side) {
                    const float nx = side & 1 ? 1.0f : -1.0f, ny = side & 2 ? 1.0f : -1.0f;
                    const auto out = [&](const SDL_FPoint& q) { return nx * (q.x - cx) + ny * (q.y - cy) - kHalf; };
                    next.clear();
                    for (std::size_t i = 0; i < cut.size(); ++i) {
                        const SDL_FPoint a = cut[i], b = cut[(i + 1) % cut.size()];
                        const float da = out(a), db = out(b);
                        if (da <= 0) {
                            next.push_back(a);
                        }
                        if ((da < 0) != (db < 0) && da != db) {
                            const float s = da / (da - db);
                            next.push_back({a.x + (b.x - a.x) * s, a.y + (b.y - a.y) * s});
                        }
                    }
                    cut.swap(next);
                }
                if (const float area = cut.size() > 2 ? areaOf(cut) : 0; area > 0.5f) {
                    covered += area;
                    parts.push_back({t, cut});
                }
            }
            if (covered == 0) {
                clear.push_back({t, {cx, cy}});
            } else if (covered > 2 * kHalf * kHalf - 2) {
                parts.resize(before);
                parts.push_back({t, {{cx, cy - kHalf}, {cx + kHalf, cy}, {cx, cy + kHalf}, {cx - kHalf, cy}}});
            }
        }
        // Each from one of the few nearest: plain tiles before the painting's own, which don't fit together elsewhere.
        const auto& floors = f.view.things_.floors;
        std::uint32_t last = ~0u, from = 0;
        std::vector<std::pair<float, std::uint32_t>> near;
        for (const Part& part : parts) {
            const auto& t = tiles[part.tile];
            if (part.tile != last) {
                last = part.tile;
                near.clear();
                for (const auto& [i, c] : clear) {
                    const auto& other = tiles[i];
                    const bool painted = other.floor < floors.size() && floors[other.floor].name.find("Facade") != std::string::npos;
                    near.emplace_back(std::hypot(c.x - t.x - kHalf, c.y - t.y - kHalf) * (painted ? 2.0f : 1.0f) + (other.edges.empty() ? 0.0f : 60.0f), i);
                }
                const std::size_t few = std::min<std::size_t>(near.size(), 5);
                if (few == 0) {
                    break;
                }
                std::ranges::partial_sort(near, near.begin() + static_cast<std::ptrdiff_t>(few));
                const auto seed = static_cast<std::uint32_t>(t.x) * 73856093u ^ static_cast<std::uint32_t>(t.y) * 19349663u;
                from = near[(seed >> 7) % few].second;
            }
            ground_.push_back({from, t.x - tiles[from].x, t.y - tiles[from].y, static_cast<std::uint32_t>(groundPoints_.size()),
                               static_cast<std::uint32_t>(part.points.size())});
            groundPoints_.insert(groundPoints_.end(), part.points.begin(), part.points.end());
        }
    }
    std::ranges::stable_sort(ground_, {}, &Ground::tile);
}

void View3D::drawGround(const Frame& f, SDL_Renderer* renderer, const Camera& camera)
{
    for (std::size_t i = 0; i < ground_.size();) {
        const std::uint32_t tile = ground_[i].tile;
        const auto& t = f.view.tiles_[tile];
        const Sprite* s = nullptr;
        openVerts_.clear();
        openIndices_.clear();
        float tw = 0, th = 0;
        for (; i < ground_.size() && ground_[i].tile == tile; ++i) {
            const Ground& g = ground_[i];
            const SDL_FRect at = camera.toScreen(t.x + g.dx, t.y + g.dy, 46, 46);
            if (at.x + at.w < 0 || at.y + at.h < 0 || at.x > static_cast<float>(camera.viewWidth) || at.y > static_cast<float>(camera.viewHeight)) {
                continue;
            }
            if (!s) {
                s = f.sprites.usingPack() ? f.view.hdTile(t, f.sprites) : nullptr;
                if (!s) {
                    const auto* ref = f.view.floorRef(t.floor, t.variant);
                    s = ref ? f.sprites.get(*ref) : nullptr;
                }
                if (!s || !SDL_GetTextureSize(s->texture, &tw, &th) || tw <= 0 || th <= 0) {
                    s = nullptr;
                    continue;
                }
            }
            const int first = static_cast<int>(openVerts_.size());
            for (std::uint32_t k = 0; k < g.count; ++k) {
                const SDL_FPoint& p = groundPoints_[g.first + k];
                const float u = (p.x - t.x - g.dx) / 46, v = (p.y - t.y - g.dy) / 46;
                openVerts_.push_back({{at.x + u * at.w, at.y + v * at.h}, {1, 1, 1, 1}, {(s->rect.x + u * s->rect.w) / tw, (s->rect.y + v * s->rect.h) / th}});
            }
            for (int k = 1; k + 1 < static_cast<int>(g.count); ++k) {
                openIndices_.insert(openIndices_.end(), {first, first + k, first + k + 1});
            }
        }
        if (s && !openIndices_.empty()) {
            SDL_RenderGeometry(renderer, s->texture, openVerts_.data(), static_cast<int>(openVerts_.size()), openIndices_.data(),
                               static_cast<int>(openIndices_.size()));
        }
    }
}

// The floor open where models go down through it (pits, stairs, lifts): into its texture, last of all.
void View3D::openFloor(const Frame& f)
{
    if (!modelsUp() || !floorTexture_) {
        return;
    }
    openVerts_.clear();
    openIndices_.clear();
    const auto polygon = [&](std::span<const SDL_FPoint> points, SDL_FColor colour) {
        const int at = static_cast<int>(openVerts_.size());
        for (const SDL_FPoint& p : points) {
            openVerts_.push_back({{(p.x - floorLeft_) * floorTexelsPerUnit_, (p.y - floorTop_) * floorTexelsPerUnit_}, colour, {0, 0}});
        }
        for (int i = 1; i + 1 < static_cast<int>(points.size()); ++i) {
            openIndices_.insert(openIndices_.end(), {at, at + i, at + i + 1});
        }
    };
    std::vector<SDL_FPoint> turned;
    for (const AssetPack::Placement* p : placed_) {
        if (p->floored && store_->ready(p->mesh)) {
            for (const auto& outline : p->hidden) {
                polygon(outline, {0, 0, 0, 0});
            }
        }
    }
    for (const Stand& s : stands_) {
        const AssetPack::Mesh& mesh = assets_->meshes()[s.variant->mesh];
        if (mesh.hole.empty()) {
            continue;
        }
        const Variant& v = *s.variant;
        const float a = v.yaw * kPi / 180;
        const float c = std::cos(a) * v.size, n = std::sin(a) * v.size;
        turned.clear();
        for (const SDL_FPoint& p : mesh.hole) {
            const float px = v.mirror ? -p.x : p.x;
            turned.push_back({s.x + v.dx + px * c - p.y * n, s.y + v.dy + px * n + p.y * c});
        }
        polygon(turned, {0, 0, 0, 0});
    }
    if (openIndices_.empty()) {
        return;
    }
    SDL_Texture* const previous = SDL_GetRenderTarget(f.renderer);
    SDL_BlendMode blend = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(f.renderer, &blend);
    SDL_SetRenderTarget(f.renderer, floorTexture_);
    SDL_SetRenderDrawBlendMode(f.renderer, SDL_BLENDMODE_NONE);
    SDL_RenderGeometry(f.renderer, nullptr, openVerts_.data(), static_cast<int>(openVerts_.size()), openIndices_.data(),
                       static_cast<int>(openIndices_.size()));
    SDL_SetRenderDrawBlendMode(f.renderer, blend);
    SDL_SetRenderTarget(f.renderer, previous);
}

ModelStore::View View3D::viewNumbers(const Frame& f) const
{
    // (View3D::drawDepth's numbers.)
    const float kFar = std::max(4000.0f, top_ + (above_ >= 1 ? 2000.0f : 3200.0f));
    const float nearest = std::max(kNear, top_ - 2000);
    ModelStore::View view;
    view.eyeX = camX_;
    view.eyeY = camY_;
    view.aboutX = eyeX_;
    view.aboutY = eyeY_;
    view.eyeZ = eyeZ_;
    view.cos = cos_;
    view.sin = sin_;
    view.across = focal_ / (static_cast<float>(viewW_) / 2);
    view.ownLens = ownFocal() / focal_;
    view.yDepth = 1 - 2 * horizon_ / static_cast<float>(viewH_);
    view.yUp = 2 * focal_ / static_cast<float>(viewH_);
    view.zDepth = kFar / (kFar - nearest);
    view.zNear = -nearest * kFar / (kFar - nearest);
    view.high = static_cast<float>(viewH_);
    view.fogEnd = above_ >= 1 ? 1e9f : seen() + clearer() + top_;
    view.fogLength = seen() - fadeFrom();
    view.clock = static_cast<float>(std::fmod(f.time / 30, static_cast<double>(FirePass::kRound)));
    view.through = seeThrough(view.zDepth, view.zNear);
    if (view.through[7] > 0) {
        constexpr float kGone = 0.45f, kThere = 0.7f; // (of the way from the camera to us)
        view.close = {std::max(view.zDepth + view.zNear / (boom_ * kGone), 0.0f), std::max(view.zDepth + view.zNear / (boom_ * kThere), 0.0f)};
    }
    return view;
}

void View3D::beginAssets(const Frame& f)
{
    planAssets(f);
    if (depth_) {
        depth_->setFires(nullptr);
    }
    if (!modelsUp()) {
        gatherAssets(f);
        beyond_.on = false;
        return;
    }
    const ModelStore::View view = viewNumbers(f);
    store_->begin(view);
    store_->setOrdered(flat());
    if (depth_ && !firesTried_) {
        firesTried_ = true;
        fires_ = FirePass::create(*depth_);
    }
    if (fires_) {
        fires_->begin(view, f.time / 30, fog::hides(f.air.haze, above()));
        depth_->setFires(fires_.get());
        stirFires(f);
    }
    if (const LightMap* light = f.light) {
        store_->setLight([light](float x, float y) { return light->sample(x, y); });
    } else {
        store_->setLight({});
    }
    if (assetsAskedMs_ != 0 && assetsThereMs_ == 0 && store_->settled()) {
        assetsThereMs_ = SDL_GetTicks();
    }
    store_->setFine(shadowsOn_);
    store_->flow(f.time / 30);
    gatherAssets(f);
    lookBeyond(f);
}

// NOXSDL_VIEW3D_DEBUG's lines: how long a map's models took to come, and what a frame draws.
void View3D::logAssets(int frames)
{
    if (!modelsUp() || frames <= 0) {
        return;
    }
    const auto& s = store_->stats();
    constexpr double kMb = 1048576.0;
    const auto n = static_cast<std::uint32_t>(frames);
    SDL_Log("view3d: models: %u parts, %u draws, %u triangles, %u light samples a frame, %.2f ms to upload (%.1f the longest); %.1f MB held%s",
            s.instances / n, s.draws / n, s.triangles / n, s.lightSamples / n, s.uploadMs / frames, s.longestMs, static_cast<double>(s.bytes) / kMb,
            store_->settled() ? "" : ", more on their way");
    if (assetsAskedMs_ != 0 && assetsThereMs_ != 0) {
        SDL_Log("view3d: the map's models were there within %llu ms (%.1f MB asked for, the limit %.0f MB)",
                static_cast<unsigned long long>(assetsThereMs_ - assetsAskedMs_), static_cast<double>(s.sentFor) / kMb,
                static_cast<double>(s.limit) / kMb);
        assetsAskedMs_ = 0;
    }
    SDL_Log("view3d: %d far things drawn", beyond_.drawn);
    store_->countAfresh();
}

} // namespace noxsdl

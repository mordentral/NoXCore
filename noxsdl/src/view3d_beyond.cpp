// The 3D view past the near world (view3d_far.hpp): which of the map's walls and things stand there, block by block, what
// of them is in view and not behind a wall, and the ground painted.
#include "view3d.hpp"

#include "view3d_laps.hpp"
#include "render_target.hpp"

#include "noxcore/things/object_class.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <utility>

namespace noxsdl {

namespace oc = nox::things::ObjectClass;

namespace {

constexpr float kCell = 23;
constexpr int kCells = Beyond::kBlockCells;
constexpr float kBlock = kCells * kCell;
constexpr float kBlockReach = kBlock * std::numbers::sqrt2_v<float> / 2 + 60; // (with what stands at its edge)
constexpr float kWallReach = 24;
constexpr float kHides = 1400;    // walls further off than this aren't asked what they hide
constexpr float kLeast = 3;       // pixels: what's smaller isn't drawn
constexpr int kFills = 8;         // blocks looked at again a frame, once a map's all are there
constexpr std::uint64_t kLampsMs = 2000;
constexpr float kDegree = std::numbers::pi_v<float> / 180;

// The arms of a wall piece, by direction, from its cell's middle to its corners (view3d.cpp's).
constexpr std::uint8_t kEdgeFlags[] = {0x09, 0x06, 0x0F, 0x0B, 0x07, 0x0D, 0x0E, 0x03, 0x05, 0x0C, 0x0A};
struct Arm {
    std::uint8_t flag;
    int dx, dy;
};
constexpr Arm kArms[4] = {{1, 1, -1}, {4, 1, 1}, {8, -1, 1}, {2, -1, -1}}; // (in the order of a WallAsset's ends)

std::uint8_t armsOf(const nox::map::Wall& w)
{
    const std::size_t dir = w.direction & 0x7F;
    return dir < std::size(kEdgeFlags) ? kEdgeFlags[dir] : std::uint8_t{0};
}

} // namespace

// Whether another wall of its kind meets a wall's arm at its corner.
bool View3D::wallGoesOn(const Frame& f, const nox::map::Wall& w, std::size_t arm)
{
    const int px = w.x + (kArms[arm].dx > 0 ? 1 : 0), py = w.y + (kArms[arm].dy > 0 ? 1 : 0); // the corner
    constexpr struct {
        int dx, dy;
        std::uint8_t flag;
    } kRound[4] = {{-1, -1, 4}, {0, -1, 8}, {-1, 0, 1}, {0, 0, 2}};
    return std::ranges::any_of(kRound, [&](const auto& r) {
        const int x = px + r.dx, y = py + r.dy;
        if (x < 0 || y < 0 || x > 255 || y > 255 || (x == w.x && y == w.y)) {
            return false;
        }
        const nox::map::Wall* other = f.view.wallByKey(MapView::wallKey(static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y)));
        return other && other->material == w.material && (armsOf(*other) & r.flag) != 0;
    });
}

bool View3D::wallCloses(const Frame& f, const nox::map::Wall& w) const
{
    const auto& walls = f.view.things_.walls;
    constexpr std::uint32_t kBlocksSight = 1, kSeenThrough = 4;
    return w.material < walls.size() && (walls[w.material].flags & (kBlocksSight | kSeenThrough)) == kBlocksSight &&
           !((w.direction & 0x7F) <= 1 && f.view.windows_.contains(MapView::wallKey(w.x, w.y)));
}

// A block's walls and things as they are now.
void View3D::fillBlock(const Frame& f, int column, int row)
{
    Beyond::Block& block = beyond_.blocks[static_cast<std::size_t>(row * Beyond::kBlocks + column)];
    block.stale = false;
    block.things.clear();
    block.flames.clear();
    block.closed.clear();
    block.top = 0;
    const auto& all = f.view.walls();
    const auto put = [&](Beyond::Thing t) {
        block.top = std::max(block.top, t.top);
        block.things.push_back(t);
    };
    // (The walls about it too: what hangs on them may be in this block.)
    f.view.wallGrid().find(column * kCells - 2, row * kCells - 2, column * kCells + kCells + 1, row * kCells + kCells + 1, beyond_.found);
    beyond_.lines.clear();
    for (const std::uint32_t index : beyond_.found) {
        const nox::map::Wall& w = all[index];
        const WallAsset* asset = wallAsset(f, w);
        const float height = asset ? wallTop(*asset, asset->high != nullptr, 0) : wallHeight(f, w.material) * (1 + wallRaise_);
        const float x = static_cast<float>(w.x) * kCell + 11.5f, y = static_cast<float>(w.y) * kCell + 11.5f;
        const std::uint8_t arms = armsOf(w);
        const bool own = w.x / kCells == column && w.y / kCells == row;
        const bool closed = own && wallCloses(f, w);
        for (const Arm& arm : kArms) {
            if (arms & arm.flag) {
                const float bx = x + static_cast<float>(arm.dx) * 11.5f, by = y + static_cast<float>(arm.dy) * 11.5f;
                beyond_.lines.push_back({x, y, bx, by, height, asset ? asset->half : 3.0f, asset != nullptr});
                if (closed) {
                    block.closed.push_back({x, y, bx, by, height * 0.9f}); // (its top isn't even)
                }
            }
        }
        if (!own || !asset) {
            continue;
        }
        const auto piece = [&](const AssetPack::Variant& v) {
            const float tall = wallScale(*asset, asset->high != nullptr, 0);
            put({v.mesh, v.farMesh, ModelStore::Matrix::stood(x, y, 0, v.yaw, v.size, tall, v.mirror), x, y, kWallReach, height, true, v.mirror, false});
        };
        const auto& ends = asset->high ? asset->highEnds : asset->ends;
        piece(asset->high ? *asset->high : *asset->piece);
        for (std::size_t i = 0; i < 4; ++i) {
            if ((arms & kArms[i].flag) && ends[i] && !wallGoesOn(f, w, i)) {
                piece(*ends[i]);
            }
        }
    }
    const float left = static_cast<float>(column) * kBlock, top = static_cast<float>(row) * kBlock;
    std::swap(wallLines_, beyond_.lines); // (hangOnWall's)
    const float above = std::exchange(above_, 0.0f); // (as in first person)
    f.view.objectGrid_.find(left, top, left + kBlock, top + kBlock, beyond_.found);
    for (const std::uint32_t index : beyond_.found) {
        const auto& o = f.view.objects_[index];
        if (o.x < left || o.y < top || o.x >= left + kBlock || o.y >= top + kBlock || !o.art || o.plate ||
            (o.art->classes & (oc::Monster | oc::Player)) || hiddenWhileOff(*o.art, o.enabled)) {
            continue;
        }
        const AssetPack::Thing* thing = assetOf(*o.art);
        const bool lit = (o.art->classes & oc::Light) != 0 && o.enabled;
        const auto burn = [&](float x, float y, float z, float width, float height) {
            block.flames.push_back({&flameOf(*o.art), x, y, z, width, height, o.x, o.y, o.extent});
            block.top = std::max(block.top, z + height);
        };
        if (const AssetPack::Flame* look = !thing && lit && !o.art->hanging ? &flameOf(*o.art) : nullptr; look && (look->flags & AssetPack::Flame::Free)) {
            const Over on = overThing(o.x, o.y);
            burn(o.x + on.x, o.y + on.y, std::max(o.art->z - look->height / 2 - 1, 0.0f) + on.up, look->width, look->height); // (addFreeFire's)
            continue;
        }
        const auto* image = thing ? mapObjectImage(*o.art, o.extent, o.doorAngle, o.frame, o.enabled, o.xStatus, o.xStatusSince, f.time) : nullptr;
        if (!image) {
            continue;
        }
        Stand s;
        s.art = o.art;
        s.image = image;
        const SDL_FPoint by = joinedBy(o);
        s.x = o.x + by.x;
        s.y = o.y + by.y;
        if (o.doorAngle && (thing->flags & AssetPack::Door)) {
            s.door = *o.doorAngle;
        }
        if (!pickVariant(s, *thing, image)) {
            continue;
        }
        const StandPlace at = placeOf(s);
        const AssetPack::Mesh& mesh = assets_->meshes()[s.variant->mesh];
        put({s.variant->mesh, s.variant->farMesh, ModelStore::Matrix::stood(at.x, at.y, at.z, at.yaw, s.variant->size, at.tall, s.variant->mirror),
             at.x, at.y, meshReach(mesh) * s.variant->size, at.z + mesh.hi[1] * s.variant->size * at.tall, false, s.variant->mirror,
             (thing->flags & AssetPack::SelfLit) != 0, s.variant->shine, o.x, o.y});
        if (lit || !(thing->flags & AssetPack::FiresIfLit)) {
            const auto& m = block.things.back().at.m;
            for (const AssetPack::Fire& fire : s.variant->fires) {
                burn(m[0] * fire.x + m[1] * fire.y + m[2] * fire.z + m[3], m[4] * fire.x + m[5] * fire.y + m[6] * fire.z + m[7],
                     m[8] * fire.x + m[9] * fire.y + m[10] * fire.z + m[11], fire.width * s.variant->size, fire.height * s.variant->size);
            }
        }
    }
    std::swap(wallLines_, beyond_.lines);
    above_ = above;
    block.behind.assign(block.things.size() + block.flames.size(), 0);
    block.looked = 0;
}

// Where the map has a door between walls that are higher than it in first person, the wall over it: the pack's piece for the
// way it runs, of the set of a wall beside it. None over a gate (as high as that wall's foot is, or higher).
void View3D::findLintels(const Frame& f)
{
    lintels_.clear();
    const auto& walls = f.view.things_.walls;
    const auto wallAt = [&](int x, int y) {
        return x < 0 || y < 0 || x > 255 || y > 255 ? nullptr : f.view.wallByKey(MapView::wallKey(static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y)));
    };
    for (const std::size_t index : f.view.doorObjects_) {
        const auto& o = f.view.objects_[index];
        const int px = static_cast<int>(std::lround(o.x / kCell)), py = static_cast<int>(std::lround(o.y / kCell)); // its hinge
        if (!o.art) {
            continue;
        }
        const AssetPack::Thing* thing = assetOf(*o.art);
        float high = 0;
        for (const AssetPack::Variant& v : thing ? std::span(thing->variants) : std::span<const AssetPack::Variant>()) {
            high = std::max(high, assets_->meshes()[v.mesh].hi[1] * v.size * (1 + wallRaise_));
        }
        for (int i = 0; i < 4; ++i) {
            const int x = px - (i & 1), y = py - (i >> 1);
            if (x < 0 || y < 0 || x > 255 || y > 255 || !f.view.doorWalls_.test(MapView::wallKey(static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y)))) {
                continue;
            }
            // Through the hinge: "\" from its north-west and south-east cells, "/" from the others. The walls it goes on from: past
            // either of its ends, or past another leaf's.
            const bool down = i == 0 || i == 3;
            const WallAsset* beside = nullptr;
            const AssetPack::Variant* piece = nullptr;
            // (Of the set most of them are; else the nearest one's.)
            std::array<const nox::map::Wall*, 4> round{};
            constexpr std::array<int, 4> kSteps{-1, 1, -2, 2};
            std::ranges::transform(kSteps, round.begin(), [&](int step) { return wallAt(x + step, down ? y + step : y - step); });
            const std::array<const nox::map::Wall*, 4> all = round;
            std::ranges::stable_sort(round, std::greater{}, [&](const nox::map::Wall* w) {
                return w ? std::ranges::count_if(all, [&](const nox::map::Wall* o) { return o && o->material == w->material; }) : 0;
            });
            for (const nox::map::Wall* w : round) {
                const WallAsset* asset = w && w->material < walls.size() && !piece ? wallAsset(f, *w) : nullptr;
                const AssetPack::Thing* over = asset && asset->high ? assets_->find("Wall_" + walls[w->material].name + (down ? "_over_01_tall" : "_over_00_tall")) : nullptr;
                if (over) {
                    beside = asset;
                    piece = over->find(AssetPack::Picture::Any, 0, -1);
                }
            }
            // (A wall's own piece may run on over the door as a beam.)
            for (int step = -3; piece && step <= 3; ++step) {
                const nox::map::Wall* w = step ? wallAt(x + step, down ? y + step : y - step) : nullptr;
                const WallAsset* asset = w && w->material < walls.size() ? wallAsset(f, *w) : nullptr;
                if (asset && asset->high) {
                    SDL_FPoint foot[4];
                    footprint(assets_->meshes()[asset->high->mesh], *asset->high, static_cast<float>(w->x) * kCell + 11.5f, static_cast<float>(w->y) * kCell + 11.5f,
                              asset->high->yaw, -4, foot);
                    const float cx = static_cast<float>(x) * kCell + 11.5f, cy = static_cast<float>(y) * kCell + 11.5f;
                    int in = 0;
                    for (int k = 0; k < 4; ++k) {
                        const SDL_FPoint& p = foot[k];
                        const SDL_FPoint& q = foot[(k + 1) % 4];
                        in += (q.x - p.x) * (cy - p.y) - (q.y - p.y) * (cx - p.x) >= 0 ? 1 : -1;
                    }
                    piece = std::abs(in) == 4 ? nullptr : piece;
                }
            }
            if (piece && high < assets_->meshes()[piece->mesh].lo[1] + 8) {
                lintels_.push_back({static_cast<float>(x) * kCell + 11.5f, static_cast<float>(y) * kCell + 11.5f, piece, beside});
            }
        }
    }
}

void View3D::addLintels()
{
    if (!modelsUp() || flat()) {
        return;
    }
    for (const Lintel& l : lintels_) {
        const float distance = std::hypot(l.x - eyeX_, l.y - eyeY_);
        const float tall = wallScale(*l.wall, true, above_);
        if (distance > far3d::kSeen || !inSight(l.x, l.y, kWallReach) || hidden(l.x, l.y, kWallReach, assets_->meshes()[l.piece->mesh].hi[1])) {
            continue;
        }
        const std::uint32_t mesh = l.piece->mesh;
        if (!store_->ready(mesh)) {
            continue;
        }
        const auto at = ModelStore::Matrix::stood(l.x, l.y, 0, l.piece->yaw, l.piece->size, tall, l.piece->mirror);
        if (distance > far3d::kNearby) {
            store_->addFar(mesh, at, l.piece->mirror, false, 0, {{{255, 255, 255}, {255, 255, 255}}});
        } else {
            store_->add(mesh, at, {}, l.piece->mirror, l.x, l.y, kWallReach);
        }
    }
}

// The map's lamps, for its own light.
void View3D::lightBeyond(const Frame& f)
{
    std::vector<FarLight::Lamp> lamps;
    const auto frame = static_cast<std::uint32_t>(std::max(f.time, 0.0));
    for (const auto& l : f.view.lights()) {
        const LightSource s = l.at(frame);
        if (l.enabled && !s.glow && !s.cone && s.intensity > 1) {
            lamps.push_back({s.x, s.y, s.intensity, s.color, s.anti});
        }
    }
    beyond_.light.clearWalls();
    if (shadowsOn_) {
        for (const auto& w : f.view.walls()) {
            if (wallCloses(f, w)) {
                beyond_.light.wall(w.x, w.y, armsOf(w));
            }
        }
    }
    beyond_.light.build(lamps, shadowsOn_);
    beyond_.litMs = SDL_GetTicks();
    beyond_.lampsStale = false;
    beyond_.lampsStopped = shadowsOn_;
}

void View3D::lookBeyond(const Frame& f)
{
    beyond_.on = !flat();
    if (!beyond_.floorTried) {
        beyond_.floorTried = true;
        beyond_.floor = FarFloor::create(*depth_);
    }
    const bool fresh = beyond_.map != f.view.serial() || beyond_.of != store_.get();
    if (fresh) {
        beyond_.map = f.view.serial();
        beyond_.of = store_.get();
        beyond_.wallsBuilt = f.view.wallsBuilt();
        beyond_.wallsAre.fill(0);
        for (auto& b : beyond_.blocks) {
            b.stale = true;
        }
        beyond_.lampsStale = true;
        beyond_.litMs = 0;
        beyond_.empty = true;
        beyond_.sinceMs = SDL_GetTicks();
        std::array<float, 4> area{1e9f, 1e9f, 0, 0};
        for (const auto& t : f.view.tiles_) {
            area = {std::min(area[0], t.x), std::min(area[1], t.y), std::max(area[2], t.x + 46), std::max(area[3], t.y + 46)};
        }
        if (beyond_.floor) {
            beyond_.floor->begin(area[0] < area[2] ? area : std::array<float, 4>{0, 0, 46, 46});
        }
    }
    if (beyond_.empty || beyond_.wallsBuilt != f.view.wallsBuilt()) {
        findLintels(f);
        // The blocks whose walls are others now, and those beside them.
        beyond_.wallsBuilt = f.view.wallsBuilt();
        std::array<std::uint32_t, Beyond::kBlocks * Beyond::kBlocks> are{};
        for (const auto& w : f.view.walls()) {
            const std::uint32_t is = (std::uint32_t{w.x} << 24 | std::uint32_t{w.y} << 16 | std::uint32_t{w.material} << 8 | w.variant) * 0x9E3779B1u ^ w.direction;
            are[static_cast<std::size_t>(w.y / kCells * Beyond::kBlocks + w.x / kCells)] += is * 0x85EBCA6Bu + 1;
        }
        for (int row = 0; row < Beyond::kBlocks; ++row) {
            for (int column = 0; column < Beyond::kBlocks; ++column) {
                const auto i = static_cast<std::size_t>(row * Beyond::kBlocks + column);
                if (are[i] == beyond_.wallsAre[i]) {
                    continue;
                }
                for (int y = std::max(row - 1, 0); y <= std::min(row + 1, Beyond::kBlocks - 1); ++y) {
                    for (int x = std::max(column - 1, 0); x <= std::min(column + 1, Beyond::kBlocks - 1); ++x) {
                        beyond_.blocks[static_cast<std::size_t>(y * Beyond::kBlocks + x)].stale = true;
                    }
                }
            }
        }
        beyond_.wallsAre = are;
        beyond_.lampsStale = beyond_.lampsStale || shadowsOn_;
    }
    if (f.view.touched_.any()) {
        for (std::size_t i = 0; i < beyond_.blocks.size(); ++i) {
            beyond_.blocks[i].stale = beyond_.blocks[i].stale || f.view.touched_.test(i);
        }
        f.view.touched_.reset();
        beyond_.lampsStale = true;
    }
    bool changed = false;
    int fills = std::exchange(beyond_.empty, false) ? Beyond::kBlocks * Beyond::kBlocks : kFills;
    for (std::size_t i = 0; i < beyond_.blocks.size() && fills > 0; ++i) {
        if (beyond_.blocks[i].stale) {
            fillBlock(f, static_cast<int>(i) % Beyond::kBlocks, static_cast<int>(i) / Beyond::kBlocks);
            --fills;
            changed = true;
        }
    }
    if ((beyond_.lampsStale && SDL_GetTicks() - beyond_.litMs > kLampsMs) || beyond_.litMs == 0 || beyond_.lampsStopped != shadowsOn_) {
        lightBeyond(f);
    }
    store_->setFarFloor(beyond_.floor.get());
    store_->setFarLight(flat() ? nullptr : &beyond_.light, f.light && !flat() ? f.light->ambient() : Rgb{255, 255, 255});
    if (flat()) {
        return; // (it's all got ready, for the way down)
    }

    // What the walls hide from here.
    const std::array<float, 4> eye{eyeX_, eyeY_, eyeZ_, above_ > 0 ? 1.0f : 0.0f};
    if (changed || eye != beyond_.eye) {
        beyond_.eye = eye;
        ++beyond_.looks;
        beyond_.skyline.begin(eyeX_, eyeY_, std::min(eyeZ_, far3d::kLooks));
        for (int row = 0; above_ <= 0 && row < Beyond::kBlocks; ++row) {
            for (int column = 0; column < Beyond::kBlocks; ++column) {
                const auto& b = beyond_.blocks[static_cast<std::size_t>(row * Beyond::kBlocks + column)];
                const float x = (static_cast<float>(column) + 0.5f) * kBlock, y = (static_cast<float>(row) + 0.5f) * kBlock;
                if (b.closed.empty() || std::hypot(x - eyeX_, y - eyeY_) > kHides) {
                    continue;
                }
                for (const auto& l : b.closed) {
                    beyond_.skyline.wall(l.ax, l.ay, l.bx, l.by, l.top);
                }
            }
        }
    }
    addBeyond();
}

bool View3D::hidden(float x, float y, float reach, float top) const
{
    return beyond_.on && above_ <= 0 && beyond_.skyline.hides(x, y, reach, top);
}

void View3D::addBehind(const Frame& f)
{
    if (!beyond_.on || eyeZ_ < far3d::kLooks + 25 || above_ > 0 || !floorTexture_) {
        return;
    }
    // (The doors' leaves too, those one doesn't see through. The skyline's made afresh whenever the eye moves.)
    for (const std::size_t index : f.view.doorObjects_) {
        const auto& o = f.view.objects_[index];
        if (pickFrom_ > 0 && std::hypot(o.x - eyeX_, o.y - eyeY_) < boom_ + 46) {
            continue; // (third person: one beside the camera isn't drawn, and hides nothing)
        }
        if (o.doorAngle && o.art && !(o.art->subclasses & nox::things::ObjectSubclass::DoorGate) && std::hypot(o.x - eyeX_, o.y - eyeY_) < kHides) {
            const SDL_Point leaf = doorLeaf(*o.doorAngle);
            beyond_.skyline.door(o.x, o.y, o.x + static_cast<float>(leaf.x), o.y + static_cast<float>(leaf.y));
        }
    }
    Batch batch{floorTexture_, nullptr, static_cast<int>(tris_.size()), 0, 255, true};
    batch.foot[3] = 0;
    constexpr int kWays = Skyline::kWays;
    constexpr float kNearer = 0.996f; // (over the ground, along the way it's seen)
    const float spread = static_cast<float>(viewW_) / 2 / focal_;
    const auto at = [&](const std::array<float, 2>& way, float distance) {
        ClipVertex v;
        v.p = toCam(eyeX_ + way[0] * distance, eyeY_ + way[1] * distance, 0);
        v.p = {v.p.x * kNearer, v.p.depth * kNearer, v.p.up * kNearer};
        v.c = {0, 0, 0, 1};
        return v;
    };
    const auto edge = [&](int i, float own) {
        const float beside = beyond_.skyline.ground((i + kWays) % kWays);
        return beside > 0 && beside < own * 1.3f && own < beside * 1.3f ? (own + beside) / 2 : own;
    };
    for (int i = 0; i < kWays; ++i) {
        const float distance = beyond_.skyline.ground(i);
        const std::array<float, 2> a = Skyline::edge(i), b = Skyline::edge(i + 1);
        const float ahead = a[0] * cos_ + a[1] * sin_, across = std::abs(a[1] * cos_ - a[0] * sin_);
        if (distance <= 0 || ahead < 0 || across > ahead * spread + 0.02f) {
            continue;
        }
        const float da = edge(i - 1, distance), db = edge(i + 1, distance);
        for (const auto& [from, to] : {std::pair{0.0f, fadeFrom()}, std::pair{fadeFrom(), seen() + 40}}) {
            const ClipVertex quad[4] = {at(a, std::max(da, from)), at(b, std::max(db, from)), at(b, std::max(to, db)), at(a, std::max(to, da))};
            emit(batch, quad, 4);
        }
    }
    if (batch.count > 0) {
        items_.push_back({1e8f, false, static_cast<int>(batches_.size())});
        batches_.push_back(batch);
    }
}

void View3D::addBeyond()
{
    int kept = 0;
    for (int row = 0; row < Beyond::kBlocks; ++row) {
        for (int column = 0; column < Beyond::kBlocks; ++column) {
            auto& b = beyond_.blocks[static_cast<std::size_t>(row * Beyond::kBlocks + column)];
            if (b.things.empty() && b.flames.empty()) {
                continue;
            }
            const float x = (static_cast<float>(column) + 0.5f) * kBlock, y = (static_cast<float>(row) + 0.5f) * kBlock;
            const float distance = std::hypot(x - eyeX_, y - eyeY_);
            if (distance - kBlockReach > far3d::kSeen || distance + kBlockReach < far3d::kNearby || !inSight(x, y, kBlockReach)) {
                continue;
            }
            if (b.looked != beyond_.looks) {
                b.looked = beyond_.looks;
                b.hidden = hidden(x, y, kBlockReach, b.top);
                for (std::size_t i = 0; !b.hidden && i < b.things.size(); ++i) {
                    const auto& t = b.things[i];
                    b.behind[i] = hidden(t.x, t.y, t.reach, t.top) ? 1 : 0;
                }
                for (std::size_t i = 0; !b.hidden && i < b.flames.size(); ++i) {
                    const auto& l = b.flames[i];
                    b.behind[b.things.size() + i] = hidden(l.x, l.y, l.width, l.z + l.height) ? 1 : 0;
                }
            }
            if (b.hidden) {
                continue;
            }
            for (std::size_t i = 0; i < b.things.size(); ++i) {
                const auto& t = b.things[i];
                if (b.behind[i]) {
                    continue;
                }
                // (Those nearer are the near world's: addWalls and gatherAssets go by the same places.)
                const float d = std::hypot((t.wall ? t.x : t.ownX) - eyeX_, (t.wall ? t.y : t.ownY) - eyeY_);
                if (d <= (t.wall ? far3d::kNearby + 40 : far3d::kNearby) || d > far3d::kSeen || std::max(t.reach * 2, t.top) * focal_ < kLeast * d ||
                    !inSight(t.x, t.y, t.reach)) {
                    continue;
                }
                const std::uint32_t mesh = t.farMesh != AssetPack::kNone && store_->ready(t.farMesh) ? t.farMesh : t.mesh;
                if (store_->ready(mesh)) {
                    store_->addFar(mesh, t.at, t.mirrored, t.selfLit, t.shine, {{{255, 255, 255}, {255, 255, 255}}});
                    ++kept;
                }
            }
            for (std::size_t i = 0; fires_ && i < b.flames.size(); ++i) {
                const auto& l = b.flames[i];
                const float d = std::hypot(l.ownX - eyeX_, l.ownY - eyeY_);
                if (!b.behind[b.things.size() + i] && d > far3d::kNearby && d < far3d::kSeen && l.height * focal_ > kLeast * d) {
                    addFire(*l.look, 0, l.seed, l.x, l.y, l.z, l.width, l.height);
                }
            }
        }
    }
    beyond_.drawn = kept;
}

// More of the ground further off, for as long as a frame can spare.
void View3D::paintBeyond(const Frame& f)
{
    const std::uint64_t since = SDL_GetTicks() - beyond_.sinceMs;
    if (!modelsUp() || !beyond_.floor || sideEye_ || !beyond_.floor->begun() ||
        (since < 6000 && !std::ranges::all_of(placed_, [&](const auto* p) { return store_->ready(p->mesh); }))) {
        return;
    }
    const std::uint64_t spareNs = since < 2000 ? 4'000'000 : 1'000'000; // (as the map comes up: more)
    const std::uint64_t from = SDL_GetTicksNS();
    SDL_Texture* const previous = SDL_GetRenderTarget(f.renderer);
    SDL_FPoint corner;
    SDL_Rect on;
    bool begun = false;
    while ((!begun || SDL_GetTicksNS() - from < spareNs) && beyond_.floor->next(eyeX_, eyeY_, corner, on)) {
        if (!begun) {
            SDL_Texture* const canvas = beyond_.floor->canvas(f.renderer);
            if (!canvas) {
                return;
            }
            SDL_SetRenderTarget(f.renderer, canvas);
            SDL_SetRenderDrawColor(f.renderer, 0, 0, 0, SDL_ALPHA_OPAQUE);
            SDL_RenderClear(f.renderer);
            begun = true;
        }
        SDL_SetRenderViewport(f.renderer, &on);
        paintPiece(f, corner);
        SDL_SetRenderViewport(f.renderer, nullptr);
    }
    if (begun) {
        SDL_SetRenderTarget(f.renderer, previous);
    }
}

void View3D::paintPiece(const Frame& f, SDL_FPoint corner)
{
    constexpr float kTexels = FarFloor::kPieceSide / FarFloor::kPieceUnits;
    Camera from;
    from.zoom = kTexels;
    from.viewWidth = from.viewHeight = FarFloor::kPieceSide;
    from.x = corner.x + FarFloor::kPieceUnits / 2;
    from.y = corner.y + FarFloor::kPieceUnits / 2;
    f.view.drawTiles(f.renderer, from, f.sprites, false);
    if (!ground_.empty()) {
        drawGround(f, f.renderer, from);
    }
    // What lies on it (drawFloorTexture's), but what has a model.
    constexpr float kRound = 200;
    f.view.objectGrid_.find(corner.x - kRound, corner.y - kRound, corner.x + FarFloor::kPieceUnits + kRound, corner.y + FarFloor::kPieceUnits + kRound,
                            beyond_.found);
    for (const bool decals : {true, false}) {
        for (const std::uint32_t index : beyond_.found) {
            const auto& o = f.view.objects_[index];
            if (!o.art || o.plate || !floorType(*o.art) || o.art->floorDecal != decals || assetOf(*o.art)) {
                continue;
            }
            const auto* image = mapObjectImage(*o.art, o.extent, o.doorAngle, o.frame, o.enabled, o.xStatus, o.xStatusSince, f.time);
            const Sprite* s = !image ? nullptr : o.colours ? f.sprites.tinted(*image, *o.colours) : f.sprites.get(*image);
            if (s) {
                f.view.drawSprite(f.renderer, f.sprites, from, *s, o.x - o.art->halfWidth, o.y - o.art->halfHeight - o.art->z, Rgb{255, 255, 255});
            }
        }
    }
    shareLava(f, corner.x, corner.y, FarFloor::kPieceUnits, kTexels);
}

} // namespace noxsdl

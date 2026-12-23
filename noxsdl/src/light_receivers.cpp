// Where the scene's things are looked at for the shadows on them (light_receivers.hpp).
#include "light_receivers.hpp"

#include "map_view.hpp"
#include "sprite_cache.hpp"
#include "thing_art.hpp"

#include "noxcore/client/sight.hpp"
#include "noxcore/client/state_draw.hpp"
#include "noxcore/things/object_class.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

namespace {

namespace oc = nox::things::ObjectClass;
using lightshadow::besideLeaf;
using lightshadow::Point;
using lightshadow::Receiver;

constexpr float kCell = 23; // a wall cell
constexpr std::uint32_t kGate = 4; // the DOOR subclass GATE: bars, which light goes through
/// How near a fixed thing's middle is to a wall to be set in it, and a wall hanging's to hang on it.
constexpr float kInWall = 3;
constexpr float kHangsBy = 8;
/// How high a wall's light is looked at: about as high as its picture shows.
constexpr float kWallHeight = 72;

/// (x, y) as everything's test place.
Receiver at(float x, float y)
{
    Receiver r;
    r.x = r.wallX = r.objectX = x;
    r.y = r.wallY = r.objectY = y;
    return r;
}

void testAt(Receiver& r, Point p)
{
    r.wallX = r.objectX = p.x;
    r.wallY = r.objectY = p.y;
}

Point beside(const nox::map::Wall& w, Point from)
{
    return lightshadow::besideWall(nox::client::wallArms(static_cast<std::uint8_t>(w.direction & 0x7F)),
                                   (static_cast<float>(w.x) + 0.5f) * kCell, (static_cast<float>(w.y) + 0.5f) * kCell, from);
}

} // namespace

float standingHeight(const TypeArt& art, SpriteCache* sprites)
{
    if (art.extentBox) {
        return art.zSizeMax;
    }
    if (art.standing >= 0) {
        return art.standing;
    }
    // (A creature drawn in layers, a player or an NPC, has no picture of its own to go by.)
    constexpr float kPersonHeight = 45;
    if (art.drawFn == DrawFn::NPC || art.draw.kind == nox::things::DrawKind::Player) {
        return art.standing = std::max(art.zSizeMax, kPersonHeight);
    }
    // (The original picture's pixels: no texture made of one that may never be drawn.)
    if (art.still && !sprites) {
        return art.zSizeMax;
    }
    art.standing = std::max(0.0f, art.zSizeMax);
    if (art.still) {
        sprites->lookAt(sprites->indexOf(*art.still), [&](const nox::video::DecodedImage& picture) {
            art.standing = std::max(art.standing, static_cast<float>(picture.height) - 2 * art.extentRadius);
        });
    }
    return art.standing;
}

bool lies(const TypeArt& art, std::uint8_t animState, std::uint32_t xStatus)
{
    // (The states creatures lie dead in: monsters' and players'.)
    constexpr std::uint8_t kMonsterDead = 10;
    constexpr std::uint8_t kPlayerDead = 2;
    return ((art.classes & oc::Monster) && animState == kMonsterDead) || ((art.classes & oc::Player) && animState == kPlayerDead) ||
           ((art.classes & oc::MonsterGenerator) && nox::client::generatorHoldsLast(xStatus));
}

bool stopsLight(const MapView& view, const nox::things::ThingDb& things, const nox::map::Wall& wall, bool windowsToo)
{
    const std::uint16_t key = MapView::wallKey(wall.x, wall.y);
    return wall.material < things.walls.size() && (things.walls[wall.material].flags & 1) && !view.doorWalls().test(key) &&
           (windowsToo || !view.windows().contains(key));
}

bool wallBetween(const MapView& view, const nox::things::ThingDb& things, Point a, Point b)
{
    const auto cell = [](float v) { return std::clamp(static_cast<int>(std::floor(v / kCell)), 0, 255); };
    for (int cy = cell(std::min(a.y, b.y)); cy <= cell(std::max(a.y, b.y)); ++cy) {
        for (int cx = cell(std::min(a.x, b.x)); cx <= cell(std::max(a.x, b.x)); ++cx) {
            const nox::map::Wall* w = view.wallByKey(MapView::wallKey(static_cast<std::uint8_t>(cx), static_cast<std::uint8_t>(cy)));
            if (!w || !stopsLight(view, things, *w)) {
                continue;
            }
            const Point middle{(static_cast<float>(cx) + 0.5f) * kCell, (static_cast<float>(cy) + 0.5f) * kCell};
            bool crossed = false;
            nox::client::eachWallArm(w->direction, [&](float dx, float dy) {
                crossed = crossed || lightshadow::meet({a.x, a.y, b.x, b.y}, {middle.x, middle.y, middle.x + dx, middle.y + dy});
            });
            if (crossed) {
                return true;
            }
        }
    }
    return false;
}

Receiver LightReceivers::wall(const nox::map::Wall& w, bool front) const
{
    // (The falloff where drawWalls takes a wall's light: 23x + 11, 23y + 11.)
    Receiver r = at(w.x * kCell + 11, w.y * kCell + 11);
    r.high = kWallHeight;
    testAt(r, beside(w, front ? Point{r.x, r.y + kCell} : Point{eyeX_, eyeY_}));
    return r;
}

LightReceivers::OnWall LightReceivers::wallBy(float x, float y, float near) const
{
    OnWall on;
    if (!(std::abs(x) < 1e6f && std::abs(y) < 1e6f)) {
        return on;
    }
    const auto cell = [](float v) { return std::clamp(static_cast<int>(std::floor(v / kCell)), 0, 255); };
    float best = near * near;
    for (int cy = cell(y - near); cy <= cell(y + near); ++cy) {
        for (int cx = cell(x - near); cx <= cell(x + near); ++cx) {
            const nox::map::Wall* w = view_.wallByKey(MapView::wallKey(static_cast<std::uint8_t>(cx), static_cast<std::uint8_t>(cy)));
            if (!w || !stopsLight(view_, things_, *w)) {
                continue;
            }
            const float mx = (static_cast<float>(cx) + 0.5f) * kCell - x;
            const float my = (static_cast<float>(cy) + 0.5f) * kCell - y;
            nox::client::eachWallArm(w->direction, [&](float ax, float ay) {
                const float t = std::clamp(-(mx * ax + my * ay) / (ax * ax + ay * ay), 0.0f, 1.0f);
                const float px = mx + ax * t;
                const float py = my + ay * t;
                if (px * px + py * py < best) {
                    best = px * px + py * py;
                    on.wall = w;
                }
            });
        }
    }
    // Clearly to one side of it, it's on that side; else, in the wall, we see it on ours.
    constexpr float kWithin = 2;
    if (on.wall) {
        on.beside = beside(*on.wall, best < kWithin * kWithin ? Point{eyeX_, eyeY_} : Point{x, y});
    }
    return on;
}

Receiver LightReceivers::thing(const TypeArt& art, float x, float y, float z, std::uint8_t doorAngle) const
{
    Receiver r = at(x, y);
    if (art.below) {
        return r; // (it lies on the floor, and is lit as the floor)
    }
    if (art.classes & oc::Door) {
        r.high = kWallHeight;
        const SDL_Point to = doorLeaf(doorAngle);
        const Point leaf{static_cast<float>(to.x), static_cast<float>(to.y)};
        // (Seen end on, neither of its sides is the lower one: ours, then.)
        constexpr float kEndOn = 4;
        const Point from = std::abs(leaf.x) > kEndOn ? Point{x + leaf.x / 2, y + leaf.y / 2 + kCell} : Point{eyeX_, eyeY_};
        testAt(r, (art.subclasses & kGate) ? Point{x + leaf.x / 2, y + leaf.y / 2} : besideLeaf(x, y, leaf, from));
        return r;
    }
    if (art.hanging || (art.airborne && (art.classes & oc::Immobile))) { // (a painting; a switch, a chain)
        r.low = z + art.zSizeMin;
        r.high = z + std::max(art.zSizeMin, art.zSizeMax);
        if (const OnWall on = wallBy(x, y, kHangsBy); on.wall) {
            testAt(r, on.beside); // (as the piece of wall it's on)
            r.low = 0;
            r.high = kWallHeight;
        }
        return r;
    }
    r.low = z + art.zSizeMin;
    r.high = z + std::max(art.zSizeMin, standingHeight(art, &sprites_));
    if (art.classes & oc::Immobile) {
        // Set in a wall (a crystal, a bookcase), which mustn't shade it. It casts a shadow of its own
        // all the same: the objects are looked for short of its edge as ever.
        if (const OnWall on = wallBy(x, y, kInWall); on.wall) {
            r.wallX = on.beside.x;
            r.wallY = on.beside.y;
        }
    }
    r.reaches = true;
    if (art.extentBox) {
        // (The half sides from the corners: boxCorners' order is the top, left, right, bottom one.)
        const auto c = nox::client::SightRegion::boxCorners(art.extentWidth, art.extentHeight);
        r.a = {(c[4] - c[0]) / 2, (c[5] - c[1]) / 2};
        r.b = {(c[0] - c[2]) / 2, (c[1] - c[3]) / 2};
    } else {
        r.radius = art.extentRadius;
    }
    return r;
}

} // namespace noxsdl

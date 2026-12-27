// What stands in the way of the lights (light_occluders.hpp): the caster filter and its shapes.
#include "light_occluders.hpp"

#include "app.hpp"
#include "light_receivers.hpp"

#include "noxcore/client/sight.hpp"
#include "noxcore/things/object_class.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

namespace noxsdl {

namespace {

namespace oc = nox::things::ObjectClass;

constexpr std::uint32_t kInvisible = 1u << 0; // the enchantment (a drawable's buffs)
constexpr std::uint32_t kNoTarget = 0x4000; // the MONSTER subclass NO_TARGET: the fish, under water
// The least a thing is to cast a shadow: its radius, its box's longer side, its height.
constexpr float kLeastRadius = 5;
constexpr float kLeastSide = 6;
constexpr float kLeastHeight = 12;
constexpr float kLeafLength = 32;
// The highest an item that lies on the floor is.
constexpr float kFlat = 5;
// How much higher each of a lift's pictures shows its platform, and by which its shadow is all there.
constexpr float kLiftStep = 3.4f;
constexpr float kLiftUp = 4;

/// A creature that's drawn and seen on the screen (liveSprites' own tests), and may be known of.
bool creatureCasts(const nox::client::HeadlessClient& client, std::uint16_t netCode, const nox::client::Drawable& d, const TypeArt& a,
                   const Interpolator::Position& at, const SightMap* sight)
{
    const bool own = netCode == client.netCode();
    if ((a.drawFn == DrawFn::NPC || a.drawFn == DrawFn::Maiden) && !client.world().npc(netCode)) {
        return false; // (nothing's drawn of it without its record)
    }
    if (a.classes & oc::Monster) {
        // (9: dying, 10: dead.)
        if (client.frame() > d.lastSeenFrame + 5 && d.animState != 9 && d.animState != 10) {
            return false;
        }
    } else {
        // An observer isn't there, nor a dedicated server's host, who is no player.
        const auto player = client.world().players().find(netCode);
        if ((!own && client.frame() > d.lastSeenFrame + 5) || player == client.world().players().end() ||
            (player->second.status & 1)) {
            return false;
        }
    }
    // (Not one off the screen's edge: its shadow would come into view before it does.)
    return own || !sight || sight->drawableSeenOnScreen(a, SightMap::liveKey(netCode), at.x, at.y, at.z, d.special.value_or(0), d.drawn);
}

/// A lift: down it's the floor, up its platform stands over it, with its own picture for each height.
bool isLift(const TypeArt& art) { return art.extentBox && (art.classes & oc::Elevator); }
bool liftDown(const TypeArt& art, std::uint8_t frame) { return isLift(art) && frame == 0; }
/// How much higher than down, and how much of its shadow there is there (of anything else: all).
float liftRise(const TypeArt& art, std::uint8_t frame) { return isLift(art) ? static_cast<float>(frame) * kLiftStep : 0; }
float liftShadow(const TypeArt& art, std::uint8_t frame) { return isLift(art) ? std::min(static_cast<float>(frame) / kLiftUp, 1.0f) : 1; }

/// Whether one of those lies flat. (By their names what the data doesn't tell from what stands.)
bool liesFlat(const TypeArt& art)
{
    const auto named = [&](std::string_view part) { return art.name.find(part) != std::string::npos; };
    if (art.classes & oc::Pickup) {
        return art.zSizeMax <= kFlat || (art.classes & oc::Key) || named("Torch") || named("Amulet");
    }
    return named("OnGround") || named("Carcass") || named("Rubble");
}

bool solidCasts(const TypeArt& art, SpriteCache& sprites)
{
    if (art.casts) {
        return *art.casts;
    }
    // (AIRBORNE and IMMOBILE: a switch or chain fixed on a wall. An EXIT that doesn't block sight is
    // the ground or the stairs it's on. The Extent... types line the fronts of buildings, unseen, and
    // a Ghost shows only from near by.)
    const bool person = art.drawFn == DrawFn::NPC || art.draw.kind == nox::things::DrawKind::Player;
    if ((art.classes & (oc::Pickup | oc::Missile | oc::Fire)) || art.below || art.hanging || !art.solid || art.editorOnly ||
        (art.airborne && (art.classes & oc::Immobile)) || ((art.classes & oc::Exit) && !art.shadow) || art.name.starts_with("Extent") ||
        art.ghost || ((art.classes & oc::Monster) && (art.subclasses & kNoTarget)) || (!art.still && !person) || (art.classes & oc::Door) ||
        (art.extentBox ? std::max(art.extentWidth, art.extentHeight) < kLeastSide : art.extentRadius < kLeastRadius)) {
        art.casts = false;
    } else {
        art.casts = art.shadow || standingHeight(art, &sprites) >= kLeastHeight;
    }
    return *art.casts;
}

} // namespace

bool castsSlightly(const TypeArt& art, SpriteCache& sprites)
{
    if (art.slightFor == sprites.masksSerial()) {
        return art.slight;
    }
    art.slightFor = sprites.masksSerial();
    art.slight = false;
    const bool item = (art.classes & (oc::Pickup | oc::Flag)) != 0;
    if (!art.still || art.hanging || art.airborne || art.editorOnly || !(art.extentRadius > 0) ||
        (art.classes & (oc::Missile | oc::Fire | oc::Player | oc::Door | oc::Exit)) || art.name.find("Shadow") != std::string::npos) {
        return false;
    }
    if (isLift(art)) {
        // (Only the pictures of it up have a shadow. The lit one's, in the Land of the Dead, have none.)
        return art.slight = !art.draw.images.empty() && sprites.hasPaintedShadow(sprites.indexOf(art.draw.images.back()));
    }
    // (Not the ground itself and piers; nor a fish, under water.)
    if (!item && ((art.extentBox && art.below) || ((art.classes & oc::Monster) && (art.subclasses & kNoTarget)) ||
                  art.ghost || solidCasts(art, sprites))) {
        return false;
    }
    return art.slight = item || sprites.hasPaintedShadow(sprites.indexOf(*art.still));
}

bool castsShadow(const TypeArt& art, SpriteCache& sprites) { return solidCasts(art, sprites) || castsSlightly(art, sprites); }

bool shadowOfCaster(const TypeArt& art, ThingArt& types, SpriteCache& sprites)
{
    if (!art.castersShadow) {
        // (Named after it: StreetLamp1Shadow, OgrePostShadowSkull1, DruidRockShadow1 of a DruidRockTall1,
        // DunMirThroneShadow of a DunMirThroneBack. The trader's tent's stay: its roof casts none.)
        constexpr std::string_view kShadow = "Shadow";
        art.castersShadow = false;
        if (const auto at = art.name.find(kShadow); at != std::string::npos) {
            for (const std::string_view part : {"", "Tall", "Back"}) {
                const TypeArt* a = types.get(std::string(art.name).replace(at, kShadow.size(), part));
                art.castersShadow = *art.castersShadow || (a && castsShadow(*a, sprites));
            }
        }
    }
    return *art.castersShadow;
}

bool onlyCastersShadow(const TypeArt& art, ThingArt& types, SpriteCache& sprites)
{
    // (The masks have a shadow to take out only of those with something left after it.)
    return shadowOfCaster(art, types, sprites) && !(art.still && sprites.hasPaintedShadow(sprites.indexOf(*art.still)));
}

bool losesPaintedShadow(const TypeArt& art, ThingArt& types, SpriteCache& sprites)
{
    const bool wallLamp = art.airborne && (art.classes & oc::Light) && (art.classes & oc::Immobile);
    return wallLamp || castsShadow(art, sprites) || shadowOfCaster(art, types, sprites);
}

const LightOccluders::Shape& LightOccluders::shapeOf(SpriteCache& sprites, const TypeArt& art, bool fallen)
{
    const auto [it, fresh] = (fallen ? fallen_ : shapes_).try_emplace(&art);
    Shape& s = it->second;
    if (!fresh) {
        return s;
    }
    if (art.classes & oc::Door) {
        s.kind = (art.subclasses & nox::things::ObjectSubclass::DoorGate) ? Shape::Kind::None : Shape::Kind::Door;
        return s;
    }
    if (!castsShadow(art, sprites)) {
        return s;
    }
    if (fallen || castsSlightly(art, sprites)) {
        s.kind = Shape::Kind::Round;
        s.radius = art.extentRadius;
        s.slight = true;
        s.lies = !fallen && !liesFlat(art) ? 0.0f : art.classes & (oc::Weapon | oc::Wand) ? lightshadow::kThinLies : lightshadow::kLies;
        s.based = !(s.lies > 0) && (art.classes & oc::Pickup);
        s.top = s.lies > 0 ? kFlat : std::max(standingHeight(art, &sprites), kFlat);
        // (An apple is far smaller than the circle it's picked up by.)
        standsNarrow(art, sprites);
        s.foot = art.foot->wide < s.radius ? art.foot->wide : 0.0f;
        return s;
    }
    if (standsNarrow(art, sprites)) {
        s.footX = art.foot->x;
        s.footY = art.foot->y;
        s.foot = art.foot->radius;
    } else if (art.foot->several) {
        s.foot = -1;
    }
    s.top = standingHeight(art, &sprites);
    s.endless = art.shadow;
    if (art.extentBox) {
        // (boxCorners gives the top, left, right and bottom corner: here round the edge.)
        const auto c = nox::client::SightRegion::boxCorners(art.extentWidth, art.extentHeight);
        s.kind = Shape::Kind::Box;
        s.corners = {c[4], c[5], c[6], c[7], c[2], c[3], c[0], c[1]};
        for (std::size_t i = 0; i < 4; ++i) {
            s.radius = std::max(s.radius, std::hypot(c[i * 2], c[i * 2 + 1]));
        }
    } else {
        s.kind = Shape::Kind::Round;
        s.radius = art.extentRadius;
    }
    return s;
}

bool LightOccluders::add(const Shape& shape, float x, float y, float z, std::uint8_t angle, std::uint32_t key,
                         const std::array<float, 4>& area)
{
    const float reach = shape.kind == Shape::Kind::Door ? kLeafLength : shape.radius;
    if (shape.kind == Shape::Kind::None || x + reach < area[0] || y + reach < area[1] || x - reach > area[2] || y - reach > area[3]) {
        return false;
    }
    if (shape.kind == Shape::Kind::Door) {
        const SDL_Point leaf = doorLeaf(angle);
        walls_.push_back({x, y, x + static_cast<float>(leaf.x), y + static_cast<float>(leaf.y)});
        return false;
    }
    if (!(shape.top + z > 0) && !(shape.endless && z >= 0)) {
        return false;
    }
    casters_.push_back({x, y, shape.radius, shape.kind == Shape::Kind::Box, shape.corners, shape.top + z, shape.endless, key, -1, shape.slight, shape.lies, z, shape.based,
                        shape.footX, shape.footY, shape.foot});
    return true;
}

std::span<const lightshadow::Segment> LightOccluders::highWalls()
{
    if (windows_.empty()) {
        return walls_;
    }
    high_ = walls_;
    high_.insert(high_.end(), windows_.begin(), windows_.end());
    return high_;
}

void LightOccluders::gather(App& app, const std::set<std::uint32_t>& liveCodes, const SightMap* sight, const std::array<float, 4>& area)
{
    walls_.clear();
    windows_.clear();
    casters_.clear();
    contacts_.clear();
    if (shapesFor_ != app.sprites->masksSerial()) {
        shapesFor_ = app.sprites->masksSerial();
        shapes_.clear();
        fallen_.clear();
    }
    const MapView& view = *app.view;
    const auto inView = [&](float x, float y, float reach) {
        return x + reach >= app.camera.left() && x - reach <= app.camera.right() && y + reach >= app.camera.top() && y - reach <= app.camera.bottom();
    };
    // The walls: each arm from its cell's middle to a corner.
    constexpr float kCell = 23;
    const auto cell = [](float v) { return static_cast<int>(std::floor(v / kCell)); };
    view.wallGrid().find(cell(area[0]), cell(area[1]), cell(area[2]), cell(area[3]), found_);
    for (const std::uint32_t i : found_) {
        const nox::map::Wall& w = view.walls()[i];
        const bool stops = stopsLight(view, app.things, w);
        if (!stops && !(app.light.sun() && stopsLight(view, app.things, w, true))) {
            continue;
        }
        std::vector<lightshadow::Segment>& into = stops ? walls_ : windows_;
        const float x = (static_cast<float>(w.x) + 0.5f) * kCell;
        const float y = (static_cast<float>(w.y) + 0.5f) * kCell;
        nox::client::eachWallArm(w.direction, [&](float dx, float dy) { into.push_back({x, y, x + dx, y + dy}); });
    }
    app.dynamic.outlines.begin(*app.sprites);
    view.objectsNear(area[0], area[1], area[2], area[3], [&](const MapView::PlacedObject& o) {
        if ((!app.live || !liveCodes.contains(o.extent)) && !liftDown(o.art, o.frame)) {
            const Shape& shape = shapeOf(*app.sprites, o.art, lies(o.art, 0, o.xStatus));
            if (!add(shape, o.x, o.y, 0, o.doorAngle, LightSource::mapOwner(o.extent), area)) {
                return;
            }
            if (throwsOutline(o.art, *app.sprites)) {
                casters_.back().outline = app.dynamic.outlines.placed(o.art, view.pictureOf(o, *app.sprites), liftShadow(o.art, o.frame));
                casters_.back().top += liftRise(o.art, o.frame);
            }
            if (!shape.slight && inView(o.x, o.y, shape.radius) && view.seen(o, sight)) {
                contacts_.push_back(casters_.size() - 1);
            }
        }
    });
    if (!app.live) {
        return;
    }
    const auto& client = app.live->client();
    for (const auto& [netCode, d] : client.world().drawables()) {
        const TypeArt* a = app.art->get(d.typeId);
        // (`told`: the server has hidden it, and it only fades out where it was last seen.)
        if (!a || hiddenWhileOff(*a, d.enabled, client.world().game().gameFlags) || d.fade.told || (d.buffs & kInvisible)) {
            continue;
        }
        const Shape& shape = shapeOf(*app.sprites, *a, lies(*a, d.animState, d.xStatus));
        const std::uint8_t frame = d.frame.value_or(std::uint8_t{0});
        if (shape.kind == Shape::Kind::None || liftDown(*a, frame)) {
            continue;
        }
        auto at = app.interpolator.position(netCode, d);
        at.z = drawnHeight(app, netCode, d, at.z);
        const bool creature = (a->classes & (oc::Monster | oc::Player)) != 0;
        if (creature && !creatureCasts(client, netCode, d, *a, at, sight)) {
            continue;
        }
        if (!add(shape, at.x, at.y, at.z, d.special.value_or(0), LightSource::liveOwner(netCode), area)) {
            continue;
        }
        // (A sleeping Mimic is a chest, and chests throw wedges.)
        if (throwsOutline(*a, *app.sprites) && !(a->mimic && d.animState == 0)) {
            // One coming in at the screen's edge shows its shape a little at a time, not before itself.
            constexpr float kComesIn = 40;
            const float in = std::min({at.x - app.camera.left(), app.camera.right() - at.x, at.y - app.camera.top(), app.camera.bottom() - at.y});
            const bool all = !creature || netCode == client.netCode();
            const float strength = all ? liftShadow(*a, frame) : std::clamp(in / kComesIn, 0.0f, 1.0f);
            casters_.back().outline = app.dynamic.outlines.live(netCode, at.z, strength, shape.lies > 0);
            casters_.back().top = (shape.top + liftRise(*a, frame)) * app.dynamic.outlines.scale(casters_.back().outline) + at.z;
        }
        if (!shape.slight && inView(at.x, at.y, shape.radius) &&
            (creature || !sight || sight->drawableSeen(*a, SightMap::liveKey(netCode), at.x, at.y, at.z, d.special.value_or(0), d.drawn))) {
            contacts_.push_back(casters_.size() - 1);
        }
    }
}

std::vector<const lightshadow::Caster*> LightOccluders::standing() const
{
    constexpr float kOn = 6; // (units off it at most)
    std::vector<const lightshadow::Caster*> out;
    for (const std::size_t i : contacts_) {
        if (std::abs(casters_[i].lift) < kOn) {
            out.push_back(&casters_[i]);
        }
    }
    return out;
}

} // namespace noxsdl

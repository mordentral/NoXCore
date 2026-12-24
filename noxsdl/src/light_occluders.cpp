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

/// A creature that's drawn and seen on the screen (liveSprites' own tests), and may be known of.
bool creatureCasts(const nox::client::HeadlessClient& client, std::uint16_t netCode, const nox::client::Drawable& d, const TypeArt& a,
                   const Interpolator::Position& at, const SightMap* sight)
{
    const bool own = netCode == client.netCode();
    if ((a.drawFn == DrawFn::NPC || a.drawFn == DrawFn::Maiden) && !client.world().npc(netCode)) {
        return false; // (nothing's drawn of it without its record)
    }
    if (a.classes & oc::Monster) {
        // (9: dying.)
        if (client.frame() > d.lastSeenFrame + 5 && d.animState != 9) {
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

} // namespace

bool castsShadow(const TypeArt& art, SpriteCache& sprites)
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

const LightOccluders::Shape& LightOccluders::shapeOf(SpriteCache& sprites, const TypeArt& art)
{
    const auto [it, fresh] = shapes_.try_emplace(&art);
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
    casters_.push_back({x, y, shape.radius, shape.kind == Shape::Kind::Box, shape.corners, shape.top + z, shape.endless, key});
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
        if ((!app.live || !liveCodes.contains(o.extent)) && !lies(o.art, 0, o.xStatus)) {
            const Shape& shape = shapeOf(*app.sprites, o.art);
            if (!add(shape, o.x, o.y, 0, o.doorAngle, LightSource::mapOwner(o.extent), area)) {
                return;
            }
            if (throwsOutline(o.art, *app.sprites)) {
                casters_.back().outline = app.dynamic.outlines.placed(o.art, view.pictureOf(o, *app.sprites));
            }
            if (inView(o.x, o.y, shape.radius) && view.seen(o, sight)) {
                contacts_.push_back({casters_.size() - 1, 0});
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
        if (!a || hiddenWhileOff(*a, d.enabled, client.world().game().gameFlags) || d.fade.told || (d.buffs & kInvisible) || lies(*a, d.animState, d.xStatus)) {
            continue;
        }
        const Shape& shape = shapeOf(*app.sprites, *a);
        if (shape.kind == Shape::Kind::None) {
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
            casters_.back().outline = app.dynamic.outlines.live(netCode, at.z, all ? 1.0f : std::clamp(in / kComesIn, 0.0f, 1.0f));
            casters_.back().top = shape.top * app.dynamic.outlines.scale(casters_.back().outline) + at.z;
        }
        if (inView(at.x, at.y, shape.radius) &&
            (creature || !sight || sight->drawableSeen(*a, SightMap::liveKey(netCode), at.x, at.y, at.z, d.special.value_or(0), d.drawn))) {
            contacts_.push_back({casters_.size() - 1, at.z});
        }
    }
}

std::vector<const lightshadow::Caster*> LightOccluders::standing() const
{
    constexpr float kOn = 6; // (units off it at most)
    std::vector<const lightshadow::Caster*> out;
    for (const Contact& c : contacts_) {
        if (std::abs(c.lift) < kOn) {
            out.push_back(&casters_[c.caster]);
        }
    }
    return out;
}

void LightOccluders::drawContacts(SDL_Renderer* renderer, const Camera& camera)
{
    // Each a dark middle that fades out across the extent's edge: its corners, or a circle's.
    constexpr int kRound = 16;
    constexpr float kDark = 0.45f;
    constexpr float kInside = 4; // units, but no more than kMost of the way to the middle
    constexpr float kMost = 0.4f;
    constexpr float kOutside = 4;
    constexpr float kHigh = 48; // as far off the floor (or down a lift's shaft), none
    vertices_.clear();
    indices_.clear();
    const float left = camera.left();
    const float top = camera.top();
    for (const Contact& c : contacts_) {
        const lightshadow::Caster& a = casters_[c.caster];
        const float dark = kDark * (1 - std::abs(c.lift) / kHigh);
        if (!(dark > 0)) {
            continue;
        }
        const int first = static_cast<int>(vertices_.size());
        const auto put = [&](float dx, float dy, float alpha) {
            vertices_.push_back({{(a.x + dx - left) * camera.zoom, (a.y + dy - top) * camera.zoom}, {0, 0, 0, alpha}, {0, 0}});
        };
        put(0, 0, dark);
        const int sides = a.box ? 4 : kRound;
        // (A box's halves of its sides: the way from its middle to each side, and how far that is.)
        const auto& k = a.corners;
        const float ux = (k[2] - k[0]) / 2, uy = (k[3] - k[1]) / 2, vx = (k[4] - k[2]) / 2, vy = (k[5] - k[3]) / 2;
        const float u = std::max(std::hypot(ux, uy), 1.0f), v = std::max(std::hypot(vx, vy), 1.0f);
        const auto side = [&](int i, float by, float alpha) { // corner i, or place i of the circle, `by` further out
            if (a.box) {
                const float s = (i == 1 || i == 2 ? 1 : -1) * (1 + by / u);
                const float t = (i == 2 || i == 3 ? 1 : -1) * (1 + by / v);
                put(ux * s + vx * t, uy * s + vy * t, alpha);
            } else {
                const float turn = static_cast<float>(i) * 2 * SDL_PI_F / kRound;
                put(std::cos(turn) * (a.radius + by), std::sin(turn) * (a.radius + by), alpha);
            }
        };
        const float inside = std::min(kInside, kMost * (a.box ? std::min(u, v) : a.radius));
        for (int i = 0; i < sides; ++i) {
            side(i, -inside, dark);
            side(i, kOutside, 0);
        }
        for (int i = 0; i < sides; ++i) {
            const int in = first + 1 + i * 2;
            const int next = first + 1 + (i + 1) % sides * 2;
            for (const int corner : {first, in, next, in, in + 1, next + 1, in, next + 1, next}) {
                indices_.push_back(corner);
            }
        }
    }
    if (indices_.empty()) {
        return;
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(renderer, nullptr, vertices_.data(), static_cast<int>(vertices_.size()), indices_.data(),
                       static_cast<int>(indices_.size()));
}

} // namespace noxsdl

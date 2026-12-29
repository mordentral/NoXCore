// ThingArt (thing_art.hpp): thing.bin types decoded into TypeArt once each, and the image and
// animation frame a drawable shows for its pose.
#include "thing_art.hpp"

#include "effects_draw.hpp"
#include "scene_order.hpp"

#include "noxcore/client/fade.hpp"
#include "noxcore/client/state_draw.hpp"
#include "noxcore/things/modifier.hpp"
#include "noxcore/things/object_class.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <exception>

namespace noxsdl {

namespace {

/// Leading integers of an attribute value such as "128 128".
template <std::size_t N>
std::array<int, N> readInts(std::string_view text)
{
    std::array<int, N> out{};
    std::size_t n = 0;
    const char* p = text.data();
    const char* end = text.data() + text.size();
    while (n < N && p < end) {
        while (p < end && (*p == ' ' || *p == '\t')) {
            ++p;
        }
        const auto [next, ec] = std::from_chars(p, end, out[n]);
        if (ec != std::errc{}) {
            break;
        }
        ++n;
        p = next;
    }
    return out;
}

// The animation's frame for the pose (null with no frames), and in `blend` the one after it.
const nox::things::ImageRef* frameAt(const std::vector<nox::things::ImageRef>& frames, nox::things::AnimPlayback kind,
                                     std::uint8_t delay, const Pose& pose, FrameBlend* blend)
{
    if (frames.empty()) {
        return nullptr;
    }
    const AnimationStep step = animationStep(kind, frames.size(), delay, pose);
    if (blend && step.phase > 0) {
        *blend = {&frames[step.next], step.phase};
    }
    if (blend) {
        blend->laps = step.laps;
    }
    return &frames[step.frame];
}

/// A type's still, or null.
const nox::things::ImageRef* stillOf(const TypeArt& art)
{
    return art.still ? &*art.still : nullptr;
}

/// The DRAW function by name (TypeArt::drawFn).
DrawFn drawFnOf(std::string_view name)
{
    static constexpr std::pair<std::string_view, DrawFn> kNames[] = {
        {"DoorDraw", DrawFn::Door},
        {"NPCDraw", DrawFn::NPC},
        {"MaidenDraw", DrawFn::Maiden},
        {"MonsterDraw", DrawFn::Monster},
        {"FlagDraw", DrawFn::Flag},
        {"SlaveDraw", DrawFn::Slave},
        {"PressurePlateDraw", DrawFn::PressurePlate},
        {"HarpoonDraw", DrawFn::Harpoon},
        {"MagicDraw", DrawFn::Magic},
        {"MagicMissileDraw", DrawFn::MagicMissile},
        {"PixieDraw", DrawFn::Pixie},
        {"SpiderSpitDraw", DrawFn::SpiderSpit},
        {"PlayerWaypointDraw", DrawFn::PlayerWaypoint},
        {"ArrowDraw", DrawFn::Arrow},
        {"WeakArrowDraw", DrawFn::WeakArrow},
        {"LevelUpDraw", DrawFn::LevelUp},
        {"OblivionUpDraw", DrawFn::OblivionUp},
        {"BlueRainDraw", DrawFn::BlueRain},
        {"BoulderDraw", DrawFn::Boulder},
        {"MonsterGeneratorDraw", DrawFn::MonsterGenerator},
        {"GlyphDraw", DrawFn::Glyph},
        {"StaticRandomDraw", DrawFn::StaticRandom},
        {"BlackPowderDraw", DrawFn::BlackPowder},
    };
    for (const auto& [n, fn] : kNames) {
        if (n == name) {
            return fn;
        }
    }
    return DrawFn::Other;
}

/// The CLIENTUPDATE function by name (TypeArt::updateFn).
UpdateFn updateFnOf(std::string_view name)
{
    static constexpr std::pair<std::string_view, UpdateFn> kNames[] = {
        {"FistUpdateDraw", UpdateFn::Fist},
        {"MeteorUpdateDraw", UpdateFn::Meteor},
        {"PitifulFireballUpdateDraw", UpdateFn::PitifulFireball},
        {"WeakFireballUpdateDraw", UpdateFn::WeakFireball},
        {"FireballUpdateDraw", UpdateFn::Fireball},
        {"StrongFireballUpdateDraw", UpdateFn::StrongFireball},
        {"TitanFireballUpdateDraw", UpdateFn::TitanFireball},
        {"MagicMissileUpdateDraw", UpdateFn::MagicMissile},
        {"MagicUpdateDraw", UpdateFn::Magic},
        {"SparkleTrailUpdateDraw", UpdateFn::SparkleTrail},
        {"DeathBallUpdateDraw", UpdateFn::DeathBall},
        {"DeathBallFragmentUpdateDraw", UpdateFn::DeathBallFragment},
        {"DeathBallChargeUpdateDraw", UpdateFn::DeathBallCharge},
        {"TeleportWakeUpdateDraw", UpdateFn::TeleportWake},
        {"ManaBombChargeClientUpdate", UpdateFn::ManaBombCharge},
        {"CloudUpdateDraw", UpdateFn::Cloud},
        {"SmallCloudUpdateDraw", UpdateFn::SmallCloud},
        {"VortexSourceClientUpdate", UpdateFn::VortexSource},
    };
    if (name.empty()) {
        return UpdateFn::None;
    }
    for (const auto& [n, fn] : kNames) {
        if (n == name) {
            return fn;
        }
    }
    return UpdateFn::Other;
}

} // namespace

std::size_t animationFrame(nox::things::AnimPlayback kind, std::size_t frames, std::uint8_t frameDelay, const Pose& pose)
{
    return animationStep(kind, frames, frameDelay, pose).frame;
}

AnimationStep animationStep(nox::things::AnimPlayback kind, std::size_t frames, std::uint8_t frameDelay, const Pose& pose)
{
    const auto held = [](std::size_t frame) { return AnimationStep{frame, frame, 0}; };
    // `at`: frames gone since the first, of an animation that goes round (or stops at its last).
    const auto running = [frames](double at, bool round) {
        const auto whole = static_cast<std::size_t>(at);
        if (!round && whole >= frames - 1) {
            return AnimationStep{frames - 1, frames - 1, 0};
        }
        return AnimationStep{whole % frames, (whole + 1) % frames, static_cast<float>(at - static_cast<double>(whole)),
                             static_cast<std::uint32_t>(whole / frames)};
    };
    if (frames == 0) {
        return {};
    }
    if (pose.share >= 0) {
        return held(std::min(static_cast<std::size_t>(pose.share * static_cast<float>(frames)), frames - 1));
    }
    const double step = frameDelay + 1.0;
    switch (kind) {
    case nox::things::AnimPlayback::OneShot:
    case nox::things::AnimPlayback::OneShotRemove:
        return running(std::max(0.0, pose.time - pose.animStart) / step, false);
    case nox::things::AnimPlayback::Loop:
        return running((pose.netCode + std::max(0.0, pose.time)) / step, true);
    case nox::things::AnimPlayback::Slave: {
        // The server steps it, a frame each `step`: on its way to the next one till that's overdue.
        const double each = pose.frameTime > 0 ? pose.frameTime : step;
        const std::size_t frame = pose.variant % frames;
        const double gone = pose.time - pose.frameSince;
        const bool last = pose.frameWay > 0 ? frame + 1 == frames : frame == 0;
        if (pose.frameWay == 0 || last || gone <= 0 || gone >= each + kFrameLate) {
            return held(frame);
        }
        // (Overdue: at the last moment before it.)
        constexpr double kAlmost = 1.0 - 1.0 / 1024;
        return {frame, pose.frameWay > 0 ? frame + 1 : frame - 1, static_cast<float>(std::min(gone / each, kAlmost))};
    }
    case nox::things::AnimPlayback::Random: {
        // A new random frame every game frame in the game; a fixed hash here, so it only changes
        // with the game frame rather than with every render frame.
        const auto t = static_cast<std::uint32_t>(std::max(0.0, pose.time));
        return held(((t * 2654435761u) ^ (pose.netCode * 40503u)) % frames);
    }
    case nox::things::AnimPlayback::LoopAndFade:
    case nox::things::AnimPlayback::Other:
        break;
    }
    return held(0);
}

SDL_Point doorLeaf(std::uint8_t angle)
{
    // 32 entries: (-23,-23), (-18,-27), (-12,-30), (-6,-31), (0,-32), ... round the
    // circle clockwise on screen.
    static constexpr SDL_Point kLeaf[32] = {
        {-23, -23}, {-18, -27}, {-12, -30}, {-6, -31}, {0, -32},  {6, -31},   {12, -30},  {18, -27},
        {23, -23},  {27, -18},  {30, -12},  {31, -6},  {32, 0},   {31, 6},    {30, 12},   {27, 18},
        {23, 23},   {18, 27},   {12, 30},   {6, 31},   {0, 32},   {-6, 31},   {-12, 30},  {-18, 27},
        {-23, 23},  {-27, 18},  {-30, 12},  {-31, 6},  {-32, 0},  {-31, -6},  {-30, -12}, {-27, -18},
    };
    return kLeaf[angle & 31];
}

std::size_t directionSlot(std::uint8_t direction)
{
    using nox::things::GridDirection;
    if (direction == 4 || direction > 8) {
        return static_cast<std::size_t>(GridDirection::S);
    }
    // AnimDirs 0-3 keep their slot, 5-8 move down one past the unused centre; anything else faces south.
    return direction < 4 ? direction : direction - 1u;
}

const nox::things::ImageRef* pickImage(const TypeArt& art, const Pose& pose, FrameBlend* blend)
{
    using nox::things::DrawKind;
    const auto& d = art.draw;
    switch (d.kind) {
    case DrawKind::Static:
        return d.images.empty() ? stillOf(art) : &d.images.front();
    case DrawKind::Random:
        // (BoulderDraw too: its variant is its roll's image, set + frame.)
        return d.images.empty() ? stillOf(art) : &d.images[pose.variant % d.images.size()];
    case DrawKind::Animate:
    case DrawKind::Conditional:
        if (art.drawFn == DrawFn::MonsterGenerator) {
            // MonsterGeneratorDraw: the animation its xStatus picks, whether enabled or not; its frame
            // by its kind, the last held with 0x800. Of the other kinds it draws nothing. (Every
            // generator's animations loop.)
            const std::size_t slot = nox::client::generatorAnimation(pose.xStatus);
            if (slot >= d.animations.size() || d.animations[slot].frames.empty()) {
                return nullptr;
            }
            const auto& a = d.animations[slot];
            using nox::things::AnimPlayback;
            if (a.playback != AnimPlayback::Loop && a.playback != AnimPlayback::Random && a.playback != AnimPlayback::Slave) {
                return nullptr;
            }
            return nox::client::generatorHoldsLast(pose.xStatus) ? &a.frames.back()
                                                                  : frameAt(a.frames, a.playback, a.frameDelay, pose, blend);
        }
        if (!d.animations.empty()) {
            // ConditionalAnimateDraw plays its first animation while the object is
            // enabled (ObjFlags 0x1000000: a lit flame basin) and its second while it's off.
            const bool off = d.kind == DrawKind::Conditional && !pose.enabled && d.animations.size() > 1;
            const auto& a = d.animations[off ? 1 : 0];
            if (d.kind == DrawKind::Animate && a.playback == nox::things::AnimPlayback::Loop && !pose.enabled && !a.frames.empty()) {
                // The animation step's case 2: a loop turns only while the drawable is enabled (ObjFlags
                // 0x1000000); off, its first frame (a gear or pulley standing still).
                return &a.frames[0];
            }
            if (d.kind == DrawKind::Animate && a.playback == nox::things::AnimPlayback::LoopAndFade && !a.frames.empty()) {
                // The animation step's case 3: round and round from its start (as it fades: fadeAlpha).
                const double t = std::max(0.0, pose.time - pose.animStart) / (a.frameDelay + 1.0);
                return &a.frames[static_cast<std::size_t>(t) % a.frames.size()];
            }
            if (auto img = frameAt(a.frames, a.playback, a.frameDelay, pose, blend)) {
                return img;
            }
        }
        break;
    case DrawKind::Vector:
        if (d.directional) {
            const auto& a = *d.directional;
            if (auto img = frameAt(a.directions[directionSlot(pose.direction)], a.playback, a.frameDelay, pose, blend)) {
                return img;
            }
        }
        break;
    case DrawKind::Monster: {
        // The pose's state; a live drawable's without art for it nothing (Pose::serverState), anything
        // else the first state the type has art for.
        const auto* state = pose.animState < d.monsterStates.size() && d.monsterStates[pose.animState]
                                ? &*d.monsterStates[pose.animState]
                                : nullptr;
        if (!state && pose.serverState) {
            return nullptr;
        }
        for (std::size_t i = 0; !state && i < d.monsterStates.size(); ++i) {
            if (d.monsterStates[i]) {
                state = &*d.monsterStates[i];
            }
        }
        if (state) {
            const auto& a = state->animation;
            if (auto img = frameAt(a.directions[directionSlot(pose.direction)], a.playback, a.frameDelay, pose, blend)) {
                return img;
            }
        }
        break;
    }
    case DrawKind::AnimateState: {
        // AnimateStateDraw: the state by its xStatus: 2 the first (held at its first frame: its start
        // is now), 4 the second, 8 the third, none the first. One without frames draws nothing
        // (a trap door's Pit shut, then open).
        std::size_t slot = 0;
        Pose p = pose;
        if (pose.xStatus & 2u) {
            p.animStart = pose.time;
        } else if (pose.xStatus & 4u) {
            slot = 1;
        } else if (pose.xStatus & 8u) {
            slot = 2;
        }
        const auto& a = d.stateAnimations[slot];
        if (!a || a->frames.empty()) {
            return nullptr;
        }
        return frameAt(a->frames, a->playback, a->frameDelay, p, blend);
    }
    case DrawKind::None:
    case DrawKind::Player:
        break;
    }
    return stillOf(art);
}

const nox::things::ImageRef* overImage(const TypeArt& art, const Pose& pose, FrameBlend* blend)
{
    // MonsterGeneratorDraw, after its image, while 0x400 and 0x800 are clear (and its image
    // was drawn): the fifth animation by net code and game frame, whatever its kind.
    const auto& d = art.draw;
    if (art.drawFn != DrawFn::MonsterGenerator || !nox::client::generatorOverlay(pose.xStatus) || d.animations.size() < 5) {
        return nullptr;
    }
    const auto& a = d.animations[4];
    return frameAt(a.frames, nox::things::AnimPlayback::Loop, a.frameDelay, pose, blend);
}

const nox::things::ImageRef* mapObjectImage(const TypeArt& art, std::uint32_t extent, std::optional<std::uint8_t> doorAngle,
                                            std::optional<std::uint8_t> frame, bool enabled, std::uint32_t xStatus,
                                            double xStatusSince, double time, FrameBlend* blend)
{
    using nox::things::DrawKind;
    const auto& images = art.draw.images;
    if (doorAngle && !images.empty()) {
        return &images[*doorAngle % images.size()]; // DoorDraw: image[angle]
    }
    if (frame && art.drawFn == DrawFn::Slave && !images.empty()) {
        return &images[*frame % images.size()]; // image[AnimFrameSlave]
    }
    if (frame && art.drawFn == DrawFn::StaticRandom && !images.empty()) {
        return &images[*frame % images.size()]; // image[AnimFrameSlave]: its pick at load, or the server's
    }
    const DrawKind kind = art.draw.kind;
    if (kind == DrawKind::Animate || kind == DrawKind::Conditional || kind == DrawKind::AnimateState) {
        // (Conditional: Dun Mir's flame basins, lit or not. AnimateState: a pit shut or open.)
        Pose pose;
        pose.netCode = static_cast<std::uint16_t>(extent);
        pose.time = time;
        pose.animStart = xStatusSince;
        pose.enabled = enabled;
        pose.xStatus = xStatus;
        const nox::things::ImageRef* picked = pickImage(art, pose, blend);
        if (!picked && kind == DrawKind::AnimateState) {
            return nullptr; // (a state without frames: nothing drawn)
        }
        return picked ? picked : stillOf(art);
    }
    return stillOf(art);
}

std::optional<std::uint8_t> fadeAlpha(const TypeArt& art, const Pose& pose)
{
    const auto& d = art.draw;
    if (d.kind != nox::things::DrawKind::Animate || d.animations.empty() || d.animations.front().playback != nox::things::AnimPlayback::LoopAndFade ||
        d.animations.front().frames.empty()) {
        return std::nullopt;
    }
    const auto& a = d.animations.front();
    const int frames = static_cast<int>(a.frames.size());
    const int t = static_cast<int>(std::max(0.0, pose.time - pose.animStart) / (a.frameDelay + 1.0));
    if (t >= 2 * frames) {
        return std::uint8_t{0}; // (the game deletes it then)
    }
    // From 200 down to 0 over twice the animation's length.
    return static_cast<std::uint8_t>(std::clamp(200 - t * 200 / (2 * frames), 0, 255));
}

const TypeArt* ThingArt::get(std::uint16_t typeId)
{
    if (typeId == 0 || typeId > things_.things.size()) {
        return nullptr;
    }
    if (byId_.size() <= typeId) {
        byId_.resize(things_.things.size() + 1u, nullptr);
    }
    const std::optional<TypeArt>*& art = byId_[typeId];
    if (!art) {
        art = &entry(things_.things[typeId - 1u].name);
    }
    return *art ? &**art : nullptr;
}

const TypeArt* ThingArt::get(std::string_view name)
{
    const std::optional<TypeArt>& art = entry(name);
    return art ? &*art : nullptr;
}

const std::optional<TypeArt>& ThingArt::entry(std::string_view name)
{
    auto it = types_.find(name);
    // First asked for: decoded from the thing's attributes and kept (a type that draws nothing too,
    // as nullopt).
    if (it == types_.end()) {
        std::optional<TypeArt> art;
        const auto* def = things_.findThing(name);
        if (def && def->draw) {
            try {
                TypeArt a;
                a.name = def->name;
                a.draw = nox::things::decodeDraw(*def->draw);
                // WeaponDraw / ArmorDraw (and their animated forms) set the item's colours first.
                const std::string_view drawType = def->draw->type;
                // FlagDraw and BaseDraw colour a flag and a team's base the same way: the team is
                // a modifier (MaterialTeamRed and so on).
                if (drawType == "WeaponDraw" || drawType == "WeaponAnimateDraw" || drawType == "FlagDraw" || drawType == "BaseDraw") {
                    a.itemColours = ItemColours::Weapon;
                } else if (drawType == "ArmorDraw" || drawType == "ArmorAnimateDraw") {
                    a.itemColours = ItemColours::Armor;
                }
                a.still = a.draw.firstImage();
                // SIZE w h: the drawing box; the image is drawn from the position less half of it.
                if (const auto size = def->lastAttribute("SIZE")) {
                    const auto wh = readInts<2>(*size);
                    a.halfWidth = static_cast<float>(wh[0] / 2);
                    a.halfHeight = static_cast<float>(wh[1] / 2);
                }
                // Z: how high the image is drawn (taken off its y).
                if (const auto z = def->lastAttribute("Z")) {
                    a.z = static_cast<float>(readInts<1>(*z)[0]);
                }
                bool noCollide = false;
                bool allowOverlap = false;
                bool ownerVisible = false;
                if (const auto flags = def->lastAttribute("FLAGS")) {
                    a.editorOnly = flags->find("EDIT_VISIBLE") != std::string_view::npos;
                    a.flicker = flags->find("FLICKER") != std::string_view::npos;
                    a.shadow = flags->find("SHADOW") != std::string_view::npos;
                    a.below = flags->find("BELOW") != std::string_view::npos;
                    bool airborne = false;
                    // FLAGS is a list joined by '+': these matched whole.
                    for (std::size_t at = 0; at <= flags->size();) {
                        const auto end = std::min(flags->find('+', at), flags->size());
                        const std::string_view flag = flags->substr(at, end - at);
                        airborne = airborne || flag == "AIRBORNE";
                        noCollide = noCollide || flag == "NO_COLLIDE";
                        allowOverlap = allowOverlap || flag == "ALLOW_OVERLAP";
                        ownerVisible = ownerVisible || flag == "OWNER_VISIBLE";
                        a.sightDestroy = a.sightDestroy || flag == "SIGHT_DESTROY";
                        at = end + 1;
                    }
                    a.hanging = airborne && noCollide && !a.editorOnly;
                    a.airborne = airborne;
                }
                const std::string_view collide = def->lastAttribute("COLLIDE").value_or("NoCollide");
                a.solid = !noCollide && !allowOverlap && !collide.starts_with("NoCollide") && !collide.starts_with("PickupCollide");
                // EXTENT CIRCLE r, or BOX w h: the collision shape (a box's radius: half its larger side).
                // (Its whole numbers: pick::Extent's; the hover's shape below takes its decimals.)
                const std::optional<pick::Extent> extent = pick::extentOf(*def);
                if (extent && extent->spaced && extent->kind != pick::Extent::Kind::None) {
                    const bool circle = extent->kind == pick::Extent::Kind::Circle;
                    const auto& size = extent->whole;
                    a.extentRadius = static_cast<float>(circle ? size[0] : std::max(size[0], size[1]) / 2);
                    a.extentBox = !circle;
                    a.extentWidth = static_cast<float>(size[0]);
                    a.extentHeight = static_cast<float>(size[1]);
                }
                // ZSIZE: the height the thing spans, 0 to 30 without a ZSIZE line (thingZSize); the
                // hover's shape stands on the same.
                const nox::things::ZSize zsize = nox::things::thingZSize(*def);
                a.zSizeMin = zsize.bottom;
                a.zSizeMax = zsize.top;
                a.hover = pick::shapeOf(*def, extent);
                if (const auto li = def->lastAttribute("LIGHTINTENSITY")) {
                    a.lightIntensity = std::strtof(std::string(*li).c_str(), nullptr);
                }
                if (const auto lc = def->lastAttribute("LIGHTCOLOR")) {
                    const auto rgb = readInts<3>(*lc);
                    for (std::size_t i = 0; i < 3; ++i) {
                        a.lightColor[i] = static_cast<std::uint8_t>(std::clamp(rgb[i], 0, 255));
                    }
                }
                // LIGHTDIRECTION 0-359 sets the light's direction and makes it a cone (LightOmni 0);
                // LIGHTPENUMBRA 0-179 its half width; each as degrees / 360 * 65536 + 0.5 (the
                // thing.bin parsers; out of range: the line is refused).
                {
                    std::optional<lightcone::Cone> cone;
                    std::uint16_t width = 0;
                    if (const auto pen = def->lastAttribute("LIGHTPENUMBRA")) {
                        const int deg = readInts<1>(*pen)[0];
                        if (deg >= 0 && deg < 180) {
                            width = lightcone::angleFromDegrees(deg);
                        }
                    }
                    if (const auto dir = def->lastAttribute("LIGHTDIRECTION")) {
                        const int deg = readInts<1>(*dir)[0];
                        if (deg >= 0 && deg < 360) {
                            cone = lightcone::Cone{lightcone::angleFromDegrees(deg), width};
                        }
                    }
                    a.lightCone = cone;
                }
                const auto xfer = def->lastAttribute("XFER");
                a.xfer = xfer ? std::string(*xfer) : "DefaultXfer";
                a.drawName = def->draw->type;
                if (const auto update = def->lastAttribute("CLIENTUPDATE")) {
                    a.clientUpdate = std::string(*update);
                }
                a.drawFn = drawFnOf(a.drawName);
                a.updateFn = updateFnOf(a.clientUpdate);
                {
                    using enum DrawFn;
                    const DrawFn fn = a.drawFn;
                    a.stepsEffects = !a.clientUpdate.empty() || a.drawName.find("Magic") != std::string::npos ||
                                     fn == Pixie || fn == Arrow || fn == WeakArrow || fn == LevelUp || fn == OblivionUp ||
                                     fn == BlueRain || fn == SpiderSpit || fn == PlayerWaypoint;
                }
                a.subclasses = nox::things::thingSubclasses(*def);
                a.classes = nox::things::thingClasses(*def);
                if (def->lastAttribute("WEIGHT")) {
                    a.classes |= nox::things::ObjectClass::Pickup; // the client's WEIGHT reader
                }
                a.afterImages = a.airborne && (a.classes & nox::things::ObjectClass::Weapon) && (a.subclasses & 0xC0u); // CHAKRAM, SHURIKEN
                a.visibleEnable = (a.classes & nox::things::ObjectClass::VisibleEnable) != 0;
                // (Candles and lanterns are what's turned on and off of the things with a weight; the burning torch isn't, the others don't burn.)
                a.foundByGlow = (a.classes & nox::things::ObjectClass::Pickup) && !a.visibleEnable && a.name != "TorchInventory";
                a.foundByWhite = a.foundByGlow && std::ranges::min(a.lightColor) >= 200;
                a.floorDecal = scene::floorDecal(a.below, a.editorOnly, a.drawName, a.classes, allowOverlap, noCollide, ownerVisible);
                a.fades = nox::client::drawFades(a.drawName);
                // (By its kind: a type a mod or content pack made like one of these looks as it.)
                const std::string_view kind = nox::things::kindOfType(a.name);
                a.ghost = kind == "Ghost";
                a.polyp = kind == "Polyp";
                a.mimic = kind == "Mimic";
                a.nameShadowOrBridge = a.name.find("Shadow") != std::string::npos || a.name.find("Bridge") != std::string::npos;
                a.nameObelisk = a.name.find("Obelisk") != std::string::npos;
                a.nameShield = a.name.find("Shield") != std::string::npos;
                a.nameRound = a.name.find("Barrel") != std::string::npos || a.name.find("Column") != std::string::npos ||
                              a.name.find("Pillar") != std::string::npos;
                // Kept if it draws anything, gives light (ColorLight has no image) or makes
                // effects (TeleportWake draws nothing itself; LevelUpDraw and the like draw
                // effects rather than an image).
                const bool effectDraw = a.draw.kind == nox::things::DrawKind::None && a.drawName != "NoDraw";
                if (a.still || a.draw.kind == nox::things::DrawKind::Player ||
                    (a.classes & nox::things::ObjectClass::Light) || !a.clientUpdate.empty() || effectDraw) {
                    art = std::move(a);
                }
            } catch (const std::exception& ex) {
                SDL_Log("%s: %s", def->name.c_str(), ex.what());
            }
        }
        it = types_.emplace(std::string(name), std::move(art)).first;
    }
    return it->second;
}

void drawBlackPowder(SDL_Renderer* renderer, const Camera& camera, float x, float y)
{
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(renderer, 0x73, 0x73, 0x73, 255);
    fxdraw::fillRect(renderer, camera, x - 1, y - 1, 3, 3);
    fxdraw::fillRect(renderer, camera, x - 5, y, 1, 1);
    fxdraw::fillRect(renderer, camera, x, y + 7, 1, 1);
    fxdraw::fillRect(renderer, camera, x + 8, y - 2, 1, 1);
}

} // namespace noxsdl

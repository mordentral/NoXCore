// (noxcpp) The game controller in a game (pad_play.hpp).
#include "pad/pad_play.hpp"
#include "pad/pad_glyphs.hpp"

#include "cursor_pick.hpp"
#include "friend_dot.hpp"
#include "pad/pad_mod_windows.hpp"
#include "pad/pad_panels.hpp"

#include "noxcore/strings/l10n.hpp"
#include "noxcore/things/object_class.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string>
#include <string_view>

namespace noxsdl {

namespace {

using pad::StickVec;
using pad::WorldPoint;
namespace oc = nox::things::ObjectClass;

constexpr float kNearReach = 130;                       ///< things a hand may take, gathered within this
constexpr float kWantReach = pad::kTargetReach * 1.5f;  ///< creatures, gathered within this
constexpr std::size_t kMaxSeen = 256;
constexpr std::uint32_t kUseableKey = 0x80000000u;      ///< an interact option's key for a map object

SDL_FPoint toScreen(const App& app, WorldPoint p)
{
    return {(p.x - app.camera.left()) * app.camera.zoom, (p.y - app.camera.top()) * app.camera.zoom};
}

/// The pointer (mousePos) on world point `p`, kept on the view.
void setPointer(App& app, WorldPoint p)
{
    const SDL_FPoint s = toScreen(app, p);
    app.padPlay.hasPointer = true;
    app.padPlay.pointerX = std::clamp(s.x, 0.0f, std::max(static_cast<float>(app.camera.viewWidth) - 1, 0.0f));
    app.padPlay.pointerY = std::clamp(s.y, 0.0f, std::max(static_cast<float>(app.camera.viewHeight) - 1, 0.0f));
}

/// The way our drawable faces (its AnimDir: a 3 x 3 grid without the centre), for the aim before
/// the stick has leaned.
StickVec ownFacingWay(const App& app)
{
    const auto& client = app.live->client();
    if (const auto* me = client.world().drawable(client.netCode()); me && me->direction != 4 && me->direction <= 8) {
        const StickVec v{static_cast<float>(me->direction % 3) - 1.0f, static_cast<float>(me->direction / 3) - 1.0f};
        const float l = v.length();
        if (l > 0) {
            return {v.x / l, v.y / l};
        }
    }
    return {1, 0};
}

const pad::AimCandidate* enemyById(const App& app, std::optional<std::uint16_t> id)
{
    if (!id) {
        return nullptr;
    }
    for (const auto& c : app.padPlay.enemies) {
        if (c.id == *id) {
            return &c;
        }
    }
    return nullptr;
}

/// The attack or a slot button held (the lock's hold).
bool lockHeld(const App& app)
{
    static const int kAction = InputBindings::control("Action");
    static const std::array<int, 5> kSlots = {InputBindings::control("InvokeSlot1"), InputBindings::control("InvokeSlot2"),
                                              InputBindings::control("InvokeSlot3"), InputBindings::control("InvokeSlot4"),
                                              InputBindings::control("InvokeSlot5")};
    if (!app.input) {
        return false;
    }
    if (app.input->held(kAction)) {
        return true;
    }
    return std::ranges::any_of(kSlots, [&](int c) { return app.input->held(c); });
}

std::uint8_t facingTo(WorldPoint from, WorldPoint to)
{
    return pick::facing(from.x, from.y, to.x, to.y, std::nullopt);
}

WorldPoint ahead(WorldPoint from, StickVec dir, float by)
{
    return {from.x + dir.x * by, from.y + dir.y * by};
}

/// The 3D view's flat forward, as an aim way.
StickVec viewForward(const App& app)
{
    const SDL_FPoint f = app.view3d.forward();
    return {f.x, f.y};
}

/// The 3D view's crosshair as a world point (cursorMouse, as mousePos gives it), if it's on one.
std::optional<WorldPoint> crosshairPoint(const App& app)
{
    const auto v = app.view3d.cursorMouse(app.camera);
    if (!v) {
        return std::nullopt;
    }
    return WorldPoint{app.camera.left() + v->x / app.camera.zoom, app.camera.top() + v->y / app.camera.zoom};
}

// ------------------------------------------------------------------------- interact

float extentRing(const TypeArt* art)
{
    if (!art) {
        return 6;
    }
    return art->extentBox ? std::floor((art->extentWidth + art->extentHeight) / 2) + 6
           : art->extentRadius > 0 ? std::floor(art->extentRadius) + 6
                                   : 6;
}

/// An interact pick's key: a drawable's net code, or a map object's extent with kUseableKey.
std::optional<std::uint32_t> interactKey(const std::optional<pad::PlayState::Interact>& it)
{
    if (!it) {
        return std::nullopt;
    }
    return it->drawable ? std::uint32_t{*it->drawable} : kUseableKey | it->extent;
}

bool takes(CursorType c)
{
    return c == CursorType::Pickup || c == CursorType::Caution || c == CursorType::Talk || c == CursorType::Trade || c == CursorType::Use;
}

/// What A takes this frame (app.padPlay.interact): of what's near us, what the mouse's hands
/// would take there (handCursor), the best in front (pad::bestInteract).
void pickInteract(App& app, WorldPoint from, StickVec dir)
{
    auto& s = app.padPlay;
    s.interact.reset();
    const auto& client = app.live->client();
    if (!playing(client) || pick::worldSkipped(worldGate(app))) {
        return;
    }
    static std::vector<pad::InteractOption> options;
    static std::vector<pad::PlayState::Interact> what;
    options.clear();
    what.clear();
    for (const auto& n : s.near) {
        const auto hand = handCursor(app, n.netCode, nullptr);
        if (!hand || !takes(*hand)) {
            continue;
        }
        const auto* d = client.world().drawable(n.netCode);
        const TypeArt* a = d ? app.art->get(d->typeId) : nullptr;
        // (Talk and Trade within the mouse's hand's 125; the pickup hands' 75.)
        const bool talk = *hand == CursorType::Talk || *hand == CursorType::Trade;
        options.push_back({n.netCode, n.at, talk ? 125.0f : 75.0f, talk});
        what.push_back({static_cast<std::uint8_t>(*hand), n.netCode, 0, n.at, extentRing(a)});
    }
    if (app.view) {
        const SightMap* sight = app.lineOfSight.value_or(true) && app.sight.polygon().size() >= 3 ? &app.sight : nullptr;
        app.view->useablesNear(from.x, from.y, 80, sight, [&](const MapView::Useable& u) {
            const auto hand = handCursor(app, std::nullopt, &u);
            if (hand && *hand == CursorType::Use) {
                options.push_back({kUseableKey | u.extent, {u.x, u.y}, 75.0f});
                what.push_back({static_cast<std::uint8_t>(*hand), std::nullopt, u.extent, {u.x, u.y}, extentRing(u.art)});
            }
        });
    }
    if (options.empty()) {
        return;
    }
    const bool recent = SDL_GetTicks() < s.triedUntilMs;
    const std::span<const std::uint32_t> skip = recent ? std::span<const std::uint32_t>(s.tried.data(), s.triedCount) : std::span<const std::uint32_t>{};
    if (const auto best = pad::bestInteract(options, from, dir, skip)) {
        s.interact = what[*best];
    }
}

/// The 3D view: what the crosshair is on, if a hand takes it there (chooseCursor's, as the mouse's
/// click would take it).
std::optional<pad::PlayState::Interact> crosshairInteract(App& app)
{
    if (!app.view3d.looking() || !takes(app.cursorType)) {
        return std::nullopt;
    }
    pad::PlayState::Interact it;
    it.cursor = static_cast<std::uint8_t>(app.cursorType);
    if (app.cursorType == CursorType::Use && app.cursorUseable) {
        it.extent = app.cursorUseable->extent;
        it.at = {app.cursorUseable->x, app.cursorUseable->y};
        return it;
    }
    if (!app.cursorHovered) {
        return std::nullopt;
    }
    it.drawable = app.cursorHovered;
    return it;
}

void interact(App& app)
{
    auto& s = app.padPlay;
    if (app.view3d.active()) {
        // What the crosshair is on; else, as in 2D, the best near us in front (the view's way).
        s.interact = crosshairInteract(app);
        if (!s.interact) {
            pickInteract(app, s.from, viewForward(app));
        }
    } else if (!s.interact && s.collecting) {
        pickInteract(app, s.from, s.dir); // (none picked this frame yet: from what last frame saw)
    }
    if (!s.interact) {
        return;
    }
    const auto it = *s.interact;
    // A pile's things in turn: what was just taken is left out of the next pick a moment.
    const std::uint32_t key = *interactKey(s.interact);
    const std::uint64_t now = SDL_GetTicks();
    if (now >= s.triedUntilMs) {
        s.triedCount = 0;
    }
    if (s.triedCount == s.tried.size()) {
        std::copy(s.tried.begin() + 1, s.tried.end(), s.tried.begin());
        --s.triedCount;
    }
    s.tried[s.triedCount++] = key;
    s.triedUntilMs = now + 1500;
    if (app.scriptPad) {
        SDL_Log("pad: interact %u with hand %u", key, static_cast<unsigned>(it.cursor));
    }
    switch (static_cast<CursorType>(it.cursor)) {
    case CursorType::Pickup:
    case CursorType::Caution:
        if (it.drawable) {
            tryPickup(app, *it.drawable);
        }
        break;
    case CursorType::Talk:
    case CursorType::Trade:
        if (it.drawable) {
            talkOrTrade(app, static_cast<CursorType>(it.cursor) == CursorType::Talk, *it.drawable);
        }
        break;
    case CursorType::Use:
        useWithHand(app, it.drawable ? std::nullopt : std::optional<std::uint32_t>(it.extent), it.drawable);
        break;
    default:
        break;
    }
}

// ---------------------------------------------------------------------------- casts

/// How long a cast's aim is held: its chant (a phoneme every three frames) and a little for the
/// server's word that it began.
std::uint64_t castHoldMs(const App& app, std::uint32_t spell)
{
    const auto* def = spell != 0 ? app.things.findSpell(spell) : nullptr;
    return 400 + (def ? def->phonemes.size() : 0) * 100;
}

/// A spell's chant till it goes out: a phoneme every three frames, and a little
/// for the server's word.
std::uint64_t chantMs(const App& app, std::uint32_t spell)
{
    const auto* def = spell != 0 ? app.things.findSpell(spell) : nullptr;
    return 50 + (def ? def->phonemes.size() : 0) * 100;
}

/// How far the nearest enemy is looked for when none is in the aim's cone: the
/// server's own search for a hostile spell's target (searchTarget, 600).
constexpr float kCastSeek = 600;

/// A spell cast on a foe: Swap Location (0x73), or a hostile one at a creature's
/// flags (4 / 0x80), or Lightning, Chain Lightning and Plasma, which the server sends to a
/// creature it finds itself.
bool seeksCreature(const App& app, pad::SpellAim kind, std::uint32_t spell)
{
    if (spell == 0 || kind == pad::SpellAim::Self) {
        return false;
    }
    if (spell == 0x73) {
        return true;
    }
    if (!(nox::client::spellFlags(app.things, spell) & 0x20u)) {
        return false; // (not hostile: a heal, a charm's friend... aimed as before)
    }
    return kind == pad::SpellAim::Creature || spell == 0x18 || spell == 0x2B || spell == 0x3B;
}

/// The enemy in sight nearest to `from`, within `reach`.
const pad::AimCandidate* nearestEnemy(const App& app, WorldPoint from, float reach)
{
    const pad::AimCandidate* best = nullptr;
    float bestD = reach;
    for (const auto& c : app.padPlay.enemies) {
        const float d = pad::distance(from, c.at);
        if (d <= bestD) {
            bestD = d;
            best = &c;
        }
    }
    return best;
}

/// The cursor put on a cast's aim and sent at once, ahead of the cast; held there through its chant.
void aimCast(App& app, pad::SpellAim kind, std::uint32_t spell)
{
    auto& s = app.padPlay;
    auto& client = app.live->client();
    const auto at = client.position();
    if (!at) {
        return;
    }
    const WorldPoint from{static_cast<float>(at->first), static_cast<float>(at->second)};
    if (app.view3d.active()) {
        // The 3D view: at the crosshair, as the mouse's cast there (on a thing, at it); with no
        // crosshair (a window has the view), a short way ahead of the view.
        const auto cross = crosshairPoint(app);
        const WorldPoint point = cross ? *cross : ahead(from, viewForward(app), pad::kCastAhead);
        const std::optional<std::uint16_t> sprite = cross && app.view3d.onThing() ? app.hovered : std::nullopt;
        client.setCursor(static_cast<int>(point.x), static_cast<int>(point.y));
        client.setCursorSprite(sprite);
        if (const auto f = app.view3d.facing()) {
            client.face(*f);
        }
        client.flushCursor();
        s.castAt = point;
        s.castTarget = sprite;
        s.castUntilMs = SDL_GetTicks() + castHoldMs(app, spell);
        if (app.scriptPad) {
            SDL_Log("pad: 3D cast %u aimed at %.0f, %.0f (target %d)", spell, point.x, point.y, sprite ? static_cast<int>(*sprite) : -1);
        }
        return;
    }
    auto target = kind == pad::SpellAim::Self ? std::nullopt : s.targetAt;
    std::optional<std::uint16_t> sprite = target ? s.target : std::nullopt;
    if (!target && app.padConfig.settings.aimAssist != pad::AimAssist::Off && seeksCreature(app, kind, spell)) {
        // No enemy in the aim's cone (running away from them): the nearest in
        // sight, as the server's own search finds one for it, so the player turns to it.
        if (const auto* n = nearestEnemy(app, from, kCastSeek)) {
            target = n->at;
            sprite = n->id;
        }
    }
    const auto point = pad::castPoint(kind, target, from, s.dir);
    if (!point) {
        return;
    }
    client.setCursor(static_cast<int>(point->x), static_cast<int>(point->y));
    client.setCursorSprite(sprite);
    if (!sprite) {
        s.castFacing.reset();
        client.face(facingTo(from, *point)); // (at a point: the way it goes)
    }
    client.flushCursor();
    setPointer(app, *point);
    s.castAt = point;
    s.castTarget = sprite;
    const std::uint64_t now = SDL_GetTicks();
    s.castUntilMs = now + castHoldMs(app, spell);
    s.faceFromMs = sprite ? now + chantMs(app, spell) : 0;
    if (app.scriptPad) {
        SDL_Log("pad: cast %u aimed at %.0f, %.0f (target %d)", spell, point->x, point->y, sprite ? static_cast<int>(*sprite) : -1);
    }
}

/// A slot's aim: its ability's, or its spell's by the spell's flags and the slot's on-self flag.
std::optional<std::pair<pad::SpellAim, std::uint32_t>> slotAim(const App& app, std::size_t i)
{
    if (i >= 5) {
        return std::nullopt;
    }
    const auto slot = app.bars.current()[i];
    if (nox::client::isModAbility(slot.id)) {
        // (noxcpp, client level 18) A mod's ability: aimed when it's used at a point.
        const std::uint32_t ref = nox::client::modAbilityRef(slot.id);
        const bool point = ref < app.modBarAbilities.size() && app.modBarAbilities[ref].target == 0; // (uimsg::AbilityTarget::Point)
        return std::pair{point ? pad::SpellAim::Point : pad::SpellAim::Self, 0u};
    }
    if (isWarrior(app)) {
        return std::pair{pad::abilityAim(slot.id), 0u};
    }
    if (nox::client::isTaggedAbility(slot.id)) {
        return std::pair{pad::abilityAim(nox::client::untagged(slot.id)), 0u};
    }
    if (slot.id == 0) {
        return std::nullopt;
    }
    return std::pair{pad::spellAim(nox::client::spellFlags(app.things, slot.id), slot.target), slot.id};
}

/// A spell waiting for its target (app.armed) fired at the aim, as the target cursor's click
/// off the GUI does (leftMouse).
void fireArmed(App& app)
{
    auto& s = app.padPlay;
    const auto a = *app.armed;
    const pad::SpellAim kind = a.trap || a.ability ? pad::SpellAim::Point : pad::spellAim(nox::client::spellFlags(app.things, a.id), false);
    aimCast(app, kind, a.ability || a.trap ? 0u : a.id);
    if (!s.castAt) {
        return;
    }
    app.armed.reset();
    auto& client = app.live->client();
    if (a.trap) {
        buildTrap(app); // where the cursor is
    } else if (nox::client::isModAbility(a.id)) {
        useModBarAbility(app, a.id); // (noxcpp: a mod's, at the aim; never the game's ability of its low byte)
    } else if (a.ability) {
        client.useAbility(static_cast<std::uint8_t>(a.id));
    } else {
        const std::array<std::uint32_t, 1> spells{a.id};
        client.castSpells(spells, false);
        app.lastTargetFlag = false;
        noteCast(app, a.id);
    }
}

bool isSlotControl(const std::string& c)
{
    return c.starts_with("InvokeSlot") && c.size() == 11 && c[10] >= '1' && c[10] <= '5';
}

} // namespace

// ------------------------------------------------------------------------------ the frame

void padPlayIdle(App& app)
{
    auto& s = app.padPlay;
    s.dropAim();
    s.collecting = false;
    s.enemies.clear();
    s.near.clear();
}

PadSteer padPlaySteer(App& app, float fromX, float fromY)
{
    auto& s = app.padPlay;
    auto& client = app.live->client();
    const auto& frame = app.pads.frame();
    const auto& settings = app.padConfig.settings;
    const WorldPoint from{fromX, fromY};
    const StickVec left = frame.left;
    const float tilt = left.length();
    s.from = from;
    // (What liveSprites gathered last frame is used below, then gathered again.)
    const auto regather = [&] {
        s.enemies.clear();
        s.near.clear();
        s.collecting = true;
    };
    // The aim: the right stick's way while it's held, else the left stick's, else the way last
    // aimed, kept (app.padAim): letting the sticks go never turns the player.
    // (A game window or a panel that has the pad has the right stick too, its jumps between groups:
    // no aim from it then.)
    const bool rightIsMenus = padMenusUp(app) || app.padPanels.active;
    const StickVec rightStick = rightIsMenus ? StickVec{} : frame.right;
    const pad::RightStickFrame r = s.right.update(rightStick, frame.seconds);
    const std::optional<StickVec> lean = tilt > 0 ? std::optional<StickVec>(StickVec{left.x / tilt, left.y / tilt}) : std::nullopt;
    if (r.aim) {
        app.padAim = *r.aim;
    } else if (lean) {
        app.padAim = *lean;
    }
    const StickVec dir = pad::aimWay(r.aim, left, app.padAim, ownFacingWay(app));
    s.dir = dir;
    pad::TargetFrame tf;
    tf.from = from;
    tf.dir = dir;
    tf.idle = tilt <= 0 && !r.aim && rightStick.length() <= 0;
    tf.enemies = s.enemies;
    tf.assist = settings.aimAssist;
    tf.lockMode = settings.lockMode;
    tf.lockHeld = lockHeld(app);
    tf.seconds = frame.seconds;
    tf.flick = r.flick;
    tf.step = std::exchange(s.pendingStep, 0);
    static const int kAction = InputBindings::control("Action");
    const bool attacking = app.input && app.input->held(kAction);
    // The player's own word on where to look, over a cast's.
    const bool steered = lean || r.aim || r.flick || tf.step != 0 || attacking;
    if (steered) {
        s.castFacing.reset();
    }
    const auto before = s.target;
    s.target = s.targeter.update(tf);
    const pad::AimCandidate* target = enemyById(app, s.target);
    if (app.scriptPad && before != s.target) {
        // (--pad-script runs: the target's changes, for the test's log)
        SDL_Log("pad: target %d%s, %zu enemies in sight", s.target ? static_cast<int>(*s.target) : -1,
                s.targeter.locked() ? " (locked)" : "", s.enemies.size());
    }
    s.targetAt = target ? std::optional<WorldPoint>(target->at) : std::nullopt;
    // A cast's aim through its chant (following its creature).
    std::optional<WorldPoint> castAim;
    std::optional<std::uint16_t> castSprite;
    const std::uint64_t tick = SDL_GetTicks();
    const bool chanting = tick < s.castUntilMs && s.castAt;
    if (chanting) {
        if (const auto* c = enemyById(app, s.castTarget)) {
            castAim = c->at;
            castSprite = s.castTarget;
        } else {
            castAim = s.castAt;
        }
    } else {
        s.castAt.reset();
        s.castTarget.reset();
    }
    // A live beam is authoritative even when it jumps to a different target.
    // Otherwise turn once at release. Never resume tracking the initial target after a beam ends.
    std::optional<WorldPoint> turnTo;
    std::optional<std::uint16_t> turnSprite;
    if (const auto beam = app.effects ? app.effects->beamTargetOf(client.netCode()) : std::nullopt) {
        turnTo = WorldPoint{beam->at.x, beam->at.y};
        turnSprite = beam->netCode;
        s.faceFromMs = 0;
    } else if (s.faceFromMs && tick >= s.faceFromMs) {
        s.faceFromMs = 0;
        if (const auto* c = enemyById(app, s.castTarget)) {
            turnTo = c->at;
            turnSprite = s.castTarget;
        }
    }
    if (steered) {
        turnTo.reset();
    }
    if (!chanting && turnTo) {
        castAim = turnTo; // (standing, the cursor kept on it: a Lightning looks there first for its next)
        castSprite = turnSprite;
    }
    const WorldPoint aim = castAim ? *castAim : s.targetAt ? *s.targetAt : ahead(from, dir, pad::kWalkReach);
    const std::optional<std::uint16_t> sprite = castAim ? castSprite : s.targetAt ? s.target : std::nullopt;
    // Keep steering normally through the chant, even if its cursor is behind us.
    const WorldPoint faceAt = chanting && castSprite ? s.targetAt.value_or(ahead(from, dir, pad::kWalkReach)) : aim;
    s.aimAt = aim;
    const auto hadInteract = interactKey(s.interact);
    pickInteract(app, from, dir);
    if (app.scriptPad && interactKey(s.interact) != hadInteract) {
        // (--pad-script runs: what A takes, for the test's log)
        SDL_Log("pad: A takes %lld (hand %d)", s.interact ? static_cast<long long>(*interactKey(s.interact)) : -1LL,
                s.interact ? s.interact->cursor : -1);
    }
    setPointer(app, aim);
    regather();
    if (lean) {
        // Moving: the cursor point out the stick's way by its tilt (walk or run), unless a chant's
        // aim holds it; with the attack held, a target close by and ahead is gone for.
        WorldPoint p = ahead(from, *lean, pad::stickReach(tilt, settings.runThreshold));
        std::uint8_t way = facingTo(from, p);
        std::optional<std::uint16_t> pSprite;
        bool goingFor = false;
        if (castAim && castSprite && chanting && tick < s.faceFromMs) {
            // (only a chant's creature holds the cursor while moving, for the
            // server to take it, and only till it goes out; else the stick's cursor point, as the
            // server runs or walks by the cursor's distance: a cursor left near slowed the run
            // to a walk, or brought it to a stop)
            p = *castAim;
            pSprite = castSprite;
            goingFor = true;
        } else if (attacking && s.targetAt && pad::distance(from, *s.targetAt) < pad::kRunDistance &&
                   pad::angleBetween(*lean, pad::wayTo(from, *s.targetAt)) < 90) {
            p = *s.targetAt;
            pSprite = s.target;
            way = facingTo(from, p);
            goingFor = true;
        }
        // Running, the stick leaned back to a walk: the server keeps a run till the player stops
        // (the mouse's way: let the button go), so the move is let go till the run has ended
        // (our RUN gone), then it walks on at the lean's distance.
        const std::uint64_t now = SDL_GetTicks();
        const bool running = ownAnimState(app) == 6;
        const bool walkAgain = running && !goingFor && pad::walkAgain(tilt, settings.runThreshold);
        if (s.walkAgainUntilMs == 0 && walkAgain && now >= s.walkAgainNotBeforeMs) {
            s.walkAgainUntilMs = now + 300; // (at most: the server's word that the run ended comes sooner)
        }
        if (s.walkAgainUntilMs != 0) {
            if (walkAgain && now < s.walkAgainUntilMs) {
                client.face(way);
                client.setCursor(static_cast<int>(p.x), static_cast<int>(p.y));
                client.setCursorSprite(std::nullopt);
                return PadSteer::Holds; // (sendGameInput lets the move go)
            }
            if (walkAgain) {
                s.walkAgainNotBeforeMs = now + 1000; // (still running: not asked again at once)
            }
            s.walkAgainUntilMs = 0;
        }
        client.move(way);
        client.setCursor(static_cast<int>(p.x), static_cast<int>(p.y));
        client.setCursorSprite(pSprite);
        return PadSteer::Moves;
    }
    s.walkAgainUntilMs = 0;
    // Remember a direction, not the target's position. Idle aim assist can select a
    // different creature on the very next frame, even with both sticks released.
    if (turnTo && pad::distance(from, *turnTo) > 0.0001f) {
        s.dir = pad::wayTo(from, *turnTo);
        app.padAim = s.dir;
        s.castFacing = facingTo(from, *turnTo);
    }
    client.face(s.castFacing.value_or(facingTo(from, faceAt)));
    client.setCursor(static_cast<int>(aim.x), static_cast<int>(aim.y));
    client.setCursorSprite(sprite);
    return PadSteer::Holds;
}

PadSteer padPlaySteer3D(App& app, float fromX, float fromY)
{
    auto& s = app.padPlay;
    const auto& frame = app.pads.frame();
    const auto& settings = app.padConfig.settings;
    // No target, aim point or pointer of the pad's own: the crosshair is the aim (mousePos). What's
    // near is gathered still, for A's pick in front when the crosshair is on nothing it takes.
    s.from = {fromX, fromY};
    s.dir = viewForward(app);
    s.castFacing.reset();
    s.faceFromMs = 0;
    s.targeter.clear();
    s.right.clear();
    s.target.reset();
    s.targetAt.reset();
    s.aimAt.reset();
    s.pendingStep = 0;
    s.interact.reset();
    s.hasPointer = false;
    s.enemies.clear();
    s.near.clear();
    s.collecting = true;
    // The right stick turns the view (not while a window has the pad; the inventory's and the
    // book's cursor, which has it too, stops the steer before this).
    if (!padMenusUp(app)) {
        const StickVec turn = pad::lookTurn(frame.right, frame.seconds);
        app.view3d.padLook(turn.x, turn.y);
    }
    const StickVec left = frame.left;
    const float tilt = left.length();
    if (tilt <= 0) {
        s.walkAgainUntilMs = 0;
        return PadSteer::None;
    }
    // Running, the stick leaned back to a walk: the move let go till the run has ended, as in 2D
    // (padPlaySteer), then it walks on.
    const std::uint64_t now = SDL_GetTicks();
    const bool walkAgain = ownAnimState(app) == 6 && pad::walkAgain(tilt, settings.runThreshold);
    if (s.walkAgainUntilMs == 0 && walkAgain && now >= s.walkAgainNotBeforeMs) {
        s.walkAgainUntilMs = now + 300;
    }
    if (s.walkAgainUntilMs != 0) {
        if (walkAgain && now < s.walkAgainUntilMs) {
            return PadSteer::None; // (no walk this frame: sendGameInput lets the run go)
        }
        if (walkAgain) {
            s.walkAgainNotBeforeMs = now + 1000;
        }
        s.walkAgainUntilMs = 0;
    }
    // The stick from the view: up ahead, right to the right; out by its lean as in 2D.
    const pad::ViewWalk walk = pad::viewWalk(left, settings.runThreshold);
    app.view3d.setPadWalk(walk.right, walk.forward, walk.reach);
    return PadSteer::None;
}

// ---------------------------------------------------------------------------- buttons

bool padPlayControls(App& app, const pad::PadActionSet& actions, const std::vector<std::string>& controls)
{
    if (!app.pads.padInUse()) {
        return false;
    }
    const bool slot = std::ranges::any_of(controls, isSlotControl);
    if (app.armed && (actions.has(pad::PadAction::Interact) || slot)) {
        fireArmed(app);
        return true;
    }
    for (const auto& c : controls) {
        if (isSlotControl(c)) {
            const auto aim = slotAim(app, static_cast<std::size_t>(c[10] - '1'));
            if (app.view3d.active()) {
                app.view3d.noteCast(castHoldMs(app, aim ? aim->second : 0)); // (facing the crosshair, as after 1-5)
            }
            if (aim && aim->first != pad::SpellAim::Self) {
                aimCast(app, aim->first, aim->second);
            }
            break;
        }
        if (c == "PlaceTrapBomber" && !isWarrior(app)) {
            aimCast(app, pad::SpellAim::Point, 0);
            break;
        }
    }
    return false;
}

void padPlayAction(App& app, pad::PadAction action, bool down)
{
    auto& s = app.padPlay;
    if (!down || !app.live) {
        return;
    }
    switch (action) {
    case pad::PadAction::Interact:
        interact(app);
        break;
    case pad::PadAction::TargetNext:
    case pad::PadAction::TargetPrevious:
        s.pendingStep = action == pad::PadAction::TargetNext ? 1 : -1;
        break;
    default:
        break;
    }
}

// ----------------------------------------------------------------------- the drawables

bool padWants(const App& app, const nox::client::Drawable& d, const TypeArt& a)
{
    const auto& s = app.padPlay;
    const float dx = static_cast<float>(d.x) - s.from.x;
    const float dy = static_cast<float>(d.y) - s.from.y;
    const float reach = (a.classes & (oc::Monster | oc::Player)) ? kWantReach : kNearReach;
    return dx * dx + dy * dy <= reach * reach && s.enemies.size() < kMaxSeen && s.near.size() < kMaxSeen;
}

void padNoteSeen(App& app, std::uint16_t netCode, const nox::client::Drawable& d, const TypeArt& a)
{
    auto& s = app.padPlay;
    const WorldPoint at{static_cast<float>(d.x), static_cast<float>(d.y)};
    if (pad::distance(s.from, at) <= kNearReach) {
        s.near.push_back({netCode, at}); // (handCursor says what a hand makes of it)
    }
    if (!(a.classes & (oc::Monster | oc::Player))) {
        return;
    }
    const auto& client = app.live->client();
    const auto& world = client.world();
    pad::CreatureFacts facts;
    facts.player = (a.classes & oc::Player) != 0;
    if (facts.player) {
        const auto* p = world.player(netCode);
        if (!p || p->dead || (p->status & 1)) {
            return;
        }
        facts.team = p->team;
    } else {
        if (d.animState == 9 || d.animState == 10) {
            return; // dying or dead
        }
        facts.subclasses = a.subclasses;
        facts.talks = (d.xStatus & 0x10) != 0;
        facts.friendListed = world.isFriend(netCode);
        facts.partyCreature = app.partyDots && partyCreature(world, netCode, app.partyCreatures);
    }
    const auto* me = ownPlayer(client);
    if (pad::creatureSide(facts, me ? me->team : 0, world.game().gameFlags) == pad::Side::Enemy) {
        s.enemies.push_back({netCode, at, facts.player});
    }
}

// --------------------------------------------------------------------------- the draw

bool padHidesPointer(const App& app)
{
    return app.live && app.pads.padInUse() && !app.view3d.active();
}

std::optional<View3D::Ring> padTargetRing(App& app)
{
    const auto& s = app.padPlay;
    if (!s.target || !app.live || !app.renderGui) {
        return std::nullopt;
    }
    const auto* d = app.live->client().world().drawable(*s.target);
    const TypeArt* art = d ? app.art->get(d->typeId) : nullptr;
    if (!art) {
        return std::nullopt;
    }
    const auto p = app.interpolator.position(*s.target, *d);
    // Locked: steady red; the soft target: the hover ring's flicker, dark red and red.
    const std::uint32_t pick = ((gameFrame(app) * 2654435761u) ^ (*s.target * 40503u)) >> 16;
    const std::uint8_t color = s.targeter.locked() ? Red : pick % 2 == 0 ? DarkRed : Red;
    return View3D::Ring{p.x, p.y, extentRing(art), paletteColor(color)};
}

std::optional<View3D::Ring> padInteractRing(App& app)
{
    const auto& s = app.padPlay;
    if (!padHidesPointer(app) || !s.interact || !app.renderGui) {
        return std::nullopt;
    }
    WorldPoint at = s.interact->at;
    if (s.interact->drawable) {
        if (const auto* d = app.live->client().world().drawable(*s.interact->drawable)) {
            const auto p = app.interpolator.position(*s.interact->drawable, *d);
            at = {p.x, p.y};
        }
    }
    const std::uint32_t pick = ((gameFrame(app) * 2654435761u) ^ (s.interact->extent * 40503u + 7u)) >> 16;
    const std::uint8_t color = pick % 3 == 0 ? White : pick % 3 == 1 ? LightBlue : Blue;
    return View3D::Ring{at.x, at.y, s.interact->radius, paletteColor(color)};
}

void drawPadOverlay(App& app)
{
    drawPadPanels(app); // (the panels' snap cursor, pad_panels.cpp)
    drawPadModWindows(app); // (on a mod's window, pad_mod_windows.cpp)
    const auto& s = app.padPlay;
    // A's prompt over what it takes (the 2D view's: the 3D view's crosshair shows its hand).
    if (s.interact && app.font && app.renderGui && !app.view3d.active()) {
        std::string_view word;
        switch (static_cast<CursorType>(s.interact->cursor)) {
        case CursorType::Pickup:
        case CursorType::Caution: word = NOX_TR("game.pad.prompt.pickup", "Pick up"); break;
        case CursorType::Talk: word = NOX_TR("game.pad.prompt.talk", "Talk"); break;
        case CursorType::Trade: word = NOX_TR("game.pad.prompt.trade", "Trade"); break;
        case CursorType::Use: word = NOX_TR("game.pad.prompt.use", "Use"); break;
        default: return;
        }
        // The button's glyph (the HUD's and the Controller screen's), then the word.
        const pad::PromptLabels button = padPrompt(app, "Interact");
        const std::string text(word);
        WorldPoint at = s.interact->at;
        if (s.interact->drawable) {
            if (const auto* d = app.live->client().world().drawable(*s.interact->drawable)) {
                const auto p = app.interpolator.position(*s.interact->drawable, *d);
                at = {p.x, p.y};
            }
        }
        const SDL_FPoint sp = toScreen(app, at);
        const int size = std::clamp(static_cast<int>(std::lround(11 * app.camera.zoom)), 9, 64);
        const float gh = static_cast<float>(size) * 1.25f;
        const float gw = pad::promptWidth(app.font.get(), button, gh);
        const float gap = gw > 0 ? static_cast<float>(size) * 0.4f : 0;
        const float w = gw + gap + app.font->measure(text, size);
        const float x = std::round(sp.x - w / 2);
        const float y = std::round(sp.y - s.interact->radius * app.camera.zoom - 2.2f * static_cast<float>(size));
        static const pad::GlyphInk ink{{1, 1, 1, 1}, {0.04f, 0.04f, 0.04f, 0.8f}, {0.55f, 0.55f, 0.55f, 1}};
        pad::drawPrompt(app.renderer, app.font.get(), button, x, y + app.font->lineHeight(size) / 2, gh, ink);
        const float shadow = std::max(1.0f, std::round(app.camera.zoom));
        app.font->draw(text, x + gw + gap + shadow, y + shadow, size, {8, 8, 8, 255});
        app.font->draw(text, x + gw + gap, y, size, {255, 255, 255, 255});
    }
}

} // namespace noxsdl

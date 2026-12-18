// (noxcpp) WASD Movement in a game (app.hpp, wasd_move.hpp): the keys' run each frame, the aim a
// cast from a key takes, and the keys it has. Off, none of it does anything.
#include "app.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace noxsdl {

namespace {

/// Whether the server shows us facing the mouse already.
bool facingMouse(const App& app)
{
    const auto& client = app.live->client();
    const auto* self = client.world().drawable(client.netCode());
    return self && self->direction == wasdmove::shownDirection(facingToMouse(app));
}

} // namespace

std::optional<std::uint8_t> wasdRun(App& app, PadSteer steer, bool keysFree, std::pair<int, int>& cursor)
{
    app.wasdRunning = false;
    if (!app.wasdMovement || !app.input || !app.live) {
        app.wasdHeldAbility = 0;
        return std::nullopt;
    }
    // A held ability: sent once the server has us facing the mouse (the frames meanwhile face it,
    // the aim window lasting past the hold).
    if (app.wasdHeldAbility != 0 && (facingMouse(app) || SDL_GetTicks() >= app.wasdHeldUntilMs)) {
        app.live->client().useAbility(std::exchange(app.wasdHeldAbility, std::uint8_t{0}));
    }
    // (The control table's places, looked up once.)
    static const int kAction = InputBindings::control("Action");
    static const int kMoveForward = InputBindings::control("MoveForward");
    const InputBindings& in = *app.input;
    wasdmove::Frame f;
    f.on = true;
    f.mouseMode = steer == PadSteer::None && !app.pads.padInUse() && !app.view3d.active();
    // (A chat line or the console has the keys: what was held before it opened moves nobody.)
    f.keysFree = keysFree && !(app.chat && app.chat->isOpen()) && !(app.console && app.console->isOpen());
    f.moveForward = in.held(kMoveForward);
    f.action = in.held(kAction);
    f.nowMs = SDL_GetTicks();
    f.aimUntilMs = app.wasdAimUntilMs;
    f.keys = wasdmove::way(in.isDown(wasdmove::kKeyW), in.isDown(wasdmove::kKeyA), in.isDown(wasdmove::kKeyS),
                           in.isDown(wasdmove::kKeyD));
    const auto facing = wasdmove::decide(f);
    const auto at = facing ? app.live->client().position() : std::nullopt;
    if (!at) {
        return std::nullopt;
    }
    const auto [x, y] = wasdmove::runPoint(static_cast<float>(at->first), static_cast<float>(at->second), f.keys);
    cursor = {static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y))};
    app.wasdRunning = true;
    return facing;
}

void wasdAim(App& app, std::uint32_t spell)
{
    if (!app.wasdMovement || !app.live || app.pads.padInUse() || app.view3d.active()) {
        return;
    }
    const auto* def = spell != 0 ? app.things.findSpell(spell) : nullptr;
    app.wasdAimUntilMs = SDL_GetTicks() + wasdmove::aimMs(def ? def->phonemes.size() : 0);
    if (!app.wasdRunning) {
        return; // (not the keys' run: the cursor point is the mouse's already, as the frame sends it)
    }
    // Running on the keys: stopped, facing the mouse, and its cursor point sent now, ahead of the
    // cast in the same send (the frame's input, the stop and the facing, comes after it).
    auto& client = app.live->client();
    client.move(std::nullopt);
    app.running = false;
    app.wasdRunning = false;
    client.face(facingToMouse(app));
    const SDL_FPoint m = mousePos(app);
    client.setCursor(static_cast<int>(app.camera.left() + m.x / app.camera.zoom), static_cast<int>(app.camera.top() + m.y / app.camera.zoom));
    client.setCursorSprite(app.hovered);
    client.flushCursor();
}

bool wasdHoldAbility(App& app, std::uint8_t ability)
{
    if (!app.wasdMovement || !app.live || app.pads.padInUse() || app.view3d.active() || !wasdmove::aimedAbility(ability) ||
        facingMouse(app)) {
        return false;
    }
    app.wasdHeldAbility = ability;
    app.wasdHeldUntilMs = SDL_GetTicks() + wasdmove::kHoldMs;
    app.wasdAimUntilMs = std::max(app.wasdAimUntilMs, app.wasdHeldUntilMs + wasdmove::kAimMs);
    app.live->client().face(facingToMouse(app));
    return true;
}

bool wasdKey(const App& app, std::uint32_t code)
{
    return app.wasdMovement && wasdmove::claims(code, app.wasdKeys);
}

} // namespace noxsdl

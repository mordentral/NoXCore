// (noxcpp) The game controller on a script mode UI's windows (pad_mod_windows.hpp).
#include "pad/pad_mod_windows.hpp"

#include "cinematics.hpp"
#include "gui_focus_frame.hpp"
#include "gui_nav.hpp"
#include "hud.hpp"
#include "mode_ui.hpp"
#include "mode_ui_pad.hpp"
#include "pad/pad_play.hpp"
#include "trade_screens.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>

namespace noxsdl {

namespace {

using pad::NavDir;
using pad::PadButton;

/// The UI whose window the pad is on, if it's still one of the program's.
ModeUi* owner(App& app)
{
    ModeUi* o = app.padModWindows.owner;
    if (!o) {
        return nullptr;
    }
    const auto it = std::ranges::find_if(app.modeUis, [o](const auto& e) { return e.second.get() == o; });
    return it != app.modeUis.end() ? o : nullptr;
}

void log(const App& app, const char* what)
{
    if (app.scriptPad) {
        SDL_Log("pad mod windows: %s", what); // (--pad-script runs: for the test's log)
    }
}

} // namespace

bool padModWindowsFree(const App& app)
{
    if (!app.live || !app.pads.padInUse() || !padGameInput(app) || padHasMenus(app) || app.armed ||
        (app.cinematics && app.cinematics->screenUp())) {
        return false;
    }
    if (app.tradeScreens && (app.tradeScreens->modalUp() || app.tradeScreens->shopOpen() || app.tradeScreens->tradeOpen() ||
                             app.tradeScreens->dialogOpen())) {
        return false;
    }
    return gui::navOwner() == nullptr;
}

bool padModWindowsFrame(App& app, bool free)
{
    auto& s = app.padModWindows;
    ModeUi* on = nullptr;
    for (auto& [id, ui] : app.modeUis) {
        if (ui->padWindows(app, free && !on) && !on) {
            on = ui.get();
        }
    }
    if (!on) {
        if (s.active) {
            log(app, "back to play");
            s.clear();
        }
        return false;
    }
    if (!s.active || s.owner != on) {
        log(app, "on a window");
    }
    s.active = true;
    s.owner = on;
    // A held direction: the D-pad's, else the left stick's (the player stands).
    const std::uint64_t now = SDL_GetTicks();
    std::optional<NavDir> held;
    for (const PadButton b : {PadButton::DpadUp, PadButton::DpadDown, PadButton::DpadLeft, PadButton::DpadRight}) {
        if (app.pads.isDown(b)) {
            held = pad::dpadDir(b);
            break;
        }
    }
    // (The stick still leaning as the pad came, the walk into a chest that opened the window: it
    // steps nothing until it's let go.)
    s.stick = pad::stickDir(app.pads.frame().left, s.stick);
    s.stickCentred = s.stickCentred || !s.stick;
    if (!held && s.stickCentred) {
        held = s.stick;
    }
    if (const auto d = s.repeat.frame(held, now)) {
        on->padWindowsStep(app, *d);
    }
    // The right stick up or down: the wheel, repeated as a step is.
    s.right = pad::stickDir(app.pads.frame().right, s.right);
    const std::optional<NavDir> way = s.right && (*s.right == NavDir::Up || *s.right == NavDir::Down) ? s.right : std::nullopt;
    if (const auto d = s.wheelRepeat.frame(way, now)) {
        on->padWindowsWheel(app, *d == NavDir::Up ? 1 : -1);
    }
    padPlayIdle(app); // (no aim, no target: the player stands)
    if (const auto r = on->padWindowsSpot(app)) {
        app.padPlay.hasPointer = true;
        app.padPlay.pointerX = r->x + r->w / 2;
        app.padPlay.pointerY = r->y + r->h / 2;
    }
    return true;
}

void padModWindowsIdle(App& app)
{
    for (auto& [id, ui] : app.modeUis) {
        ui->padWindowsLeave(app);
    }
    if (app.padModWindows.active) {
        app.padModWindows.clear();
    }
}

bool padModWindowsPress(App& app, const pad::PadEdge& edge)
{
    auto& s = app.padModWindows;
    if (!edge.down || !s.active || !padModWindowsFree(app)) {
        return false;
    }
    ModeUi* on = owner(app);
    if (!on) {
        s.clear();
        return false;
    }
    // The modifier and its layer stay the game's (a mod's hotkeys there, LT + RB off the windows).
    if (const auto mod = app.padRouter.modifier(); pad::modifierLayerPress(edge.button, mod, mod && app.pads.isDown(*mod))) {
        return false;
    }
    if (const auto d = pad::dpadDir(edge.button)) {
        on->padWindowsStep(app, *d);
        s.repeat.press(*d, SDL_GetTicks());
        return true;
    }
    const modeui::PadPress p = modeui::padPressOf(edge.button);
    if (p == modeui::PadPress::None) {
        return false; // (View, Start, the triggers, the sticks' clicks: the game's)
    }
    if (!on->padWindowsPress(app, p)) {
        log(app, "back to play (B)");
        s.clear();
    }
    return true;
}

void padModWindowsToggle(App& app)
{
    auto& s = app.padModWindows;
    if (!app.live || !app.pads.padInUse() || !padGameInput(app)) {
        return;
    }
    if (s.active) {
        if (ModeUi* on = owner(app)) {
            on->padWindowsLeave(app);
        }
        log(app, "back to play (Mod Windows)");
        s.clear();
        return;
    }
    for (auto& [id, ui] : app.modeUis) {
        if (ui->padWindowsToggle(app)) {
            log(app, "onto the windows (Mod Windows)");
            return;
        }
    }
    log(app, "no window to go to (Mod Windows)");
}

void drawPadModWindows(App& app)
{
    const auto& s = app.padModWindows;
    if (!s.active || !app.pads.padInUse() || !app.renderGui) {
        return;
    }
    ModeUi* on = owner(app);
    const auto spot = on ? on->padWindowsSpot(app) : std::nullopt;
    if (!spot) {
        return;
    }
    // The panels' highlight round the spot, a little inside it; round a small one (a close box, a
    // key), a little outside, so what it marks shows (pale steel while dragging).
    const float unit = Hud::scale(app.camera.viewWidth, app.camera.viewHeight);
    const float in = std::min(spot->w, spot->h) < 16 * unit ? -std::round(unit * 2) : std::round(unit * 2);
    const SDL_FRect r{spot->x + in, spot->y + in, spot->w - 2 * in, spot->h - 2 * in};
    gui::drawFocusFrame(app.renderer, r, unit, on->padWindowsHolding() ? gui::FocusLook::Holding : gui::FocusLook::Normal);
}

} // namespace noxsdl

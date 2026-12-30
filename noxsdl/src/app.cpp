// The small helpers the front end's files share (app.hpp): the mouse in the game's area, the
// string table's texts, the centred messages, the game's flags as the client reads them.
#include "app.hpp"

#include "hud_shown.hpp"
#include "pointer_map.hpp"

#include "noxcore/client/inform_text.hpp"
#include "noxcore/modes/registry.hpp"
#include "noxcore/modes/script/script_ui.hpp"
#include "noxcore/server/solo.hpp"
#include "noxcore/strings/l10n.hpp"
#include "noxcore/util/random.hpp"

#include <algorithm>
#include <functional>
#include <utility>

#if NOX_PRIVATE_TOOLS
#include "dev_hooks.hpp"
#endif

namespace fs = std::filesystem;

namespace noxsdl {

bool gameHudShown(const App& app)
{
    if (!app.live) {
        return true;
    }
    const bool covered = std::ranges::any_of(app.modeUis, [](const auto& m) { return m.second && m.second->coversHud(); });
    const auto& client = app.live->client();
    return hudShownTo(client.world(), client.netCode(), covered);
}

bool matchStatsShown(const App& app)
{
    return app.live && app.rankBoard && app.matchStatsPage && app.rankBoard->matchStats() && app.live->client().world().matchStats().on();
}

bool matchStatsAtEnd(const App& app)
{
    if (!app.live || !app.matchStatsPage) {
        return false;
    }
    const auto& stats = app.live->client().world().matchStats();
    return stats.on() && (stats.flags() & nox::net::matchstats::kVersus) != 0;
}

std::string modeTitle(const App& app)
{
    if (app.host && !app.host->modeId().empty()) {
        const nox::modes::Mode* mode = nox::modes::registry().find(app.host->modeId());
        return mode ? mode->info.name : app.host->modeId();
    }
    return app.live && app.live->extended() ? app.live->extended()->modeName : std::string();
}

std::string rankKey(const App& app)
{
    if (app.pads.connected() && app.pads.padInUse()) {
        const pad::PromptLabels on = padPrompt(app, "ToggleRank", false);
        if (!on.button) {
            return {};
        }
        return (on.modifier ? pad::labelWords(*on.modifier) + " + " : std::string()) + pad::labelWords(*on.button);
    }
    if (app.input) {
        for (const auto* b : app.input->config().bindingsFor("ToggleRank")) {
            std::string keys;
            for (const std::uint32_t code : b->keys) {
                keys += (keys.empty() ? "" : " + ") + InputBindings::keyLabel(code);
            }
            if (!keys.empty()) {
                return keys;
            }
        }
    }
    return {};
}

bool mapsPointer(const App& app)
{
    return pointermap::needed(app.pixelDensity, app.letterboxed);
}

/// A window point in the game's output pixels (pointer_map.hpp: times the pixel density), and
/// letterboxed in the game's area (from its corner, the bars aside), kept on it as the game kept
/// the mouse on its screen.
void intoGameArea(const App& app, float& x, float& y)
{
    pointermap::toGame(x, y, app.pixelDensity,
                       pointermap::Area{app.gameArea.x, app.gameArea.y, app.gameArea.w, app.gameArea.h}, app.letterboxed);
}

/// An event with its mouse point there, for what's drawn in the game's area.
SDL_Event eventInGameArea(const App& app, const SDL_Event& event)
{
    SDL_Event e = event;
    if (mapsPointer(app)) {
        if (e.type == SDL_EVENT_MOUSE_MOTION) {
            intoGameArea(app, e.motion.x, e.motion.y);
        } else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) {
            intoGameArea(app, e.button.x, e.button.y);
        }
    }
    return e;
}

/// The mouse in window pixels (or --mouse's point).
SDL_FPoint mousePos(const App& app)
{
    if (const auto v = app.view3d.cursorMouse(app.camera, app.running)) {
        return *v; // the 3D view's crosshair
    }
    SDL_FPoint m{};
#if NOX_PRIVATE_TOOLS
    if (devhooks::pointer(m.x, m.y)) { // (a recorded walkthrough's pointer: the desktop's mouse left alone)
        intoGameArea(app, m.x, m.y);
        return m;
    }
#endif
    // (mouse_handover.hpp) A held place only while a game is in the editor's Map panel without the
    // input: anywhere else a stale one froze the drawn pointer (the menus' buttons still lit under
    // the real mouse).
    const bool heldShown = app.editor && app.live && (app.playTestEmbedded || app.sessionEmbedded) && !app.playTestCaptured;
    // (noxcpp) The game controller's pointer while it's in use in a game: in the game's pixels already.
    const bool padPoint = app.padPlay.hasPointer && app.live && app.pads.padInUse();
    if (!padPoint && app.pads.padInUse() && !app.testMouse && !heldShown && !app.editor && !padModeAsking(app)) {
        // The pad's mode with no pointer of its own: where its focus is (a tooltip, a hover follow
        // it), else nowhere on the screen; never where the mouse was left.
        if (const gui::Gui* owner = gui::navOwner()) {
            if (const auto p = owner->navFocusPoint(app.camera.viewWidth, app.camera.viewHeight)) {
                return *p;
            }
        }
        return SDL_FPoint{-1, -1};
    }
    switch (pointerSource(app.testMouse.has_value(), app.playTestMouse.has_value(), heldShown, padPoint)) {
    case PointerSource::Test:
        m = *app.testMouse;
        break;
    case PointerSource::Pad:
        return SDL_FPoint{app.padPlay.pointerX, app.padPlay.pointerY};
    case PointerSource::Held:
        m = *app.playTestMouse; // (a play-test in the editor's Map panel, the input the editor's: where the game had it)
        break;
    case PointerSource::Mouse:
        SDL_GetMouseState(&m.x, &m.y);
        break;
    }
    intoGameArea(app, m.x, m.y);
    return m;
}

/// The string table's text for `id` as UTF-8; nullopt without the table or the string.
std::optional<std::string> tableText(const App& app, std::string_view id)
{
    const auto t = app.strings ? app.strings->text(id) : std::nullopt;
    return t ? std::optional<std::string>(nox::strings::toUtf8(*t)) : std::nullopt;
}

/// A thing type's network id (its THNG index + 1); 0 for a name thing.bin doesn't have.
std::uint16_t typeIdOf(const nox::things::ThingDb& things, std::string_view name)
{
    return things.typeId(name);
}

/// A line the server sent as a string-table id (chat flag 8, MSG_INFORM's ids), which noxcore
/// passes on as "[file:id]": its text, as the exe looks it up (Str_GetString); else as it came.
std::string resolveStringId(const App& app, const std::string& text)
{
    if (app.strings && text.size() > 2 && text.front() == '[' && text.back() == ']') {
        if (const auto t = app.strings->text(text.substr(1, text.size() - 2))) {
            return nox::strings::toUtf8(*t);
        }
    }
    return text;
}

/// A chat line as the game shows it in the console and its bubble: a string id's
/// text, and team chat as "<Guirank.c:team>: text".
std::string chatLine(const App& app, const std::string& text, bool team)
{
    std::string line = resolveStringId(app, text);
    if (team) {
        line = tableText(app, "Guirank.c:team").value_or(NOX_TR("game.chat.team", "Team")) + ": " + line;
    }
    return line;
}

/// A --map argument as a file: a path when it has an extension, else maps\NAME\NAME.map in the game folder.
fs::path resolveMap(const fs::path& gameDir, const std::string& arg)
{
    const fs::path p(arg);
    if (p.has_extension()) {
        return p;
    }
    return gameDir / "maps" / arg / (arg + ".map");
}

/// Str_GetString's pick of a string's variants (at least one): one at random, no draw for a
/// string that has only one.
std::size_t pickVariant(App& app, const nox::strings::StringEntry& e)
{
    return e.variants.size() < 2 ? 0 : nox::util::uniform_int_distribution<std::size_t>(0, e.variants.size() - 1)(app.rng);
}

/// Str_GetString: a label's text, one of its variants at random (the label itself when missing).
std::string gameString(App& app, std::string_view label)
{
    if (app.strings) {
        if (const auto* e = app.strings->find(label); e && !e->variants.empty()) {
            return nox::strings::toUtf8(e->variants[pickVariant(app, *e)].text);
        }
    }
    return std::string(label);
}

/// Gui_PrintCenteredMessage: the line in the middle of the screen for 5 s of game
/// frames (CentredMessages), and in the console in red as "GuiMsg.c:SystemMsg" ("system> %s").
/// `colour`: a script mode's line's (client level 8), the centred one drawn in it.
void centredMessage(App& app, const std::string& text, std::optional<SDL_Color> colour)
{
    if (text.empty()) {
        return;
    }
    app.centred.print(text, gameFrame(app), colour);
    if (app.console) {
        app.console->print(nox::client::inform::format(gameString(app, "GuiMsg.c:SystemMsg"), {text}), Red);
    }
}

/// Game_HasFlags(0x800), a solo game. The exe's client and server share the game flags; our
/// client's copy lacks 0x800, so a game we host answers from the host's.
bool soloGame(App& app)
{
    return (app.live->client().world().game().gameFlags & 0x800) ||
           (app.host && (app.host->gameFlags() & nox::server::GameFlag::Solo));
}

/// The game flags as the exe's client reads them (the client's, with soloGame's 0x800).
std::uint32_t gameFlags(App& app)
{
    return app.live->client().world().game().gameFlags | (soloGame(app) ? 0x800u : 0u);
}

/// Our player's drawable's animation state, -1 without one.
int ownAnimState(App& app)
{
    if (!app.live) {
        return -1;
    }
    auto& client = app.live->client();
    const auto ours = client.world().drawables().find(client.netCode());
    return ours == client.world().drawables().end() ? -1 : static_cast<int>(ours->second.animState);
}

/// Our drawable's flags (MSG_REPORT_PLAYER_STATUS) have DEAD (0x8000).
bool ownDeadFlag(App& app)
{
    return app.live && (app.live->client().world().self().statusFlags & 0x8000u) != 0;
}

/// The Escape menu or a window it opens over the game (Options, the key bindings) is up.
bool gameMenuUp(const App& app)
{
    return (app.quitMenu && app.quitMenu->isOpen()) || (app.options && app.options->isOpen()) ||
           (app.inputConfig && app.inputConfig->isOpen()) || (app.controllerWindow && app.controllerWindow->isOpen());
}

/// One of those, or the box dynamic shadows ask in (with the input its own).
bool menuWindowUp(const App& app) { return gameMenuUp(app) || shadowSetupHasInput(app); }

/// A world on the view: a game's once it's in (not over a map's load), or the map viewer's.
bool inWorld(const App& app)
{
    return app.view != nullptr &&
           (app.live ? app.live->client().stage() == nox::client::HeadlessClient::Stage::InGame : !app.menus);
}

/// A game being played: its world up with no Escape menu, Options or key bindings, briefing or load
/// menu, or movie over it (windowed, the pointer is the game's only then: applyMouse). Dead or
/// observing counts (not playing(client)). A game in the editor's Map panel is played while the
/// editor gives it the input (capturePlayTest).
bool beingPlayed(const App& app)
{
    if (app.editor && app.live && (app.playTestEmbedded || app.sessionEmbedded)) {
        return app.playTestCaptured;
    }
    return inWorld(app) && !menuWindowUp(app) && !(app.cinematics && app.cinematics->screenUp()) &&
           !(app.movie && app.movie->active());
}

/// Snd_PlaySound for the HUD's and the controls' own sounds.
void uiSound(App& app, std::uint32_t id, int volume)
{
    if (app.audio) {
        app.audio->play(id, volume);
    }
}

/// What the .wnd windows draw and sound with: thing.bin, the sprites, the fonts (default.fnt's and
/// large.fnt's), the string table, and the interface's sounds.
gui::Resources guiResources(App& app)
{
    gui::Resources res{app.things, *app.sprites, app.font.get(), app.strings.get()};
    res.playSound = [&app](std::uint32_t id) { uiSound(app, id); };
    res.largeFont = app.largeFont.get();
    // (noxcpp) A name the game's pictures haven't: the hosted mod's picture of that name, as its
    // UI's set came (a dialog's StoryPic portrait).
    res.modImage = [&app](const std::string& name) -> const Sprite* {
        if (!app.scriptUi || !app.scriptUi->assets() || !app.renderer) {
            return nullptr;
        }
        if (!app.modImages) {
            app.modImages = std::make_unique<ModImages>(app.renderer);
        }
        return app.modImages->get(app.scriptUi->assets(), name);
    };
    return res;
}

/// The player for `name` when game_setMovieFile finds it, else `next` at once.
void playMovie(App& app, const std::string& name, movies::Skip skip, std::function<void()> next)
{
    if (app.movie && app.movie->available(name)) {
        app.movie->play(name, skip, std::move(next));
    } else if (next) {
        next();
    }
}

/// The game frame by the wall clock (30 a second), for things timed in the client alone.
std::uint32_t clockFrame()
{
    return static_cast<std::uint32_t>(SDL_GetTicks() * 30 / 1000);
}

/// How far (0-1) the wall clock is past client frame `frame` toward the next: what's stepped 30
/// a second (the award's sparks and flight) drawn between its steps at higher frame rates.
float clockBetween(std::uint32_t frame)
{
    const double clock = static_cast<double>(SDL_GetTicksNS()) * 30.0 / 1e9;
    return static_cast<float>(std::clamp(clock - static_cast<double>(frame), 0.0, 1.0));
}

/// The viewer's frame for its lights (30 a second): the clock's, or a --shot-sequence's shot's
/// own time (as the view's objects take it), so a shot is the same in every run.
std::uint32_t viewerFrame(const App& app)
{
    return app.shotSequence > 1 ? static_cast<std::uint32_t>(static_cast<double>(app.shotAfterSeconds) * 30) : clockFrame();
}

} // namespace noxsdl

// Settings (app.hpp): nox.cfg's and noxcore.cfg's into the App and back, the Options' switches
// applied, the window's display mode, the mouse as the game read it and who has it, and the
// game view's size.
#include "app.hpp"
#include "backend_hooks.hpp"
#include "effects_draw.hpp"
#include "language_pick.hpp"
#include "mod_hotkeys.hpp"
#include "resolutions.hpp"
#include "snapshot_pacing.hpp"
#include "sound_parts.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/things/object_class.hpp"
#include "noxcore/util/text.hpp"

#include <span>
#include <sstream>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <utility>

namespace fs = std::filesystem;

namespace noxsdl {

/// "1024x768" or "1024 768 16" (nox.cfg's VideoMode) as a width and height.
std::optional<std::pair<int, int>> parseSize(std::string_view s)
{
    const auto number = [&](std::size_t& at) {
        int v = 0;
        bool any = false;
        while (at < s.size() && s[at] >= '0' && s[at] <= '9') {
            v = v * 10 + (s[at++] - '0');
            any = true;
        }
        return any ? v : -1;
    };
    std::size_t at = 0;
    const int w = number(at);
    while (at < s.size() && (s[at] == 'x' || s[at] == ' ')) {
        ++at;
    }
    const int h = number(at);
    if (w <= 0 || h <= 0) {
        return std::nullopt;
    }
    return std::pair{w, h};
}

/// Takes on nox.cfg's settings: the bindings, a game's view (VideoMode, VideoSize) and what the
/// Options' advanced panel switches (RenderGUI, RenderBubbles, RenderGlow, SoftShadowEdge,
/// FadeObjects).
void applySettings(App& app, const nox::config::Config& config)
{
    if (app.input) {
        app.input->setConfig(config);
    } else {
        app.input = std::make_unique<InputBindings>(config);
    }
    if (const auto mode = config.setting("VideoMode")) {
        if (const auto wh = parseSize(*mode)) {
            // One of the resolutions Options offers, or a size held to the smaller ones.
            const auto [width, height] = viewSizeOf(wh->first, wh->second);
            // Changed in a game we host: the host told, so it sends what the new view shows. (Another
            // host learns it at the next join.)
            if (app.host && app.live && (width != app.viewWidth || height != app.viewHeight)) {
                app.host->post([width, height](nox::server::GameHost& g) { g.setHostView(width, height); });
            }
            app.viewWidth = width;
            app.viewHeight = height;
        }
    }
    if (const auto size = config.setting("VideoSize")) {
        app.windowSize = std::clamp(std::atoi(size->c_str()), 40, 100);
    }
    // A switch takes a value given (atoi, non-zero on); a key missing or with no value leaves it
    // as it is (the game's readers take the value only when there is one).
    const auto flag = [&](std::string_view name, bool& to) {
        if (const auto v = config.setting(name); v && !v->empty()) {
            to = std::atoi(v->c_str()) != 0;
        }
    };
    flag("RenderGUI", app.renderGui);
    flag("RenderBubbles", app.renderBubbles);
    flag("RenderGlow", app.renderGlow);
    flag("SoftShadowEdge", app.softShadowEdge);
    flag("FadeObjects", app.fadeObjects);

    if (app.audio) {
        app.audio->setVolumes(config);
    }
}

/// Writes nox.cfg in the settings directory (the game folder by default) when Options close.
void saveSettings(App& app)
{
    if (!app.input) {
        return;
    }
    try {
        const auto& dir = backend::settingsDirectory(app.gameDir);
        nox::config::saveConfig(dir, soundparts::written(app.input->config(), app.soundOn));
        SDL_Log("saved %s", nox::pathUtf8(dir / "nox.cfg").c_str());
        if (const auto off = soundparts::toKeep(app.input->config(), app.soundOn); off != app.volumesOff) {
            app.volumesOff = off;
            saveExtras(app, currentExtras(app));
        }
    } catch (const std::exception& ex) {
        SDL_Log("nox.cfg: %s", ex.what());
    }
}

/// `c` made the settings in use and nox.cfg written, if its settings differ from those.
void storeConfig(App& app, const nox::config::Config& c)
{
    if (c.settings != app.input->config().settings) {
        app.input->setConfig(c);
        saveSettings(app);
    }
}

/// noxsdl's own settings (the Options' added switches), in noxcore.cfg beside nox.cfg:
/// "Name = 0 / 1" lines. The game would reject nox.cfg with them in it. The exe was noxsdl.exe
/// and the file noxsdl.cfg: with no noxcore.cfg yet, noxsdl.cfg is copied to it once (and left
/// as it was), so the settings carry over.
OptionsWindow::Extras loadExtras(const fs::path& gameDir)
{
    OptionsWindow::Extras e;
    fs::path file = gameDir / "noxcore.cfg";
    std::error_code ec;
    if (const fs::path old = gameDir / "noxsdl.cfg"; !fs::exists(file, ec) && fs::exists(old, ec)) {
        if (fs::copy_file(old, file, ec)) {
            SDL_Log("noxcore.cfg: the settings carried over from noxsdl.cfg (left as it was)");
        } else {
            SDL_Log("noxcore.cfg: couldn't copy noxsdl.cfg to it (%s); read from noxsdl.cfg", ec.message().c_str());
            file = old;
        }
    }
    std::ifstream in(file);
    std::string line;
    bool perPixel = true; // Lighting: two lines, PerPixelLight as ever and DynamicShadows with it alone
    bool shadows = false;
    while (std::getline(in, line)) {
        const auto eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        std::string name = line.substr(0, eq);
        std::erase_if(name, [](char c) { return c == ' ' || c == '\t'; });
        const bool on = std::atoi(line.c_str() + eq + 1) != 0;
        // ((noxcpp) The accessibility options: InterfaceSize, TextSize, ColourBlind, Subtitles.)
        if (a11y::Settings a = e.accessibility(); a11y::readSetting(name, std::string_view(line).substr(eq + 1), a)) {
            e.setAccessibility(a);
            continue;
        }
        if (name == "FrameRate") {
            e.frameRate = on;
        } else if (name == "Bloom") {
            e.bloom = on;
        } else if (name == "PerPixelLight") {
            perPixel = on;
        } else if (name == "DynamicShadows") {
            shadows = on;
        } else if (name == "AmbientLight") {
            e.ambientLight = a11y::stepped(std::atoi(line.c_str() + eq + 1), OptionsWindow::kAmbientMin, OptionsWindow::kAmbientMax,
                                           OptionsWindow::kAmbientStep);
        } else if (name == "ShadowDarkness") {
            e.shadowDarkness = a11y::stepped(std::atoi(line.c_str() + eq + 1), 0, 100, OptionsWindow::kShadowStep);
        } else if (name == "AutoAmbient") {
            e.autoAmbient = on;
        } else if (name == "LightLooks") {
            std::string v = line.substr(eq + 1); // (as --light-looks: light_looks.hpp)
            std::erase_if(v, [](char c) { return c == ' ' || c == '\t' || c == '\r'; });
            e.looks.set(v); // (one that's no look any more is passed over)
        } else if (name == "SmoothEffects") {
            e.smoothEffects = on;
        } else if (name == "HDSpellFX") {
            e.hdSpellFx = on;
        } else if (name == "Smoothing") {
            e.smoothing = smoothingSetting(std::atoi(line.c_str() + eq + 1));
        } else if (name == "HDImages") {
            e.hdImages = on;
        } else if (name == "HDAnimations") {
            e.hdAnimations = on;
        } else if (name == "Models3D") {
            e.models3d = on;
        } else if (name == "OriginalFonts") {
            e.originalFonts = on;
        } else if (name == "CsfText") {
            std::string v = line.substr(eq + 1);
            std::erase_if(v, [](char c) { return c == ' ' || c == '\t' || c == '\r'; });
            v = nox::util::lowered(v);
            // ("cp1251:N": the letters' shift forced too)
            if (const auto colon = v.find(':'); colon != std::string::npos && v.substr(0, colon) == "cp1251") {
                e.csfShift = std::clamp(std::atoi(v.c_str() + colon + 1), 0, 63);
                v.resize(colon);
            }
            e.csfText = v == "cp1251" ? OptionsWindow::Extras::kCsfTextCp1251
                        : v == "latin1" ? OptionsWindow::Extras::kCsfTextLatin1
                                        : OptionsWindow::Extras::kCsfTextAuto;
        } else if (name == "Language") {
            std::string v = line.substr(eq + 1);
            std::erase_if(v, [](char c) { return c == ' ' || c == '\t' || c == '\r'; });
            e.language = nox::util::lowered(v);
        } else if (name == whatsnew::kSetting) {
            e.whatsNewSeen = nox::util::trim(std::string_view(line).substr(eq + 1)); // ((noxcpp) whats_new.hpp)
        } else if (name == patchwarning::kSetting) {
            e.patchWarningHidden = std::atoi(line.c_str() + eq + 1) == 0;
        } else if (const auto off = std::ranges::find(soundparts::kKept, name); off != soundparts::kKept.end()) {
            e.volumesOff[static_cast<std::size_t>(off - soundparts::kKept.begin())] = std::clamp(std::atoi(line.c_str() + eq + 1), 0, 0x4000);
        } else if (name == "HanSizeBump") {
            e.hanSizeBump = std::clamp(std::atoi(line.c_str() + eq + 1), 0, kHanSizeBumpMost);
        } else if (name == "Gamma") {
            e.gamma = std::clamp(std::atoi(line.c_str() + eq + 1), 1, 10);
        } else if (name == "MouseAccel") {
            e.mouseAccel = on;
        } else if (name == "KillFeed") {
            e.killFeed = on;
        } else if (name == "Display") {
            e.display = std::clamp(std::atoi(line.c_str() + eq + 1), 0, 2);
        } else if (name == "VSync") {
            e.vsync = on;
        } else if (name == "ServerUpdateRate") {
            e.serverUpdateRate = std::clamp(std::atoi(line.c_str() + eq + 1) / 30, 1, 4) * 30;  // (rounded down to 30, 60, 90 or 120)
        } else if (name == "ServerMapVote") {
            e.serverMapVote = on;
        } else if (name == "ExactMaths") {
            e.exactMaths = on;
        } else if (name == "UpdateCheck") {
            e.updateCheck = on;
        } else if (name == "RecordGames") {
            e.recordGames = on;
        } else if (name == "MouseSpeed") {
            e.mouseSpeed = std::clamp(std::atoi(line.c_str() + eq + 1), OptionsWindow::kMouseSpeedMin,
                                      OptionsWindow::kMouseSpeedMax);
        } else if (name == "FieldOfView") {
            e.fieldOfView = a11y::stepped(std::atoi(line.c_str() + eq + 1), OptionsWindow::kFovMin, OptionsWindow::kFovMax, OptionsWindow::kFovStep);
        } else if (name == "View3D") {
            e.view3d = on;
        } else if (name == "View3DThirdPerson") {
            e.thirdPerson = on;
        } else if (name == "MouseSpeed3D") {
            e.mouseSpeed3D = std::clamp(std::atoi(line.c_str() + eq + 1), OptionsWindow::kMouseSpeedMin,
                                        OptionsWindow::kMouseSpeedMax);
        } else if (name == "PendingChanges") {
            e.pendingView = std::clamp(std::atoi(line.c_str() + eq + 1), 0, 2);
        } else if (name == "CharactersModeOnlyHost") {
            e.charactersModeOnlyHost = on;
        } else if (name == "CharactersModeOnlyJoin") {
            e.charactersModeOnlyJoin = on;
        } else if (name == "CharactersModeOnlyLocal") {
            e.charactersModeOnlyLocal = on;
        } else if (name == "SmoothAnimations") {
            e.smoothAnimations = std::clamp(std::atoi(line.c_str() + eq + 1) / 30, 0, 2);
        } else if (name == "WeatherEffects") {
            e.weather = std::clamp(std::atoi(line.c_str() + eq + 1), 0, 2);
        } else if (name.starts_with("ModHotkey.")) {
            // (A mod's hotkey's key as the player gave it: nox.cfg's name, or None.)
            std::string key = line.substr(eq + 1);
            std::erase_if(key, [](char c) { return c == ' ' || c == '\t' || c == '\r'; });
            if (modkeys::fromSettingName(name) && (key == modkeys::kNoKey || nox::config::findKey(key))) {
                e.modHotkeys[name] = key;
            }
        } else if (spellsetkeys::readSetting(name, std::string_view(line).substr(eq + 1), e.spellSetKeys)) {
            // ((noxcpp) Select Spell Set 1-5's keys: nox.cfg's name of one, or None)
        } else if (view3dkeys::readSetting(name, std::string_view(line).substr(eq + 1), e.view3dKeys)) {
            // ((noxcpp) the 3D view's own keys: nox.cfg's name of one, or None)
        } else if (name == modkeys::kReplayKeepSetting) {
            // ((noxcpp) the replay keep key: nox.cfg's name of one, or None)
            std::string key = line.substr(eq + 1);
            std::erase_if(key, [](char c) { return c == ' ' || c == '\t' || c == '\r'; });
            if (key == modkeys::kNoKey || nox::config::findKey(key)) {
                e.replayKeepKey = key;
            }
        } else if (name.size() == 14 && name.starts_with("ModAbilityKey") && name[13] >= '1' && name[13] <= '4') {
            // (A key's name as nox.cfg has it; one the game doesn't know, or none: the default kept.)
            std::string key = line.substr(eq + 1);
            std::erase_if(key, [](char c) { return c == ' ' || c == '\t' || c == '\r'; });
            if (nox::config::findKey(key)) {
                e.modAbilityKeys[static_cast<std::size_t>(name[13] - '1')] = key;
            }
        }
    }
    e.lighting = !perPixel ? e.kLightGrid : shadows ? e.kLightShadows : e.kLightPixel;
    return e;
}

/// `text` as the whole of a settings file, line ends as the system's; the old file stays when it
/// can't be written.
static bool writeText(const fs::path& file, std::string_view text)
{
    std::string bytes;
#ifdef _WIN32
    bytes.reserve(text.size() + 128);
    for (const char c : text) {
        if (c == '\n') {
            bytes += '\r';
        }
        bytes += c;
    }
#else
    bytes = text;
#endif
    try {
        nox::rewriteFileBytes(file, std::span(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

/// Writes noxcore.cfg from the switches (what loadExtras reads back).
void saveExtras(App& app, const OptionsWindow::Extras& e)
{
    app.extrasToWrite.reset(); // (one still waiting is older than these)
    std::ostringstream out;
    out << "FrameRate = " << e.frameRate << "\nBloom = " << e.bloom << "\nPerPixelLight = " << (e.lighting != e.kLightGrid)
        << "\nDynamicShadows = " << (e.lighting == e.kLightShadows) << "\nAmbientLight = " << e.ambientLight
        << "\nShadowDarkness = " << e.shadowDarkness << "\nAutoAmbient = " << e.autoAmbient
        << "\nLightLooks = " << e.looks.text()
        << "\nSmoothEffects = " << e.smoothEffects << "\nHDSpellFX = " << e.hdSpellFx << "\nSmoothing = " << e.smoothing
        << "\nHDImages = " << e.hdImages << "\nHDAnimations = " << e.hdAnimations << "\nOriginalFonts = " << e.originalFonts << "\nGamma = " << e.gamma << "\nMouseAccel = " << e.mouseAccel
        << "\nMouseSpeed = " << e.mouseSpeed << "\nMouseSpeed3D = " << e.mouseSpeed3D << "\nFieldOfView = " << e.fieldOfView << "\nKillFeed = " << e.killFeed << "\nDisplay = " << e.display
        << "\nVSync = " << e.vsync << "\nServerUpdateRate = " << e.serverUpdateRate
        << "\nServerMapVote = " << e.serverMapVote << "\nExactMaths = " << e.exactMaths << "\nUpdateCheck = " << e.updateCheck << "\nRecordGames = " << e.recordGames << "\nPendingChanges = " << e.pendingView
        << "\nSmoothAnimations = " << e.smoothRate() << "\nWeatherEffects = " << e.weather << "\nCharactersModeOnlyHost = " << e.charactersModeOnlyHost
        << "\nCharactersModeOnlyJoin = " << e.charactersModeOnlyJoin << "\nCharactersModeOnlyLocal = " << e.charactersModeOnlyLocal << "\nCsfText = "
        << (e.csfText == OptionsWindow::Extras::kCsfTextCp1251   ? (e.csfShift >= 0 ? "cp1251:" + std::to_string(e.csfShift) : std::string("cp1251"))
            : e.csfText == OptionsWindow::Extras::kCsfTextLatin1 ? std::string("latin1")
                                                                 : std::string("auto"))
        << "\n";
    out << a11y::settingLines(e.accessibility());
    if (e.models3d) {
        out << "Models3D = " << e.models3d << "\n"; // (only when on)
    }
    if (e.view3d) {
        out << "View3D = " << e.view3d << "\n"; // (the same)
    }
    if (e.thirdPerson) {
        out << "View3DThirdPerson = " << e.thirdPerson << "\n";
    }
    if (!e.language.empty()) {
        out << "Language = " << e.language << "\n"; // (only when set: an unset one stays chosen at start)
    }
    if (e.hanSizeBump != kHanSizeBump) {
        out << "HanSizeBump = " << e.hanSizeBump << "\n"; // (only when set)
    }
    if (!e.whatsNewSeen.empty()) {
        out << whatsnew::kSetting << " = " << e.whatsNewSeen << "\n"; // ((noxcpp) whats_new.hpp; only when set)
    }
    if (e.patchWarningHidden) {
        out << patchwarning::kSetting << " = 0\n"; // (only when hidden)
    }
    for (std::size_t i = 0; i < app.volumesOff.size(); ++i) {
        if (app.volumesOff[i] != 0) {
            out << soundparts::kKept[i] << " = " << app.volumesOff[i] << "\n"; // (only while the part is off)
        }
    }
    for (std::size_t i = 0; i < e.modAbilityKeys.size(); ++i) {
        out << "ModAbilityKey" << (i + 1) << " = " << e.modAbilityKeys[i] << "\n";
    }
    if (e.replayKeepKey == modkeys::kNoKey || nox::config::findKey(e.replayKeepKey)) {
        out << modkeys::kReplayKeepSetting << " = " << e.replayKeepKey << "\n";
    }
    out << spellsetkeys::settingLines(e.spellSetKeys);
    out << view3dkeys::settingLines(e.view3dKeys);
    for (const auto& [name, key] : e.modHotkeys) {
        if (modkeys::fromSettingName(name) && (key == modkeys::kNoKey || nox::config::findKey(key))) {
            out << name << " = " << key << "\n"; // (only a setting's name and a key's: a line each)
        }
    }
    if (!writeText(backend::settingsDirectory(app.gameDir) / "noxcore.cfg", out.view())) {
        SDL_Log("noxcore.cfg: couldn't write it");
    }
}

/// The Options' last change written to noxcore.cfg, once no other has followed for a moment (a
/// slider dragged across changes at every step), or at once with no `nowMs`.
void writeExtras(App& app, std::optional<std::uint64_t> nowMs)
{
    if (app.extrasToWrite && (!nowMs || *nowMs - app.extrasChangedMs >= 400)) {
        saveExtras(app, *std::exchange(app.extrasToWrite, std::nullopt));
    }
}

/// The switches as they stand now.
OptionsWindow::Extras currentExtras(const App& app)
{
    OptionsWindow::Extras e;
    e.frameRate = app.showFps;
    e.bloom = app.bloom != nullptr;
    e.lighting = app.light.shadows() || app.shadowSetup.waiting ? e.kLightShadows : app.light.perPixel() ? e.kLightPixel : e.kLightGrid;
    e.ambientLight = app.dynamic.ambientLight;
    e.shadowDarkness = app.dynamic.shadowDarkness;
    e.autoAmbient = app.dynamic.autoAmbientOn;
    e.looks = app.dynamic.looks;
    e.smoothEffects = fxdraw::smoothOn();
    e.hdSpellFx = fxdraw::spellFxOn();
    e.smoothing = app.smoothing;
    e.hdImages = app.artWished.images;
    e.hdAnimations = app.artWished.animations;
    e.models3d = app.artWished.models;
    // (The models: with the shaders, by the GPU renderer.)
    e.artPacks = {.images = !app.imagePack.empty(), .animations = !app.animationPack.empty(),
                  .models = app.view3d.hasModelFile() && app.shaders && app.white};
    e.view3d = app.view3d.enabled();
    e.thirdPerson = app.view3d.thirdPerson();
    e.showArt();
    e.originalFonts = app.originalFonts;
    e.csfText = app.csfText;
    e.csfShift = app.csfShift;
    e.language = app.language;
    e.languages = app.languages;
    e.hanSizeBump = app.hanSizeBump;
    e.gamma = app.gamma;
    e.gpu = app.shaders != nullptr && app.white != nullptr;
    e.mouseAccel = app.mouseAccel;
    e.mouseSpeed = app.mouseSpeed;
    e.mouseSpeed3D = app.mouseSpeed3D;
    e.fieldOfView = app.view3d.fieldOfView();
    e.killFeed = app.killFeed;
    e.display = app.display;
    e.vsync = app.vsync;
    e.serverUpdateRate = app.serverUpdateRate;
    e.serverMapVote = app.serverMapVote;
    e.exactMaths = app.exactMaths;
    e.updateCheck = app.updateCheck;
    e.updateLocation = app.updatePackaged;
    e.whatsNewSeen = app.whatsNew.seen;
    e.patchWarningHidden = app.patchWarning.hidden;
    e.recordGames = app.recordGames;
    e.setAccessibility(a11y::current());
    e.pendingView = static_cast<int>(app.pendingView);
    e.smoothAnimations = app.smoothAnimations / 30;
    e.weather = app.weatherEffects;
    e.modAbilityKeys = app.modAbilityKeyNames;
    e.modHotkeys = app.modHotkeys;
    e.replayKeepKey = app.replayKeepKey;
    e.spellSetKeys = app.spellSetKeys;
    e.view3dKeys = app.view3d.keys();
    const auto modeOnly = [&app](std::string_view screen) {
        const auto it = app.charactersModeOnly.find(screen);
        return it != app.charactersModeOnly.end() && it->second;
    };
    e.charactersModeOnlyHost = modeOnly("host");
    e.charactersModeOnlyJoin = modeOnly("join");
    e.charactersModeOnlyLocal = modeOnly("local");
    return e;
}

namespace {

/// Options' Display and VSync onto the window and renderer: a window (bordered, resizable),
/// fullscreen windowed (SDL's desktop fullscreen: borderless at the desktop's size) or fullscreen
/// (exclusive, in the desktop's display mode); frames waiting for the refresh, or not. Not for a
/// hidden screenshot run.
void applyDisplay(App& app)
{
    if (!app.window || !app.renderer) {
        return;
    }
    if (!SDL_SetRenderVSync(app.renderer, app.vsync ? 1 : SDL_RENDERER_VSYNC_DISABLED)) {
        SDL_Log("vsync: %s", SDL_GetError());
    }
    if (!app.screenshot.empty()) {
        return;
    }
    bool ok = true;
    if (app.display == 0) {
        ok = SDL_SetWindowFullscreen(app.window, false);
    } else {
        const SDL_DisplayMode* mode = nullptr;
        if (app.display == 2) {
            mode = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(app.window));
        }
        ok = SDL_SetWindowFullscreenMode(app.window, mode) && SDL_SetWindowFullscreen(app.window, true);
    }
    if (!ok) {
        SDL_Log("display: %s", SDL_GetError());
    }
    // (Fullscreen alone sets the monitor's mode, which can leave it black a while: a movie waits for it.)
    app.screenSwitchedMs = ok && app.display == 2 ? SDL_GetTicks() : 0;
    if (app.movie) {
        app.movie->setScreenSwitched(app.screenSwitchedMs);
    }
    SDL_Log("display: %s, vsync %s", app.display == 2 ? "fullscreen" : app.display == 1 ? "fullscreen windowed" : "windowed",
            app.vsync ? "on" : "off");
}

} // namespace

/// The mouse as the original read it: raw movement counts (DirectInput's DIMOFS_X / DIMOFS_Y,
/// client_nextMouseEvent), each moving the cursor one pixel of the game's screen (added and clamped
/// by client_changeMousePos, no scaling). Here that's SDL's relative mode (raw input) with each count moving
/// the cursor one game pixel: in a game a world unit (camera.zoom output pixels), in the menus
/// one of their 640 x 480. Then Win Mouse Accel (on by default) puts Windows' pointer speed and
/// acceleration curve on the counts, and Mouse's speed multiplies them. SDL keeps the cursor's
/// place in the window from that, so everything reading the mouse reads it as before. The
/// pointer stays in the window while it has the focus, as the original's did, except in a
/// windowed window's menus (wantRelative: mouse_handover.hpp), where it's the desktop's pointer,
/// at the desktop's speed, free to leave the window.
/// Called every frame: the game pixel's size changes with the window and the resolution; SDL's
/// mode is set only when it changes (mouseMode).
void applyMouse(App& app)
{
    if (!app.window) {
        return;
    }
    // layoutView has already fitted the menu/game to this frame's usable area.
    const int outW = app.camera.viewWidth, outH = app.camera.viewHeight;
    const float gamePixel = app.live ? app.camera.zoom // (viewZoom, set this frame)
                                     : std::min(static_cast<float>(outW) / 640.0f, static_cast<float>(outH) / 480.0f);
    // (Events are in window points: the density the pointer mapping uses, layoutView's this frame.)
    const float density = std::max(app.pixelDensity, 0.01f);
    // The 3D view's mouse look turns by the same counts at its own speed (Options' Mouse slider
    // sets that one while the 3D view is on); a window open there gets the cursor's speed back.
    const bool looking = app.view3d.looking();
    const int speed = looking ? app.mouseSpeed3D : app.mouseSpeed;
    if (looking != app.mouseLooking) {
        app.mouseLooking = looking;
        SDL_Log("mouse: %s, speed x%.2f", looking ? "3D mouse look" : "cursor", speed / 100.0);
    }
    const float scale = std::max(gamePixel, 0.01f) / density * static_cast<float>(speed) / 100.0f;
    // (a --screenshot run's hidden window leaves the desktop's mouse alone)
    const bool relative = wantRelative(beingPlayed(app), app.display == 0, SDL_GetMouseFocus() == app.window,
                                       !app.screenshot.empty());
    if (const auto change = mouseModeChange(app.mouseMode, relative)) {
        app.mouseMode = *change; // (tried once: a failure isn't tried again every frame)
        if (relative) {
            SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_MODE_CENTER, "0"); // (the cursor stays where it is)
            SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE, app.mouseAccel ? "1" : "0");
        }
        if (!SDL_SetWindowRelativeMouseMode(app.window, relative)) {
            SDL_Log("mouse: relative mode %s: %s", relative ? "on" : "off", SDL_GetError());
        } else if (relative) {
            SDL_Log("mouse: raw input, speed x%.2f%s", app.mouseSpeed / 100.0,
                    app.mouseAccel ? " with Windows' acceleration" : " (1:1 with the original at x1)");
        } else {
            SDL_Log("mouse: the desktop's pointer%s", app.screenshot.empty() ? " (windowed, not playing: free to leave the window)" : " (a hidden run)");
        }
        app.mouseScale = 0; // (set below)
    }
    if (std::abs(scale - app.mouseScale) > 0.001f) {
        app.mouseScale = scale;
        SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SPEED_SCALE, std::to_string(scale).c_str());
    }
}

/// The window's mouse handed to the menus or a game over the whole window (mouse_handover.hpp),
/// whole: every way out of the editor and of a play view comes through here. Nothing of the
/// editor's or the panel's game's left behind: no held pointer place (the drawn pointer follows the
/// mouse again), no confinement, grab or capture, SDL's pointer hidden (the game's own is drawn), and
/// relative mode set again by applyMouse at the next frame as wantRelative says (never in a hidden
/// run), whatever the editor or a play view turned off.
void handMouseTo(App& app, MouseOwner owner)
{
    const WindowMouse want = windowMouse(owner, !app.screenshot.empty());
    app.playTestCaptured = false;
    const bool dropped = !want.heldPointer && app.playTestMouse.has_value();
    if (!want.heldPointer) {
        app.playTestMouse.reset();
    }
    if (app.input) {
        app.input->releaseAll(); // (what a press began in the editor or the panel waits for no release)
    }
    if (!app.window) {
        return;
    }
    if (!want.confined) {
        app.playTestMouseRect = {};
        SDL_SetWindowMouseRect(app.window, nullptr);
    }
    if (!want.grabbed) {
        SDL_SetWindowMouseGrab(app.window, false);
    }
    SDL_CaptureMouse(false); // (ImGui's backend captures it while a button is held)
    if (want.systemPointer) {
        SDL_ShowCursor();
    } else {
        SDL_HideCursor();
    }
    app.mouseMode = MouseMode::Unknown; // (applyMouse: the mode with its speed, at the next frame)
    if (!want.relative && !want.byPlay && SDL_GetWindowRelativeMouseMode(app.window)) {
        SDL_SetWindowRelativeMouseMode(app.window, false);
    }
    SDL_Log("mouse: to the %s (relative %s, pointer %s, grab %s, confined %s, drawn pointer from %s%s)",
            owner == MouseOwner::Menus ? "menus" : "game",
            want.byPlay || want.relative ? "set next frame" : SDL_GetWindowRelativeMouseMode(app.window) ? "on" : "off",
            SDL_CursorVisible() ? "shown" : "hidden", SDL_GetWindowMouseGrab(app.window) ? "on" : "off",
            SDL_GetWindowMouseRect(app.window) ? "yes" : "no", pointerSourceName(pointerSource(app.testMouse.has_value(), app.playTestMouse.has_value(), false)),
            dropped ? "; the panel's held place dropped" : "");
}

/// Options' Other Units into the interpolator: Ahead moves players and monsters on, and the
/// harpoon: its bolt sits on whoever it struck (HarpoonUpdate puts it at their
/// position each frame), so it goes on as they do and stays on them, at the rope's end.
void setOtherUnits(App& app)
{
    app.interpolator.setOthers(static_cast<Interpolator::Others>(app.otherUnits));
    app.interpolator.setAheadFilter([&app](const nox::client::Drawable& d) {
        const TypeArt* a = app.art ? app.art->get(d.typeId) : nullptr;
        return a && ((a->classes & (nox::things::ObjectClass::Player | nox::things::ObjectClass::Monster)) != 0 ||
                     a->drawFn == DrawFn::Harpoon);
    });
}

/// The map's own images queued for the HD decoders and kept till the next map (SpriteCache::beginMap):
/// as a map loads, and when the HD images are turned on in one.
void preloadMap(App& app, const std::string& name)
{
    if (app.sprites && app.sprites->usingPack() && app.view && app.art) {
        app.sprites->beginMap(app.view->preloadList(app.map, *app.art, *app.sprites, name, app.light.shadows()));
    } else if (app.sprites) {
        app.sprites->beginMap({}); // (no pack: only the last map's decoded pixels go)
    }
}

/// The images any map can need queued for the HD decoders and kept for the session
/// (SpriteCache::beginSession): at start-up, and when the HD images are turned on.
void preloadSession(App& app)
{
    if (app.sprites && app.sprites->usingPack() && app.art) {
        const std::uint64_t start = SDL_GetTicksNS();
        std::string counts;
        const auto images = sessionImages(app.things, *app.art, *app.sprites, app.light.shadows(), &counts);
        SDL_Log("session images: %zu HD (%s), listed in %.1f ms", images.images.size(), counts.c_str(),
                static_cast<double>(SDL_GetTicksNS() - start) / 1e6);
        app.sprites->beginSession(images);
    }
}

/// Every picture dropped and made again as it's drawn: from the HD image pack, the HD animations over it (as
/// they were, if none can be used), or from video.bag.
void remakePictures(App& app, bool hdImages, bool hdAnimations)
{
    std::vector<fs::path> packs; // (the undermost first)
    if (hdImages && !app.imagePack.empty()) {
        packs.push_back(app.imagePack);
    }
    if (hdAnimations && !app.animationPack.empty()) {
        packs.push_back(app.animationPack);
    }
    if (packs.empty()) {
        app.sprites->setPack(nullptr);
        app.hdPlayerArt = false;
        app.packQuiver = {};
        SDL_Log("images: video.bag");
        return;
    }
    bool checkSources = false; // (another video.idx's pack with source keys: setPack checks each slot)
    if (auto pack = SpriteCache::openPacks(packs, app.gameDir / "video.idx", checkSources)) {
        app.packQuiver = packQuiver(*pack);
        app.sprites->setPack(std::move(pack), !app.hdDecodeSync, checkSources);
        app.hdPlayerArt = app.sprites->usingPack(app.animationPack);
        preloadSession(app);
        preloadMap(app, app.viewMap);
    }
}

/// Switches the renderer's extras on or off at once (they need the GPU renderer's shaders).
void applyExtras(App& app, const OptionsWindow::Extras& e)
{
    app.showFps = e.frameRate;
    app.killFeed = e.killFeed;
    app.serverUpdateRate = e.serverUpdateRate;
    app.serverMapVote = e.serverMapVote;
    app.exactMaths = e.exactMaths;
    app.updateCheck = e.updateCheck; // (read at start: a change counts from the next)
    app.recordGames = e.recordGames; // ((noxcpp) from the next game joined)
    // ((noxcpp) The accessibility options, at once: read as the HUD, the text and the colours are drawn.)
    a11y::current() = {a11y::interfacePercent(e.interfaceSize), a11y::textPercent(e.textSize), e.colourBlind, e.subtitles};
    app.pendingView = static_cast<nox::mapedit::PendingView>(std::clamp(e.pendingView, 0, 2));
    app.smoothAnimations = e.smoothRate();
    if (app.sprites) {
        app.sprites->setSmoothRate(app.smoothAnimations);
    }
    app.weatherEffects = std::clamp(e.weather, 0, 2);
    app.modAbilityKeyNames = e.modAbilityKeys;
    app.modHotkeys = e.modHotkeys;
    app.replayKeepKey = e.replayKeepKey;
    app.spellSetKeys = e.spellSetKeys;
    if (e.view3dKeys != app.view3d.keys()) {
        app.view3d.setKeys(e.view3dKeys);
    }
    app.charactersModeOnly = {{"host", e.charactersModeOnlyHost}, {"join", e.charactersModeOnlyJoin}, {"local", e.charactersModeOnlyLocal}};
    for (std::size_t i = 0; i < e.modAbilityKeys.size(); ++i) {
        const auto* key = nox::config::findKey(e.modAbilityKeys[i]);
        app.modAbilityKeys[i] = key ? key->code : 0;
    }
    if (e.display != app.display || e.vsync != app.vsync) {
        app.display = std::clamp(e.display, 0, 2);
        app.vsync = e.vsync;
        applyDisplay(app);
    }
    // Options' Smoothing: Off, Smooth Movement, Smooth Network, Match Server.
    app.smoothing = smoothingSetting(e.smoothing);
    app.smoothMotion = app.smoothing == 2;
    app.smoothScrolling = app.smoothing == 2;
    app.interpolator.setEasing(app.smoothing == 1);
    app.gamma = std::clamp(e.gamma, 1, 10);
    if (e.mouseAccel != app.mouseAccel || e.mouseSpeed != app.mouseSpeed) {
        app.mouseAccel = e.mouseAccel;
        app.mouseSpeed = e.mouseSpeed;
        app.mouseMode = MouseMode::Unknown; // (applyMouse, next frame)
    }
    app.view3d.setFieldOfView(e.fieldOfView);
    app.mouseSpeed3D = e.mouseSpeed3D; // (applyMouse picks it up while the 3D view looks)
    app.interpolator.setSmoothing(app.smoothMotion);
    app.interpolator.setScrolling(app.smoothScrolling);
    app.interpolator.setPrediction(app.predictMovement);
    setOtherUnits(app);
    app.dynamic.ambientLight = e.ambientLight;
    app.dynamic.shadowDarkness = e.shadowDarkness;
    app.dynamic.autoAmbientOn = e.autoAmbient;
    app.dynamic.looks = e.looks;
    // (The lights before the images: what's drawn without its painted shadow is wanted that way too.)
    const bool shadows = app.light.shadows();
    bool wantsShadows = app.shaders && app.white && e.lighting == e.kLightShadows;
    if (!wantsShadows) {
        shadowMasksNotWanted(app);
    } else if (!shadowMasksReady(app, e.hdImages, e.hdAnimations)) {
        wantsShadows = false; // (Pixel Light, till the player has said whether to make the masks)
    }
    if (app.shaders && app.white) {
        app.light.setPerPixel(e.lighting != e.kLightGrid ? app.shaders->light() : nullptr, app.white);
        app.light.setShadows(app.renderer, wantsShadows ? app.shaders->lightShadow() : nullptr);
        app.light.setSkyBlur(app.shaders->blur());
    }
    if (!app.light.shadows()) {
        app.dynamic.releaseGpu(app); // (the looks' textures, as big as the view)
    }
    // The Art box: the packs' images (upscaled ones and the originals), or video.bag's.
    app.artWished = e.artSwitches();
    app.view3d.setEnabled(e.view3d);
    app.view3d.setThirdPerson(e.thirdPerson);
    app.view3d.setFromAbove(e.models3d && app.view3d.hasModelFile() && app.shaders && app.white);
    const artchoice::Packs pictures{.images = e.hdImages && !app.imagePack.empty(), .animations = e.hdAnimations && !app.animationPack.empty()};
    if (app.sprites && pictures != app.artTried) {
        app.artTried = pictures;
        remakePictures(app, pictures.images, pictures.animations);
    } else if (app.light.shadows() != shadows && app.sprites && app.sprites->usingPack()) {
        preloadSession(app); // (its images without their painted shadows, or no more of those)
        if (app.view) {
            preloadMap(app, app.viewMap);
        }
    }
    // Original Style Fonts, and the HD Nox-style fonts with the HD images.
    app.originalFonts = e.originalFonts;
    app.hanSizeBump = e.hanSizeBump;
    applyFonts(app);
    app.csfText = e.csfText; // (taken at start, with nox.csf: applyTextCodepage)
    app.csfShift = e.csfShift;
    app.language = e.language; // (taken at start: applyLanguage)
    if (!app.shaders || !app.white) {
        return;
    }
    if (e.bloom && !app.bloom) {
        app.bloom = std::make_unique<Bloom>(app.shaders->blur(), app.shaders->bright(), app.bloomStrength);
    } else if (!e.bloom) {
        app.bloom.reset();
    }
    fxdraw::smooth() = e.smoothEffects
                           ? fxdraw::Smooth{app.white, app.shaders->disc(), app.shaders->rect(), app.shaders->glow(),
                                            app.shaders->puff(), app.shaders->glowLine()}
                           : fxdraw::Smooth{};
    // HD Spell FX: the toxic cloud's puffs, the Force Field's sphere, the Reflective Shield's water,
    // the Water floors.
    fxdraw::spellFx() = e.hdSpellFx ? fxdraw::SpellFx{app.white, app.shaders->puff(), app.shaders->barrier(),
                                                      app.shaders->ripple(), app.shaders->water()}
                                    : fxdraw::SpellFx{};
}

/// The game text's fonts to Original Style Fonts' faces (the HD Nox-style ones while the HD images
/// are in use), switched in place: the Fonts' holders keep them (GameFonts::apply, font_choice.hpp).
/// Nothing is done for a font whose face is unchanged.
void applyFonts(App& app)
{
    if (app.fontFaces && app.font && app.largeFont) {
        // (noxcpp) The Han faces before the Hangul one under Chinese.
        const GameFonts::Han han{nox::l10n::language() == "zh", app.hanSizeBump};
        app.fontFaces->apply(*app.font, *app.largeFont, app.originalFonts, app.sprites && app.sprites->usingPack(app.imagePack), han);
    }
}

/// The program's text convention, once at start with nox.csf loaded (or not there): noxcore.cfg's
/// CsfText, or with auto what nox.csf's letters said (App::csfGuess). Under Windows-1251 the table is
/// decoded to real Cyrillic here, and the wire, .plr files and the lobby's text convert at their
/// edges (nox::strings::toWire / fromWire). A changed CsfText takes effect at the next start.
void applyTextCodepage(App& app)
{
    using nox::strings::LegacyCodepage;
    std::optional<LegacyCodepage> forced;
    if (app.csfText == OptionsWindow::Extras::kCsfTextCp1251) {
        forced = LegacyCodepage::Cp1251;
    } else if (app.csfText == OptionsWindow::Extras::kCsfTextLatin1) {
        forced = LegacyCodepage::Latin1;
    }
    std::optional<std::uint8_t> shift;
    if (app.csfShift >= 0) {
        shift = static_cast<std::uint8_t>(app.csfShift);
    }
    const auto text = nox::strings::adoptLegacyCodepage(app.strings.get(), app.csfGuess, forced, shift);
    if (text.plain()) {
        SDL_Log("text: Latin-1 (as stored)");
    } else {
        SDL_Log("text: Windows-1251 (Cyrillic), letters shifted %d: nox.csf decoded; names, chat, .plr and lobby text "
                "converted where they meet the original game",
                text.shift);
    }
}

/// noxcore.cfg's `name` line set to `value`, the file's other lines as they are (not the whole file
/// rewritten: this run's command line switches aren't settings).
void rememberSetting(const App& app, std::string_view name, const std::string& value)
{
    const fs::path file = backend::settingsDirectory(app.gameDir) / "noxcore.cfg";
    std::string kept;
    if (std::ifstream in(file); in) {
        std::string line;
        while (std::getline(in, line)) {
            const auto eq = line.find('=');
            if (eq != std::string::npos && nox::util::trim(std::string_view(line).substr(0, eq)) == name) {
                continue;
            }
            kept += line + "\n";
        }
    }
    const bool written = writeText(file, kept + std::string(name) + " = " + value + "\n");
    SDL_Log("noxcore.cfg: %s%s = %s", written ? "" : "couldn't write ", std::string(name).c_str(), value.c_str());
}

/// NoX Core's own text's language, once at start after applyTextCodepage (language_pick.hpp):
/// noxcore.cfg's Language, else nox.csf's, else the system's, else English. Before the menus and
/// windows are built, so they are built in it. (noxcpp) Then nox.csf's fallback in that language
/// for the labels it lacks (attachCsfFallback).
void applyLanguage(App& app)
{
    nox::strings::CsfLanguageGuess csfLanguage;
    pickLanguage(app.language, app.strings.get(), nox::strings::wireCodepage(), &csfLanguage);
    app.languages = nox::l10n::availableLanguages(languageDirectory()); // ((noxcpp) Options' Language row)
    if (app.strings) {
        attachCsfFallback(*app.strings, csfLanguage);
    }
    // (noxcpp) Simplified Chinese taken from a Chinese system with no Language set yet (no csf is
    // ever Chinese): written to noxcore.cfg, so it was chosen on the first start only and stays
    // (the others are chosen afresh each start, as before). A language chosen in Options is
    // noxcore.cfg's Language: never overruled here.
    if ((app.language.empty() || app.language == "auto") && nox::l10n::language() == "zh") {
        app.language = "zh";
        rememberSetting(app, "Language", app.language); // (the system's)
    }
    applyFonts(app); // (noxcpp: the Han faces' place follows the language)
}

/// Opens the Options window on the current settings (in a game the resolution stays).
void openOptions(App& app)
{
    if (app.options && app.input) {
        app.options->open(app.input->config(), app.live != nullptr, currentExtras(app), app.soundOn);
    }
}

/// nox.cfg's TrackData: the classes whose ending was seen, 0x80 the intro; a
/// byte, as the exe reads it.
int trackData(App& app)
{
    const auto v = app.input ? app.input->config().setting("TrackData") : std::nullopt;
    return nox::client::movies::trackDataByte(v ? std::atoi(v->c_str()) : 0);
}

/// TrackData set (a byte), written to nox.cfg at once (the exe writes it with nox.cfg's next save).
void setTrackData(App& app, int mask)
{
    if (!app.input) {
        return;
    }
    auto config = app.input->config();
    config.set("TrackData", std::to_string(nox::client::movies::trackDataByte(mask)));
    app.input->setConfig(config);
    saveSettings(app);
}

/// The zoom in a game: the game's area (the window, less the bars that keep the chosen
/// resolution's shape) filled with that resolution's area of the world.
float viewZoom(const App& app)
{
    const float w = static_cast<float>(app.camera.viewWidth) / static_cast<float>(std::max(app.viewWidth, 1));
    const float h = static_cast<float>(app.camera.viewHeight) / static_cast<float>(std::max(app.viewHeight, 1));
    return std::max({w, h, 0.125f});
}

/// The game window's size (VideoSize) up or down by `by` percent, 40-100 (draw_setCutSize).
void stepWindowSize(App& app, int by)
{
    app.windowSize = std::clamp(app.windowSize + by, 40, 100);
    if (app.input) {
        app.input->setSetting("VideoSize", std::to_string(app.windowSize)); // (saved with the Options)
    }
}

/// The game window at its size (VideoSize, draw_setCutSize) in the view, in its pixels: the middle
/// windowSize percent each way, on whole pixels.
SDL_FRect gameWindowBox(const App& app)
{
    const auto w = static_cast<float>(app.camera.viewWidth);
    const auto h = static_cast<float>(app.camera.viewHeight);
    if (app.windowSize >= 100) {
        return {0, 0, w, h};
    }
    const float cw = std::floor(w * static_cast<float>(app.windowSize) / 100);
    const float ch = std::floor(h * static_cast<float>(app.windowSize) / 100);
    return {std::floor((w - cw) / 2), std::floor((h - ch) / 2), cw, ch};
}

} // namespace noxsdl

// The game's Options window (Options.wnd, with the advanced video options AdVidOpt.wnd in its
// middle; game_showOptions from the main menu, game_initOptionsInGame in
// a game), on nox.cfg's settings:
//
//   Screen Resolution     VideoMode: the game's 640 x 480, 800 x 600, 1024 x 768 and 1024 x 576,
//                         and noxsdl's widescreen ones up to 3840 x 2160 (resolutions.hpp), a
//                         drop-down in place of the game's radio buttons (its rows don't fit the
//                         panel's box). It sets how
//                         much of the world a game shows (App::viewWidth). Each can be
//                         chosen in a game too, applied at once (the game, game_initOptionsInGame, leaves only
//                         the one in use on).
//   Language              (noxcpp) under the resolution's drop-down: NoX Core's text's language
//                         (noxcore.cfg's Language), each named in its own script; taken at the
//                         next start, as the note under it says.
//   Game Window Size      VideoSize: 65, 75, 85 or 100 percent (windowOptionsProc).
//   Colour depth          16-bit, as always here; 8-bit is off.
//   Input Config          closes this and opens the input configuration (InputCfg.wnd).
//   Controller            (noxsdl's, under Input Config) closes this and opens the Controller screen
//                         (controller_window.hpp): the game controller's buttons and settings.
//   volume sliders        FXVolume, DialogVolume, MusicVolume (0-16384), live as they move; the
//                         three checkboxes switch sound effects, speech and music on and off (kept
//                         as volume 0: sound_parts.hpp).
//                         A slider at 0 switches its part off, raised it switches it back on;
//                         the effects slider plays a lever as a sample of the level.
//   advanced options      AdVidOpt.wnd's checkboxes on their nox.cfg settings (client_advVideoOptsLoad):
//                         Soft Shadow Edge, RenderGlow, Fade Objects, RenderBubbles and RenderGUI
//                         act here and are shown; the others are kept in the file but have
//                         nothing to switch, so they're left out of the panel.
//   noxsdl's switches     below those: the frame-rate counter, bloom, smooth
//                         effects, HD spell effects, HD images, the kill feed, Windows' mouse
//                         acceleration, VSync and the original style fonts (Extras), in the panel's own checkbox style; then
//                         the drop-downs: Lighting (on its own page: Grid / Pixel Light / Dynamic
//                         Shadows), Smoothing (Off / Smooth Movement / Smooth
//                         Network / Match Server) and Display (Windowed / Fullscreen Windowed /
//                         Fullscreen); the mouse's speed, a slider; and on More, Weather Effects (On / Reduced / Off), and
//                         the accessibility options (accessibility.hpp): Colour-Blind Colours and
//                         Subtitles, switches, and Interface Size and Text Size, sliders.
//   the panel's tabs      (noxsdl's) General, More and Lighting along its top, in the game's tab look (the
//                         Server Settings' tabs, servopts.wnd): More has the rarely changed
//                         switches (Soft Shadow Edge, Fade Objects, Render GUI, Frame Rate), HD
//                         Spell FX and Original Style Fonts (General is full), General the rest.
//                         It opens on General each time. Lighting has its drop-down and what goes
//                         with dynamic shadows, greyed without them: Auto Ambient, the Ambient Light slider and a
//                         switch for each of their extra looks (light_looks.hpp).
//
// Changes apply at once (onChange); nox.cfg is written when the window closes.
#pragma once

#include "accessibility.hpp"
#include "art_choice.hpp"
#include "gui.hpp"
#include "light_looks.hpp"
#include "light_shadow.hpp"
#include "options_trip.hpp"
#include "spell_set_keys.hpp"
#include "view3d_keys.hpp"

#include "noxcore/config/nox_config.hpp"
#include "noxcore/strings/l10n.hpp"

#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace noxsdl {

class OptionsWindow {
public:
    /// noxsdl's own switches, added below the advanced options (kept in noxcore.cfg: the game
    /// would reject nox.cfg with them in it).
    struct Extras {
        bool frameRate = true;     ///< the frame-rate counter
        bool bloom = true;         ///< bloom round bright effects and lights
        /// Lighting: the game's light grid, per-pixel lighting, or that with dynamic shadows (walls and
        /// objects stop the lights: light_occluders.hpp), which are off by default (by decision,
        /// 2026-12-20). All but the grid need the GPU renderer's shaders.
        static constexpr int kLightGrid = 0;
        static constexpr int kLightPixel = 1;
        static constexpr int kLightShadows = 2;
        int lighting = kLightPixel;
        /// Ambient Light: how much of a map's own light, away from its lamps and fires, there is with dynamic
        /// shadows, percent (kAmbientMin-Max, in steps of kAmbientStep). Darker, lights and shadows show more.
        int ambientLight = kAmbientMax;
        /// Auto Ambient: instead of that, by the place: bright ones are darkened, the more the brighter and where
        /// there are lamps to see by, and dark ones aren't (auto_ambient.hpp).
        bool autoAmbient = false;
        /// Either, from "60" or "auto"; whether it's one of them.
        bool setAmbient(std::string_view text);
        /// Shadows: how dark dynamic shadows are, percent (0-100, in steps of kShadowStep): 0, none show.
        int shadowDarkness = lightshadow::kDefaultDarkness;
        /// It, from "40"; whether it's a number.
        bool setShadowDarkness(std::string_view text);
        LightLooks looks; ///< the Lighting page's: dynamic shadows' extra looks that are on
        bool smoothEffects = true; ///< effects drawn smooth at the screen's resolution (sparks, rays, glows)
        /// HD Spell FX (the More page): the poison cloud and Force Field drawn as noxsdl's own shader
        /// effects instead of the game's sprites (the Reflective Shield's is off for now, to be
        /// reworked). Needs the GPU renderer's shaders. Off by default (by decision, 2026-10-29).
        bool hdSpellFx = false;
        /// Smoothing: 0 off (as vanilla), 1 Smooth Movement (everything eased to each new position
        /// over a server frame), 2 Smooth Network (everything drawn between server snapshots: the
        /// default), 3 Match Server (off, a frame drawn as each update comes, including movement
        /// substeps).
        int smoothing = 2;
        /// The Art box's switches (art_choice.hpp), each as the player wishes it, its pack there or not:
        /// images from the HD image pack (.nxp) instead of video.bag, the HD animations' pack over that (or
        /// over video.bag), the 3D models everywhere. And whether there's a pack for each.
        bool hdImages = false, hdAnimations = false, models3d = false;
        artchoice::Packs artPacks;
        int artRow = 0; ///< the row of theirs shown (worked out from those: showArt)
        artchoice::Packs artSwitches() const { return {hdImages, hdAnimations, models3d}; }
        void showArt() { artRow = artchoice::rows(artPacks).of(artchoice::shown(artSwitches(), artPacks, seenFrom())); }
        artchoice::From seenFrom() const { return !view3d ? artchoice::From::Above : thirdPerson ? artchoice::From::Shoulder : artchoice::From::Eyes; }
        /// Row `row` picked: its switches.
        void pickArt(int row)
        {
            const artchoice::Art art = artchoice::rows(artPacks).art[static_cast<std::size_t>(row)];
            const auto on = artchoice::switches(art);
            view3d = artchoice::from(art) != artchoice::From::Above;
            if (view3d) {
                thirdPerson = artchoice::from(art) == artchoice::From::Shoulder; // (else as it was, for the key)
            }
            hdImages = on.images;
            hdAnimations = on.animations;
            models3d = on.models;
            artRow = row;
        }
        /// Original Style Fonts (the More page): the game's text in the Nox-style fonts (their HD
        /// forms with the HD images), off in Caudex Bold (text.hpp's GameFonts). On by default.
        bool originalFonts = true;
        /// Not shown here: how the game text's U+0080-U+00FF are drawn (noxcore.cfg's CsfText =
        /// auto, latin1 or cp1251; kCsfText*): auto as nox.csf's letters say
        /// (nox::strings::guessLegacyCodepage), cp1251 as the Russian fan translations' fonts draw
        /// them, latin1 as themselves. `cp1251:N` also forces the letters' shift (0-63,
        /// nox::strings::LegacyText::shift; csfShift, -1: as nox.csf's letters say).
        int csfText = kCsfTextAuto;
        int csfShift = -1;
        static constexpr int kCsfTextAuto = 0;
        static constexpr int kCsfTextLatin1 = 1;
        static constexpr int kCsfTextCp1251 = 2;
        /// NoX Core's own text's language (noxcore.cfg's Language = de; empty: nox.csf's, else the
        /// system's: nox::l10n::chooseLanguage), taken at the next start. (noxcpp) The Language row
        /// under the resolution sets it, from `languages`.
        std::string language;
        /// (noxcpp) The languages there are lang files for, English first (App::languages, found
        /// once at start): the Language row's choices.
        std::vector<std::string> languages;
        /// Not shown here: (noxcpp) game pixels added to the Chinese characters' size (noxcore.cfg's
        /// HanSizeBump, 0-4; text.hpp's kHanSizeBump). Kept as it was when saved.
        int hanSizeBump = kHanSizeBump;
        int gamma = 1;           ///< Insert / Delete's brightness, 1-10 (not on the panel)
        bool gpu = false;          ///< whether the GPU renderer's shaders are there (the last three need them)
        /// Win Mouse Accel: Windows' pointer speed and acceleration (Enhance Pointer Precision)
        /// on the mouse's raw movement. On by default; off it's the original's 1:1.
        bool mouseAccel = true;
        int mouseSpeed = 100;      ///< Mouse: the cursor's speed, percent (kMouseSpeedMin-Max)
        int mouseSpeed3D = 100;    ///< the 3D view's mouse look speed, percent (the same range)
        bool view3d = false;       ///< the 3D view is on: the Mouse slider sets mouseSpeed3D
        bool thirdPerson = false;  ///< and it's from over our shoulder (the last it was, when it's off)
        int fieldOfView = kFovDefault; ///< the 3D view's: how wide it sees, degrees across (kFovMin-Max, in steps of kFovStep)
        /// The speed the Mouse slider shows and sets.
        int& sliderSpeed() { return view3d ? mouseSpeed3D : mouseSpeed; }
        bool killFeed = true;      ///< Kill Feed: the game's kill feed at the top (off: the console only)
        /// (noxcpp) Check for Updates (the More page): a release package's update check
        /// (updater.hpp), on by default; greyed without updateLocation (a package's updateloc.txt).
        bool updateCheck = true;
        bool updateLocation = false;
        /// Not shown here: (noxcpp) the build What's New was last shown for (noxcore.cfg's
        /// WhatsNewSeen; whats_new.hpp). Kept as it was when saved.
        std::string whatsNewSeen;
        /// Not shown here: the warning about old game files is off (noxcore.cfg's PatchWarning = 0;
        /// patch_warning.hpp).
        bool patchWarningHidden = false;
        /// Not shown here: as read at start, the volumes of the parts switched off (App::volumesOff,
        /// which is what's saved: sound_parts.hpp).
        std::array<int, 3> volumesOff{};
        /// (noxcpp) Record Games (replay_file.hpp): every game played recorded into the replays
        /// folder; off unless set.
        bool recordGames = false;
        /// (noxcpp) The accessibility options (the More page; accessibility.hpp): Interface Size
        /// and Text Size (percent), Colour-Blind Colours, Subtitles.
        int interfaceSize = 100;
        int textSize = 100;
        bool colourBlind = false;
        bool subtitles = false;
        a11y::Settings accessibility() const { return {interfaceSize, textSize, colourBlind, subtitles}; }
        void setAccessibility(const a11y::Settings& a)
        {
            interfaceSize = a.interfaceSize;
            textSize = a.textSize;
            colourBlind = a.colourBlind;
            subtitles = a.subtitles;
        }
        /// Display: 0 a window, 1 fullscreen windowed (borderless, the desktop's size), 2 fullscreen
        /// (exclusive, the desktop's display mode).
        int display = 0;
        bool vsync = true;         ///< VSync: frames wait for the screen's refresh (off: as fast as it goes)
        /// Not shown here: a game we host's update rate (Server Settings' General page: 30-120).
        int serverUpdateRate = 60;
        bool serverMapVote = true; ///< Not shown here either: a game we host's map vote (the General page)
        /// Exact Original Maths (the More page): games we host figure their floats as the original's x87.
        bool exactMaths = true;
        /// Not shown here: a map editor session's pending edits in the game (0 Shaded, 1 As final,
        /// 2 Hidden: nox::mapedit::PendingView; the console's noxsdl pending).
        int pendingView = 0;
        /// Smooth Animations (under Art): the HD animations' in-between pictures: 0 Off, 1 at 30 a second, 2 at 60.
        int smoothAnimations = 1;
        int smoothRate() const { return smoothAnimations * 30; }
        /// Weather Effects (the More page): a mod's rain, snow, storm and wind drawn (0 On), with
        /// fewer particles and softer flashes (1 Reduced), or not at all (2 Off). Needs the GPU
        /// renderer's shaders.
        int weather = 0;
        /// Not shown here: the keys of a mod's ability strip's four buttons (client level 8:
        /// noxcore.cfg's ModAbilityKey1-4, nox.cfg's key names; the stock table leaves 3-6 free).
        std::array<std::string, 4> modAbilityKeys{"3", "4", "5", "6"};
        /// Not shown here (Input Config's mod section: mod_hotkeys.hpp): the keys the player gave a
        /// mod's hotkeys, by setting name ("ModHotkey.<mod>.<hotkey>") to nox.cfg's key name (None: no key).
        std::map<std::string, std::string> modHotkeys;
        /// Not shown here (Input Config's NoX Core row): the key that keeps this game's replay
        /// (noxcore.cfg's ReplayKeepKey: nox.cfg's key name, None: no key).
        std::string replayKeepKey = "F8";
        /// Not shown here (Input Config's rows under Select Spell Set): Select Spell Set 1-5's keys
        /// (noxcore.cfg's SelectSpellSet1Key..5Key: nox.cfg's key name, None: no key, the default).
        spellsetkeys::KeyNames spellSetKeys = spellsetkeys::noKeys();
        /// Not shown here (Input Config's 3D View section): first person's own keys (view3d_keys.hpp).
        view3dkeys::Keys view3dKeys = view3dkeys::defaults();
        /// Not shown here: the character screen's switch (character_labels.hpp), each screen's:
        /// its characters for the game's mode alone, not every one (noxcore.cfg's
        /// CharactersModeOnlyHost, ...Join, ...Local).
        bool charactersModeOnlyHost = false;
        bool charactersModeOnlyJoin = false;
        bool charactersModeOnlyLocal = false;
    };
    static constexpr int kMouseSpeedMin = 25, kMouseSpeedMax = 300;
    static constexpr int kAmbientMin = 20, kAmbientMax = 100, kAmbientStep = 5;
    static constexpr int kShadowStep = 5;
    static constexpr int kFovMin = 45, kFovMax = 120, kFovStep = 5, kFovDefault = 90;
    /// Sound effects, speech and music on (the checkboxes; not kept in nox.cfg, whose volumes say
    /// whether each starts on).
    using SoundOn = std::array<bool, 3>;
    struct Callbacks {
        std::function<void(const nox::config::Config&)> onChange; ///< a setting changed
        std::function<void(const nox::config::Config&)> onClose;  ///< closed (save it)
        std::function<void()> onInputConfig; ///< Input Config pressed (this has closed)
        std::function<void()> onController;  ///< (noxcpp) Controller pressed (this has closed)
        std::function<void(const Extras&)> onExtras; ///< one of noxsdl's switches changed
        std::function<void(const SoundOn&)> onSound; ///< a sound checkbox changed
        /// Gone for good (Escape, close()), not on to the input configuration: from the menus,
        /// once it has slid out.
        std::function<void()> onDismissed;
    };

    OptionsWindow(gui::Resources res, std::filesystem::path windowDir, Callbacks callbacks);

    /// Opens on `config`'s settings and noxsdl's; `inGame` locks the resolution and colour depth.
    /// From the menus (not `inGame`) it slides in from above, as their screens do.
    void open(const nox::config::Config& config, bool inGame, const Extras& extras, const SoundOn& sound);
    /// Closes it (nox.cfg saved: onClose); from the menus it slides out first, then onDismissed.
    void close();
    /// Open, or still sliding out.
    bool isOpen() const { return life_.isOpen(); }
    /// The lighting changed from outside (Extras::lighting), shown if the window is open.
    void lightingChanged(int lighting);
    /// The tooltip for what's under the mouse: noxsdl's switches say what they do, with their
    /// upsides and downsides (the game's own have none).
    std::string tooltip() const;

    /// (noxcpp) Tests (--open-options): the panel turned to page `page` (0 General, 1 More, 2 Lighting).
    void showPageForTest(int page) { showPage(page); }

    void update(std::uint64_t nowMs);
    void draw(SDL_Renderer* renderer, int width, int height);
    /// Takes the input while open; Escape closes it.
    bool handleEvent(const SDL_Event& event, int width, int height);

private:
    using After = optionstrip::WindowLife::After;
    /// close(), going on to `after` once gone (Input Config: the input configuration in place of
    /// onDismissed). nox.cfg is saved (onClose) as it starts out from the menus, or once it's gone
    /// in a game.
    void closeThen(After after);
    /// The windows gone once it's out (or at once in a game).
    void takeDown();
    /// Gone: on to `after` (onInputConfig or onDismissed).
    void goOn(After after);
    /// The advanced panel (a window of its own here) kept in its place on the sliding window.
    void followSlide();
    bool onMessage(int message, gui::Window& from);
    void setting(std::string_view name, std::string value);
    /// One of noxsdl's switches usable or greyed (its light and its label).
    void setExtraEnabled(std::int32_t id, bool enabled);
    /// A drop-down (Smoothing, Display): its label, button, first choice and the Extras field it
    /// sets.
    struct DropDown {
        std::int32_t label;
        std::int32_t box;
        std::int32_t item;
        std::span<const nox::l10n::Key> names; ///< (the Art box's: every row it can have)
        int Extras::*value;
    };
    /// The drop-downs: Lighting, Art, Smooth Animations, Smoothing, Display, then Weather Effects (on the More page).
    static const std::array<DropDown, 6>& drops();
    /// How many choices it has now (the Art box's: by the packs there are), and choice `i`'s name (-1: what's
    /// set though it isn't offered).
    int choices(const DropDown& d) const;
    nox::l10n::Key choiceName(const DropDown& d, int i) const;
    /// Whether its button is greyed: needing the shaders, or with nothing to choose.
    bool dropGreyed(const DropDown& d) const;
    /// A drop-down's choices shown under it, or not; its button's text.
    void showDrop(const DropDown& d, bool open);
    void setDropText(const DropDown& d);
    /// The resolution drop-down: the one in use (kResolutions' index, -1 none) on its button and lit
    /// in its list, the list shown or not.
    void showResolutions(int inUse, bool open);
    /// (noxcpp) The Language drop-down: its list shown or not, its button's text (the language
    /// chosen, in its own script), and the restart note under it while the choice isn't the
    /// language in use.
    void showLanguages(bool open);
    void setLanguageText();
    /// The mouse speed's label, with the speed ("Mouse x1.25").
    void setMouseText();
    /// Ambient Light's label, with how much ("Ambient Light 70%"), it and its slider greyed without dynamic shadows.
    void setLightTexts();
    /// The Lighting page's switches greyed without dynamic shadows.
    void setFovText();
    void setLooksUsable();
    /// (noxcpp) Interface Size's and Text Size's labels, with their sizes ("Text x1.50").
    void setSizeTexts();
    /// The panel's page shown (0 General, 1 More, 2 Lighting): its tab lit, its rows shown, the others' hidden.
    void showPage(int page);

    gui::Gui gui_;
    std::filesystem::path windowDir_;
    Callbacks callbacks_;
    gui::Window* window_ = nullptr;
    gui::Window* advanced_ = nullptr;
    nox::gui::Color extraText_; ///< noxsdl's switches' label colour while usable
    /// The panel's rows by the page they're on (the tabs' windows aren't in it).
    std::vector<std::pair<std::int32_t, int>> paged_;
    nox::config::Config config_;
    Extras extras_;
    SoundOn sound_{true, true, true};
    int resolution_ = -1; ///< the resolution drop-down's choice (kResolutions' index, -1 none)
    /// (noxcpp) The Language row's choices (language codes: English, Russian, Korean, Chinese,
    /// then any other in code order) and the one shown (an index, -1 none).
    std::vector<std::string> languageCodes_;
    int languageShown_ = -1;
    bool inGame_ = false;
    optionstrip::WindowLife life_;   ///< open, sliding out (the input ignored), gone
    gui::Slide* slide_ = nullptr;    ///< the menus' slide in and out (none in a game)
    SDL_Point advancedHome_{};       ///< the advanced panel's place with the window at 0, 0
    std::vector<std::function<void()>> deferred_;
};

} // namespace noxsdl

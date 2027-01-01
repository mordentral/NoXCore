// The front end's state (App: SDL's appstate, made in SDL_AppInit, main.cpp), and the functions
// its files share. Each group below is defined in the file it's under:
//   app.cpp               small shared helpers: the mouse, the string table, centred messages, flags
//   app_settings.cpp      nox.cfg's and noxcore.cfg's settings, the display and the mouse modes
//   game_windows.cpp      the game's windows made at start-up, with their callbacks
//   console_commands.cpp  the console's commands
//   hosting.cpp           a game hosted here: its settings, XWIS post, bots and router port
//   game_session.cpp      a game joined: the live session, the game's windows, chat and saves
//   quickbar.cpp          the spell bars, traps and the award flight, as played
//   live_scene.cpp        the world's drawables as the scene draws them, lights and sounds
//   live_controls.cpp     what the bound controls do in a game, and picking up
//   overlays.cpp          what's drawn over the world: names, bars, bubbles, banner, tooltips
//   test_drive.cpp      the tests' fake screens and scripted input
//   frame.cpp             the frame's way to the screen: targets, gamma, present, screenshots
//   game_cursor.cpp       the game's cursor: which one this frame shows, and its draw
//   editor_glue.cpp      the map editor's glue: opening it, its play-test and edit sessions
//   pad/pad_game.cpp      the game controller: the pads, noxcore_controller.cfg, its buttons routed
//   (pad/pad_play.cpp     the pad in a game: aim, targets, interact, its pointer: pad/pad_play.hpp)
//   (pad/pad_panels.cpp   the pad's snap cursor on the game's panels: pad/pad_panels.hpp)
//   (pad/osk_game.cpp     the pad's on-screen keyboard: entry fields, chat, the console)
//   (pad/pad_mode.cpp     the input mode, the pad's or the mouse's, and the question which)
// main.cpp has SDL's callbacks, the frame and the input's routing; command_line.hpp the
// command line's reading.
#pragma once

#include <SDL3/SDL.h>

#include "accessibility.hpp"
#include "anim_track_rules.hpp"
#include "audio.hpp"
#include "bloom.hpp"
#include "browser_screen.hpp"
#include "camera.hpp"
#include "centred_messages.hpp"
#include "chat_entry.hpp"
#include "cinematics.hpp"
#include "console.hpp"
#include "controller_window.hpp"
#include "creature_bar.hpp"
#include "cursor.hpp"
#include "discon_window.hpp"
#include "editor/map_editor.hpp"
#include "editor/session_setup.hpp"
#include "effects.hpp"
#include "dynamic_lighting.hpp"
#include "gpu_shaders.hpp"
#include "host_listing.hpp"
#include "hud.hpp"
#include "input.hpp"
#include "input_config_window.hpp"
#include "input_mode_ask.hpp"
#include "interpolator.hpp"
#include "inventory.hpp"
#include "item_names.hpp"
#include "legal_screen.hpp"
#include "lighting.hpp"
#include "live_session.hpp"
#include "local_bots.hpp"
#include "local_host.hpp"
#include "map_download.hpp"
#include "map_thumbnail.hpp"
#include "map_view.hpp"
#include "map_vote_window.hpp"
#include "menus.hpp"
#include "minimap.hpp"
#include "mod_images.hpp"
#include "mode_ui.hpp"
#include "motd_window.hpp"
#include "mouse_handover.hpp"
#include "movie_player.hpp"
#include "net_stat.hpp"
#include "options_window.hpp"
#include "pad/gamepad_manager.hpp"
#include "pad/input_mode.hpp"
#include "pad/pad_bindings.hpp"
#include "pad/pad_panels_state.hpp"
#include "pad/osk_state.hpp"
#include "pad/pad_play_state.hpp"
#include "pad/virtual_pad.hpp"
#include "pencil_icon.hpp"
#include "port_mapper.hpp"
#include "quest_windows.hpp"
#include "quit_menu.hpp"
#include "match_stats_page.hpp"
#include "rank_board.hpp"
#include "replay_view.hpp"
#include "screen_particles.hpp"
#include "server_options.hpp"
#include "shadow_setup.hpp"
#include "sight.hpp"
#include "spell_chant.hpp"
#include "subtitles.hpp"
#include "spell_limits.hpp"
#include "spell_set_keys.hpp"
#include "spellbook.hpp"
#include "sprite_cache.hpp"
#include "summon_window.hpp"
#include "text.hpp"
#include "thing_art.hpp"
#include "trade_screens.hpp"
#include "updater.hpp"
#include "view3d.hpp"
#include "whats_new.hpp"
#include "patch_warning.hpp"
#include "weather.hpp"

#include "noxcore/client/character_notes.hpp"
#include "noxcore/client/edit_session_client.hpp"
#include "noxcore/client/spell_bars.hpp"
#include "noxcore/client/state_draw.hpp"
#include "noxcore/io/wol_login.hpp"
#include "noxcore/lobby/xwis_host.hpp"
#include "noxcore/map/map_file.hpp"
#include "noxcore/player/player_file.hpp"
#include "noxcore/server/play_from_here.hpp"
#include "noxcore/strings/string_table.hpp"
#include "noxcore/things/game_data.hpp"
#include "noxcore/things/modifier.hpp"
#include "noxcore/things/thing_db.hpp"
#include "noxcore/video/video_bag.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace nox::modes::script {
class ScriptUiClient;
}

namespace noxsdl {

namespace movies = nox::client::movies;

struct AnimTrack {
    std::uint8_t state = 0;
    nox::client::HeldFacing facing; ///< a creature's, held a moment before it shows another
    double start = 0;   ///< game frame (interpolated clock) the state was first seen
    double landed = -1; ///< a player's jump held past its landing: when the landing came (else -1)
    FrameSteps steps;   ///< the server's frames of it (a Slave animation's)
};

/// A player's name over their head, anchored at their feet (x, y) in world units.
struct NamePlate {
    float x = 0;
    float y = 0;
    std::string name;
    SDL_Color color{};
    /// A map editor session's editor (the host's Editors message): the pencil before the name
    /// (alone when there's no name to draw), in their colour, greyed while they're idle.
    struct Pencil {
        PeerRgb colour;
        bool idle = false;
    };
    std::optional<Pencil> pencil;
};

/// The health bar PlayerDraw puts beside another player in a quest game.
struct HealthBar {
    float x = 0; ///< the player's feet, in world units
    float y = 0;
    float z = 0;    ///< their height
    float side = 0; ///< the bar's left from x: twice their radius
    std::uint8_t percent = 0;
    bool poisoned = false;
};

/// The dot over a creature on our friends list, in our team's colour (MonsterDraw).
struct MinionDot {
    float x = 0; ///< where it's drawn, in world units: twice its height over its feet
    float y = 0;
    SDL_Color color{};
    float height = 0; ///< and how far over the floor there
};

struct App {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    long frameLimit = -1;
    long frames = 0;
    std::string screenshot;
    bool shotTaken = false;
    float shotAfterSeconds = 0;
    /// --shot-sequence N STEP (tests): N shots STEP seconds apart from --shot-after's, the path's
    /// name numbered (shot_00.png...), the run going on between them; 1: the one shot.
    int shotSequence = 1;
    float shotStep = 0;
    int shotIndex = 0;
    /// --water-demo (the viewer, tests): made-up things wading, flying and falling into the water
    /// by the view's middle, fed to HD water's ripples as a game's drawables are (feedWaterRipples).
    bool waterDemo = false;
    std::uint64_t inGameSinceMs = 0;
    bool dragging = false;
    bool running = false; ///< live: right button held, running toward the cursor
    std::filesystem::path gameDir;
    /// The folder a solo game's Save\ is under (Game_GetWorkDir's in the exe): the game's, or with
    /// --save-dir DIR, DIR's parent when DIR is a "Save" folder, else DIR.
    std::filesystem::path saveRoot;
    bool soloFromMenus = false; ///< the game was the main menu's Solo (its end goes back there)
    /// A join from the menus waiting for the host (join_wait.hpp): the menus stay up with the
    /// 1.2b client's "Attempting to connect" dialog till the host lets us in or the join fails.
    bool joinWaiting = false;
    bool joinWaitShow = false; ///< the dialog's still to be put up (next frame, outside the menus' handlers)
    /// The join's wait for an XWIS game's ping still out (identify_wait.hpp's PingWait), before its
    /// session starts: the game to join once it's answered or given up (empty: none), and when the
    /// wait began.
    std::string pingWaitHost;
    std::uint32_t pingWaitStartedAt = 0;

    nox::things::ThingDb things;
    nox::things::ModifierDb modifiers; ///< item colours (empty if modifier.bin is missing)
    nox::things::GameData gameData; ///< gamedata.bin's tables (read at start-up, as thing.bin)
    /// (game_data_swap.hpp) While a game reads a mod's own game data: the install's three tables,
    /// kept here (the three above are the mod's, in their place), and the set's hash; null / 0:
    /// the three above are the install's, as at start-up.
    struct InstallTables {
        nox::things::ThingDb things;
        nox::things::ModifierDb modifiers;
        nox::things::GameData gameData;
    };
    std::unique_ptr<InstallTables> installTables;
    std::uint32_t gameDataHash = 0;
    /// (Client level 18) The game's mod's own texts (its strings.patch: label, text; level 19: its
    /// texts in our language over them), over nox.csf for the game (applyModStrings); empty: none.
    std::vector<std::pair<std::string, std::u16string>> modStrings;
    /// (Client level 19) The game's mod's own sounds' names (a type's AUDIOLOOP of mod:<name>);
    /// null: none. Their samples are the sound engine's (Audio::useModSounds).
    std::shared_ptr<const nox::things::ModSoundBank> modSounds;
    SpellLimits spellLimits; ///< live: spells refused while our last one is out (the HUD marks them)
    std::unique_ptr<nox::video::VideoBag> bag;
    std::unique_ptr<SpriteCache> sprites;
    /// (noxcpp) The hosted mod's own pictures the windows ask for by name (mod_images.hpp), made at
    /// the first such draw.
    std::unique_ptr<ModImages> modImages;
    std::unique_ptr<GpuShaders> shaders; ///< our shaders on SDL's GPU renderer
    SDL_Texture* white = nullptr;        ///< the white pixel smooth effects draw on
    std::unique_ptr<Bloom> bloom;        ///< the effects' bloom (GPU renderer; --no-bloom)
    /// nox.weather's rain, snow, storm, fog and wind (weather.hpp; null without the GPU renderer's
    /// shaders: none drawn), and Options' Weather Effects (0 On, 1 Reduced, 2 Off).
    std::unique_ptr<WeatherFx> weather;
    int weatherEffects = 0;
    /// The live game's script mode UI side (its weather: ScriptUiClient::weather); null: none.
    nox::modes::script::ScriptUiClient* scriptUi = nullptr;
    /// The console's "weather KIND ...": drawn in place of the server's; unset: the server's.
    std::optional<nox::modes::script::weather::Told> weatherHere;
    float bloomStrength = 0.2f;          ///< --bloom N
    std::unique_ptr<ThingArt> art;
    /// The types the scene names itself (live_scene.cpp: NewPlayer for NPCs, the skull and crown
    /// over a player, the carried flag, the Glyph the cursor's pick treats apart; main.cpp's
    /// chooseCursor: the Mimic, asleep), looked up in `art` once each.
    ThingArt::Named newPlayerArt, skullArt, crownArt, flagArt, glyphArt;
    nox::map::MapFile map;
    std::unique_ptr<MapView> view;
    Camera camera;
    View3D view3d; ///< the world in first person (the console's "nx 3d"; view3d.hpp)
#ifndef NOX_NO_TEST_COMMANDS
    /// The console's "view3d sight": the 3D view held to the 2D view's sight in a game (release
    /// builds always are; tests of that here).
    bool view3dSight = false;
#endif

    /// The map editor (editor/map_editor.hpp), from the mode lists or --map-editor: while open it
    /// has the window (its own panels; the game's screens wait under it).
    std::unique_ptr<MapEditor> editor;
    std::filesystem::path editorMapsDir;   ///< --editor-maps-dir: where it lists and saves maps (else the game's maps\)
    std::filesystem::path editorUserDir;   ///< --editor-user-dir: its favourites, prefabs, categories and thumbnail cache (else the user's editor folder)
    std::string editorRun;    ///< --editor-run "cmd;cmd": its commands run once it's up (tests)
    bool editorDirect = false; ///< opened by --map-editor (its close ends the program)
    bool editorFromList = false; ///< opened from the game list (Host Custom > Map Editor): its close goes back there
    /// The editor's play-test (editor/play_test.hpp): the map hosted here, played in the editor's
    /// Map panel (playTestEmbedded: drawn into gammaTarget for it, gameArea there; the game has the
    /// keyboard and mouse while playTestCaptured), or full window, the editor waiting behind the
    /// game while playTestInGame (F2 comes back); the map cache the test swapped in.
    bool playTest = false;
    bool playTestInGame = false;
    bool playTestEmbedded = false;
    bool playTestCaptured = false;
    bool playTestPaused = false;
    std::optional<SDL_FPoint> playTestMouse; ///< (in the panel, the input the editor's) the game's mouse where it was left
    SDL_Rect playTestMouseRect{};            ///< the pointer's confinement set (the game's area while it has the mouse)
    SDL_Texture* playTestFrame = nullptr;    ///< (in the panel) the game's last frame for it: gammaTarget, or playTestGamma
    SDL_Texture* playTestGamma = nullptr;    ///< (in the panel) the frame through the gamma ramp (Options' gamma above 1)
    std::filesystem::path playTestSavedCache;
    /// What a test changed for its game and puts back at its end (playTestRestore): the profile
    /// (its class), and a solo or quest test's save folder and character (the test's own, in its
    /// folder: never the player's saves).
    bool playTestRestore = false;
    nox::client::PlayerProfile playTestSavedProfile;
    std::filesystem::path playTestSavedRoot;
    std::filesystem::path playTestSavedCharacter;
    bool playTestSavedHostQuestRul = false;
    std::optional<nox::player::FileInfo> playTestSavedHeld;
    /// Jump in at the cursor: where the test's player goes once it's in (playTestJump); a quest
    /// test's once the quest has begun on the test's map (not in the chat map before it).
    std::optional<SDL_FPoint> playTestJumpTo;
    /// The placing under way (server/play_from_here.hpp: in, then kept off the map's spawns a while).
    std::optional<nox::server::PlayFromHere> playTestPlacing;
    bool playTestQuest = false;
    std::string playTestMap; ///< the test's map's name (EDTEST)
    /// A collaborative map editor session's client side (edit_session_client.hpp) on the game we're
    /// in: made with every live game (idle unless its server is an edit session); the client it's
    /// on (when that goes, so does it). sessionInGame: the editor waits behind the game (F2
    /// toggles); sessionHosting: ours (Host Custom > Map Editor, the editor's File > Host a Session,
    /// --host-edit).
    std::unique_ptr<nox::client::EditSessionClient> editSession;
    const nox::client::HeadlessClient* editSessionOn = nullptr;
    /// Hosting a mode started through the solo screens (a campaign mode: mode_ui.hpp's
    /// SoloScreensStart): the solo saves' root, kept while saveRoot is the mode's (back at the
    /// game's end: endSoloScreensHost). Empty: not hosting one.
    std::filesystem::path modeKeptRoot;
    /// The mod's campaign it hosts (the Campaign choice: mode.json's "campaign" title), while it's
    /// hosted (beginSoloScreensHost to endSoloScreensHost); empty: none, or the game's own.
    std::string campaignTitle;
    std::string hostSoloScreensTest; ///< (tests: --host-coop, that mode of --class's hosted: its id)
    std::string hostCoopCampaignTest; ///< (tests: --host-coop-campaign ID, mod ID's campaign so hosted)
    bool sessionInGame = false;
    bool sessionHosting = false;
    bool sessionNoticed = false;
    /// A session's chat that came before its editor was attached: given to the editor's Chat panel
    /// as it attaches (at most the panel's 500 lines).
    std::deque<editor::ChatLine> sessionChat;
    bool sessionEditorAuto = false; ///< --session-editor: the editor in front as soon as a session greets us (tests)
    /// The session's game in the editor's Map panel (Play with the editor up: the play-test's
    /// presentation, gameArea there, playTestCaptured while it has the input); F2 goes back to
    /// editing (our character parked as an observer).
    bool sessionEmbedded = false;
    /// The hosted session's "approve always" list changed (on the host's thread): the main loop
    /// keeps it in the editor's settings.
    struct AlwaysEditors {
        std::mutex m;
        std::optional<std::vector<std::string>> changed;
    };
    std::shared_ptr<AlwaysEditors> alwaysEditors = std::make_shared<AlwaysEditors>();
    /// A private local test of a session's working copy: a game of its own in its own process
    /// (unlisted, loopback, a free port); the session's game here untouched.
    SDL_Process* privateTest = nullptr;
    bool privateTestRun = false;    ///< --private-test: this process is one (no router port asked for)
    std::filesystem::path exePath;               ///< argv[0] (a private test runs another of us)
    bool hostLoopback = false;      ///< --host-loopback: a game hosted here binds the loopback alone (local tests)
    std::uint16_t menuHostPort = 0; ///< --menu-host-port: every game the menus host on it (host_listing.hpp's menuHostSocket; 0: the game's)
    /// The session's pending edits in our game view: "Pending changes" Shaded / As final / Hidden
    /// (noxsdl pending, noxcore.cfg's PendingChanges; --pending-view for one run), and what the
    /// view was last given (updatePending).
    nox::mapedit::PendingView pendingView = nox::mapedit::PendingView::Shaded;
    struct PendingShown {
        std::uint64_t view = 0; ///< MapView::serial
        std::uint64_t revision = ~0ull;
        std::uint32_t version = ~0u;
        nox::mapedit::PendingView mode = nox::mapedit::PendingView::Shaded;
        bool any = false;
    } pendingShown;
    /// The map the game view loaded as a document (the pending edits' reference), made once per
    /// view in a session.
    std::unique_ptr<nox::mapedit::MapDocument> pendingReference;
    std::uint64_t pendingReferenceFor = 0; ///< MapView::serial
    std::uint64_t playTestReturnAfterMs = 0; ///< --playtest-return S: back to the editor S seconds into a test (tests)
    std::uint64_t playTestStartedMs = 0;

    std::unique_ptr<BrowserScreen> browser; ///< the game list, when started without --map / --connect
    std::unique_ptr<nox::strings::StringTable> strings; ///< nox.csf, for the menus
    std::unique_ptr<Menus> menus;                       ///< the game's menus (hold the game list)
    /// The movie player (movie_player.hpp): over everything while a movie plays.
    std::unique_ptr<MoviePlayer> movie;
    /// The legal screen after the start-up movies (legal_screen.hpp), till the main menu.
    std::unique_ptr<LegalScreen> legal;
    /// The menus' pointer sparks (mainloop), stepped 30 times a second; a press since
    /// the last step counts even if it's let go already.
    std::unique_ptr<ScreenParticles> shellSparks;
    std::uint64_t shellSparkTick = 0;
    bool shellPressed = false;
    std::unique_ptr<QuitMenu> quitMenu;                 ///< in game, on Escape
    std::unique_ptr<ServerOptions> serverOptions;       ///< the host's Server Settings (Gameplay Controls)
    std::unique_ptr<MotdWindow> motdWindow;             ///< the server's message of the day
    std::unique_ptr<DisconWindow> discon;               ///< the server gone quiet: the icon and the lag window
    std::unique_ptr<QuestWindows> questWindows;         ///< a quest's game over and shared keys (per game)
    bool openQuitMenu = false;                         ///< --quit-menu: open it once in the game
    bool openServerOptions = false;                     ///< --server-options: the host's, once in the game
    int serverOptionsPage = 0;                          ///< --server-options-page N: on that page (ServerOptions::showPageForTest)
    std::string askPasswordTest;                        ///< --ask-password HOST (with --browse): the join's password dialog for HOST
    bool openInventory = false;                         ///< --open-inventory: likewise (tests)
    int openOptionsPage = -1; ///< (noxcpp) --open-options N: Options on its page N, once in the game (tests)
    bool openController = false;                        ///< (noxcpp) --open-controller: the Controller screen, once in the game (tests)
    std::optional<int> openBook;                        ///< --open-book [N]: the book, at entry N's page (tests)
    /// --mouse-script "MS down|up|rdown|rup|move|esc|goto X Y; ...": the left (or right: moving) button
    /// pressed, let go or the mouse moved at window pixel (X, Y), or Escape (in a game), or (goto) the console's "nx goto X Y" (in a game), MS after joining a game, or in the menus after start-up
    /// (tests of the windows' mouse handling).
    struct ScriptedMouse {
        std::uint64_t atMs = 0;
        int action = 0; ///< 0 move, 1 down, 2 up
        float x = 0, y = 0;
    };
    std::vector<ScriptedMouse> mouseScript;
    /// (noxcpp) --pad-script "MS press|release|tap BUTTON; MS stick L|R X Y; MS trigger L|R V; ...":
    /// a made-up pad (scriptPad, pad/virtual_pad.hpp) driven so, MS after joining a game, or in the
    /// menus after start-up (tests of the pad's input); BUTTON by noxcore_controller.cfg's names.
    struct ScriptedPad {
        enum Kind : std::uint8_t { Press, Release, LeftStick, RightStick, LeftTrigger, RightTrigger };
        std::uint64_t atMs = 0;
        Kind kind = Press;
        pad::PadButton button = pad::PadButton::South;
        float x = 0, y = 0; ///< a stick's point, a trigger's x
    };
    std::vector<ScriptedPad> padScript;
    std::unique_ptr<pad::VirtualPad> scriptPad;
    bool expandBarsTest = false;                       ///< --all-spell-sets: the five sets shown (tests)
    std::uint32_t awardTest = 0; ///< --award-test N: spell N awarded as a quest does (shown, to the bars), 2 s in
    bool dropEquipped = false;   ///< --drop-equipped: what we wear and hold taken off, 1.5 s in (tests)
    bool quitRequested = false;
    /// (noxcpp) The in-client updater (updater.hpp): null without updateloc.txt, with the check off
    /// or --no-update-check; the start-up's gate on it.
    std::unique_ptr<Updater> updater;
    UpdateGateState updateGateState;
    bool noUpdateCheck = false; ///< --no-update-check
    /// (noxcpp) What's New over the main menu after an update (whats_new.hpp), and its noxcore.cfg line.
    whatsnew::State whatsNew;
    patchwarning::State patchWarning; ///< (noxcpp) the game's files older than the 1.2b patch (patch_warning.hpp)
    nox::client::PlayerProfile profile;     ///< for joining from the browser
    std::filesystem::path mapCache;
    std::unique_ptr<LiveSession> live;
    /// (noxcpp) A replay being watched (replay_view.hpp): `live` is its session; null in a game.
    std::unique_ptr<ReplayView> replay;
    /// (noxcpp) Record Games (Options' More page; noxcore.cfg's RecordGames, off unless set): every
    /// game played recorded into replays\ (replay_file.hpp). --record turns it on for one run.
    bool recordGames = false;
    bool recordRun = false; ///< --record
    /// (noxcpp) Our host's calls into our client, recorded as they run (replay_host_calls.hpp), while
    /// a game we host is recorded.
    std::unique_ptr<nox::server::HostClient> hostCallRecorder;
    /// Each mode's UI (mode_ui.hpp), by its mode's id: made with the game windows, for the program's life.
    std::vector<std::pair<std::string, std::unique_ptr<ModeUi>>> modeUis;
    /// A mode's --fake-* screen asked for (fakeScreen kFakeModeScreen): its flag as typed.
    std::string fakeModeFlag;
    /// A game we host (--host, the Host button): the server in this process, pumped each frame;
    /// `live` joins it. Its console takes the host's commands.
    std::unique_ptr<LocalHost> host;
    /// Bots the game we host runs (Server Settings' Bots tab): network bots joined to it over the
    /// loopback, on a thread of their own (local_bots.hpp); gone with the game.
    struct HostBots {
        std::unique_ptr<nox::bot::ItemKinds> kinds;
        std::unique_ptr<LocalBots> squad;
        std::array<int, 3> wanted{};
        int minTier = 1; ///< the difficulty, from minTier to maxTier (0 easy, 1 medium, 2 hard)
        int maxTier = 1;
    } localBots;
    /// The game we host's port opened on the router by UPnP (port_mapper.hpp); gone with the game.
    /// Not mapped: a reminder to forward it, once, as we're first in.
    std::unique_ptr<PortMapper> portMapper;
    bool portReported = false;
    /// The game we host posted to XWIS (xwis_host.hpp) while we're logged in there; its record
    /// renewed every 2 s.
    std::unique_ptr<nox::lobby::XwisHost> xwisHost;
    std::uint64_t xwisRecordAt = 0;
    bool xwisPosted = false;   ///< (logged: the game in XWIS's channel, its record its topic)
    std::string xwisError;     ///< (logged: why the post last failed)
    std::string liveHost; ///< the server `live` joined
    std::optional<std::uint32_t> wallsApplied; ///< the world's wallsVersion the view shows
    std::string liveMap; ///< the map `view` shows in a live game
    std::string viewMap; ///< the map `view` shows, by file name (the HD preload's log)
    bool hdDecodeSync = false; ///< --hd-decode-sync: the pack's images decoded on the drawing thread (for comparison)
    int smoothAnimations = 30;   ///< Options' Smooth Animations: how many pictures a second (60, 30, 0 the original's own)
    bool hdPlaceholders = false; ///< --hd-placeholders: the originals drawn till the HD images are in (for comparison)
    /// When the live map was loaded while it's held back for its HD images (0: not held).
    std::uint64_t mapHeldSinceMs = 0;
    bool mapHeld = false; ///< this frame: the map not drawn yet (its HD images on their way)
    std::uint32_t liveMapLoads = 0; ///< the client's mapLoads() when `view` was made from its map
    Interpolator interpolator;
    std::unique_ptr<Effects> effects; ///< sparks, explosions and the like
    std::unique_ptr<Audio> audio;     ///< sound effects, music and speech (nullptr: silent)
    std::unique_ptr<SpellChant> chant; ///< our spells' chant: phonemes and hand gestures
    std::vector<std::uint32_t> loopSounds; ///< by type id: the AUDIOLOOP sound's id, 0 for none
    double lastHeartBeat = -1e9;           ///< game frame of the last low-health heartbeat
    std::string speaking;                  ///< the NPC dialog or shop greeting being spoken
    std::size_t speakingVariant = 0;       ///< its string's variant (the dialog window shows that one)
    /// (noxcpp) Options' Subtitles (subtitles.hpp): the voiced lines' texts by voice file, the one
    /// shown, and this frame's chat bubbles' texts' hashes (drawChatBubbles: a subtitle whose text a
    /// bubble shows is left out).
    VoiceLines voiceLines;
    Subtitles subtitles;
    std::vector<std::size_t> bubblesShown;
    std::mt19937 rng{std::random_device{}()}; ///< the client's own random picks (Str_GetString's variant)
    std::unique_ptr<Hud> hud;         ///< live: bars and the spell bar
    std::unique_ptr<Minimap> minimap; ///< live: the map (TAB; 1 / 2 zoom)
    /// nox.cfg's key bindings (default.cfg's until something is saved).
    std::unique_ptr<InputBindings> input;
    /// (noxcpp) The game controllers (pad/gamepad_manager.hpp), noxcore_controller.cfg's settings and
    /// bindings (padConfig: applyPadConfig) and what they make of a button (padRouter; its game
    /// controls in `input` under pad codes).
    pad::GamepadManager pads;
    pad::PadConfig padConfig;
    pad::PadRouter padRouter;
    std::uint32_t padReleasesSeen = 0; ///< input->releases() as the pad's layer last saw it
    std::uint32_t padEscapes = 0;      ///< a bit per PadButton: its press went on as Escape (padEventFirst)
    bool padFocused = true;            ///< the window has the focus (its focus events; a hidden one never gets any)
    std::optional<pad::StickVec> padAim; ///< the way last aimed (one long: a stick's lean), while the pad's in use
    pad::PlayState padPlay;            ///< the pad in a game: aim, target, pointer (pad/pad_play.hpp)
    pad::InputModeChoice padModeChoice; ///< when to ask which to play with (pad/pad_mode.cpp)
    std::unique_ptr<InputModeAsk> padModeAsk; ///< the question, while it's up
    std::function<void()> padModeThen;  ///< the start-up's first screen, once answered
    std::uint64_t padModeWaitUntilMs = 0; ///< the start-up waiting a moment for a pad SDL is still finding
    std::optional<pad::InputDevice> padModeForced; ///< --input-mode pad / mouse (tests); ask: none, padModeAskForced
    bool padModeAskForced = false;      ///< --input-mode ask: asked even in a test run
    pad::PromptCache padPrompts;       ///< the HUD's pad prompts, made again when the config or the pad changes
    pad::RumbleWatch padRumble;        ///< our health and level as last seen (the rumble's cue)
    pad::PanelState padPanels;         ///< the pad's snap cursor on the game's panels (pad/pad_panels.hpp)
    pad::ModWindowsState padModWindows; ///< the pad on a script mode UI's windows (pad/pad_mod_windows.hpp)
    pad::OskState osk;                 ///< the pad's on-screen keyboard (pad/osk_game.cpp)
    /// The view in a game, as the game's Options set it: how much of the world shows (one of its
    /// screen resolutions: one screen pixel was one world unit), and the game window's size in
    /// percent (VideoSize, 40-100; Page Up / Page Down step it by 2, draw_setCutSize). The resolution's
    /// area fills the largest part of the window of its shape, black bars round it (gameArea).
    int viewWidth = 1024;
    int viewHeight = 768;
    int windowSize = 100;
    bool renderGui = true;     ///< ToggleGUI (F11), and nox.cfg's RenderGUI: the HUD drawn or not
    bool renderGlow = true;    ///< RenderGlow: the effects' glows
    bool softShadowEdge = true; ///< SoftShadowEdge: the line of sight's soft edge (engine flag 0x400)
    bool fadeObjects = true;    ///< FadeObjects: what's seen that leaves sight fades out over a second
    bool classicWalls = false;  ///< the game's own wall culling (noxsdl walls classic on); off: noxsdl's improved one
    bool traceFade = false;     ///< --trace-fade (tests): each lingering drawable's fade, every frame
    /// The brightness (1-10; Insert / Delete; noxcore.cfg's Gamma, default 1, not nox.cfg's), the
    /// game's gamma ramp over the finished frame:
    /// above 1 the frame is drawn into gammaTarget and through the gamma shader onto the screen.
    int gamma = 1;
    /// The mouse (Options' Win Mouse Accel and Mouse speed; noxcore.cfg): applyMouse.
    bool mouseAccel = true;
    int mouseSpeed = 100; ///< percent
    int mouseSpeed3D = 100; ///< percent, the 3D view's mouse look in place of mouseSpeed
    bool mouseLooking = false; ///< applyMouse's last: the 3D view's mouse look had it
    /// Kill Feed: the game's own, centred at the top; Options can switch it off.
    bool killFeed = true;
    /// A game we host's update rate to noxsdl clients (Server Settings' General page; noxcore.cfg's
    /// ServerUpdateRate): 30, 60, 90 or 120; 60 unless set (every game noxsdl hosts, solo too).
    int serverUpdateRate = 60;
    /// A game we host's map vote (the General page's Map Vote; noxcore.cfg's ServerMapVote).
    bool serverMapVote = true;
    /// Games we host (solo, quest and editor sessions too) figure their floats as the original's x87
    /// (Options' More page, Exact Original Maths; noxcore.cfg's ExactMaths; off: VD-37).
    bool exactMaths = true;
    bool updateCheck = true;    ///< (noxcpp) Check for Updates (Options' More page; updater.hpp)
    bool updatePackaged = false; ///< ...and an updateloc.txt beside the exe for it to act on (else greyed)
    /// Options' Display (0 windowed, 1 fullscreen windowed, 2 fullscreen) and VSync: applyDisplay.
    int display = 0;
    std::uint64_t screenSwitchedMs = 0; ///< when applyDisplay last switched to full screen (SDL_GetTicks; 0: never)
    bool vsync = true;
    struct KillLine {
        std::uint16_t attacker = 0;
        std::uint16_t assist = 0;
        std::uint16_t victim = 0;
        std::uint16_t weapon = 0;
        std::uint8_t kind = 0;
        std::uint32_t frame = 0; ///< the game frame it came
    };
    std::deque<KillLine> kills; ///< the latest 100 (the kill feed's ring)
    CentredMessages centred; ///< Gui_PrintCenteredMessage's slots (guimsg.c)
    bool mapDownloaded = false; ///< the map being loaded came by download (no EnterChat)
    /// A quest we host (Solo Quest) whose OTQuest.rul hasn't run yet (questStartRul).
    bool hostQuestRul = false;
    /// The map load (liveMapLoads) the host's Server Settings last came up for on arriving in a
    /// chat map (SrvNet_OnClientReady's guiServerOptsLoad).
    std::uint32_t serverOptionsLoad = 0;
    MouseMode mouseMode = MouseMode::Unknown; ///< the mode applyMouse last set (Unknown: set it again, with these)
    bool logMenuPointer = false; ///< the menus' next frame logs where their pointer is drawn (back from the editor or a game)
    std::uint64_t sessionLeaveAtMs = 0; ///< --session-leave-after (tests): the session's game left then, as its Quit menu's Leave
    float mouseScale = 0;      ///< SDL's relative speed scale as last set
    SDL_Texture* gammaTarget = nullptr; ///< the frame's target (gamma, or the game's area: below)
    /// In a game, where its view sits in the window (output pixels): the largest area of the
    /// chosen resolution's shape that fits, centred, black bars round it, so a window of another
    /// shape never crops the view. The frame is drawn at its size and put there. The whole
    /// window in the menus (they centre their own layout).
    SDL_FRect gameArea{0, 0, 0, 0};
    bool letterboxed = false; ///< gameArea is less than the window
    /// The window's output pixels to a point of SDL's mouse coordinates (pointer_map.hpp,
    /// window_density.hpp): 1 unless the window was made with SDL_WINDOW_HIGH_PIXEL_DENSITY (not
    /// noxsdl's) on a display with more pixels than points; the editor's Map panel keeps 1.
    float pixelDensity = 1.0f;
    NetStat netStat;               ///< F10 (ToggleNetstat)
    std::unique_ptr<ItemNames> itemNames; ///< items' tooltip names (ToolTip.c)
    /// The tooltip (cursorSetTooltip, drawn by client_drawCursorAndTooltips): this frame's text, and
    /// how many frames (30 a second) the mouse has kept still, under 2 pixels
    /// (client_processMouseEvents: shown from the tenth).
    std::string tooltip;
    int tooltipStill = 0;
    SDL_FPoint tooltipMouse{};
    /// The item `tooltip` names this frame (liveTooltip: its net code, 0 none) and where: "inventory",
    /// "weapon" (the weapon panel's) or "ground" (a script UI's itemTip hook is told of it).
    std::uint16_t tipItem = 0;
    const char* tipWhere = "";
    std::uint64_t tooltipStepMs = 0;
    bool screenshotWanted = false;  ///< F12 (ScreenShot): this frame to nox<n>.bmp
    int screenshotNumber = 0;       ///< g_ScreenshotPrefix_: the last number used
    bool renderBubbles = true; ///< RenderBubbles: chat bubbles
    std::unique_ptr<OptionsWindow> options; ///< the game's Options window
    std::unique_ptr<InputConfigWindow> inputConfig; ///< Options' Input Config: the key bindings
    std::unique_ptr<ControllerWindow> controllerWindow; ///< (noxcpp) Options' Controller: the pad's buttons and settings
    std::unique_ptr<ChatEntry> chat;        ///< typing a chat line (Chat / TeamChat)
    std::unique_ptr<MapDownload> mapDownload; ///< the map download screen (mapdnld.wnd)
    std::unique_ptr<RankBoard> rankBoard;     ///< the scoreboard (ToggleRank, F9)
    std::unique_ptr<MatchStatsPage> matchStatsPage; ///< noxcpp's last page of it
    std::unique_ptr<MapThumbnails> mapPictures; ///< the map vote's candidates drawn from above
    std::unique_ptr<MapVoteWindow> mapVote;     ///< noxcpp's map vote
    std::unique_ptr<Console> console;      ///< the console (F1)
    std::map<std::string, std::string> macros; ///< console bind: a key's name -> a line to say
    /// Console mute: players whose chat and bubbles aren't shown (the game's status bit 8, set
    /// only on this client: playerCanTalkMB), until they leave.
    std::set<std::uint16_t> muted;
    bool cheats = false;                   ///< the console's cheat word was typed
    std::uint64_t lastFrameMs = 0;    ///< SDL_GetTicks() at the last frame (held keys)
    bool openMap = false;             ///< --show-map (tests): TAB pressed once in the game
    std::unique_ptr<Inventory> inventory; ///< live: the inventory screen and weapon panel (per game)
    std::unique_ptr<SummonWindow> summon; ///< live: the creature cage and its command list (per game)
    std::unique_ptr<TradeScreens> tradeScreens; ///< live: shops, NPC dialogs, trades (per game)
    /// Live: the fades, widescreen bars, map intro, briefings (per game); our host's own client.
    std::unique_ptr<Cinematics> cinematics;
    struct HudBeforeCinematic { ///< the HUD switch's memory
        bool book = false, inventory = false, map = false;
    } hudBefore;
    std::unique_ptr<Spellbook> book;      ///< live: the spellbook (per game)
    /// Live: the spell bars, from the character's .plr (characterFile) and saved back to it when
    /// the game is left; without one, the class's starting sets.
    nox::client::SpellBars bars;
    std::filesystem::path characterFile;
    /// Live: a co-op guest's campaign character ("<name> (Co-op).plr", set by coop_ui.cpp): its bars
    /// are saved there when the game is left, when the campaign's save has made it (saveBars).
    std::filesystem::path guestBarsFile;
    /// (noxcpp) This game's place in the labels of the character we joined with (character_play.hpp:
    /// a mode's or the co-op campaign's, with the mode's line); none: nothing labelled (a stock or
    /// arena game, a character the network character screen doesn't list). The .plr it labels and
    /// its labels as they'll be written (in memory: they go into the file with its next write), and
    /// a co-op file labelled with it and its.
    std::optional<nox::client::character_notes::Place> characterPlace;
    std::filesystem::path characterPlaceFile;
    nox::client::character_notes::Notes characterLabels;
    std::filesystem::path characterCoopFile;
    nox::client::character_notes::Notes characterCoopLabels;
    /// The game flags of the game labelled (gameFlags, as its place was put in): whether its end
    /// writes the labels no write took (character_store::gameEndWrites) or drops them.
    std::uint32_t characterGameFlags = 0;
    /// (noxcpp) The character screen's switch, each screen's ("host", "join", "local"): its characters
    /// for the game's mode alone (noxcore.cfg's CharactersModeOnly*; Menus::setCharacterListModeOnly).
    std::map<std::string, bool, std::less<>> charactersModeOnly;
    bool barsExpanded = false;       ///< all five sets showing
    int barsClass = -1;                 ///< the class the bars were loaded for (ownClass)
    bool barsMulticlass = false;        ///< loaded for noxcpp's multiclass (a warrior's abilities tagged)
    bool barsInverted = false;          ///< InvertSpellTarget held
    std::uint8_t barsRowBefore = 0;     ///< the set in use before
    int lastSlot = -1;                  ///< the slot last used, lit for 10 frames (clientStoreLastButton)
    std::uint32_t lastSlotFrame = 0;
    int barFlash = -1;                  ///< the set arrow or all-sets button just clicked
    std::uint64_t barFlashMs = 0;
    /// SelectSpellSet's taps (client_spellSetSelect, liveControl): the last tap's time (0: none yet)
    /// and the set it chose; a tap within half a second of the last picks the next.
    std::uint64_t spellSetTapMs = 0;
    int spellSetTapped = 0;
    /// Taunt, Laugh and Point (MSG_SOCIAL, liveControl): when each was last sent, for the game's
    /// limit of one a second (a laugh every two: checkKeybTimeout).
    std::map<nox::client::HeadlessClient::Social, std::uint64_t> socialSentMs;
    /// The trap / bomber bar (casters): the tray open, the right end showing the trap or bomber,
    /// its slide off and back on when the Glyph is learned (quickbarAddTrap: one game pixel
    /// a frame down past the screen's bottom, then up), the button's lit moment.
    bool trapOpen = false;
    bool trapArt = false;
    int trapSlide = 0;
    int trapSlideDir = 0; ///< 1 going down, -1 coming back up, 0 still
    std::uint32_t trapSlideFrame = 0;
    std::uint64_t trapHitMs = 0;
    bool lastTargetFlag = false; ///< the last cast's target flag, which a trap is built with
    /// A slot's spell or ability being dragged (quickBarWnd): where from, and the press.
    struct BarDrag {
        int set = 0; ///< -1: the trap tray's set in use
        int slot = 0;
        nox::client::BarSlot what;
    };
    std::optional<BarDrag> barDrag;
    /// A spell clicked on a bar or in the book, waiting for a click in the world to cast it at
    /// (guiSpellSetCursor, the Target cursor), or an aimed ability.
    struct Armed {
        std::uint32_t id = 0;
        bool ability = false;
        bool trap = false; ///< a wizard's trap with an at-location spell, waiting to be placed (quickbarTrapButtonProc)
    };
    std::optional<Armed> armed;
    /// (noxcpp, client level 18) The game's mod abilities by their number on the bars and in the
    /// book (client::kModAbilityTag | the index here: an id keeps its number for the game, at most
    /// kMaxModBarAbilities), each as the mode last showed it (ScriptModeUi::update), and the book's
    /// mod tab (those granted now, in the mode's order). `modBarsMod`: the mod whose kept places
    /// were put on the bars this game ("": none yet).
    struct ModBarAbility {
        std::string id, title, icon;
        std::uint16_t cooldown = 0, left = 0;
        std::uint8_t granted = 0xFF; ///< its slot among the mode's grants now; 0xFF: not granted
        std::uint8_t target = 0;     ///< uimsg::AbilityTarget's
    };
    static constexpr std::size_t kMaxModBarAbilities = 64;
    std::vector<ModBarAbility> modBarAbilities;
    std::vector<std::uint32_t> modBookEntries;
    std::uint32_t modBarVersion = ~0u;
    std::string modBarsMod;
    /// The key whose press fires the controls being handled (a "hold" mod ability used from the
    /// bars is let go with it); none: not a key's.
    std::optional<SDL_Scancode> controlKey;
    Anchors anchors;                 ///< this frame's drawables, for effects that follow them
    bool fxDemo = false;              ///< --fx-demo: the viewer plays a set of effects on a loop
    std::uint32_t fxDemoNext = 0;     ///< the frame of the next round
    std::uint32_t fxDemoFrame = 0;    ///< the last frame the demo sent its held beams
    std::string fxDemoOnly;           ///< --fx-demo-only: one group of effects
    LightMap light;
    DynamicLighting dynamic; ///< dynamic shadows' part of it (dynamic_lighting.hpp)
    bool lighting = true; ///< L toggles
    /// The frame-rate counter in the top right (--no-fps hides it; an Options setting later).
    bool showFps = true;
    /// Options' Smoothing: 0 Off, 1 Smooth Movement (eased to each new position), 2 Smooth Network
    /// (everything drawn between snapshots: the default), 3 Match Server (Off, drawn as each frame
    /// or movement substep comes).
    int smoothing = 2;
    bool smoothMotion = true;    ///< Smoothing = Smooth Network: everything drawn between snapshots
    bool smoothScrolling = true; ///< Smoothing = Smooth Network: the camera (and us) on that clock too
    std::uint32_t pacedSnapshot = 0; ///< Match Server: the snapshotCount the last frame drew
    std::uint64_t pacedAtMs = 0;     ///< and when
    bool predictMovement = false; ///< --predict-movement (an experiment; runs only with smoothMotion)
    int otherUnits = 0; ///< --other-units: 0 smooth, 1 newest, 2 ahead (Interpolator::Others; an experiment)
    /// The HD image pack Options' Art box draws from (empty: none found): --image-pack, else
    /// video_hd.nxp beside noxcore.exe, else in the game folder.
    std::filesystem::path imagePack;
    /// The same for the HD animations, a pack of their own laid over it (Upscaled Everything):
    /// --animation-pack, else video_hd_animations.nxp in the same places.
    std::filesystem::path animationPack;
    /// The Art box's switches as the player set them, their packs there or not (noxcore.cfg keeps them).
    artchoice::Packs artWished;
    artchoice::Packs artTried; ///< those of them the pictures were last made by (a pack that can't be read isn't tried again)
    bool hdPlayerArt = false; ///< it's in use (remakePictures): PlayerLook::hdArt
    PackQuiver packQuiver;    ///< its quivers the game has no images of (PlayerLook::packQuiver)
    ShadowSetup shadowSetup; ///< the masks dynamic shadows take the painted shadows out by
    std::uint64_t fpsSince = 0; ///< SDL_GetTicks() when the current count started
    int fpsFrames = 0;
    /// --frame-stats: every 5 s the frame times (average, 99th percentile, worst, how many over
    /// 33 ms) and the images made into textures, logged (performance checks).
    bool frameStats = false;
    std::vector<float> frameTimes;
    std::vector<float> worldDrawTimes; ///< --frame-stats: the 2D world draw's time on this thread, ms
    std::uint64_t frameStatsSince = 0;
    std::uint64_t lastPresentNs = 0;
    std::size_t madeBefore = 0;
    float fps = 0;           ///< frames a second over the last whole second
    float frameMs = 0;       ///< the average frame time over it
    std::optional<Rgb> ambient; ///< --ambient R G B: instead of the map's (tests of lights)
    SightMap sight;
    std::vector<SightMap::Blocker> sightBlockerList; ///< drawWorld's, kept between frames (its memory)
    /// V toggles; unset: on in a live game (the eye is our player), off in the viewer.
    std::optional<bool> lineOfSight;
    std::unordered_map<std::uint16_t, AnimTrack> animTracks; ///< live: when each drawable's state began
    /// Live: each NPC's player state (npcPlayerState) for the game frame it was worked out in;
    /// the game works it out as it draws, 30 times a second, its random picks kept in `choice`.
    struct NpcPick {
        std::uint32_t frame = ~0u;
        std::uint8_t state = 0;
        std::uint8_t choice = 0; ///< the random pick (the exe keeps it on the drawable)
    };
    std::unordered_map<std::uint16_t, NpcPick> npcPicks;
    /// Live: each BoulderDraw drawable's roll, as the game steps it each frame it draws it (on
    /// screen), stepped here at most once a game frame (`frame`: the last it stepped in).
    struct BoulderPick {
        std::uint32_t frame = ~0u;
        nox::client::BoulderRoll roll;
    };
    std::unordered_map<std::uint16_t, BoulderPick> boulderRolls;
    /// Live: how each creature that looks around as it stands holds its head, stepped once every
    /// kLookAroundStep game frames (`step`: the last it stepped in). `next` is what the step after
    /// makes of it, picked one ahead: what's drawn between two frames is on its way there.
    struct LookPick {
        std::uint32_t step = 0;
        nox::client::LookAround look;
        nox::client::LookAround next;
    };
    std::unordered_map<std::uint16_t, LookPick> looks;
    /// Live: where each thrown chakram and shuriken was these last game frames, its after-images
    /// (`frame`: the last it was noted in).
    struct Trail {
        std::uint32_t frame = ~0u;
        nox::client::AfterImages images;
    };
    std::unordered_map<std::uint16_t, Trail> trails;
    /// Live: this frame's overlays drawn over the scene, each noted by its drawable's scene item as
    /// the scene's sort draws the drawable (liveSprites' overlay): the friend dots, the flags whose
    /// team name is drawn, the drawables whose damage numbers are drawn.
    std::vector<MinionDot> minionDots;
    /// Live: the game is a co-op campaign (its mode UI's client side was greeted, set each frame
    /// by ModeUi::update): the friend dot over the party's creatures (friend_dot.hpp, VD-39), ours
    /// and those the session lists (`partyCreatures`: net codes, sorted; copied as it changes).
    bool partyDots = false;
    std::vector<std::uint16_t> partyCreatures;
    /// Live: the same, for the names over the party's players (name_plate.hpp): drawn as a network
    /// game draws them, though our game's flags say solo (0x800).
    bool partyNames = false;
    std::vector<std::uint16_t> flagLabels;
    std::vector<std::uint16_t> damageShown;
    /// Live: a script mode UI's world labels (UI API 3): the net codes it labels with each one's
    /// index among its labels, sorted by net code, set each frame before the scene
    /// (ModeUi::update); and those the scene's sort drew this frame (liveSprites' overlay), each
    /// with the label's index, the drawable's place and its top in world units.
    std::vector<std::pair<std::uint16_t, std::uint16_t>> modeLabels;
    struct ModeLabelSpot {
        std::uint16_t index = 0;
        float x = 0, y = 0, top = 0;
    };
    std::vector<ModeLabelSpot> modeLabelSpots;
    /// Live: a script mode's draw scales (nox.setDrawScale, client level 5), sorted by net code,
    /// set each frame before the scene (ModeUi::update): a drawable of that code and type has
    /// its body drawn that much larger (liveSprites). Empty: nothing looked up.
    struct ModeDrawScale {
        std::uint16_t object = 0;
        std::uint16_t type = 0;
        float scale = 1;
    };
    std::vector<ModeDrawScale> modeDrawScales;
    /// Live: a script mode's leaps (nox.leap, client level 8), sorted by net code, set each frame
    /// before the scene (ModeUi::update): a drawable of that code is drawn that much higher
    /// (liveSprites), its shadow on the floor under it. Empty: nothing looked up.
    struct ModeLift {
        std::uint16_t object = 0;
        float lift = 0;
    };
    std::vector<ModeLift> modeLifts;
    /// Live: a script mode's spins (nox.setSpin, client level 8), sorted by net code, set each
    /// frame before the scene: a drawable of that code faces that many eighths of a turn round
    /// from its own facing (liveSprites). Empty: nothing looked up.
    struct ModeSpin {
        std::uint16_t object = 0;
        int eighths = 0;
    };
    std::vector<ModeSpin> modeSpins;
    /// Live: a script mode's animations (nox.playAnim, client level 9), sorted by net code, set
    /// each frame before the scene: a drawable of that code is drawn in that state of its own
    /// (a player's or a creature's, by `creature`), at that share of its frames or on the frame
    /// held, a player with `weapon`'s layer in place of what it holds (liveSprites). Empty:
    /// nothing looked up.
    struct ModeAnim {
        std::uint16_t object = 0;
        bool creature = false;
        std::uint8_t state = 0;
        std::uint8_t weapon = 0xFF; ///< a weapon class bit's index; 0xFF: none (what it holds)
        std::uint8_t hold = 0xFF;   ///< the frame held: its index (0xFE its last); 0xFF: none
        float share = 0;
    };
    std::vector<ModeAnim> modeAnims;
    /// A mod's ability strip's keys (noxcore.cfg's ModAbilityKey1-4, Extras): their names and the
    /// codes nox.cfg's names stand for (InputBindings::keyCode's; 0: none).
    std::array<std::string, 4> modAbilityKeyNames{"3", "4", "5", "6"};
    std::array<std::uint32_t, 4> modAbilityKeys{0x04, 0x05, 0x06, 0x07};
    /// (noxcpp) The keys the player gave mods' hotkeys (UI API 7, mod_hotkeys.hpp; noxcore.cfg's
    /// ModHotkey.<mod>.<hotkey> lines, Extras): by setting name to nox.cfg's key name (None: no key).
    std::map<std::string, std::string> modHotkeys;
    /// (noxcpp) The key that keeps this game's replay (noxcore.cfg's ReplayKeepKey, mod_hotkeys.hpp:
    /// nox.cfg's key name, None: no key; Input Config's NoX Core row).
    std::string replayKeepKey = "F8";
    /// (noxcpp) Select Spell Set 1-5's keys (noxcore.cfg's SelectSpellSet1Key..5Key, spell_set_keys.hpp:
    /// nox.cfg's key names, None: no key, the default; Input Config's rows under Select Spell Set).
    spellsetkeys::KeyNames spellSetKeys = spellsetkeys::noKeys();
    /// The game text's faces (text.hpp's GameFonts: before the Fonts, so it outlives them), and the
    /// Fonts that stand for default.fnt (`font`, most text) and large.fnt (`largeFont`, the menus'
    /// large text). Their faces are switched in place by Original Style Fonts and the HD images
    /// (applyFonts), so the pointers handed out stay good.
    std::unique_ptr<GameFonts> fontFaces;
    std::unique_ptr<Font> font;
    std::unique_ptr<Font> largeFont;
    /// Options' sound effects, speech and music switches, and the volumes noxcore.cfg keeps for the
    /// ones off (sound_parts.hpp).
    std::array<bool, 3> soundOn{true, true, true};
    std::array<int, 3> volumesOff{};
    std::optional<OptionsWindow::Extras> extrasToWrite; ///< the Options' last change, not yet in noxcore.cfg (writeExtras)
    std::uint64_t extrasChangedMs = 0;
    /// Options' Original Style Fonts (noxcore.cfg's OriginalFonts): the Nox-style fonts, else Caudex.
    bool originalFonts = true;
    /// noxcore.cfg's CsfText (OptionsWindow::Extras::kCsfText*), and what nox.csf's letters said
    /// at load (auto's answer): applyTextCodepage makes the result the program's, once at start.
    int csfText = OptionsWindow::Extras::kCsfTextAuto;
    int csfShift = -1; ///< CsfText = cp1251:N's N (-1: the guess's)
    nox::strings::CodepageGuess csfGuess;
    /// noxcore.cfg's Language (empty: chosen: applyLanguage), taken at start.
    std::string language;
    /// (noxcpp) The languages there are lang files for, English first: found once at start
    /// (applyLanguage), Options' Language row's choices.
    std::vector<std::string> languages;
    int hanSizeBump = kHanSizeBump; ///< noxcore.cfg's HanSizeBump (applyFonts)
    bool namePlates = true; ///< N toggles
    std::uint32_t joinTeam = 0; ///< --team: asked for once we're in the game
    bool autoSpawn = false;     ///< --spawn: leave observer mode once in the game (for tests)
    std::optional<SDL_Point> autoGoto; ///< --goto X Y: then walk there (for tests)
    bool autoDone = false;
    bool noMotd = false; ///< --no-motd: the server's message of the day never shown (screenshots)
    bool traceSelf = false; ///< --trace-self: our own motion logged each render frame (tests)

    std::unique_ptr<Cursor> cursor;            ///< the game's cursor (the system one is hidden)
    CursorType cursorType = CursorType::Select; ///< live: this frame's
    /// Live: the drawable under the mouse furthest forward (the front pick: its ring, the arrow's
    /// colour, the aim and the spells' target).
    std::optional<std::uint16_t> hovered;
    /// Live: a useable map object under the mouse (a lever, switch, button), when no drawable is
    /// in front of it.
    std::optional<MapView::Useable> hoveredUseable;
    /// Live: the cursor's pick, the same but for Glyphs (only a wizard's, and only alone): what
    /// talking, trading, picking up and using go by. A drawable, or a useable map object.
    std::optional<std::uint16_t> cursorHovered;
    std::optional<MapView::Useable> cursorUseable;
    std::optional<SDL_FPoint> testMouse;       ///< --mouse X Y: the mouse there (tests; window pixels)
    bool pickupTest = false;                   ///< --pickup-test: walk to the nearest item, pick it up
    std::uint32_t castTest = 0;                ///< --cast-test N: cast spell N once, 2.5 s in
    bool online = false;            ///< the game was joined from the XWIS (WOL) list: the scoreboard's WOL ranks
    /// A solo game's award on its way from the book to the bars (bookDrawFn):
    /// two seconds' wait, a burst, then the icon along a curve to the slot.
    struct AwardFlight {
        std::uint32_t id = 0;
        bool ability = false;
        int row = 0, slot = 0, before = 0;
        std::vector<std::pair<SDL_FPoint, SDL_FPoint>> path; ///< the curve's pieces (19 of them)
        std::size_t piece = 0;
        SDL_FPoint pos{}, step{}, target{};
        std::uint32_t frames = 0; ///< client frames (30 a second) since it started
        bool burst = false;
        bool halfSparked = true; ///< the step's second trail spark thrown (drawFlight, halfway)
    };
    std::optional<AwardFlight> flight;
    /// The quiet ability awards (MSG_REPORT_ABILITY_AWARD without 0x80, which fill no slot) the
    /// book has had, counted: a mode's UI may put them on the bars itself (coop_ui.cpp's guest).
    std::uint32_t quietAbilityAwards = 0;
    /// (Client level 10) A script mode's quiet fills of the bars (kToBars: nox.putOnBars) waiting
    /// for an award's flight to land: each a spell's or ability's bare id.
    struct QuietFill {
        std::uint8_t id = 0;
        bool ability = false;
    };
    std::vector<QuietFill> quietFills;
    /// The character's file info the client holds (a solo save's File Info is
    /// written from it; a load reads it back). Unset: the profile's.
    std::optional<nox::player::FileInfo> heldFileInfo;
    std::uint32_t flightFrame = 0; ///< the last client frame (30 a second) it was stepped on
    bool forceAwardFlight = false; ///< --award-flight: fly awards as a solo game does (tests)
    std::uint32_t gameOversSeen = 0; ///< the World's game-over count the scoreboard has opened for
    /// A count of the World's that has gone on since it was last looked at.
    struct CountSeen {
        std::uint32_t seen = 0;
        bool changed(std::uint32_t now) { return std::exchange(seen, now) != now && now != 0; }
    };
    CountSeen questBoards, countdownBoards; ///< the quest's openings of the scoreboard
    CountSeen optionsChanges;               ///< the options the server changed
    CountSeen deaths;                       ///< our own
    /// The game-over banner (Gui_SetGameOverBanner): its words, GameDefeat rather than
    /// GameVictory, and when it went up (it's shown 10 seconds).
    struct GameOverBanner {
        std::string text;
        bool defeat = false;
        std::uint64_t shownMs = 0;
    };
    std::optional<GameOverBanner> banner;
    matchstats::Result matchResult; ///< (noxcpp) who won, for the Match Stats page, till the next map
    std::uint64_t leavingNoticeTestMs = 0; ///< console "leavenotice test": the leaving notice from then, no leave (tests)
    bool gameWasOver = false; ///< the World's game-over state last frame
    /// --fake-match-stats: how many players and teams, and what else is up ("vote", "called", "fold", "result", "over", "big").
    static constexpr int kFakeMatchStats = 40;
    struct FakeStats {
        int players = 0;
        int teams = 0;
        std::string with;
    } fakeStats;
    std::uint64_t fakeVoteEndMs = 0; ///< when its vote closes (0: no)
    int fakeScreen = 0; ///< --fake-shop (1) / --fake-dialog (2) / --fake-sell (3, then 4: an offer) / --fake-quest-keys (7) / --fake-game-over (8) / a mode's own (kFakeModeScreen: fakeModeFlag: its --fake-* flags): shown locally, 2 s in (tests)
    static constexpr int kFakeModeScreen = 100;
    std::string fakeDialogText; ///< --fake-dialog-text ID: the fake dialog's string id (else Con01a:CaptainGreet)
    std::string fakeDialogPic;  ///< --fake-dialog-pic NAME: the fake dialog's picture (else AirshipCaptainPic)
    bool holdMoveTest = false;                 ///< --hold-move: the move button held from 1.5 s in
    std::string chatTest;                      ///< --chat-test TEXT: says it (Enter, TEXT, Enter), 2.5 s in
    std::string imeTest;                       ///< (noxcpp) --ime-test TEXT: the chat opened 2.5 s in, TEXT as an input method's composition
    std::uint64_t imeTestLogMs = 0;            ///< then when the candidate window's place is logged
    std::string consoleRun; ///< --console "cmd; cmd": the console opened and these run (in a game, once in)
    std::uint64_t consoleWaitUntil = 0; ///< --console's "wait MS": the rest runs from then
    bool testMoving = false;                   ///< set by --hold-move once it has pressed the button
    std::uint64_t holdMoveLogMs = 0;
    std::optional<std::uint16_t> pickupTarget;
    std::uint64_t pickupSentMs = 0;
};

/// The game frame being drawn (the interpolated clock's), whole.
inline std::uint32_t gameFrame(const App& app)
{
    return static_cast<std::uint32_t>(app.interpolator.gameTime());
}

/// Our own player's entry; nullptr till the server has listed us.
inline const nox::client::PlayerEntry* ownPlayer(const nox::client::HeadlessClient& client)
{
    const auto& players = client.world().players();
    const auto self = players.find(client.netCode());
    return self != players.end() ? &self->second : nullptr;
}

/// We're observing (our player's status bit 0).
inline bool observing(const nox::client::HeadlessClient& client)
{
    const auto* self = ownPlayer(client);
    return self && (self->status & 1);
}

/// We're in play: listed, neither observing nor dead.
inline bool playing(const nox::client::HeadlessClient& client)
{
    const auto* self = ownPlayer(client);
    return self && !(self->status & 1) && !self->dead;
}

// app.cpp
/// Whether the game's own HUD pieces are drawn and take the mouse this frame (hud_shown.hpp's
/// hudShownTo: not while we observe, nor while a mode's window covers them); F11 aside.
bool gameHudShown(const App& app);
/// (noxcpp) The scoreboard is on its Match Stats page and has the numbers for it.
bool matchStatsShown(const App& app);
/// (noxcpp) The match's end opens that page by itself: players against each other, and the numbers for it.
bool matchStatsAtEnd(const App& app);
/// (noxcpp) The game's mode by its own name (a NoX Core mode's, a mod's); empty: a game of the original's.
std::string modeTitle(const App& app);
/// (noxcpp) What turns the scoreboard's page: the key, or the button while a pad is in use; empty: nothing does.
std::string rankKey(const App& app);
/// Whether intoGameArea changes a window point (letterboxed, or the pixel density over 1).
bool mapsPointer(const App& app);
void intoGameArea(const App& app, float& x, float& y);
SDL_Event eventInGameArea(const App& app, const SDL_Event& event);
SDL_FPoint mousePos(const App& app);
std::optional<std::string> tableText(const App& app, std::string_view id);
std::uint16_t typeIdOf(const nox::things::ThingDb& things, std::string_view name);
std::string resolveStringId(const App& app, const std::string& text);
std::string chatLine(const App& app, const std::string& text, bool team);
std::filesystem::path resolveMap(const std::filesystem::path& gameDir, const std::string& arg);
std::size_t pickVariant(App& app, const nox::strings::StringEntry& e);
std::string gameString(App& app, std::string_view label);
void centredMessage(App& app, const std::string& text, std::optional<SDL_Color> colour = std::nullopt);
bool soloGame(App& app);
std::uint32_t gameFlags(App& app);
int ownAnimState(App& app);
bool ownDeadFlag(App& app);
bool menuWindowUp(const App& app);
bool gameMenuUp(const App& app);
bool inWorld(const App& app);
bool beingPlayed(const App& app);
void uiSound(App& app, std::uint32_t id, int volume = 100);
gui::Resources guiResources(App& app);
void playMovie(App& app, const std::string& name, movies::Skip skip, std::function<void()> next);
std::uint32_t clockFrame();
float clockBetween(std::uint32_t frame);
std::uint32_t viewerFrame(const App& app);

// app_settings.cpp
std::optional<std::pair<int, int>> parseSize(std::string_view s);
void applySettings(App& app, const nox::config::Config& config);
void saveSettings(App& app);
void storeConfig(App& app, const nox::config::Config& c);
OptionsWindow::Extras loadExtras(const std::filesystem::path& gameDir);
void saveExtras(App& app, const OptionsWindow::Extras& e);
void writeExtras(App& app, std::optional<std::uint64_t> nowMs = std::nullopt);
OptionsWindow::Extras currentExtras(const App& app);
void rememberSetting(const App& app, std::string_view name, const std::string& value);
void applyMouse(App& app);
void handMouseTo(App& app, MouseOwner owner);
void setOtherUnits(App& app);
void preloadMap(App& app, const std::string& name);
void preloadSession(App& app);
void remakePictures(App& app, bool hdImages, bool hdAnimations);
void applyExtras(App& app, const OptionsWindow::Extras& e);
void applyFonts(App& app);
void applyTextCodepage(App& app);
void applyLanguage(App& app);
void openOptions(App& app);
int trackData(App& app);
void setTrackData(App& app, int mask);
float viewZoom(const App& app);
void stepWindowSize(App& app, int by);
SDL_FRect gameWindowBox(const App& app);

// game_windows.cpp
void makeGameWindows(App* app, const gui::Resources& res);

// console_commands.cpp
std::vector<Console::Command> consoleCommands(App& app);

// hosting.cpp
void postToXwis(App& app);
void startXwisPost(App& app, const nox::io::SavedLogin& login);
HostListing menusHostListing(const App& app, bool listed);
void setLocalBots(App& app, const std::array<int, 3>& wanted, int minTier, int maxTier);
ServerOptions::BotsView localBotsView(App& app);
std::unique_ptr<LocalHost> makeHost(App& app, const HostSettings& settings);
void notePortMoved(App& app);
void hostSettingsFromConfig(const App& app, HostSettings& s);
void startPortMapping(App& app, bool network);
void tickPortMapping(App& app);
void tickLocalBots(App& app);
void tickHost(App& app);
nox::player::Music soloMusic(App& app);
void newSoloCharacter(App& app, const nox::client::PlayerProfile& profile, const std::string& map);

// game_session.cpp
void sendChat(App& app, const std::string& typed, bool team);
void clientQuit(App& app);
void joinLive(App& app, const std::string& host);
void startLive(App& app, const std::string& host);
/// (noxcpp) Replays (replay_view.hpp): the replay `file` played (the menus' Watch, --replay); why not
/// when it can't be. A game's recording begun (Record Games), at its join.
std::optional<std::string> startReplay(App& app, const std::filesystem::path& file);
/// The replay watched moved to `ms` (forward: decoded on; back: started again from a keyframe).
void seekReplay(App& app, std::uint32_t ms);
/// This game's replay kept (never rotated out): its key in a game (F8 unless the player gave another:
/// App::replayKeepKey), "replay keep" in the console. False: none is being recorded.
bool keepReplay(App& app);

// quickbar.cpp
void noteCast(App& app, std::uint32_t spell);
std::uint8_t ownClass(const App& app);
bool multiclass(const App& app);
bool isWarrior(const App& app);
BookContext bookContext(const App& app);
QuickbarState quickbarState(const App& app);
void castSlot(App& app, std::size_t i);
void selectSpellSet(App& app, int set);
void turnSpellSet(App& app, int by);
void expandBars(App& app, bool on);
void buildTrap(App& app);
void updateTrapBar(App& app);
void drinkPotion(App& app, int kind);
void fillBars(App& app, std::uint32_t id, bool ability);
/// (Client level 10) A script mode's quiet fill (kToBars): queued, put in after the frame's book
/// events once no award flies (quietFills).
void putOnBarsQuietly(App& app, std::uint8_t id, bool ability);
/// The quiet fills waiting put in, unless an award flies (each frame, after the book's events).
void quietFills(App& app);
void landFlightAtOnce(App& app);
void stepFlight(App& app);
void drawFlight(App& app);
void bookEvents(App& app);
void loadBars(App& app);
void saveBars(App& app);
/// (Client level 18) The bars' number of the mod ability `id` (client::kModAbilityTag | its index
/// in App::modBarAbilities, added if new); 0: the table is full.
std::uint32_t modBarId(App& app, std::string_view id);
/// (Client level 18) The mod ability numbered `barId` on the bars used now at the cursor's world
/// point (an aimed one's click, the pad's fire); the "can't" sound when it isn't granted now.
void useModBarAbility(App& app, std::uint32_t barId);
/// (Client level 18) How the HUD and the book draw the mod ability numbered `id` on the bars.
Hud::ModLook modSlotLook(App& app, std::uint32_t id);
/// (Client level 18) The mod ability `id` put on the bars where the mode asked (set 0-4; slot 0-4,
/// or 0xFF: the set's first empty; else the first empty anywhere), unless a slot holds it.
void placeModAbility(App& app, std::string_view id, std::uint8_t set, std::uint8_t slot);
/// (Client level 18) Mod `mod`'s kept places on our character's bars put in (once a game, when its
/// character is the mod's own: modBarsKept), where the slots are empty.
void loadModBars(App& app, std::string_view mod);
/// Whether the character we play is mod `mod`'s own (mod_bars.hpp): its server said so, or its
/// file lies in a mod's saves folder.
bool modBarsKept(const App& app, std::string_view mod);
bool leftMouse(App& app, bool down, float x, float y);
/// (noxcpp) The bar's spell being dragged let go off the bar, as the mouse's release there: the
/// slot it came from emptied (the game controller's drop off the bar).
void dropBarDragOff(App& app);
/// (noxcpp) A book's spell or ability put on slot `slot` of the set in use, as the book's drop there
/// (the game controller's slot buttons on a book entry).
void bookSpellToSlot(App& app, std::uint32_t id, int slot);

// live_scene.cpp
void syncWalls(App& app);
/// How high over the floor a drawable at height `z` is drawn: a falling fist or meteor's own, and a
/// script mode's leap (App::modeLifts) on top.
float drawnHeight(const App& app, std::uint16_t netCode, const nox::client::Drawable& d, float z);
/// The live drawables' sight blockers, added to `out`.
void sightBlockers(App& app, std::vector<SightMap::Blocker>& out);
std::vector<MapView::SceneSprite> liveSprites(App& app, std::vector<SDL_FPoint>& unsprited, std::vector<HealthBar>& bars);
void fxDemo(App& app, std::uint32_t frame, std::vector<MapView::SceneSprite>& extra);
/// HD water's ripples and splashes (water_ripples.hpp) fed from the game's drawables near the view:
/// the creatures, missiles and items, where they are over the water. Nothing while the view draws
/// no HD water.
void feedWaterRipples(App& app);
void soundLoops(App& app, const std::set<std::uint32_t>& liveCodes);
/// This frame's lights: the map's near `around` (null: the light map's own area, the view's), the
/// effects', the modes' and the drawables'. `sight` (null: all's seen) is for the ones the original
/// doesn't have (missile_lights.hpp).
std::vector<LightSource> frameLights(App& app, const std::set<std::uint32_t>& liveCodes, const SightMap* sight,
                                     const Camera* around = nullptr);

// overlays.cpp
void drawFps(App& app);
bool hoveredEnemy(const App& app);
std::optional<View3D::Ring> hoverRing(App& app);
void drawHoverRing(App& app);
void drawKillFeed(App& app);
void drawNamePlate(App& app, const NamePlate& plate);
void drawFlagLabels(App& app);
std::optional<App::GameOverBanner> gameOverBanner(const App& app);
void drawGameOverBanner(App& app);
void drawHealthBars(App& app, const std::vector<HealthBar>& bars);
void drawCreatureBar(SDL_Renderer* r, const Camera& cam, const CreatureBar& bar, float fx, float fy, bool poisoned);
void drawMinionDots(App& app);
void drawDamageNumbers(App& app);
void drawChatBubbles(App& app, std::uint32_t frame);
void drawSubtitles(App& app);
std::string liveTooltip(App& app);
void drawTooltip(App& app, bool below = false);

// live_controls.cpp
/// Picks up `netCode` (MSG_TRY_GET) unless there's no room for it (CliNet_SendPickup).
void tryPickup(App& app, std::uint16_t netCode);
/// Live: the Use hand's Action (MSG_TRY_COLLIDE) on a useable map object (its extent) or else a
/// drawable: the mouse's click with that hand, and the pad's A.
void useWithHand(App& app, std::optional<std::uint32_t> useableExtent, std::optional<std::uint16_t> drawable);
/// Live: the Talk hand's Action (MSG_DIALOG start) or the Trade hand's (MSG_TRADE open shop) on `netCode`.
void talkOrTrade(App& app, bool talk, std::uint16_t netCode);
/// Live: what a control does when its key is pressed; whether it did anything.
bool liveControl(App& app, std::string_view control);
/// The minimap shown or hidden, with its sound (client_toggleMap): the map key, the inventory's map square.
void toggleMinimap(App& app);
/// The controls a key or button press fired; whether there were any.
bool liveControls(App& app, const std::vector<std::string>& controls);
/// (noxcpp) A key, mouse button or wheel step no binding has: Select Spell Set N run when it's that
/// set's key (App::spellSetKeys); false when it isn't.
bool spellSetKey(App& app, std::uint32_t code);

// pad/pad_game.cpp (noxcpp: the game controller in the program)
/// The pads started (SDL's gamepad subsystem; gamecontrollerdb.txt beside the program),
/// noxcore_controller.cfg read, --pad-script's pad attached. After the window is made.
void startPads(App& app);
/// noxcore_controller.cfg read (the defaults without one) and applied.
void loadPadConfig(App& app);
/// noxcore_controller.cfg as the file has it (the defaults without one), not applied.
pad::PadConfig readPadConfig(const App& app);
/// `config` in use: the router, the dead zones, the game controls' pad bindings (what's held let go).
void applyPadConfig(App& app, pad::PadConfig config);
/// app.padConfig written to noxcore_controller.cfg (beside noxcore.cfg; never nox.cfg).
bool savePadConfig(const App& app);
/// Whether the pad drives the game now: in a game, the window focused, no chat, console, in-game
/// menu, Options, input config, movie or editor having the input.
bool padGameInput(const App& app);
/// Whether a menu, or a window owning Escape (chat, the console), has the input: the pad's MenuBack
/// is Escape then.
bool padHasMenus(const App& app);
/// First for every event: the pads kept; a pad button's or trigger's edge returned for padRelease /
/// padPress, unless it went on as an Escape key (`event` is that key's then).
std::optional<pad::PadEdge> padEventFirst(App& app, SDL_Event& event);
/// A pad button's release: what its press holds let go (whatever has the input).
void padRelease(App& app, const pad::PadEdge& edge);
/// A pad button's press that reached the game's controls (gated by padGameInput): its controls
/// fired (liveControls), the pad's own actions told to padAction.
void padPress(App& app, const pad::PadEdge& edge);
/// The pad's own game actions (Interact, TargetNext / TargetPrevious), pressed or let go.
void padAction(App& app, pad::PadAction action, bool down);
/// The HUD's pad prompts (the slots' and potions' buttons) while the pad is the device in use, else null.
const pad::HudPrompts* padHudPrompts(App& app);
/// An action's prompt (its button, after the modifier's when it's on that layer), as named now;
/// `warrior`: the buttons a warrior's pad does it on (pad_remap.hpp's actionButtonsFor, VD-85).
pad::PromptLabels padPrompt(const App& app, std::string_view action, bool warrior = false);
// (pad/pad_menu.cpp: the pad in the menus and the game's windows)
/// A pad button's press while a menu or a game window has the pad (padMenusUp): the D-pad, MenuAccept
/// and the tabs go on as a nav event (gui::navEvent: `event` becomes it), for the Gui that has the
/// pad; the edge is still padPress's when no window takes it.
void padMenuInput(App& app, const pad::PadEdge& edge, SDL_Event& event);
/// Whether a menu (padHasMenus) or a game window with somewhere for the pad to go has it.
bool padMenusUp(const App& app);
/// Each frame (beginFrame), with a pad connected: which Gui has the pad (gui::navFrame), and a held
/// D-pad direction or the left stick (in the menus) repeating.
void padMenuFrame(App& app);
/// The left stick this frame (sendGameInput, first): the pads read; walking or running the way it
/// leans (Moves: the move and the cursor point sent), or at rest with the pad in use, facing the way
/// it last leaned (Holds: the facing and cursor point sent); None: the mouse's as ever.
enum class PadSteer : std::uint8_t { None, Holds, Moves };
PadSteer padSteer(App& app);
// (pad/osk_game.cpp: the pad's on-screen keyboard)
/// Whether the on-screen keyboard is up (it has the pad then).
bool oskOpen(const App& app);
/// Every event, from padEventFirst while the keyboard is up: a pad button's press is the
/// keyboard's (true: `event` is made nobody's), a real key or the input method's typing closes it.
bool oskEvent(App& app, SDL_Event& event, const std::optional<pad::PadEdge>& edge);
/// Each frame with a pad connected (padMenuFrame): opens it on an entry field the pad's A gave the
/// typing (the chat line, the console opened with the pad in use), closes it when that's gone, the
/// held D-pad and the left stick.
void oskFrame(App& app);
/// Drawn over everything but the pointer while it's up.
void drawOsk(App& app);
/// --pad-script's steps due `elapsedMs` in (after joining, or from start-up in the menus).
void runPadScript(App& app, std::uint64_t elapsedMs);
std::vector<App::ScriptedPad> parsePadScript(std::string_view script);
// (pad/pad_mode.cpp: the input mode, the pad's or the mouse and keyboard's, and the question)
/// The start-up's first screen: `start` (the movies and the legal screen, or the main menu) runs
/// once the player has said which to play with when a pad is connected (asked before anything
/// else), at once with none.
void padModeStart(App& app, std::function<void()> start);
/// Every event, after padEventFirst: the question's while it's up, a pad coming or going; in the
/// pad's mode the mouse's events dropped. True: taken (nothing else sees it).
bool padModeEvent(App& app, const SDL_Event& event);
/// Whether the pad's presses are heard in the mouse's mode now (the question is up, the Controller
/// screen waits for a button).
bool padModeHearsPad(const App& app);
/// Each frame (menus and game): the question shown once it's due and something may ask it.
void padModeFrame(App& app);
/// The question over everything (menus and game), while it's up.
void drawPadModeAsk(App& app);
/// Whether it's up (the mouse's pointer is drawn for it whatever the mode).
bool padModeAsking(const App& app);
/// The input mode: the pad's (the mouse's pointer never drawn, the mouse ignored) or the mouse and
/// keyboard's (the pad ignored). Not kept between runs.
void setInputMode(App& app, bool pad);

// shadow_setup.cpp
/// Dynamic shadows are wanted, with the HD images and animations or not: whether they can be on now, with the
/// masks there are. False: there are none, and the player is asked whether to make them.
bool shadowMasksReady(App& app, bool hdImages, bool hdAnimations);
/// They aren't: nothing to ask.
void shadowMasksNotWanted(App& app);
/// Each frame (menus and game), before anything of it is made (new masks drop every picture there is): the
/// question once something may ask it, and the work's progress and end.
void shadowSetupFrame(App& app);
/// Whether its box is up, drawn over everything.
bool shadowSetupAsking(const App& app);
/// And has the input, as in the menus. (Beside a game being played it takes only the clicks on it.)
bool shadowSetupHasInput(const App& app);
/// True: taken.
bool shadowSetupEvent(App& app, const SDL_Event& event);
void drawShadowSetup(App& app);

// test_drive.cpp
void pickupTest(App& app);
void fakeScreen(App& app, int which);
/// (noxcpp) --fake-match-stats: made-up players, teams and numbers in the game under way, its page up.
void fakeMatchStats(App& app);
SDL_Event keyEvent(SDL_Keycode key, SDL_Scancode scancode, bool down = true);
void pushKeyTap(SDL_Keycode key, SDL_Scancode scancode);
SDL_Event scriptedKey(const App::ScriptedMouse& m);
SDL_Event scriptedMouseEvent(const App::ScriptedMouse& m);
void runGameTests(App& app, bool inGame);

// frame.cpp
bool saveScreenshot(App& app);
void beginFrame(App& app);
void endFrame(App& app);
void present(App& app);
SDL_AppResult showMovie(App& app, bool shotReady);

// game_cursor.cpp
/// The cursor update's gate on its world part, as a pick::Situation (pick::worldSkipped's fields).
pick::Situation worldGate(App& app);
/// The hand a drawable or a useable map object (that first) gives, measured from us (cursorUpdate's
/// world part: pick::worldCursor); nullopt for the arrow. The cursor's pick's (chooseCursor) and
/// the pad's A's.
std::optional<CursorType> handCursor(App& app, std::optional<std::uint16_t> drawable, const MapView::Useable* useable);
void chooseCursor(App& app, bool inGame);
void drawCursor(App& app, CursorType type, float scale);

// editor_glue.cpp
bool gameInPanel(const App& app);
/// The map editor has the keyboard and mouse: its own panels, or a play-test in one of them that hasn't been given them.
bool editorHasInput(const App& app);
void openEditor(App& app, const std::string& map);
void editorMouse(App& app);
void playTestJump(App& app);
void capturePlayTest(App& app, bool on);
void playTestLayout(App& app);
void endPlayTest(App& app);
void playTestToEditor(App& app);
void showEditSessionSetup(App& app, bool closeOnCancel = false);
std::string hostEditSession(App& app, const editor::SessionSetup& setup, std::uint16_t port, bool listed);
void sessionToEditor(App& app);
void sessionToGame(App& app, bool moveToCamera = true, std::optional<std::pair<float, float>> at = std::nullopt);
void checkSession(App& app);
void updatePending(App& app);
void detachEditor(App& app);
void endEditorGame(App& app);
SDL_AppResult toMainMenu(App& app);
SDL_AppResult editorFrame(App& app);

} // namespace noxsdl

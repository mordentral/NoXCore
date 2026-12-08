// The front-end menus' screens and their window procedures (menus.hpp lists the screens and how
// they lead to one another); the XWIS chat lobby screen is in menus_wolchat.cpp.
#include "menus.hpp"

#include "campaign_line.hpp"
#include "character_labels.hpp"
#include "cinematics.hpp"
#include "client_level_gate.hpp"
#include "console.hpp"
#include "menu_rules.hpp"
#include "mode_ui.hpp"
#include "startup_black.hpp"
#include "text_fit.hpp"
#include "wol_screens.hpp"

#include "noxcore/client/mod_bars.hpp"
#include "noxcore/client/solo_menu.hpp"
#include "noxcore/client/spell_bars.hpp"
#include "noxcore/client/text_fields.hpp"
#include "noxcore/io/file.hpp"
#include "noxcore/lobby/extended.hpp"
#include "noxcore/modes/registry.hpp"
#include "noxcore/server/rules.hpp"
#include "noxcore/server/solo_save.hpp"
#include "noxcore/strings/l10n.hpp"
#include "noxcore/util/random.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <ctime>
#include <memory>
#include <random>
#include <string_view>

namespace noxsdl {

namespace st = nox::gui::status;

namespace {

// MainMenu.wnd
constexpr std::int32_t kMainTop = 110, kMainBottom = 120;
constexpr std::int32_t kSolo = 111, kMultiplay = 112, kSoloQuest = 131, kIntro = 121, kCredits = 122;
// ArnaMain.wnd
constexpr std::int32_t kOnlineTop = 410, kOnlineBottom = 420, kWestwoodOnline = 411, kNetwork = 421;
// (noxcpp) The Online screen's Replays (replay_list.hpp's; no game window file uses the id).
constexpr std::int32_t kReplaysButton = 4296;
// OptsBack.wnd
constexpr std::int32_t kOptions = 151, kBack = 152;
// wolapi.wnd
constexpr std::int32_t kLoginName = 1701, kLoginPassword = 1702, kLoginSave = 1703, kLoginSkip = 1705,
                       kLoginGo = 1706, kLoginList = 1708, kLoginSlider = 1709, kLoginUp = 1710, kLoginDown = 1711;
// noxworld.wnd
constexpr std::int32_t kWorldListPanel = 10033, kWorldGameList = 10037, kWorldMap = 10020, kWorldMapQuads = 10021,
                       kHost = 10002, kHostQuest = 10003, kList = 10004, kFilters = 10005, kRefresh = 10006,
                       kFind = 10007, kStatus = 10011, kWorldBack = 10010, kJoin = 10001;
// noxworld.wnd's description box (10033): its list, arrows and slider.
constexpr std::int32_t kInfoList = 10034, kInfoUp = 10035, kInfoDown = 10036, kInfoSlider = 10032;
// SelChar.wnd
constexpr std::int32_t kCharNew = 501, kCharLoad = 502, kCharDelete = 503, kCharUp = 504, kCharDown = 505,
                       kCharLabel = 509, kCharLists = 510, kCharKind = 511, kCharName = 512;
// (noxcpp) The network character screen's added windows (character_labels.hpp): the selected
// character's places, above the lists where the game's layout is empty; the switch, under the
// buttons. None of the game's window files use these ids.
constexpr std::int32_t kCharPlaces = 4291, kCharSwitch = 4292, kCharRestore = 4294; // (4294: menus_restore.cpp's)
// (noxcpp) The game list's window for the game controller's focus (padGameList).
constexpr std::int32_t kPadGameList = 4293;
constexpr SDL_Rect kCharPlacesRect{108, 92, 400, 14}, kCharSwitchRect{140, 399, 336, 15};
// dlg.wnd
constexpr std::int32_t kDlgOk = 4001, kDlgCancel = 4002, kDlgText = 4004, kDlgTitle = 4005, kDlgNo = 4006,
                       kDlgYes = 4007;
/// Class names, for "nox.str:%s"; also SelClass's descriptions.
constexpr const char* kClassNames[3] = {"Warrior", "Wizard", "Conjurer"};
/// Where the world map and the game list sit in noxworld.wnd: our list goes there.
constexpr SDL_Rect kListFrame{216, 27, 384, 424};
// SelClass.wnd: the portraits are warrior 601, wizard 602, conjurer 603 (class = id - 601).
constexpr std::int32_t kClassFirst = 601, kClassLast = 603, kClassText = 605, kClassAccept = 610;
// SelColor.wnd
constexpr std::int32_t kColorSkin = 720, kColorHair = 721, kColorMustache = 722, kColorGoatee = 723,
                       kColorBeard = 724, kColorPants = 725, kColorShirt1 = 726, kColorShirt2 = 727,
                       kColorShoes1 = 728, kColorShoes2 = 729;
constexpr std::int32_t kHairLabel = 711, kMustacheLabel = 712, kGoateeLabel = 713, kBeardLabel = 714;
constexpr std::int32_t kToggleFirst = 731, kToggleLast = 734; // switch 711-714 (id - 20)
constexpr std::int32_t kPreview = 740, kPicker = 760, kSwatchFirst = 761, kSwatchLast = 792, kNameEntry = 751,
                       kColorAccept = 799;

/// The palettes' fixed tables: hair (1) and skin (2). Table 0, the clothes, is
/// modifier.bin's UserColor1-32.
constexpr std::array<std::array<std::uint8_t, 3>, 32> kHairColors{{
    {0xf3, 0xb7, 0x9f}, {0xc7, 0x84, 0x3a}, {0xff, 0xaa, 0x56}, {0x92, 0x79, 0x6a}, {0xff, 0xfb, 0xba},
    {0xf7, 0x44, 0x44}, {0x3f, 0xbb, 0xef}, {0xc4, 0xc2, 0xb1}, {0xfd, 0xf6, 0x66}, {0x73, 0x4d, 0x22},
    {0xe5, 0x79, 0x19}, {0x52, 0x44, 0x3c}, {0xeb, 0xe5, 0x89}, {0x93, 0x00, 0x00}, {0x00, 0x25, 0x44},
    {0xd6, 0xd6, 0xd6}, {0x95, 0x6c, 0x2b}, {0x34, 0x19, 0x00}, {0x96, 0x37, 0x00}, {0x09, 0x00, 0x0c},
    {0x96, 0x92, 0x51}, {0x83, 0x68, 0xb3}, {0x79, 0xa5, 0x42}, {0x75, 0x75, 0x75}, {0x64, 0x82, 0x7d},
    {0x38, 0x30, 0x28}, {0x6c, 0x51, 0x3a}, {0x34, 0x28, 0x27}, {0x8f, 0x8e, 0x7c}, {0x38, 0x1d, 0x68},
    {0x0f, 0x58, 0x00}, {0x57, 0x35, 0x35},
}};
constexpr std::array<std::array<std::uint8_t, 3>, 32> kSkinColors{{
    {0xe9, 0xde, 0xcd}, {0xde, 0xb6, 0xa8}, {0xda, 0x9a, 0x6e}, {0xec, 0xca, 0xb2}, {0x9a, 0x83, 0x69},
    {0x75, 0x5f, 0x4a}, {0xef, 0xe9, 0xc1}, {0xe4, 0xe4, 0xc1}, {0xcb, 0xb9, 0x9c}, {0xc8, 0xa4, 0x6e},
    {0xa9, 0x83, 0x4f}, {0xf3, 0x9e, 0x77}, {0x73, 0x4d, 0x22}, {0x5b, 0x37, 0x14}, {0xf9, 0xcd, 0x8a},
    {0xf0, 0xeb, 0xab}, {0x86, 0x8f, 0x9a}, {0x87, 0x66, 0x43}, {0x73, 0x50, 0x2e}, {0xa5, 0x5d, 0x46},
    {0x63, 0x41, 0x25}, {0x53, 0x34, 0x1d}, {0xa8, 0x7f, 0x54}, {0xab, 0xa0, 0x60}, {0x8d, 0x88, 0x76},
    {0x7f, 0x74, 0x52}, {0x60, 0x54, 0x33}, {0xa2, 0x81, 0x64}, {0x4e, 0x40, 0x2e}, {0x41, 0x32, 0x2d},
    {0xab, 0x9e, 0x74}, {0xaf, 0x74, 0x83},
}};

/// A colour button's data word: palette table in the low half, index in the high half.
constexpr std::uint32_t colorData(std::uint32_t table, std::uint32_t index)
{
    return (index << 16) | table;
}

/// The name check before saving: leading spaces go, the first character becomes '-'
/// if a file name can't have it, trailing spaces go. False if nothing but spaces was typed.
bool cleanName(std::u16string& name)
{
    const auto space = [](char16_t c) { return c == u' ' || (c >= u'\t' && c <= u'\r') || c == 0x3000; };
    const auto first = std::find_if_not(name.begin(), name.end(), space);
    if (first == name.end()) {
        return false;
    }
    name.erase(name.begin(), first);
    if (std::u16string_view(u"*?<>\\/:\"|").find(name.front()) != std::u16string_view::npos) {
        name.front() = u'-';
    }
    while (!name.empty() && space(name.back())) {
        name.pop_back();
    }
    return true;
}

} // namespace

Menus::Menus(gui::Resources res, std::filesystem::path gameDir, BrowserScreen& browser,
             nox::client::PlayerProfile profile, const nox::things::ModifierDb& modifiers, Callbacks callbacks)
    : gui_(std::move(res)), windowDir_(gameDir / "window"), gameDir_(gameDir), saveDir_(gameDir / "Save"),
      saveRoot_(gameDir), profile_(std::move(profile)), browser_(browser), callbacks_(std::move(callbacks)),
      modifiers_(modifiers)
{
    // wndLoadMainBG: the background and the Options / Back bar stay loaded; the shell is
    // up (its windows' text large).
    gui::setShellUp(true);
    background_ = gui_.load(windowDir_ / "MainBG.wnd", nullptr);
    if (gui::Window* loading = background_->find(99)) {
        loading->show(false); // "Loading..." is only for loading a game
    }
    // Its draw function: the background, then the eyes' lids.
    background_->draw = [this](gui::Window& w, gui::Painter& p) { drawBackground(w, p); };
    optsBack_ = gui_.load(windowDir_ / "OptsBack.wnd",
                          [this](gui::Window&, int message, gui::Window& from) {
                              return shellSound(message) && message == gui::Clicked && onOptsBack(from);
                          });
    optsBack_->navApart = true; // ((noxcpp) the pad goes to the bar once a screen has nothing more that way)
    // The game list's R / F5 as its Refresh button.
    browser_.setRefreshHandler([this](std::uint64_t nowMs) {
        nowMs_ = nowMs;
        refreshGames();
    });
}

Menus::~Menus() = default;

bool Menus::shellSound(int message) const
{
    // The shell screens' procedures (windowMainMenuProc...): ShellSelect as the
    // pointer comes onto a button, ShellClick as one is clicked.
    if (message == gui::Hover) {
        gui_.resources().sound(0x398);
    } else if (message == gui::Clicked) {
        gui_.resources().sound(0x399);
    }
    return true;
}

void Menus::wip(gui::Window* top, std::int32_t id)
{
    // Not hooked up yet: off, and marked.
    if (gui::Window* w = top ? top->find(id) : nullptr) {
        enable(top, id, false);
        w->text += NOX_TR("menus.common.wip_suffix", " - WIP");
    }
}

gui::Window* Menus::loadWolScreen(const char* file, gui::Proc proc)
{
    // The Westwood Online screens' large text at kLargeScale of its size (wol_screens.hpp).
    gui::Window* top = gui_.load(windowDir_ / file, std::move(proc));
    gui::scaleLargeFont(*top, wol_screens::kLargeScale);
    return top;
}

int Menus::loginLinesShown()
{
    // As many as the list's box holds at its font's line.
    const gui::Window* list = screen_ ? screen_->find(kLoginList) : nullptr;
    if (!list) {
        return 1;
    }
    return wol_screens::linesShown(list->rect.h, !list->text.empty(), gui::fontLine(*list), gui::listLineHeight(*list));
}

void Menus::reset()
{
    closeDialog();
    if (screen_) {
        gui_.destroy(screen_);
        screen_ = nullptr;
    }
    if (picker_) {
        gui_.destroy(picker_);
        picker_ = nullptr;
    }
    slides_.clear();
    deferred_.clear();
    leaving_ = false;
    credits_.reset();
    kept_.clear();
}

void Menus::showMainMenu()
{
    nowMs_ = SDL_GetTicks(); // (the clock stood still through a game)
    startUpBlack_ = false;   // ((noxcpp) the start-up's black over by now: the legal screen's end)
    reset();
    showLoading(false);
    stack_.clear();
    enter(State::MainMenu);
}

void Menus::showGameBrowser()
{
    // Back from a game the list is fetched again, from now: the menus' clock stood still through
    // the game, and a refresh from then had timed out before it began.
    nowMs_ = SDL_GetTicks();
    reset();
    stack_ = {State::MainMenu, State::Online};
    if (wolMode_ && wolLogin_ && !skippedLogin_) {
        // Out of the chat: logged in again (the connection was let go for the game), its Back the
        // chat's.
        stack_.push_back(State::Login);
        stack_.push_back(State::Chat);
        if (!wol_) {
            wol_.emplace(wolLogin_->nick, wolLogin_->password, static_cast<std::uint32_t>(nowMs_));
        }
    }
    enter(State::Browser);
}

void Menus::showJoinWait(std::function<void()> onCancel)
{
    // The character screen gone, the game list back under the dialog (the join from SelChar's Load
    // or SelColor's Accept destroys their screens: the world window is what shows), not fetched
    // again; logged off WOL for the join, it isn't logged in again till the list comes back
    // (showGameBrowser).
    nowMs_ = SDL_GetTicks();
    reset();
    stack_ = {State::MainMenu, State::Online};
    if (wolMode_ && wolLogin_ && !skippedLogin_) {
        stack_.push_back(State::Login);
        stack_.push_back(State::Chat);
    }
    keepList_ = true;
    enter(State::Browser);
    joinCancel_ = std::move(onCancel);
    joinWaitUp_ = true;
    joinWords_ = {};
    joinWaitWords({"", "Noxworld.c:AttemptingConn", 2}); // (Gui_Dialog_Create's 0x22: Cancel)
}

void Menus::joinWaitWords(const join_wait::Words& words)
{
    if (!joinWaitUp_ || words == joinWords_) {
        return;
    }
    joinWords_ = words;
    dialog(words.title.empty() ? std::string() : gui_.text(words.title), gui_.text(words.text), words.buttons, {},
           [this] { cancelJoinWait(); });
    if (words.buttons & 2) {
        dialogEscape_ = [this] {
            closeDialog();
            cancelJoinWait();
        };
    } else {
        dialogEscape_ = [] {}; // (no buttons: Escape does nothing)
    }
}

void Menus::cancelJoinWait()
{
    // The dialog's Cancel (windowMultiplayerSub's 0xFA2): the join dropped, the game list again.
    if (!joinWaitUp_) {
        return;
    }
    joinWaitUp_ = false;
    joinWords_ = {};
    if (auto cancel = std::exchange(joinCancel_, {})) {
        cancel();
    }
    showGameBrowser();
}

void Menus::joinWaitFailed(const join_wait::Words& words)
{
    // The lobby's error (the join's state 2): the dialog's words turned to why, its OK; OK (state
    // 1's 0xFA1) goes back to the game list, fetched again.
    joinWaitUp_ = false;
    joinCancel_ = {};
    joinWords_ = words;
    dialog(words.title.empty() ? std::string() : gui_.text(words.title), gui_.text(words.text), words.buttons | 1,
           [this] { showGameBrowser(); });
    dialogEscape_ = [this] {
        closeDialog();
        showGameBrowser();
    };
}

void Menus::endJoinWait()
{
    if (joinWaitUp_) {
        joinWaitUp_ = false;
        joinCancel_ = {};
        joinWords_ = {};
        closeDialog();
    }
}

void Menus::notice(const std::string& titleId, const std::string& textId)
{
    dialog(gui_.text(titleId), gui_.text(textId), 0x21, {});
}

void Menus::askJoinPassword(const std::string& host, const nox::client::PlayerProfile& profile, bool wrong)
{
    // The client's lobby wait on PASSWORD_REQUIRED: Gui_Dialog_Create's title noxworld.c:Password,
    // its text PasswordRequired, 7 (OK, Cancel, the entry), OK on only with the entry not empty;
    // its OK sends SERVER_PASSWORD. (noxsdl's join gives up at the request and is made again
    // here with the password; a refused one, the dialog again with the game's ErrWrongPassword.)
    if (host.empty() || host.front() == '@') {
        return; // (our own game: never asked)
    }
    pendingHost_ = host;
    constexpr std::int32_t kDlgEntry = 4003; // (dlg.wnd's short entry: Gui_Dialog_Create's 4)
    closeDialog();
    dialog_ = gui_.load(windowDir_ / "dlg.wnd", [this, profile](gui::Window&, int message, gui::Window& from) {
        const bool ok = (message == gui::Clicked && from.id == kDlgOk) || (message == gui::EntryEntered && from.id == kDlgEntry);
        const bool cancel = message == gui::Clicked && from.id == kDlgCancel;
        if (!ok && !cancel) {
            return false;
        }
        const gui::Window* entry = dialog_ ? dialog_->find(kDlgEntry) : nullptr;
        const std::string typed = entry ? nox::strings::toUtf8(entry->entry) : std::string();
        if (ok && typed.empty()) {
            return true; // (OK only with something typed)
        }
        gui_.resources().sound(0x399);
        deferred_.push_back([this, ok, typed, profile] {
            closeDialog();
            if (ok) {
                nox::client::PlayerProfile joining = profile;
                joining.password = typed;
                join(joining);
            }
        });
        return true;
    });
    gui::centreOnScreen(*dialog_);
    dialog_->status |= st::Above;
    if (gui::Window* t = dialog_->find(kDlgTitle)) {
        t->text = gui_.text("Noxworld.c:Password");
    }
    if (gui::Window* t = dialog_->find(kDlgText)) {
        t->text = gui_.text(wrong ? "Noxworld.c:ErrWrongPassword" : "Noxworld.c:PasswordRequired");
    }
    for (const auto id : {kDlgOk, kDlgCancel, kDlgEntry}) {
        if (gui::Window* w = dialog_->find(id)) {
            w->show(true);
        }
    }
    gui_.setModal(dialog_);
    gui_.setFocus(dialog_->find(kDlgEntry));
    gui_.setNavDefault(dialog_->find(kDlgEntry)); // ((noxcpp) the pad starts on the field: A types)
}

void Menus::tooOldNotice()
{
    // (kClientTooOldNotice stays English: the server sends it to stock clients too.)
    dialog(gui_.text("Noxworld.c:Notification"), NOX_TR("menus.dialog.client_too_old", "Your NoX Core is too out of date for this game."), 0x21, {});
}

void Menus::memoryTricksNotice(const std::string& map)
{
    // (The server's own words, script::memoryTricksNotice, are English: it tells stock clients too.)
    dialog(gui_.text("Noxworld.c:Notification"),
           nox::l10n::format(NOX_TR("script.memory_tricks",
                                    "{map} uses memory tricks of the original game that NoX Core does not run. Look for a NoX Core version of it."),
                             {{"map", map}}),
           0x21, {});
}

void Menus::enable(gui::Window* top, std::int32_t id, bool on)
{
    if (gui::Window* w = top ? top->find(id) : nullptr) {
        if (on) {
            w->status |= st::Enabled;
        } else {
            w->status &= ~st::Enabled;
            w->state = 0;
        }
    }
}

void Menus::setBackText(const char* id)
{
    // OptsBack's button reads "Quit" on the main menu, "Back" elsewhere.
    if (gui::Window* b = optsBack_->find(kBack)) {
        b->text = gui_.text(id);
    }
}

// Pushes screen `s` on the menu stack and builds it: its .wnd loaded, its slide-in started,
// its lists and buttons filled. Usually run from leave()'s callback, once the old screen is gone.
void Menus::enter(State s)
{
    stack_.push_back(s);
    slides_.clear();
    leaving_ = false;
    // The bar: Back's text ("Quit" on the main menu: game_showMainMenu), Options greyed on
    // Options (game_showOptions) and on again after it.
    const OptsBackLook look = optsBackLook(static_cast<int>(s));
    setBackText(look.backText);
    enable(optsBack_, kOptions, look.optionsOn);
    const auto slide = [&](std::int32_t id, SDL_Point from, SDL_Point in, SDL_Point out) {
        if (gui::Window* w = screen_->find(id)) {
            slides_.push_back(gui_.slideIn(w, from, in, out));
        }
    };
    switch (s) {
    case State::MainMenu: {
        // game_showMainMenu: the top half from 270 above, the bottom half from 510 down.
        screen_ = gui_.load(windowDir_ / "MainMenu.wnd", [this](gui::Window&, int message, gui::Window& from) {
            return shellSound(message) && message == gui::Clicked && onMainMenu(from);
        });
        slide(kMainTop, {0, -270}, {0, 20}, {0, -40});
        slide(kMainBottom, {0, 510}, {0, -20}, {0, 40});
        if (gui::Window* modes = screen_->find(kSoloQuest)) {
            // (noxcpp: Solo Quest's button opens Game Modes, soloModes; the .wnd's own font,
            // only its GeneralPrint:SoloQuest text replaced. No main-menu button has a tooltip.)
            modes->text = NOX_TR("menus.main.game_modes", "Game Modes");
        }
        optsBack_->show(true);
        break;
    }
    case State::Options:
        // game_showOptions: no screen of the menus' own; the Options window slides in from 480
        // above over the background, the bar's Back reads "Back" and its Options is greyed.
        optsBack_->show(true);
        if (callbacks_.options) {
            callbacks_.options();
        }
        break;
    case State::Online: {
        // The Online screen: from 240 above and 480 down. (noxcpp: "Replays" in the bottom half,
        // under Network: menus_replays.cpp.)
        nox::gui::WindowDef def = nox::gui::loadWindowFile(windowDir_ / "ArnaMain.wnd");
        addReplaysButton(def);
        screen_ = gui_.load(def, [this](gui::Window&, int message, gui::Window& from) {
            return shellSound(message) && message == gui::Clicked && onOnline(from);
        });
        drawReplaysButton();
        slide(kOnlineTop, {0, -240}, {0, 20}, {0, -40});
        slide(kOnlineBottom, {0, 480}, {0, -20}, {0, 40});
        optsBack_->show(true);
        break;
    }
    case State::SelChar: {
        // game_showSelChar: from 440 above; the three lists move together. (noxcpp: a mod's
        // campaign named between the heading and the lists: campaign_line.hpp.)
        nox::gui::WindowDef def = nox::gui::loadWindowFile(windowDir_ / "SelChar.wnd");
        const std::string campaign = solo_ ? soloCampaignTitle() : std::string();
        // (In the strip the places use: a solo screen has no places.)
        addCampaignLine(def, campaign, kCharPlacesRect.x, kCharPlacesRect.y, kCharPlacesRect.w, kCharPlacesRect.h);
        if (!solo_) {
            // (noxcpp: where the selected character was last played, above the lists; under the
            // buttons, when the game is a mode's, the switch between every character and that
            // mode's alone: character_labels.hpp. With no notes and no mode, nothing shows.)
            const auto add = [&def](std::int32_t id, const SDL_Rect& r, bool clickable) {
                addUserWindow(def, id, r.x, r.y, r.w, r.h, clickable);
            };
            add(kCharPlaces, kCharPlacesRect, false);
            if (charTarget_.any) {
                add(kCharSwitch, kCharSwitchRect, true);
            }
        }
        addRestoreButton(def, !solo_ && charTarget_.any); // (noxcpp: the save's copies: menus_restore.cpp)
        screen_ = gui_.load(def, [this](gui::Window&, int message, gui::Window& from) {
            if (message == gui::PadScrolled) {
                // (noxcpp) The game controller scrolled the lists' line into view: the three together.
                for (const auto id : {kCharLists, kCharKind, kCharName}) {
                    if (gui::Window* l = screen_->find(id)) {
                        l->scroll = from.scroll;
                    }
                }
                return true;
            }
            return shellSound(message) && message == gui::Clicked && onSelChar(from);
        });
        drawCampaignLine(screen_, campaign);
        if (!solo_) {
            drawCharacterExtras();
        }
        drawRestoreButton();
        slides_.push_back(gui_.slideIn(screen_, {0, -440}, {0, 20}, {0, -40}));
        if (gui::Window* lists = screen_->find(kCharLists)) {
            lists->proc = screen_->proc; // wndSetProc: the lists' clicks reach the screen
            // (noxcpp) The game controller goes to the three lists as one (the first, round them;
            // it takes no click itself).
            lists->nav = gui::Window::Nav::On;
            for (const auto id : {kCharKind, kCharName}) {
                if (gui::Window* l = lists->find(id)) {
                    l->nav = gui::Window::Nav::Off;
                }
            }
        }
        if (gui::Window* label = screen_->find(kCharLabel)) {
            label->text = gui_.text(solo_ ? "LoadLabel" : "LoadCharLabel", "SelChar.c");
        }
        if (solo_) {
            // (game_showSelChar under game flag 0x800: the arrows hidden.)
            for (const auto id : {kCharUp, kCharDown}) {
                if (gui::Window* w = screen_->find(id)) {
                    w->show(false);
                }
            }
        }
        optsBack_->show(true);
        enable(screen_, kCharNew, true); // (findAutosaves's start)
        if (solo_) {
            fillSoloList();
        } else {
            loadCharacters();
            fillCharacterList();
        }
        // Back from Options (or the restore screen): the character picked as it was (the game's picks
        // the first again).
        if (const auto kept = kept_.take<optionstrip::SelCharKept>()) {
            for (const auto& k : kept->lists) {
                if (gui::Window* list = screen_->find(k.id)) {
                    const int lines = static_cast<int>(list->lines.size());
                    list->selectedLine = k.line < lines ? k.line : list->selectedLine;
                    list->scroll = std::clamp(k.scroll, 0, std::max(lines - 1, 0));
                }
            }
        }
        break;
    }
    case State::SelClass: {
        // game_showSelClass: from 460 above. The portraits not picked are darkened. (noxcpp: a
        // mod's campaign named above the portraits: campaign_line.hpp.)
        nox::gui::WindowDef def = nox::gui::loadWindowFile(windowDir_ / "SelClass.wnd");
        const std::string campaign = solo_ ? soloCampaignTitle() : std::string();
        addCampaignLine(def, campaign, 99, 1, 442, 12);
        screen_ = gui_.load(def, [this](gui::Window&, int message, gui::Window& from) {
            return shellSound(message) && onSelClass(message, from);
        });
        drawCampaignLine(screen_, campaign);
        slides_.push_back(gui_.slideIn(screen_, {0, -460}, {0, 20}, {0, -40}));
        chosenClass_ = -1;
        for (std::int32_t id = kClassFirst; id <= kClassLast; ++id) {
            if (gui::Window* w = screen_->find(id)) {
                // (noxcpp: a class a mod's campaign doesn't offer darker still, and off below:
                // campaign_text.hpp's classPortraitShade. Every class offered otherwise.)
                w->draw = [this, offered = classOffered(id - kClassFirst)](gui::Window& self, gui::Painter& p) {
                    if (const std::uint8_t shade = classPortraitShade(self.id == chosenClass_, offered); shade != 0) {
                        const SDL_Point pos = self.screenPos();
                        p.fillAlpha(pos.x, pos.y, self.rect.w, self.rect.h, {0, 0, 0, shade});
                    }
                };
            }
        }
        // Back from Options: the class picked as it was (the game's has none picked again).
        if (const auto kept = kept_.take<optionstrip::SelClassKept>(); kept && kept->chosen >= 0 && classOffered(kept->chosen - kClassFirst)) {
            pickClass(kept->chosen);
        }
        // (noxcpp) A mod's campaign is played as its classes alone: the others' portraits off (darker
        // than a class not picked, above, and never picked), and its one class picked when it has one.
        if (soloCampaignInfo()) {
            int offered = 0;
            std::int32_t only = -1;
            for (std::int32_t id = kClassFirst; id <= kClassLast; ++id) {
                if (classOffered(id - kClassFirst)) {
                    ++offered;
                    only = id;
                } else {
                    enable(screen_, id, false);
                }
            }
            if (offered == 1 && chosenClass_ < 0) {
                pickClass(only);
            }
        }
        // (noxcpp) The game controller starts on the class picked, else the first offered (its
        // focus points as the mouse does: the class it's on is picked).
        std::int32_t start = chosenClass_;
        for (std::int32_t id = kClassFirst; start < 0 && id <= kClassLast; ++id) {
            if (classOffered(id - kClassFirst)) {
                start = id;
            }
        }
        gui_.setNavDefault(start >= 0 ? screen_->find(start) : nullptr);
        optsBack_->show(true);
        break;
    }
    case State::SelColor:
        // game_showSelColor: from 440 above.
        screen_ = gui_.load(windowDir_ / "SelColor.wnd", [this](gui::Window&, int message, gui::Window& from) {
            return shellSound(message) && message == gui::Clicked && onSelColor(from);
        });
        slides_.push_back(gui_.slideIn(screen_, {0, -440}, {0, 20}, {0, -40}));
        setupSelColor();
        optsBack_->show(true);
        break;
    case State::Login:
        // The login: from 480 above, its large text smaller (wol_screens.hpp).
        screen_ = loadWolScreen("wolapi.wnd", [this](gui::Window&, int message, gui::Window& from) {
            return onLogin(message, from);
        });
        slides_.push_back(gui_.slideIn(screen_, {0, -480}, {0, 20}, {0, -40}));
        optsBack_->show(true);
        setupLogin();
        // Back from Options: the fields as they were left, not the saved login filled in again.
        if (const auto kept = kept_.take<optionstrip::LoginKept>()) {
            selectLogin(kept->slot);
            if (gui::Window* name = screen_->find(kLoginName)) {
                name->entry = kept->name;
            }
            if (gui::Window* password = screen_->find(kLoginPassword)) {
                password->entry = kept->password;
            }
            if (gui::Window* save = screen_->find(kLoginSave)) {
                save->state = kept->save ? save->state | gui::kPressed : save->state & ~gui::kPressed;
            }
            scrollLogins(kept->scroll);
        }
        break;
    case State::Browser: {
        // game_showGameSel: the whole screen from 480 above. It has its own Back. (noxcpp: a window
        // over our game list for the game controller's focus, taking no click: padGameList.)
        nox::gui::WindowDef def = nox::gui::loadWindowFile(windowDir_ / "noxworld.wnd");
        addUserWindow(def, kPadGameList, kListFrame.x, kListFrame.y, kListFrame.w, kListFrame.h, true);
        def.children.back().status |= st::NoInput;
        screen_ = gui_.load(def, [this](gui::Window&, int message, gui::Window& from) {
            // Its procedure (windowMultiplayerSub) clicks with ButtonPress (but for 10035 / 10036 / 10043 /
            // 10044) and makes no sound on pointing.
            if (message == gui::SliderChanged && from.id == kInfoSlider) {
                // The description box's slider (its maximum at the top).
                if (gui::Window* list = screen_->find(kInfoList)) {
                    if (const auto* sl = std::get_if<nox::gui::SliderData>(&from.data)) {
                        const int most = std::max(0, static_cast<int>(list->lines.size()) - std::max(1, list->rect.h / 11));
                        list->scroll = gui::scrollFromSlider(*sl, from.sliderValue, most);
                    }
                }
                return true;
            }
            if (message == gui::PadScrolled && from.id == kInfoList) {
                scrollGameInfo(from.scroll); // ((noxcpp) the pad scrolled the description: its slider with it)
                return true;
            }
            if (message != gui::Clicked) {
                return false;
            }
            if (from.id != 10035 && from.id != 10036 && from.id != 10043 && from.id != 10044) {
                gui_.resources().sound(0x2FE);
            }
            return onBrowser(from);
        });
        slides_.push_back(gui_.slideIn(screen_, {0, -480}, {0, 20}, {0, -40}));
        optsBack_->show(false);
        for (const auto id : {kWorldListPanel, kWorldGameList, kWorldMap, kWorldMapQuads}) {
            if (gui::Window* w = screen_->find(id)) {
                w->show(false);
            }
        }
        for (std::int32_t id = 10047; id <= 10051; ++id) { // the game list's column buttons
            if (gui::Window* w = screen_->find(id)) {
                w->show(false);
            }
        }
        wip(screen_, kFilters);
        if (auto* button = screen_->find(kFind)) {
            button->text = NOX_TR("menus.servers.add_remove", "Add/Remove");
            button->show(true);
            button->tooltip = NOX_TR("menus.servers.add_remove_tip", "Add or remove saved server addresses");
            gui::setEnabled(button, true);
        }
        if (gui::Window* list = screen_->find(kList)) {
            list->state |= gui::kPressed; // showing the list
        }
        if (gui::Window* status = screen_->find(kStatus)) {
            status->text = gui_.text("Noxworld.c:JoinServer"); // game_showGameSel, the network (LAN) version's prompt
        }
        if (gui::Window* hostQuest = screen_->find(kHostQuest)) {
            hostQuest->text = NOX_TR("menus.servers.host_custom", "Host Custom"); // (noxcpp: a quest or a NoX Core mode, chosen on its click)
        }
        // The screen draws its background, then our game list in the map's frame.
        screen_->draw = [this](gui::Window& w, gui::Painter& p) {
            const SDL_Point pos = w.screenPos();
            p.image(w.backgroundImage, pos.x + w.imageOffset.x, pos.y + w.imageOffset.y);
            browser_.drawFramed(p.renderer(),
                                p.toOutput(pos.x + kListFrame.x, pos.y + kListFrame.y, kListFrame.w, kListFrame.h),
                                p.pixelSize(false));
        };
        if (gui::Window* list = screen_->find(kPadGameList)) {
            padGameList(*list);
        }
        if (gui::Window* info = screen_->find(kInfoList)) {
            // (noxcpp) The description is read, not chosen: the pad scrolls it (up / down past Join,
            // the right stick), so its arrows aren't stops.
            info->navText = true;
            for (const std::int32_t id : {kInfoUp, kInfoDown}) {
                if (gui::Window* w = screen_->find(id)) {
                    w->nav = gui::Window::Nav::Off;
                }
            }
        }
        if (!std::exchange(keepList_, false)) { // (the join's wait: the list as it was)
            refreshGames();
        }
        break;
    }
    case State::Chat:
        setupChat(); // (menus_wolchat.cpp)
        break;
    case State::Restore:
        enterRestore(); // (noxcpp: menus_restore.cpp)
        break;
    case State::Replays:
        enterReplays(); // (noxcpp: menus_replays.cpp)
        break;
    }
}

void Menus::leave(std::function<void()> next)
{
    if (leaving_) {
        return;
    }
    closeGameInfo(); // (the game list's description box with it)
    leaving_ = true;
    // Every slide goes back out; the last one to finish tears the screen down.
    auto remaining = std::make_shared<std::size_t>(slides_.size());
    auto finish = [this, next = std::move(next)] {
        deferred_.push_back([this, next] {
            gui_.destroy(screen_);
            screen_ = nullptr;
            if (picker_) {
                gui_.destroy(picker_);
                picker_ = nullptr;
            }
            slides_.clear();
            next();
        });
    };
    if (slides_.empty()) {
        finish();
        return;
    }
    for (gui::Slide* s : slides_) {
        gui_.slideOut(s, [remaining, finish] {
            if (--*remaining == 0) {
                finish();
            }
        });
    }
}

void Menus::back()
{
    if (stack_.size() <= 1) {
        // The main menu's Quit (and Escape there) asks first (ReallyQuit with
        // Yes / No, ShellClick).
        gui_.resources().sound(0x399);
        dialog(gui_.text("GUIQuit.c:ReallyQuitTitle"), gui_.text("GUIQuit.c:ReallyQuitMessage"), 8 | 0x10, [this] {
            if (callbacks_.quit) {
                callbacks_.quit();
            }
        });
        return;
    }
    if (stack_.back() == State::Options) {
        // Options' Back: the window slides out (saving nox.cfg), then the screen it came from
        // returns (optionsClosed, called by the window as it goes).
        if (!callbacks_.closeOptions || !callbacks_.closeOptions()) {
            optionsClosed();
        }
        return;
    }
    if (stack_.back() == State::Restore && restoreReturn_) {
        kept_.keep(*std::exchange(restoreReturn_, std::nullopt)); // (the character screen as it was left)
    }
    if (stack_.back() == State::Chat) {
        // The chat's Back and Escape (the chat window's 0x772): logged off (state 9's
        // RequestLogout), back to the login.
        logOffWol();
    }
    leave([this] { returnToPrevious(); });
}

void Menus::returnToPrevious()
{
    enter(optionstrip::dropToPrevious(stack_)); // (enter pushes it again)
}

bool Menus::onMainMenu(gui::Window& from)
{
    // windowMainMenuProc.
    if (from.id == kSolo) {
        onSolo();
        return true;
    }
    if (from.id == kMultiplay) {
        chooseMultiplay();
        leave([this] { enter(State::Online); });
        return true;
    }
    if (from.id == kSoloQuest) {
        soloModes(); // (noxcpp's Game Modes list; its Quest is onSoloQuest, the stock flow)
        return true;
    }
    if (from.id == kIntro) {
        // 0x79: with movies\Intro.vqa there, the menu slides out, then
        // client_drawGeneralCallback plays it (any key or click stops it) and
        // game_switchStates brings the main menu back; without it, only the click.
        if (callbacks_.intro && callbacks_.introAvailable && callbacks_.introAvailable()) {
            leave([this] { callbacks_.intro([this] { showMainMenu(); }); });
        }
        return true;
    }
    if (from.id == kCredits) {
        onCredits();
        return true;
    }
    return false;
}

void Menus::chooseMultiplay()
{
    // windowMainMenuProc's 0x70: game flag 0x800 off; setQuest(0), the quest mark 0.
    solo_ = false;
    soloScreensMode_.clear();
    questGame_ = false;
}

void Menus::onCredits()
{
    // windowMainMenuProc's 0x7A (ShellClick heard): the briefing window made (the full screen
    // black, Briefing.wnd centred in it) and the credits shown in it as the ending's are
    // (Gui_Brief_ShowLockScreen(0xFF, 1, 0)); then the main menu and its background hidden behind
    // it, not slid out (they come back as they were at the credits' end), and the button's lit
    // state cleared. (The briefing's load also loads a "CreditsImage" that nothing shows: the
    // credits set the window's picture to none.)
    if (credits_) {
        return;
    }
    credits_ = std::make_unique<Cinematics>(gui_.resources(), gameDir_, audio_, Cinematics::Hooks{});
    credits_->showCredits();
    if (gui::Window* button = screen_ ? screen_->find(kCredits) : nullptr) {
        button->state &= ~gui::kLit;
    }
}

bool Menus::creditsUp() const
{
    return credits_ && credits_->screenUp();
}

void Menus::onSolo()
{
    // windowMainMenuProc's 0x6F: the solo maps there (checkHasSoloMaps: maps\con01a\con01a.map)
    // and the game's CD (ours is always the whole game's), else
    // "caution" (OK, closed by itself: 0x21). Then game flag 0x800 (0x2000 and 0x10000 off, not a
    // quest: setQuest and the other quest flags all 0), and with a
    // saved game (client_countSaveFiles) the character screen, else the class
    // screen's new character.
    if (!nox::client::solo_menu::hasSoloMaps(gameDir_)) {
        dialog(gui_.text("mainmenu.c:solo"), gui_.text("mainmenu.c:caution"), 0x21, {});
        if (dialog_) {
            gui::setDialogFonts(*dialog_, true); // (as the exe sets them, with 1)
        }
        return;
    }
    solo_ = true;
    soloScreensMode_.clear();
    questGame_ = false;
    // (noxcpp: with no saved game but copies of one, the load list too: its Restore backup...)
    viaSelChar_ = nox::client::solo_menu::countSaveFiles(saveRoot_) != 0 || nox::player::save_backups::anyGameCopies(saveRoot_ / "Save");
    const State next = viaSelChar_ ? State::SelChar : State::SelClass;
    leave([this, next] { enter(next); });
}

void Menus::onSoloScreensMode(const std::string& modeId, bool local)
{
    // noxcpp's Host Custom > a campaign mode (a mode started through the solo screens): the solo
    // game's screens on the mode's own saves (its Save\ folder: modeSaveRoot), the class screen choosing
    // the campaign's chain and the character screen its saved campaign; the game hosted for others
    // to join (callbacks_.soloScreensMode). Game Modes' (a campaign's own row): the same, the game
    // local and unlisted.
    soloScreensLocal_ = local;
    if (!nox::client::solo_menu::hasSoloMaps(gameDir_)) {
        dialog(gui_.text("mainmenu.c:solo"), gui_.text("mainmenu.c:caution"), 0x21, {});
        if (dialog_) {
            gui::setDialogFonts(*dialog_, true);
        }
        return;
    }
    solo_ = true;
    soloScreensMode_ = modeId;
    questGame_ = false;
    viaSelChar_ = nox::client::solo_menu::countSaveFiles(soloRoot()) != 0 ||
                  nox::player::save_backups::anyGameCopies(soloRoot() / "Save"); // (noxcpp: as onSolo's)
    const State next = viaSelChar_ ? State::SelChar : State::SelClass;
    leave([this, next] { enter(next); });
}

std::filesystem::path Menus::soloRoot() const
{
    return soloScreensMode_.empty() ? saveRoot_ : modeSaveRoot(saveRoot_, soloScreensMode_, soloCampaign());
}

std::string Menus::soloCampaign() const
{
    if (soloScreensMode_.empty()) {
        return {};
    }
    const auto c = nox::modes::option(pendingModeOptions_, "campaign");
    return c ? std::string(*c) : std::string();
}

std::string Menus::soloCampaignTitle() const
{
    const nox::modes::CampaignInfo* c = soloCampaignInfo();
    return c ? c->title : std::string();
}

const nox::modes::CampaignInfo* Menus::soloCampaignInfo() const
{
    const nox::modes::Mode* m = campaignMod(soloCampaign()); // (the save folders' and hosting's rule)
    return m ? &*m->info.campaign : nullptr;
}

void Menus::startSolo(const SoloStart& start)
{
    if (!soloScreensMode_.empty()) {
        if (callbacks_.soloScreensMode) {
            callbacks_.soloScreensMode(soloScreensMode_, start);
        }
    } else if (callbacks_.solo) {
        callbacks_.solo(start);
    }
}

void Menus::onSoloQuest()
{
    // windowMainMenuProc's 0x83: the expansion's registry key (SKU over 0x24FF, else
    // GeneralPrint:InformExpansion; every copy noxsdl runs on has the quest maps), then a network
    // game (engine flag 0x10, game flags 0x2000 / 0x10000, 0x800 off) chosen as a solo quest
    // (the solo-quest flag and its fellow 1, the stage 0), and the
    // Online screen. There, and on noxworld's list (game_showGameSel),
    // the solo-quest flag at 1 presses Network (0x1A5) and Host (0x2712) itself, a quest chosen
    // (setQuest(1)), and clicks the world map at (408, 239): So_Druid, the chat map
    // the host starts on; then the character screen for quest characters. noxsdl goes straight to
    // that character screen (a deliberate deviation).
    solo_ = false;
    soloScreensMode_.clear();
    questGame_ = true;
    pendingHost_ = std::string(kSoloQuestHost);
    targetFor(pendingHost_); // (noxcpp: none, a quest)
    // (noxcpp: with no quest character left but copies of a deleted one, the screen too: its Restore backup...)
    viaSelChar_ = nox::client::solo_menu::countQuestCharacters(saveDir_) != 0 ||
                  !nox::client::solo_menu::deletedCharacters(saveDir_, true).empty();
    const State next = viaSelChar_ ? State::SelChar : State::SelClass;
    leave([this, next] { enter(next); });
}

void Menus::showLoading(bool on)
{
    // MainBG's "Loading..." (99) shown as a game starts from the menus.
    if (gui::Window* loading = background_ ? background_->find(99) : nullptr) {
        loading->show(on);
    }
}

void Menus::fillSoloList()
{
    // findAutosaves under game flag 0x800: the save menu's list on the screen's
    // three lists: each of the 14 slots read, a line in each list per slot in its
    // colour: 510 " ", 511 the date and time, 512 "<name> the <class>" with " - "
    // and the place its stage names (AUTOSAVE: " " and "Auto Save"); an empty one " " / EmptySlot
    // / EmptySlot, grey (AUTOSAVE's " " all three); the newest selected in the three. (Its Load
    // and Delete switches are the save menu's window's: none here, so the buttons stay on.)
    gui::Window* lists = screen_ ? screen_->find(kCharLists) : nullptr;
    gui::Window* dates = screen_ ? screen_->find(kCharKind) : nullptr;
    gui::Window* names = screen_ ? screen_->find(kCharName) : nullptr;
    if (!lists || !dates || !names) {
        return;
    }
    namespace saves = nox::client::solo_saves;
    lists->lines.clear();
    dates->lines.clear();
    names->lines.clear();
    lists->selectedLine = dates->selectedLine = names->selectedLine = -1;
    soloSlots_ = saves::list(soloRoot());
    const std::string campaign = soloCampaignTitle();
    for (int i = 0; i < static_cast<int>(soloSlots_.size()); ++i) {
        const auto& slot = soloSlots_[static_cast<std::size_t>(i)];
        const nox::gui::Color c = paletteWindowColor(saves::lineColor(slot));
        if (!slot.exists) {
            const std::string empty = i == 0 ? " " : gui_.text("EmptySlot", "GUISave.c");
            lists->lines.push_back({" ", c});
            dates->lines.push_back({empty, c});
            names->lines.push_back({empty, c});
            continue;
        }
        const int cls = static_cast<int>(slot.info.characterClass);
        std::string line = format("GUISave.c:the", {nox::strings::toUtf8(slot.info.name),
                                                     gui_.text("nox.str:" + std::string(saves::className(cls)))});
        if (slot.name == "AUTOSAVE") {
            line += " " + gui_.text("AutoSaveLabel", "GUISave.c");
        } else {
            // (noxcpp: a mod's campaign's at the map it was saved on: campaign_text.hpp.)
            line += " - " + campaignSavePlace(gui_.text(std::string(saves::stageLabel(slot.info.questStage, cls))), slot.info.mapName, campaign);
        }
        lists->lines.push_back({" ", c});
        dates->lines.push_back({saves::whenText(slot.info.time), c});
        names->lines.push_back({campaignSaveLine(std::move(line), campaign), c}); // (noxcpp: a mod's campaign's title after it)
    }
    if (const int newest = saves::latest(soloSlots_); newest != -1) {
        lists->selectedLine = dates->selectedLine = names->selectedLine = newest;
    }
    markCopies(); // (noxcpp)
    if (dates->selectedLine < 0) {
        // (noxcpp) No saved game left but copies of one (Solo comes here for them): the first slot
        // with copies picked, its Restore backup... lit.
        if (const auto it = std::ranges::find(hasCopies_, true); it != hasCopies_.end()) {
            lists->selectedLine = dates->selectedLine = names->selectedLine = static_cast<int>(it - hasCopies_.begin());
        }
    }
}

nox::client::PlayerProfile Menus::profileOf(const nox::player::FileInfo& info) const
{
    // The character as saved: name, class, sex, colours and clothes.
    nox::client::PlayerProfile p = profile_;
    p.name = nox::strings::toUtf8(info.name);
    p.playerClass = static_cast<std::uint8_t>(info.characterClass);
    p.female = info.isFemale != 0;
    for (std::size_t i = 0; i < 5; ++i) {
        for (std::size_t j = 0; j < 3; ++j) {
            p.colors[i * 3 + j] = info.colors[i][j];
        }
        p.clothing[i] = info.clothing[i];
    }
    return p;
}

bool Menus::onSoloSelChar(gui::Window& from)
{
    // windowSelCharProc under game flag 0x800: the slot picked is 0x1FF's (511's).
    namespace menu = nox::client::solo_menu;
    const gui::Window* dates = screen_->find(kCharKind);
    const int i = dates ? dates->selectedLine : -1;
    if (i < 0 || i >= static_cast<int>(soloSlots_.size())) {
        return true; // (-1: nothing)
    }
    const auto& slot = soloSlots_[static_cast<std::size_t>(i)];
    if (from.id == kCharLoad) {
        // 0x1F6: an empty slot NoCanDo; else the slot copied to WORKING (failing,
        // nothing more), its File Info read again and held, the
        // class's first map named, then the saved map's copy (else the game's),
        // switch-to-solo, not multiplayer, no AUTOSAVE at its load, the script ids from the save
        // (LocalHost); "Loading..." (showLoading) and the screen out, the game started.
        if (!slot.exists) {
            gui_.resources().sound(0x39D); // NoCanDo
            return true;
        }
        if (!nox::server::saves::copy(soloRoot(), slot.name, "WORKING")) {
            SDL_Log("menus: %s couldn't be copied to WORKING", slot.name.c_str());
            return true;
        }
        const auto read = nox::client::solo_saves::readPlr(slot.plr);
        if (!read.exists) {
            return true;
        }
        SoloStart start;
        start.info = read.info;
        start.profile = profileOf(read.info);
        start.characterFile = slot.plr;
        start.continueSlot = slot.name;
        // (Map_SetCurrentPath of the class's first map, then of "%s.map" of the listed record's
        // map, as it is: an empty one is ".map".)
        start.map = menu::continueMap(soloRoot(), gameDir_, slot.info.mapName);
        if (std::error_code ec; soloCampaignInfo() && !std::filesystem::exists(nox::resolveNoCase(start.map), ec)) {
            start.map = campaignMapPath(gameDir_, soloCampaign(), slot.info.mapName); // (noxcpp: no saved copy: the mod's map)
        }
        characterFile_ = slot.plr;
        showLoading(true);
        leave([this, start] { startSolo(start); });
        return true;
    }
    // 0x1F7: the slot's folder remembered; AUTOSAVE refused, an empty slot
    // NoCanDo, else asked (DeleteSave, Yes / No); Yes: the folder gone
    // (savegame_rm(name, 1)) and the list made again.
    switch (menu::soloDelete(deleteName_, slot)) {
    case menu::DeleteAnswer::NotAllowed:
        gui_.resources().sound(0x39D);
        dialog(gui_.text("GUISave.c:AutoSaveDeleteTitle"), gui_.text("GUISave.c:AutoSaveDeleteNotAllowed"), 0x21, {});
        break;
    case menu::DeleteAnswer::NoCanDo:
        gui_.resources().sound(0x39D);
        break;
    case menu::DeleteAnswer::Ask:
        dialog(gui_.text("GUISave.c:DeleteSaveTitle"), gui_.text("GUISave.c:DeleteSaveMessage"), 0x38, [this] {
            // (noxcpp: the slot kept among its copies first, for Restore backup...: save_backups.hpp)
            nox::player::save_backups::beforeGameDelete(soloRoot() / "Save" / deleteName_);
            nox::server::saves::remove(soloRoot(), deleteName_, true);
            fillSoloList();
        });
        break;
    }
    return true;
}

bool Menus::onOnline(gui::Window& from)
{
    // Westwood Online logs in first; Network goes to the game list without a login.
    if (from.id == kWestwoodOnline) {
        leave([this] { enter(State::Login); });
        return true;
    }
    if (from.id == kNetwork) {
        // LAN play: the list asks the LAN alone (refreshServerList's network branch: the
        // discovery broadcast, never WOL), and a game hosted from here isn't posted to XWIS, even
        // after an earlier login (that login was logged off on the way back here).
        wolMode_ = false;
        lanOnly_ = true;
        wolLogin_.reset();
        guestLogin_.reset();
        browser_.setXwisListing(false);
        leave([this] { enter(State::Browser); });
        return true;
    }
    if (from.id == kReplaysButton) {
        leave([this] { enter(State::Replays); }); // ((noxcpp) menus_replays.cpp)
        return true;
    }
    return false;
}

// ------------------------------------------------------------------------------ the XWIS login

void Menus::setupLogin()
{
    // The login screen: the saved logins in the list (an empty slot a space), the one last used (here the
    // one matching our account, else the first saved) picked and filled in.
    logins_ = nox::io::savedLogins();
    logins_.resize(nox::io::kSavedLoginSlots + 1);
    if (gui::Window* list = screen_->find(kLoginList)) {
        list->lines.clear();
        for (int i = 0; i < nox::io::kSavedLoginSlots; ++i) {
            const std::string& nick = logins_[static_cast<std::size_t>(i)].nick;
            list->lines.push_back({nick.empty() ? " " : nick, list->textColor});
        }
    }
    int pick = -1;
    for (int i = 0; i < nox::io::kSavedLoginSlots && pick < 0; ++i) {
        const std::string& nick = logins_[static_cast<std::size_t>(i)].nick;
        if (!nick.empty() && nick == profile_.account) {
            pick = i;
        }
    }
    for (int i = 0; i < nox::io::kSavedLoginSlots && pick < 0; ++i) {
        if (!logins_[static_cast<std::size_t>(i)].nick.empty()) {
            pick = i;
        }
    }
    // Its slider's thumb (with UISlider / UISliderLit).
    gui::useSliderThumb(screen_->find(kLoginSlider));
    selectLogin(std::max(pick, 0));
    scrollLogins(std::max(pick - loginLinesShown() / 2, 0));
    // Register: XWIS makes an account on its first login, so it's our way to go on without one.
    if (gui::Window* skip = screen_->find(kLoginSkip)) {
        skip->text = NOX_TR("lobby.login.skip", "Skip Login");
        skip->tooltip = NOX_TR("lobby.login.skip_tip",
                               "Go to the game list with no login name (a game you host is listed on XWIS under a generated one)");
    }
    if (gui::Window* go = screen_->find(kLoginGo)) {
        go->tooltip = NOX_TR("lobby.login.go_tip", "Log in to XWIS (a new name makes a new account with this password)");
    }
    // Ours: how to log in to XWIS, in the default face at the top of the screen's empty panel on the
    // right (its black box; its border is drawn over it after).
    if (gui::Window* panel = screen_->find(wol_screens::kLoginHelpPanel)) {
        panel->draw = [textColor = screen_->textColor, help = nox::l10n::tr(wol_screens::kLoginHelpText)](gui::Window& w,
                                                                                                         gui::Painter& p) {
            const SDL_Point pos = w.screenPos();
            p.fill(pos.x, pos.y, w.rect.w, w.rect.h, w.backgroundColor);
            constexpr int in = wol_screens::kLoginHelpInset;
            p.text(help, pos.x + in, pos.y + in, false, textColor, w.rect.w - 2 * in);
        };
    }
}

void Menus::selectLogin(int slot)
{
    if (slot < 0 || slot >= nox::io::kSavedLoginSlots) {
        return;
    }
    loginSlot_ = slot;
    const auto& saved = logins_[static_cast<std::size_t>(slot)];
    if (gui::Window* list = screen_->find(kLoginList)) {
        list->selectedLine = slot;
    }
    if (gui::Window* name = screen_->find(kLoginName)) {
        name->entry = nox::strings::fromUtf8(saved.nick).substr(0, name->entryMax);
    }
    if (gui::Window* password = screen_->find(kLoginPassword)) {
        password->entry = nox::strings::fromUtf8(saved.password).substr(0, password->entryMax);
    }
    // Ticked when its password was saved.
    if (gui::Window* save = screen_->find(kLoginSave)) {
        save->state = saved.password.empty() ? save->state & ~gui::kPressed : save->state | gui::kPressed;
    }
}

void Menus::scrollLogins(int first)
{
    gui::Window* list = screen_ ? screen_->find(kLoginList) : nullptr;
    if (!list) {
        return;
    }
    const int most = std::max(0, static_cast<int>(list->lines.size()) - loginLinesShown());
    list->scroll = std::clamp(first, 0, most);
    // The slider (DATA 0-128, its maximum at the top) follows.
    if (gui::Window* slider = screen_->find(kLoginSlider)) {
        if (const auto* sl = std::get_if<nox::gui::SliderData>(&slider->data); sl && most > 0) {
            slider->sliderValue = sl->max - (sl->max - sl->min) * list->scroll / most;
        }
    }
}

bool Menus::onLogin(int message, gui::Window& from)
{
    // The login window's procedure.
    shellSound(message);
    if (message == gui::SliderChanged && from.id == kLoginSlider) {
        gui::Window* list = screen_->find(kLoginList);
        const auto* sl = std::get_if<nox::gui::SliderData>(&from.data);
        if (list && sl) {
            const int most = std::max(0, static_cast<int>(list->lines.size()) - loginLinesShown());
            list->scroll = gui::scrollFromSlider(*sl, from.sliderValue, most);
        }
        return true;
    }
    if (message != gui::Clicked) {
        return false;
    }
    gui::Window* list = screen_->find(kLoginList);
    switch (from.id) {
    case kLoginList:
        selectLogin(from.selectedLine);
        return true;
    case kLoginUp:
        scrollLogins(list ? list->scroll - 1 : 0);
        return true;
    case kLoginDown:
        scrollLogins(list ? list->scroll + 1 : 0);
        return true;
    case kLoginSkip:
        // On to the game list with no login name: no account name at all (not a saved login's,
        // nor an earlier login's), XWIS listed through a throwaway login (Westwood Online's list,
        // not Network's), and a game hosted from there posted to XWIS under a generated login,
        // its password the nick (XWIS lists a game under its host's login, and makes the account
        // on the spot).
        skippedLogin_ = true;
        wolLogin_.reset();
        {
            std::random_device entropy;
            const std::string guest = nox::lobby::xwisGuestNick(static_cast<std::uint32_t>(entropy()));
            guestLogin_ = nox::io::SavedLogin{guest, guest};
        }
        wolMode_ = false;
        lanOnly_ = false;
        profile_.account.clear();
        browser_.setXwisLogin({}, {});
        leave([this] { enter(State::Browser); });
        return true;
    case kLoginGo:
        startLogin();
        return true;
    default:
        return from.id == kLoginSave; // (the box ticks itself)
    }
}

void Menus::startLogin()
{
    const gui::Window* name = screen_->find(kLoginName);
    const gui::Window* password = screen_->find(kLoginPassword);
    const gui::Window* save = screen_->find(kLoginSave);
    std::string nick = name ? nox::strings::toUtf8(name->entry) : std::string();
    while (!nick.empty() && nick.front() == ' ') {
        nick.erase(0, 1);
    }
    while (!nick.empty() && nick.back() == ' ') {
        nick.pop_back();
    }
    const std::string typed = password ? nox::strings::toUtf8(password->entry) : std::string();
    const std::string title = gui_.text("wolpatch.c:LoginFailed");
    if (nick.empty()) {
        wolDialog(title, gui_.text("Wolreg.c:ErrNoNick"), 1, {});
        return;
    }
    if (!std::isalpha(static_cast<unsigned char>(nick.front()))) {
        wolDialog(title, gui_.text("Wolreg.c:ErrNickFirstLetter"), 1, {});
        return;
    }
    // No password is allowed, as in the game: WOLAPI encodes the empty one like any other
    // ("aaaaaaaa"), the account XWIS made for a login without one.
    // A password filled in from the saved login is already encoded; anything typed isn't.
    const auto& picked = logins_[static_cast<std::size_t>(loginSlot_)];
    const bool savedPassword = !picked.password.empty() && typed == picked.password && nick == picked.nick;
    pendingLogin_ = {nick, savedPassword ? typed : nox::lobby::apgar(typed)};
    // Kept in the slot picked if it's free or this nick's, else this nick's slot, else the first
    // free one, else the one picked; not kept without the box ticked.
    pendingSlot_ = -1;
    if (save && (save->state & gui::kPressed)) {
        const auto slotOf = [&](const std::string& who) {
            for (int i = 0; i < nox::io::kSavedLoginSlots; ++i) {
                if (logins_[static_cast<std::size_t>(i)].nick == who) {
                    return i;
                }
            }
            return -1;
        };
        if (picked.nick.empty() || picked.nick == nick) {
            pendingSlot_ = loginSlot_;
        } else if (const int mine = slotOf(nick); mine >= 0) {
            pendingSlot_ = mine;
        } else if (const int free = slotOf(""); free >= 0) {
            pendingSlot_ = free;
        } else {
            pendingSlot_ = loginSlot_;
        }
    }
    // The connection the chat and the game list go on with (WOLAPI's one session).
    wol_.reset();
    wol_.emplace(pendingLogin_.nick, pendingLogin_.password, static_cast<std::uint32_t>(nowMs_));
    wolLoggingIn_ = true;
    // "Connecting...", with Cancel.
    wolDialog(gui_.text("WolProg.wnd:Connecting"), gui_.text("Wolchat.c:PleaseWait"), 2, {}, [this] {
        wol_.reset();
        wolLoggingIn_ = false;
    });
}

void Menus::loginDone()
{
    // The login's connection logged in, or failed (pollWol).
    wolLoggingIn_ = false;
    closeDialog();
    if (wol_->state() == nox::lobby::WolChat::State::Failed) {
        const nox::lobby::WolChat done = std::move(*wol_);
        wol_.reset();
        SDL_Log("XWIS login as %s failed: %s", pendingLogin_.nick.c_str(), done.error().c_str());
        std::string why;
        if (!done.refused()) {
            why = gui_.text("Wol.c:Connectionerror");
        } else if (done.error().find(" 433 ") != std::string::npos) {
            why = gui_.text("Wol.c:NickInUse");
        } else {
            // The server's own words (after its numeric and our nick: ":server 464 nick :why").
            const auto colon = done.error().find(" :");
            why = colon != std::string::npos ? done.error().substr(colon + 2) : done.error();
        }
        wolDialog(gui_.text("wolpatch.c:LoginFailed"), why, 1, {});
        return;
    }
    SDL_Log("XWIS: logged in as %s", pendingLogin_.nick.c_str());
    if (pendingSlot_ >= 0) {
        if (nox::io::saveLogin(pendingSlot_, pendingLogin_)) {
            logins_[static_cast<std::size_t>(pendingSlot_)] = pendingLogin_;
        } else {
            SDL_Log("XWIS: couldn't save the login");
        }
    }
    profile_.account = pendingLogin_.nick;
    skippedLogin_ = false;
    wolLogin_ = pendingLogin_;
    guestLogin_.reset();
    browser_.setXwisLogin(pendingLogin_.nick, pendingLogin_.password); // (lists without the connection)
    if (callbacks_.loggedIn) {
        callbacks_.loggedIn(pendingLogin_.nick);
    }
    // Sub-state 3: the login slides out, the chat comes in.
    wolMode_ = true;
    lanOnly_ = false;
    leave([this] { enter(State::Chat); });
}

void Menus::showGameInfo(const nox::lobby::ServerEntry& entry, SDL_FPoint at, int width, int height)
{
    // client_gui_serverInfoBlockCheckExp (the quest expansion check aside: every copy
    // noxsdl runs on has it): the box at the click, on top, taking the mouse,
    // filled (client_gui_serverInfoBlock).
    gui::Window* box = screen_ ? screen_->find(kWorldListPanel) : nullptr;
    gui::Window* list = box ? box->find(kInfoList) : nullptr;
    if (!list) {
        return;
    }
    const SDL_FPoint m = gui::Painter(nullptr, gui_.resources(), width, height).toLayout(at.x, at.y);
    const int mx = static_cast<int>(std::floor(m.x));
    const int my = static_cast<int>(std::floor(m.y));
    // Placed 0x41 left of and 0x14 above the click, then kept inside the screen's list area.
    int x = mx - 0x41;
    int y = my - 0x14;
    if (mx + 0x41 > 600) {
        x = 0x1D6;
    }
    if (my + 100 > 0x1C3) {
        y = 0x14B;
    }
    y = std::max(y, 0x1B); // (0x37 with the world map up: noxsdl shows the list)
    x = std::max(x, 0xD8);
    box->rect.x = x - screen_->rect.x;
    box->rect.y = y - screen_->rect.y;

    infoAt_ = at;
    infoWidth_ = width;
    infoHeight_ = height;
    infoStatus_ = BrowserScreen::statusText(entry);
    const bool saved = browser_.isSaved(entry);
    if (auto* join = box->find(kJoin)) {
        gui::setGreyed(join, entry.unresolved); // (an unanswered server may still be joined)
    }
    const auto& g = entry.game;
    const nox::gui::Color plain = list->textColor;
    list->lines.clear();
    const auto add = [&](const std::string& text, std::optional<int> index = std::nullopt) {
        list->lines.push_back({text.empty() ? std::string(" ") : text, index ? paletteWindowColor(*index) : plain});
    };
    const auto title = [&](const char* id) { add(gui_.text(std::string("Noxworld.c:") + id), 0xE); };
    const auto gap = [&] { add(" "); }; // (L"\n")
    if (saved || !entry.answered) {
        add(saved ? NOX_TR("menus.servers.info_saved_server", "Saved server") : NOX_TR("menus.servers.info_server", "Server"),
            0xE);
        for (const auto& address : entry.listedAddresses) add(address);
        add(BrowserScreen::statusText(entry));
        gap();
    }
    if (!entry.answered) {
        scrollGameInfo(0);
        infoServer_ = BrowserScreen::rowKey(entry);
        box->show(true);
        gui_.setModal(box);
        gui_.setNavDefault(box->find(kJoin)); // ((noxcpp) the pad on its Join)
        return;
    }
    title("Name");
    add(g.name.empty() ? BrowserScreen::address(g) : g.name);
    if (wolMode_) {
        gap();
        title("GameHost");
        add(g.host);
    }
    gap();
    title("Ping");
    add(entry.pingMs ? std::to_string(*entry.pingMs) : std::string("--"));
    gap();
    title("GameType");
    // The game type by the low game flags: 0x1000 quest, 0x20 CTF, 0x400 Highlander, 0x10 KotR,
    // 0x40 Flagball, 0x80 chat, none of those arena.
    const std::uint32_t f = g.gameFlags & 0xFFFF;
    add(gui_.text(std::string("Noxworld.c:") + ((f & 0x1000)  ? "Quest"
                                                : (f & 0x20)  ? "CTF"
                                                : (f & 0x400) ? "Highlander"
                                                : (f & 0x10)  ? "KotR"
                                                : (f & 0x40)  ? "Flagball"
                                                : (f & 0x80)  ? "Chat"
                                                              : "Arena")));
    if (f & 0x1000) {
        gap();
        title("Stage");
        add(std::to_string(g.questStage));
    }
    gap();
    title("Map");
    add(g.map);
    gap();
    // 0x4000 / 0x8000: an individual or a clan ladder game.
    if (f & 0xC000) {
        add(gui_.text((f & 0x4000) ? "Noxworld.c:Individual" : "Noxworld.c:Clan"), 6);
        add(gui_.text("Noxworld.c:Ladder"), 6);
    }
    gap();
    title("Occupancy");
    add(std::to_string(g.players) + "/" + std::to_string(g.maxPlayers));
    if (f & 0x2000) {  // game flag 0x2000: a network game
        gap();
        title("Resolution");
        static constexpr std::array<const char*, 3> kResolutions = {"640x480", "800x600", "1024x768"};
        const std::size_t res = g.resolution & 0x7Fu;
        add(res < kResolutions.size() ? kResolutions[res] : "");
        gap();
        title("DisabledSpells");
        bool any = false;
        // Spells off in the game: a clear bit in its spell bit set (a bit per spell number).
        for (std::uint32_t spell = 1; things_ && spell <= 0x88; ++spell) {
            const auto* def = things_->findSpell(spell);
            const bool allowed = (g.spells[spell / 8] >> (spell % 8)) & 1u;
            if (def && !allowed && (def->flags & 0x7000000u)) {  // a spell some class can cast (the any-caster, wizard or conjurer bit)
                add(gui_.text(def->title), 4);
                any = true;
            }
        }
        if (!any) {
            add(gui_.text("Noxworld.c:None"), 4);
        }
        gap();
        // Weapons, then armour, off in the game: a clear bit in its 27 weapon / 26 armour bits.
        title("DisabledWeapons");
        any = false;
        for (int k = 0; k < 27; ++k) {
            const std::uint32_t bit = 1u << k;
            if (!(g.weapons & bit)) {
                if (const auto* item = nox::server::ruleWeaponFor(bit)) {
                    add(gui_.text(item->label));
                    any = true;
                }
            }
        }
        if (!any) {
            add(gui_.text("Noxworld.c:None"), 4);
        }
        gap();
        title("DisabledArmor");
        any = false;
        for (int k = 0; k < 26; ++k) {
            const std::uint32_t bit = 1u << k;
            if (!(g.armor & bit)) {
                if (const auto* item = nox::server::ruleArmourFor(bit)) {
                    add(gui_.text(item->label));
                    any = true;
                }
            }
        }
        if (!any) {
            add(gui_.text("Noxworld.c:None"), 4);
        }
    }
    scrollGameInfo(0);
    infoServer_ = BrowserScreen::address(g);
    box->show(true);
    gui_.setModal(box);
    gui_.setNavDefault(box->find(kJoin)); // ((noxcpp) the pad on its Join)
}

void Menus::padGameList(gui::Window& list)
{
    // Our game list for the game controller: up and down its rows (the list's own arrow keys),
    // off its ends to the buttons; A a click on the row (the description box, its Join).
    list.draw = [](gui::Window&, gui::Painter&) {}; // (the screen draws the list)
    list.nav = gui::Window::Nav::On;
    list.padInput = [this](gui::Window&, gui::NavInput in) {
        const int rows = static_cast<int>(browser_.gameCount());
        const int row = browser_.selectedRow();
        switch (in) {
        case gui::NavInput::Up:
        case gui::NavInput::Down: {
            const bool down = in == gui::NavInput::Down;
            if (rows == 0 || (down ? row >= rows - 1 : row <= 0)) {
                return false; // (off its end)
            }
            SDL_Event key{};
            key.type = SDL_EVENT_KEY_DOWN;
            key.key.key = down ? SDLK_DOWN : SDLK_UP;
            key.key.down = true;
            browser_.handleEvent(key, nowMs_);
            return true;
        }
        case gui::NavInput::Accept:
            if (const nox::lobby::ServerEntry* entry = browser_.selectedEntry()) {
                const nox::lobby::ServerEntry chosen = *entry;
                showGameInfo(chosen, browser_.selectedRowPoint(), outputSize_.x, outputSize_.y);
            }
            return true;
        default:
            return false;
        }
    };
}

void Menus::scrollGameInfo(int first)
{
    gui::Window* box = screen_ ? screen_->find(kWorldListPanel) : nullptr;
    gui::Window* list = box ? box->find(kInfoList) : nullptr;
    if (!list) {
        return;
    }
    const int shown = std::max(1, list->rect.h / 11);
    const int most = std::max(0, static_cast<int>(list->lines.size()) - shown);
    list->scroll = std::clamp(first, 0, most);
    if (gui::Window* slider = box->find(kInfoSlider)) {
        if (const auto* sl = std::get_if<nox::gui::SliderData>(&slider->data)) {
            slider->sliderValue = gui::sliderFromScroll(*sl, list->scroll, most);
        }
    }
}

void Menus::closeGameInfo()
{
    // Off the stack, hidden.
    if (!infoServer_) {
        return;
    }
    infoServer_.reset();
    if (gui::Window* box = screen_ ? screen_->find(kWorldListPanel) : nullptr) {
        box->show(false);
        if (gui_.modal() == box) {
            gui_.setModal(nullptr);
        }
    }
}

bool Menus::onBrowser(gui::Window& from)
{
    // windowMultiplayerSub.
    switch (from.id) {
    case kJoin:
        // 0x2711, the description box's Join game: the game it's up for.
        if (const auto host = infoServer_ ? infoServer_ : browser_.selectedServer()) {
            closeGameInfo();
            chooseCharacter(*host);
        }
        return true;
    case kInfoUp:
    case kInfoDown:
        if (gui::Window* list = screen_ ? screen_->find(kInfoList) : nullptr) {
            scrollGameInfo(list->scroll + (from.id == kInfoUp ? -1 : 1));
        }
        return true;
    case kHost:
        // Host: a character, then our own game (noxsdl's server in this process; its map and
        // rules from the console till the host windows are in: kHostGame to the join callback).
        chooseCharacter(std::string(kHostGame));
        return true;
    case kHostQuest:
        // Host Quest (0x2713): Host with a quest chosen (setQuest(1), game flag
        // 0x10000 off), so a quest character (the expansion check: every copy noxsdl
        // runs on has the quest's maps). noxcpp's Host Custom asks first: the quest or a NoX Core
        // mode (the registry's), most of the modes played with a network character, as joining
        // their servers.
        hostCustom();
        return true;
    case kFind:
        deferred_.push_back([this] { serverDialog(); });
        return true;
    case kRefresh:
        closeGameInfo();
        refreshGames();
        return true;
    case kWorldBack:
        back();
        return true;
    default:
        return false;
    }
}

bool Menus::onOptsBack(gui::Window& from)
{
    // The OptsBack bar's procedure.
    if (from.id == kBack) {
        back();
        return true;
    }
    if (from.id == kOptions && callbacks_.options) {
        // game_checkStateOptions: the screen up slides out, then Options (game_showOptions).
        if (!optionstrip::mayOpen(stack_, leaving_)) {
            return true;
        }
        keepForOptions();
        leave([this] { enter(State::Options); });
        return true;
    }
    return false;
}

void Menus::keepForOptions()
{
    // The screen's choices kept for its return (game_switchStates enters it again). The game's
    // SelColor keeps its own (game_showSelColor fills them back in); its class and character
    // screens start over, and its login has Options greyed. Here each comes back as it was left.
    kept_.clear();
    if (!screen_ || stack_.empty()) {
        return;
    }
    switch (stack_.back()) {
    case State::SelColor: {
        optionstrip::SelColorKept kept;
        for (std::int32_t id = kColorSkin; id <= kColorShoes2; ++id) {
            if (const gui::Window* w = screen_->find(id)) {
                kept.colors.emplace_back(id, w->userData);
            }
        }
        for (const auto id : {kHairLabel, kMustacheLabel, kGoateeLabel, kBeardLabel}) {
            if (const gui::Window* w = screen_->find(id)) {
                kept.labelsOn.emplace_back(id, w->enabled());
            }
        }
        if (const gui::Window* name = screen_->find(kNameEntry)) {
            kept.name = name->entry;
        }
        kept_.keep(std::move(kept));
        break;
    }
    case State::SelClass:
        kept_.keep(optionstrip::SelClassKept{chosenClass_});
        break;
    case State::SelChar: {
        optionstrip::SelCharKept kept;
        for (const auto id : {kCharLists, kCharKind, kCharName}) {
            if (const gui::Window* list = screen_->find(id)) {
                kept.lists.push_back({id, list->selectedLine, list->scroll});
            }
        }
        kept_.keep(std::move(kept));
        break;
    }
    case State::Login: {
        optionstrip::LoginKept kept;
        kept.slot = loginSlot_;
        if (const gui::Window* name = screen_->find(kLoginName)) {
            kept.name = name->entry;
        }
        if (const gui::Window* password = screen_->find(kLoginPassword)) {
            kept.password = password->entry;
        }
        if (const gui::Window* save = screen_->find(kLoginSave)) {
            kept.save = (save->state & gui::kPressed) != 0;
        }
        if (const gui::Window* list = screen_->find(kLoginList)) {
            kept.scroll = list->scroll;
        }
        kept_.keep(std::move(kept));
        break;
    }
    default:
        break; // (the main menu and Online: nothing to keep)
    }
}

void Menus::optionsClosed()
{
    // Options gone: the screen under it shown again (game_switchStates), sliding in. (A second
    // report before then finds Options gone already.)
    if (!optionsUp()) {
        return;
    }
    deferred_.push_back([this] {
        if (optionsUp()) {
            returnToPrevious();
        }
    });
}

void Menus::stepEyes()
{
    // The background's draw, a frame (Math_RandIntVisual's picks).
    const auto rand = [this](int lo, int hi) {
        eyeSeed_ = eyeSeed_ * 1103515245u + 12345u;
        return lo + static_cast<int>((eyeSeed_ >> 16) % static_cast<std::uint32_t>(hi - lo + 1));
    };
    // Each eye a frame: the wait and rest count down (each frame of rest pushes the wait back to
    // 60-120); at a spell's end it swaps between open and blinking; while the lid shows, a 24% chance of a rest.
    for (auto& e : eyes_) {
        if (e.wait != 0) {
            --e.wait;
        }
        if (e.rest != 0) {
            --e.rest;
            e.wait = rand(60, 120);
        }
        if (--e.timer == 0) {
            if (!e.open) {
                e.open = true;
                e.timer = rand(e.openMin, e.openMax);
            } else {
                e.open = false;
                e.timer = rand(e.blinkMin, e.blinkMax);
                e.wait = rand(60, 90);
            }
        } else if (!e.open && e.wait == 0 && e.rest == 0 && rand(0, 100) > 75) {
            e.rest = rand(4, 8);
        }
    }
}

void Menus::drawBackground(gui::Window& w, gui::Painter& p)
{
    // MainBG's own image (MenuSystemBG), then each lid that's shut: in a blinking spell and not
    // waiting.
    const SDL_Point pos = w.screenPos();
    const bool lit = (w.state & gui::kLit) != 0;
    const std::string& image = lit && !w.hiliteImage.empty() ? w.hiliteImage : w.backgroundImage;
    if ((w.status & nox::gui::status::Image) && !image.empty()) {
        p.image(image, pos.x + w.imageOffset.x, pos.y + w.imageOffset.y);
    }
    for (const auto& e : eyes_) {
        if (!e.open && e.wait == 0) {
            p.image(e.image, e.x, e.y);
        }
    }
}

void Menus::update(std::uint64_t nowMs)
{
    nowMs_ = nowMs;
    gui_.update(nowMs);
    // The eyes at the shell's 30 frames a second.
    if (eyesStepMs_ == 0 || nowMs < eyesStepMs_) {
        eyesStepMs_ = nowMs;
    }
    const bool hidden = creditsUp(); // (the background hidden: its draw, which moves the eyes, not run)
    for (int n = 0; nowMs - eyesStepMs_ >= 33 && n < 30; ++n) {  // at most a second's steps per call
        eyesStepMs_ += 1000 / 30;
        if (!hidden) {
            stepEyes();
        }
    }
    if (credits_) {
        // The credits' client frames (30 a second, as the shell's); gone once the fade back from
        // them is over.
        credits_->update(nowMs, false, 480, 0);
        if (!credits_->briefingShown()) {
            credits_.reset();
        }
    }
    // Work queued by the button handlers, run now that no event is being handled.
    gui::runQueued(deferred_);
    if (!stack_.empty() && stack_.back() == State::Browser) {
        browser_.update(nowMs);
        if (infoServer_) {
            if (const auto* entry = browser_.entryFor(*infoServer_);
                entry && BrowserScreen::statusText(*entry) != infoStatus_) {
                showGameInfo(*entry, infoAt_, infoWidth_, infoHeight_);
            }
        }
    }
    pollWol();
    if (!clicks_.empty() && clicks_.front().starts_with('+')) {
        // "+ms": the next steps wait that long (for a server's answer).
        if (clickWaitMs_ == 0) {
            clickWaitMs_ = nowMs + static_cast<std::uint64_t>(std::atoi(clicks_.front().c_str() + 1));
        }
        if (nowMs < clickWaitMs_) {
            return;
        }
        clickWaitMs_ = 0;
        clicks_.erase(clicks_.begin());
    }
    // One queued test step once the screens are still: its window looked for in the dialog, the picker,
    // the screen, then the Options / Back bar.
    if (!clicks_.empty() && !gui_.sliding() && !leaving_ && deferred_.empty() && !credits_) {
        const std::string step = clicks_.front();
        clicks_.erase(clicks_.begin());
        // A step is a window id: "~id" only points at it, "id=text" types into it, and "id!" on an
        // entry field presses Enter in it; a plain id clicks it.
        const bool point = !step.empty() && step[0] == '~';
        const auto eq = step.find('=');
        const std::int32_t id = std::atoi(step.c_str() + (point ? 1 : 0));
        gui::Window* w = dialog_ ? dialog_->find(id) : nullptr;
        if (!w && picker_ && !picker_->hidden()) {
            w = picker_->find(id);
        }
        if (!w && screen_) {
            w = screen_->find(id);
        }
        if (!w && optsBack_ && !optsBack_->hidden()) {
            w = optsBack_->find(id);
        }
        if (!w) {
            SDL_Log("menus: no window %d for \"%s\"", id, step.c_str());
        } else if (!w->enabled()) {
            SDL_Log("menus: %d is disabled", id); // as the mouse would find it
        } else if (eq != std::string::npos) {
            SDL_Log("menus: typing into %d", id);
            w->entry = nox::strings::fromUtf8(step.substr(eq + 1)).substr(0, w->entryMax);
        } else {
            // As if the mouse were on its middle.
            const SDL_Point pos = w->screenPos();
            mouse_ = {pos.x + w->rect.w / 2, pos.y + w->rect.h / 2};
            SDL_Log("menus: %s %d", point ? "pointing at" : "clicking", id);
            if (!point && w->type == nox::gui::WindowType::CheckBox) {
                w->state ^= gui::kPressed; // (a check box ticks itself as it's clicked, as the mouse's)
            }
            const bool enter = step.ends_with('!') && w->type == nox::gui::WindowType::EntryField;
            w->notify(enter ? gui::EntryEntered : point ? gui::Hover : gui::Clicked);
        }
    }
}

std::string Menus::format(const std::string& id, std::initializer_list<std::string_view> args) const
{
    // The string table's formats are printf ones: %s / %S / %ls take the next argument.
    return nox::client::fields::fill(gui_.text(id), args, nox::client::fields::kLongStrings);
}

void Menus::dialog(const std::string& title, const std::string& text, std::uint32_t flags,
                   std::function<void()> onOk, std::function<void()> onCancel, const std::string& yesText,
                   const std::string& noText)
{
    closeDialog();
    dialog_ = gui_.load(windowDir_ / "dlg.wnd",
                        [this, onOk = std::move(onOk), onCancel = std::move(onCancel)](gui::Window&, int message,
                                                                                        gui::Window& from) {
                            if (message != gui::Clicked) {
                                return false;
                            }
                            gui_.resources().sound(0x399); // (the screen under it clicks: windowDlgProc forwards)
                            std::function<void()> then;
                            if (from.id == kDlgOk || from.id == kDlgYes) {
                                then = onOk;
                            } else if (from.id == kDlgCancel || from.id == kDlgNo) {
                                then = onCancel;
                            } else {
                                return false;
                            }
                            deferred_.push_back([this, then] {
                                closeDialog();
                                if (then) {
                                    then();
                                }
                            });
                            return true;
                        });
    // Centred, its buttons shown by the flags.
    gui::centreOnScreen(*dialog_);
    dialog_->status |= st::Above;
    if (gui::Window* t = dialog_->find(kDlgTitle)) {
        t->text = title;
    }
    if (gui::Window* t = dialog_->find(kDlgText)) {
        t->text = text;
    }
    const std::pair<std::uint32_t, std::int32_t> buttons[] = {
        {1, kDlgOk}, {2, kDlgCancel}, {8, kDlgYes}, {0x10, kDlgNo}};
    for (const auto& [bit, id] : buttons) {
        if (gui::Window* b = dialog_->find(id)) {
            b->show((flags & bit) != 0);
        }
    }
    if (gui::Window* b = yesText.empty() ? nullptr : dialog_->find(kDlgYes)) {
        b->text = yesText;
    }
    if (gui::Window* b = noText.empty() ? nullptr : dialog_->find(kDlgNo)) {
        b->text = noText;
    }
    gui_.setModal(dialog_);
    // (noxcpp) The game controller starts on No when it asks, else on OK.
    gui_.setNavDefault(dialog_->find((flags & 0x10) ? kDlgNo : (flags & 1) ? kDlgOk : (flags & 8) ? kDlgYes : kDlgCancel));
}

void Menus::wolDialog(const std::string& title, const std::string& text, std::uint32_t flags, std::function<void()> onOk,
                      std::function<void()> onCancel)
{
    dialog(title, text, flags, std::move(onOk), std::move(onCancel));
    gui::scaleLargeFont(*dialog_, wol_screens::kLargeScale);
    // The title's box (15 high, 2 below the dialog's top) as tall as its lines: centred in it, a
    // title that wraps grows down, not up past the dialog's edge. (Measured a twentieth narrower
    // than it's drawn: the size drawn at is a whole number of output pixels.)
    if (gui::Window* t = dialog_->find(kDlgTitle)) {
        gui::Painter p(nullptr, gui_.resources(), 640, 480);
        p.setLargeScale(t->largeScale);
        t->rect.h = std::max(t->rect.h, p.textHeight(t->text, t->largeFont, t->rect.w * 19 / 20));
    }
}

void Menus::updaterDialog(const std::string& title, const std::string& text, std::uint32_t flags, std::function<void()> onOk,
                          std::function<void()> onCancel, const std::string& yesText, const std::string& noText)
{
    optsBack_->show(false);
    // (Escape: its No or Cancel; with OK alone, its OK; with no button, nothing.)
    std::function<void()> escape = (flags & (2 | 0x10)) ? onCancel : (flags & 1) ? onOk : nullptr;
    const bool canEscape = (flags & (1 | 2 | 0x10)) != 0;
    dialog(title, text, flags, std::move(onOk), std::move(onCancel), yesText, noText);
    // The box made wider and taller for a few lines of text (dlg.wnd's holds one), its buttons along
    // its foot: the first shown left of the middle, the second right of it, one alone in the middle.
    constexpr int kW = 320, kH = 190, kButtonY = kH - 30;
    dialog_->rect.w = kW;
    dialog_->rect.h = kH;
    if (gui::Window* t = dialog_->find(kDlgTitle)) {
        t->rect = {5, 4, kW - 10, 15};
    }
    if (gui::Window* t = dialog_->find(kDlgText)) {
        t->rect = {12, 26, kW - 24, kButtonY - 32};
    }
    std::vector<gui::Window*> shown;
    for (const auto id : {kDlgOk, kDlgYes, kDlgCancel, kDlgNo}) {
        if (gui::Window* b = dialog_->find(id); b && !b->hidden()) {
            shown.push_back(b);
        }
    }
    for (std::size_t i = 0; i < shown.size(); ++i) {
        const int w = shown[i]->rect.w;
        shown[i]->rect.x = shown.size() == 1 ? (kW - w) / 2 : i == 0 ? kW / 2 - w - 12 : kW / 2 + 12;
        shown[i]->rect.y = kButtonY;
    }
    gui::centreOnScreen(*dialog_);
    if (canEscape) {
        dialogEscape_ = [this, escape] {
            closeDialog();
            if (escape) {
                escape();
            }
        };
    } else {
        dialogEscape_ = [] {}; // (no way out: the box goes by itself)
    }
}

void Menus::updaterText(const std::string& text)
{
    if (gui::Window* t = dialog_ ? dialog_->find(kDlgText) : nullptr) {
        t->text = text;
    }
}

std::string Menus::modeHostKey(std::string_view modeId, bool local)
{
    return std::string(local ? "@solomode:" : "@hostnetmode:") + std::string(modeId);
}

std::optional<Menus::ModeHost> Menus::modeOfHostKey(std::string_view host)
{
    for (const auto& [prefix, local] : {std::pair{std::string_view("@hostnetmode:"), false}, std::pair{std::string_view("@solomode:"), true}}) {
        if (host.starts_with(prefix) && host.size() > prefix.size()) {
            return ModeHost{std::string(host.substr(prefix.size())), local};
        }
    }
    return std::nullopt;
}

void Menus::loadCharacters()
{
    // findAutosaves: every .plr in the Save folder read into the records that suit the game
    // (a quest character for a quest game, any other for the rest; an unreadable
    // one out of a quest a zeroed record), newest first.
    // (noxcpp: each one's labels read with it, from its own .plr in the same read, once: where it was
    // last played, character_labels.hpp)
    listed_.clear();
    for (Character& c : nox::client::solo_menu::listCharacters(saveDir_, questGame_)) {
        std::optional<nox::client::character_notes::Notes> notes;
        if (!c.path.empty() && !c.labels.empty()) {
            notes = nox::client::character_notes::decode(c.labels);
        }
        listed_.push_back({std::move(c), std::move(notes)});
    }
    arrangeCharacters();
}

void Menus::arrangeCharacters()
{
    // (noxcpp) Those played at the game's mode first, the most recent there first; the rest as the
    // game lists them (newest first), unless the switch shows the mode's alone. No mode: as listed.
    std::vector<const nox::client::character_notes::Notes*> of;
    of.reserve(listed_.size());
    for (const Listed& l : listed_) {
        of.push_back(l.notes ? &*l.notes : nullptr);
    }
    shown_.clear();
    shownNotes_.clear();
    for (const std::size_t i : nox::client::character_notes::order(of, charTarget_, characterModeOnly())) {
        shown_.push_back(i);
        shownNotes_.push_back(of[i]);
    }
}

bool Menus::characterModeOnly() const
{
    if (!charTarget_.any) {
        return false;
    }
    const auto it = modeOnly_.find(charScreen_);
    return it != modeOnly_.end() && it->second;
}

void Menus::targetFor(const std::string& host)
{
    // (noxcpp) What's being started: a mode hosted here (Host Custom's, or Game Modes' on this
    // computer), or a listed game's mode or co-op campaign as its extended reply names it (the
    // campaign's title for a mod's, the co-op row's name for the game's own). Anything else (Host,
    // Host Quest, the Map Editor, a stock or arena game): none.
    namespace charnotes = nox::client::character_notes;
    charTarget_ = {};
    charScreen_.clear();
    if (const std::optional<ModeHost> m = modeOfHostKey(host)) {
        charScreen_ = m->local ? "local" : "host";
        const nox::modes::Mode* mode = nox::modes::registry().find(m->id);
        charTarget_ = {charnotes::Place::Kind::Mode, m->id, mode ? mode->info.name : m->id, true};
        return;
    }
    if (host.starts_with('@')) {
        return;
    }
    charScreen_ = "join";
    const nox::lobby::ServerEntry* e = browser_.entryFor(host);
    if (!e) {
        e = browser_.selectedEntry();
    }
    if (!e || !e->extended) {
        return;
    }
    // (the host's name as sent: cleaned as a note's title is, for the switch's words)
    const std::string name = charnotes::cleanText(e->extended->modeName, charnotes::kMaxTitleBytes);
    if (e->extended->features & nox::lobby::ServerFeature::CoopCampaign) {
        const nox::modes::Mode* coop = nox::modes::registry().find("coop");
        const bool own = name.empty() || (coop && name == coop->info.name);
        charTarget_ = {charnotes::Place::Kind::Coop, {}, own ? std::string() : name, true};
        return;
    }
    if (name.empty()) {
        return;
    }
    charTarget_ = {charnotes::Place::Kind::Mode, modeIdByName(name), name, true}; // (one of ours by that name: its id)
}

std::string Menus::fitToList(const std::string& text, const gui::Window& list)
{
    // (Measured as the list draws its lines: its font at its share; a line wider than the list
    // less 7 would wrap there and stand taller than its row in the other lists. A little spare for
    // the drawing's rounding at other sizes.)
    gui::Painter measure(nullptr, gui_.resources(), 2.0f, 0.0f, 0.0f);
    measure.setLargeScale(list.largeScale);
    const int room = list.rect.w - 7 - 6;
    return fitText(text, room, [&](const std::string& t) { return measure.textWidth(t, list.largeFont); }, true);
}

void Menus::drawCharacterExtras()
{
    // (noxcpp) The selected character's places above the lists, centred in the small font, the
    // menus' gold; cut with "..." to the strip. Its text made with the list (placeLines_), each
    // frame only looked up.
    gui::Window* names = screen_ ? screen_->find(kCharName) : nullptr;
    if (gui::Window* w = screen_ ? screen_->find(kCharPlaces) : nullptr; w && names) {
        w->draw = [this, names, shown = std::string(), from = std::string()](gui::Window& self, gui::Painter& p) mutable {
            const int sel = names->selectedLine;
            if (sel < 0 || sel >= static_cast<int>(placeLines_.size()) || placeLines_[static_cast<std::size_t>(sel)].empty()) {
                return;
            }
            const std::string& text = placeLines_[static_cast<std::size_t>(sel)];
            if (text != from) {
                from = text;
                shown = fitText(text, self.rect.w - 4, [&](const std::string& t) { return p.textWidth(t, false); });
            }
            drawGoldLine(self, p, shown);
        };
    }
    // The switch: "Show all" and "<the mode> only" on a dark strip, the one chosen in the gold, the
    // other dim; a click takes the other.
    if (gui::Window* w = screen_ ? screen_->find(kCharSwitch) : nullptr) {
        w->draw = [this, all = showAllText(), only = onlyTargetText(charTarget_), fitted = false](gui::Window& self, gui::Painter& p) mutable {
            const SDL_Point pos = self.screenPos();
            const bool lit = (self.state & gui::kLit) != 0;
            p.fillAlpha(pos.x, pos.y, self.rect.w, self.rect.h, SDL_Color{0, 0, 0, static_cast<std::uint8_t>(lit ? 200 : 160)});
            const bool on = characterModeOnly();
            const nox::gui::Color chosen{240, 180, 42}, other{150, 132, 100};
            const std::string bar = "  |  ";
            if (!fitted) {
                // (a long mode name, a remote host's: its choice cut with "..." to the strip, once)
                fitted = true;
                const int room = self.rect.w - 4 - p.textWidth(all, false) - p.textWidth(bar, false);
                only = fitText(std::move(only), room, [&](const std::string& t) { return p.textWidth(t, false); });
            }
            const int wa = p.textWidth(all, false), wb = p.textWidth(bar, false), wo = p.textWidth(only, false);
            int x = pos.x + std::max(2, (self.rect.w - (wa + wb + wo)) / 2);
            const int y = pos.y + (self.rect.h - p.fontHeight(false)) / 2;
            p.text(all, x, y, false, on ? other : chosen);
            x += wa;
            p.text(bar, x, y, false, other);
            x += wb;
            p.text(only, x, y, false, on ? chosen : other);
        };
    }
}

void Menus::fillCharacterList()
{
    gui::Window* lists = screen_ ? screen_->find(kCharLists) : nullptr;
    gui::Window* kind = screen_ ? screen_->find(kCharKind) : nullptr;
    gui::Window* name = screen_ ? screen_->find(kCharName) : nullptr;
    if (!lists || !kind || !name) {
        return;
    }
    lists->lines.clear();
    kind->lines.clear();
    name->lines.clear();
    // Each record's three lines in palette colour 14 (0x400D's): 0x1FE " ", 0x1FF Multiplayer or
    // Noxworld.c:Quest, 0x200 ElaborateNameFormat (the name, nox.str:<class>) with, for a quest
    // character, " - " Noxworld.c:Stage " %d" (its stage, 0 shown as 1).
    const SDL_Color pc = paletteColor(14);
    const nox::gui::Color color{pc.r, pc.g, pc.b, false};
    placeLines_.assign(shown_.size(), std::string());
    for (std::size_t i = 0; i < shown_.size(); ++i) {
        const auto& c = shownCharacter(i);
        const auto cls = static_cast<std::size_t>(c.info.characterClass);
        const std::string className = gui_.text(std::string("nox.str:") + kClassNames[std::min<std::size_t>(cls, 2)]);
        lists->lines.push_back({" ", color});
        std::string line = format("GuiInv.c:ElaborateNameFormat", {nox::strings::toUtf8(c.info.name), className});
        std::string what = gui_.text("Multiplayer", "SelChar.c");
        if (c.info.flags & 4) {
            const int stage = static_cast<std::int8_t>(c.info.questStage);
            line += " - " + gui_.text("Noxworld.c:Stage") + " " + std::to_string(stage == 0 ? 1 : stage);
            what = gui_.text("Noxworld.c:Quest");
        }
        // (noxcpp: where it was last played, in place of its kind, the game's mode's place first;
        // every place above the lists when it's selected. No note: as the game's.)
        if (const nox::client::character_notes::Notes* notes = i < shownNotes_.size() ? shownNotes_[i] : nullptr) {
            if (const nox::client::character_notes::Place* place = nox::client::character_notes::shownPlace(*notes, charTarget_)) {
                what = fitToList(placeTitle(*place), *kind);
            }
            placeLines_[i] = placesLine(*notes, charTarget_);
        }
        name->lines.push_back({line, color});
        kind->lines.push_back({what, color});
    }
    const int selected = shown_.empty() ? -1 : 0;
    lists->selectedLine = kind->selectedLine = name->selectedLine = selected;
    // findAutosaves: Load and Delete with something to load; New with nothing, or out of a quest, or
    // with fewer than 14 quest characters (client_countPlayerFiles04).
    enable(screen_, kCharLoad, !shown_.empty());
    enable(screen_, kCharDelete, !shown_.empty());
    enable(screen_, kCharNew,
           shown_.empty() || !questGame_ || nox::client::solo_menu::countQuestCharacters(saveDir_) < 14);
    markCopies(); // (noxcpp)
}

void Menus::chooseCharacter(const std::string& host)
{
    // (only a listed name that didn't resolve can't be joined; an unanswered server may)
    if (!host.starts_with('@')) {
        if (const auto* entry = browser_.entryFor(host); entry && entry->unresolved) {
            browser_.setMessage(NOX_TR("menus.servers.address_not_found_refresh", "Address not found. Refresh to try again."));
            return;
        }
    }
    // (noxcpp: a listed game that wants a newer NoX Core, marked "Update needed": its notice
    // instead of the join, however it was chosen; client_level_gate.hpp)
    if (!host.starts_with('@') && client_level::noticeInsteadOfJoin(browser_.entryFor(host))) {
        tooOldNotice();
        return;
    }
    // noxworld's Join: the saved characters if there are any, else a new one. A listed
    // game flagged 0x1000 is a quest's (the quest mark 1), and so is Host Quest's; Host's isn't.
    pendingHost_ = host;
    solo_ = false;
    soloScreensMode_.clear();
    targetFor(host); // (noxcpp: the characters played at its mode first: character_labels.hpp)
    // (A mode with a generated lobby: a network character, as one joining its server from the list,
    // whose lobby is a chat map with the quest only chosen.)
    // (noxcpp: a co-op campaign is listed as a quest for stock players; a NoX Core guest brings a
    // network character.)
    const auto* selected = browser_.selectedEntry();
    const bool coopGame = selected && selected->extended && (selected->extended->features & nox::lobby::ServerFeature::CoopCampaign);
    questGame_ = host == kHostQuestGame ||
                 (host != kHostGame && host != kHostEditGame && !modeOfHostKey(host) && !coopGame && (browser_.selectedGameFlags() & 0x1000u) != 0);
    // The character screen when there are characters of the game's kind by the File Info's own
    // flag (client_countPlayerFiles02, a quest's 04), not the list's filter: a
    // .plr flagged only 1 (or unread) is listed there but doesn't lead to it.
    namespace menu = nox::client::solo_menu;
    // (noxcpp: or, with none, copies of a deleted one of the kind: the screen's Restore backup...)
    viaSelChar_ = (questGame_ ? menu::countQuestCharacters(saveDir_) : menu::countNetworkCharacters(saveDir_)) != 0 ||
                  !menu::deletedCharacters(saveDir_, questGame_).empty();
    const State next = viaSelChar_ ? State::SelChar : State::SelClass;
    leave([this, next] { enter(next); });
}

void Menus::join(const nox::client::PlayerProfile& profile)
{
    if (wol_ && !wolLoggingIn_) {
        // Logged off WOL first (WOLAPI's connection isn't kept through the game here: a hosted
        // game posts itself with the same login), the join once the server has closed it.
        joinAfterLogOff_ = profile;
        logOffWol();
        wolDialog(gui_.text("Wolchat.c:PleaseWait"), gui_.text("WolChat.c:LoggingOff"), 0, {});
        return;
    }
    if (callbacks_.join && !pendingHost_.empty()) {
        // A listed quest game is joined as a quest client (CLIENT_ACCEPT's flags bit 7); our own
        // hosted quest isn't one yet when its client joins (the quest begins after).
        nox::client::PlayerProfile joining = profile;
        joining.quest = questGame_ && pendingHost_.front() != '@';
        callbacks_.join(pendingHost_, joining);
    }
}

bool Menus::onSelChar(gui::Window& from)
{
    // windowSelCharProc.
    if (solo_ && (from.id == kCharLoad || from.id == kCharDelete)) {
        return onSoloSelChar(from);
    }
    gui::Window* lists = screen_->find(kCharLists);
    gui::Window* kind = screen_->find(kCharKind);
    gui::Window* name = screen_->find(kCharName);
    const int selected = name ? name->selectedLine : -1;
    switch (from.id) {
    case kCharLists:
    case kCharKind:
    case kCharName:
        // The three lists select the same line.
        for (gui::Window* l : {lists, kind, name}) {
            if (l) {
                l->selectedLine = from.selectedLine;
            }
        }
        return true;
    case kCharLoad: {
        if (selected < 0 || selected >= static_cast<int>(shown_.size())) {
            return true;
        }
        // 0x1F6: a record with no path NoCanDo; the file read again (failing,
        // nothing) and held. The character as saved: name, class, sex, colours
        // and clothes; its spell bars come from its file in the game.
        const auto& record = shownCharacter(static_cast<std::size_t>(selected));
        if (record.path.empty()) {
            gui_.resources().sound(0x39D); // NoCanDo
            return true;
        }
        const auto read = nox::client::solo_saves::readPlr(record.path);
        if (!read.exists) {
            return true;
        }
        const nox::player::FileInfo info = read.infoRead ? read.info : record.info; // (the record kept without one)
        characterFile_ = record.path;
        const nox::client::PlayerProfile p = profileOf(info);
        leave([this, p] { join(p); });
        return true;
    }
    case kCharDelete: {
        if (selected < 0 || selected >= static_cast<int>(shown_.size())) {
            return true;
        }
        const auto path = shownCharacter(static_cast<std::size_t>(selected)).path;
        if (path.empty()) {
            gui_.resources().sound(0x39D); // (0x1F7: a record with no path, NoCanDo)
            return true;
        }
        dialog(gui_.text("GUISave.c:DeleteCharacterTitle"), gui_.text("GUISave.c:DeleteCharacterMessage"), 8 | 0x10,
               [this, path] {
                   // (noxcpp: the character kept among its copies first, for Restore backup...)
                   nox::player::save_backups::beforeCharacterDelete(path);
                   std::error_code ec;
                   std::filesystem::remove(path, ec);
                   std::filesystem::remove(nox::client::modbars::sidecarOf(path), ec); // (noxcpp: its mod slots, if any)
                   loadCharacters();
                   fillCharacterList();
               });
        return true;
    }
    case kCharSwitch: {
        // (noxcpp) The switch: the game's mode's characters alone, or every one (kept per screen).
        const bool on = !characterModeOnly();
        modeOnly_[charScreen_] = on;
        if (callbacks_.characterListModeOnly) {
            callbacks_.characterListModeOnly(charScreen_, on);
        }
        arrangeCharacters();
        fillCharacterList();
        for (gui::Window* l : {lists, kind, name}) {
            if (l) {
                l->scroll = 0;
            }
        }
        return true;
    }
    case kCharRestore: // (noxcpp) Restore backup... (menus_restore.cpp)
        openRestore();
        return true;
    case kCharNew:
        // (0x1F5: the script ids' counter set to 1000000000: our new game's own.)
        leave([this] { enter(State::SelClass); });
        return true;
    default:
        return false;
    }
}

bool Menus::onSelClass(int message, gui::Window& from)
{
    // The class screen: pointing at a portrait picks its class and shows its description; clicking
    // one does nothing more. Accept goes on to the looks.
    if (message == gui::Hover) {
        if (from.id >= kClassFirst && from.id <= kClassLast && classOffered(from.id - kClassFirst)) {
            pickClass(from.id);
        }
        return true;
    }
    if (message != gui::Clicked) {
        return false;
    }
    if (from.id == kClassAccept && chosenClass_ >= 0) {
        leave([this] { enter(State::SelColor); });
    }
    return true;
}

bool Menus::classOffered(int playerClass) const
{
    const nox::modes::CampaignInfo* campaign = soloCampaignInfo();
    return !campaign || (playerClass >= 0 && playerClass < 3 && (campaign->classes & (1u << playerClass)));
}

void Menus::pickClass(std::int32_t id)
{
    chosenClass_ = id;
    newClass_ = static_cast<std::uint8_t>(id - kClassFirst);
    enable(screen_, kClassAccept, true);
    if (gui::Window* t = screen_->find(kClassText)) {
        t->text = gui_.text(kClassNames[newClass_], "SelClass.c");
    }
}

// ------------------------------------------------------------------------------ SelColor

void Menus::setupSelColor()
{
    // The clothes' palette from modifier.bin; hair and skin are fixed.
    for (std::size_t i = 0; i < 32; ++i) {
        const auto* m = modifiers_.findModifier("UserColor" + std::to_string(i + 1));
        palette_[0][i] = m ? m->color : Rgb{0, 0, 0};
    }
    palette_[1] = kHairColors;
    palette_[2] = kSkinColors;

    // The starting colours.
    const std::pair<std::int32_t, std::uint32_t> starts[] = {
        {kColorSkin, colorData(2, 2)},    {kColorHair, colorData(1, 9)},    {kColorMustache, colorData(1, 9)},
        {kColorGoatee, colorData(1, 9)},  {kColorBeard, colorData(1, 9)},   {kColorPants, colorData(0, 12)},
        {kColorShirt1, colorData(0, 7)},  {kColorShirt2, colorData(0, 19)}, {kColorShoes1, colorData(0, 23)},
        {kColorShoes2, colorData(0, 6)},
    };
    const auto swatch = [this](gui::Window& self, gui::Painter& p) {
        // The whole button in its colour.
        const SDL_Point pos = self.screenPos();
        const Rgb c = colorOf(self.userData);
        p.fill(pos.x, pos.y, self.rect.w, self.rect.h, nox::gui::Color{c[0], c[1], c[2], false});
    };
    for (const auto& [id, data] : starts) {
        if (gui::Window* w = screen_->find(id)) {
            w->userData = data;
            w->draw = swatch;
        }
    }
    // The name: "DefaultName" to start with (game_showSelColor).
    if (gui::Window* name = screen_->find(kNameEntry)) {
        name->entry = nox::strings::fromUtf8(gui_.text("DefaultName", "SelColor.c")).substr(0, name->entryMax);
    }
    // Back from Options: the name, colours and facial hair as they were chosen.
    if (const auto kept = kept_.take<optionstrip::SelColorKept>()) {
        for (const auto& [id, data] : kept->colors) {
            if (gui::Window* w = screen_->find(id)) {
                w->userData = data;
            }
        }
        for (const auto& [id, on] : kept->labelsOn) {
            enable(screen_, id, on);
        }
        if (gui::Window* name = screen_->find(kNameEntry)) {
            name->entry = kept->name;
        }
    }
    // The picker (760) is a window of its own on top, hidden until a colour is clicked; a click
    // outside it closes it.
    picker_ = gui_.detach(screen_->find(kPicker));
    if (picker_) {
        picker_->show(false);
        picker_->status |= nox::gui::status::Above;
        for (std::int32_t id = kSwatchFirst; id <= kSwatchLast; ++id) {
            if (gui::Window* w = picker_->find(id)) {
                w->draw = swatch;
            }
        }
    }
    if (gui::Window* preview = screen_->find(kPreview)) {
        preview->draw = [this](gui::Window& self, gui::Painter& p) { drawPreview(self, p); };
    }
}

Menus::Rgb Menus::colorOf(std::uint32_t data) const
{
    const std::uint32_t table = data & 0xFFFF;
    const std::uint32_t index = data >> 16;
    if (table >= palette_.size() || index >= 32) {
        return {0, 0, 0};
    }
    return palette_[table][index];
}

Menus::Rgb Menus::colorOf(std::int32_t id) const
{
    const gui::Window* w = screen_ ? screen_->find(id) : nullptr;
    return w ? colorOf(w->userData) : Rgb{0, 0, 0};
}

bool Menus::isEnabled(std::int32_t id) const
{
    const gui::Window* w = screen_ ? screen_->find(id) : nullptr;
    return w && w->enabled();
}

void Menus::drawPreview(gui::Window& w, gui::Painter& p) const
{
    // the body in the skin and hair colours (facial hair that's switched off is skin
    // coloured), bald if the hair is off, then the street clothes in their colours: each
    // item's own material colours, with the chosen ones on the slots its modifiers would take.
    const SDL_Point pos = w.screenPos();
    const Rgb white{255, 255, 255};
    const Rgb skin = colorOf(kColorSkin);
    const auto facial = [&](std::int32_t label, std::int32_t color) {
        return isEnabled(label) ? colorOf(color) : skin;
    };
    SpriteCache::Materials body{};
    body.fill(white);
    body[1] = colorOf(kColorHair);
    body[2] = facial(kGoateeLabel, kColorGoatee);
    body[3] = skin;
    body[4] = facial(kBeardLabel, kColorBeard);
    body[5] = facial(kMustacheLabel, kColorMustache);
    body[6] = skin;
    // Always a man here: SelColor clears the sex (game_showSelColor).
    p.image(isEnabled(kHairLabel) ? "MaleBase" : "MaleBaldBase", pos.x, pos.y, body);

    struct Item {
        const char* image;
        const char* armor;
        /// Modifier position -> colour button (a position past the four: none).
        std::array<std::pair<std::size_t, std::int32_t>, 2> slots;
    };
    // In the armour images' order: sneakers (bit 0), pants (bit 2), shirt (bit 10).
    const Item items[] = {
        {"MaleStreetSneakers", "StreetSneakers", {{{1, kColorShoes1}, {0, kColorShoes2}}}},
        {"MaleStreetPants", "StreetPants", {{{1, kColorPants}, {9, 0}}}},
        {"MaleStreetShirt", "StreetShirt", {{{1, kColorShirt1}, {2, kColorShirt2}}}},
    };
    for (const auto& item : items) {
        SpriteCache::Materials m{};
        m.fill(white);
        if (const auto* def = modifiers_.findArmor(item.armor)) {
            for (std::size_t slot = 1; slot <= 6; ++slot) {
                m[slot] = def->colors[slot - 1];
            }
            for (const auto& [position, button] : item.slots) {
                if (position < def->modifierSlots.size() && def->modifierSlots[position] != 0) {
                    m[def->modifierSlots[position]] = colorOf(button);
                }
            }
        }
        p.image(item.image, pos.x, pos.y, m);
    }
}

void Menus::openPicker(std::int32_t target, SDL_Point at)
{
    // The picker shows the button's palette, modal, its right edge at the
    // mouse and centred on it.
    if (!picker_) {
        return;
    }
    pickerTarget_ = target;
    pickerTable_ = target == kColorSkin ? 2 : target <= kColorBeard ? 1 : 0;  // skin: table 2, hair and facial hair: 1, clothes: 0
    for (std::int32_t id = kSwatchFirst; id <= kSwatchLast; ++id) {
        if (gui::Window* w = picker_->find(id)) {
            w->userData = colorData(pickerTable_, static_cast<std::uint32_t>(id - kSwatchFirst));
        }
    }
    picker_->rect.x = at.x - picker_->rect.w;
    picker_->rect.y = at.y - picker_->rect.h / 2;
    picker_->show(true);
    gui_.setModal(picker_);
}

void Menus::pick(std::uint32_t index)
{
    if (!picker_) {
        return;
    }
    picker_->show(false);
    gui_.setModal(nullptr);
    if (index < 32) {
        if (gui::Window* w = screen_ ? screen_->find(pickerTarget_) : nullptr) {
            w->userData = colorData(pickerTable_, index);
        }
    }
}

bool Menus::onSelColor(gui::Window& from)
{
    // The looks screen's procedure.
    const std::int32_t id = from.id;
    if (id >= kColorSkin && id <= kColorShoes2) {
        // (noxcpp: the game controller's A opens it beside the button, on the colour it has.)
        const SDL_Point pos = from.screenPos();
        openPicker(id, gui::navPadInUse() ? SDL_Point{pos.x - 4, pos.y + from.rect.h / 2} : mouse_);
        if (picker_ && (from.userData & 0xFFFF) == pickerTable_) {
            gui_.setNavDefault(picker_->find(kSwatchFirst + static_cast<std::int32_t>(from.userData >> 16)));
        }
    } else if (id >= kToggleFirst && id <= kToggleLast) {
        // Facial hair (and hair) on or off.
        if (gui::Window* label = screen_->find(id - 20)) {
            enable(screen_, label->id, !label->enabled());
        }
    } else if (id >= kSwatchFirst && id <= kSwatchLast) {
        pick(static_cast<std::uint32_t>(id - kSwatchFirst));
    } else if (id == kColorAccept) {
        if (solo_) {
            startNewSolo();
        } else if (const auto made = saveNewCharacter()) {
            leave([this, p = *made] { join(p); });
        }
    } else {
        return false;
    }
    return true;
}

nox::player::FileInfo Menus::madeCharacter(std::u16string& name) const
{
    // The looks screen's Accept (and its join counterpart): the name (DefaultName if blank or
    // only spaces), the colours (facial hair switched off is skin coloured), the clothes, the
    // class; flags, level and the rest as the record was zeroed.
    name.clear();
    if (const gui::Window* entry = screen_ ? screen_->find(kNameEntry) : nullptr) {
        name = entry->entry;
    }
    const std::u16string fallback = nox::strings::fromUtf8(gui_.text("DefaultName", "SelColor.c"));
    if (name.empty() || !cleanName(name)) {
        name = fallback;
    }
    nox::player::FileInfo info;
    info.flags = 0;
    const Rgb skin = colorOf(kColorSkin);
    const auto facial = [&](std::int32_t label, std::int32_t color) {
        return isEnabled(label) ? colorOf(color) : skin;
    };
    info.colors = {facial(kHairLabel, kColorHair), skin, facial(kMustacheLabel, kColorMustache),
                   facial(kGoateeLabel, kColorGoatee), facial(kBeardLabel, kColorBeard)};
    const std::int32_t clothes[] = {kColorPants, kColorShirt1, kColorShirt2, kColorShoes1, kColorShoes2};
    for (std::size_t i = 0; i < 5; ++i) {
        const gui::Window* w = screen_->find(clothes[i]);
        info.clothing[i] = static_cast<std::uint8_t>(w ? w->userData >> 16 : 0);
    }
    info.name = name;
    info.characterClass = static_cast<nox::player::CharacterClass>(newClass_);
    info.isFemale = 0;
    info.level = 1;
    return info;
}

void Menus::startNewSolo()
{
    // The looks screen's Accept in a solo game, its solo branch (WORKING emptied, the
    // character's client sections written to Save\WORKING\Player.plr by the new character's
    // section writer (info, 1): the bars as the class screen emptied them (its starting set is
    // only a network game's), its File Info, the music), the class's first map; "Loading..." and
    // the screen out, the game started. A failed write leaves this screen open with an error dialog.
    namespace menu = nox::client::solo_menu;
    std::u16string name;
    const nox::player::FileInfo held = madeCharacter(name);
    // (noxcpp: a mod's campaign begins at its own first map, whatever the class.)
    const nox::modes::CampaignInfo* campaign = soloCampaignInfo();
    const std::string map = campaign ? campaign->firstMap : std::string(menu::firstMap(newClass_));
    nox::player::Music music;
    music.solo = 1;
    if (callbacks_.music) {
        music = callbacks_.music();
    }
    const auto cls = static_cast<nox::player::CharacterClass>(newClass_);
    const auto plr = menu::writeNewCharacter(soloRoot(), held, nox::client::SpellBars{}.toGui(cls), music, map,
                                             nox::client::solo_saves::localTime());
    if (plr.empty()) {
        characterSaveFailed(soloRoot() / "Save" / "WORKING", "Cannot write new solo character");
        return;
    }
    SDL_Log("menus: saved %s", nox::pathUtf8(plr).c_str());
    characterFile_ = plr;
    SoloStart start;
    start.info = nox::client::solo_saves::readPlr(plr).info; // (as the section writer left it)
    start.profile = profileOf(held);
    start.characterFile = plr;
    start.map = campaign ? campaignMapPath(gameDir_, soloCampaign(), map) : gameDir_ / "maps" / map / (map + ".map");
    showLoading(true);
    leave([this, start] { startSolo(start); });
}

void Menus::characterSaveFailed(const std::filesystem::path& path, const std::string& reason)
{
    SDL_Log("character save failed: %s: %s", nox::pathUtf8(path).c_str(), reason.c_str());
    // Defer creation until the current button callback has returned.
    deferred_.push_back([this] {
        dialog(NOX_TR("menus.save_failed.title", "Save failed"),
               NOX_TR("menus.save_failed.body",
                      "Check that your save folder is writable and has free space. See the log for details."),
               0x21, {});
        if (gui::Window* ok = dialog_->find(kDlgOk)) {
            ok->rect.x = (dialog_->rect.w - ok->rect.w) / 2;
        }
    });
}

std::optional<nox::client::PlayerProfile> Menus::saveNewCharacter()
{
    // The looks screen's Accept: the name (DefaultName if blank), the colours, and a new Save\<x>NN.plr.
    std::u16string name;
    nox::player::FileInfo info = madeCharacter(name);
    // (parseFileInfoData's write in a network game: 2, a quest's 4.)
    info.flags = nox::client::solo_menu::fileInfoFlags(info.flags, true, questGame_);
    {
        // GetLocalTime's SYSTEMTIME: year, month, weekday, day, hour, minute, second, ms.
        const auto now = std::chrono::system_clock::now();
        const std::time_t t = std::chrono::system_clock::to_time_t(now);
        std::tm tm{};
#ifdef _WIN32
        localtime_s(&tm, &t);
#else
        localtime_r(&t, &tm);
#endif
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
        info.time = {static_cast<std::uint16_t>(tm.tm_year + 1900), static_cast<std::uint16_t>(tm.tm_mon + 1),
                     static_cast<std::uint16_t>(tm.tm_wday),        static_cast<std::uint16_t>(tm.tm_mday),
                     static_cast<std::uint16_t>(tm.tm_hour),        static_cast<std::uint16_t>(tm.tm_min),
                     static_cast<std::uint16_t>(tm.tm_sec),         static_cast<std::uint16_t>(ms)};
    }

    // The file name: sprintf("%.6s%2.2d.plr") given the wide name, so its UTF-16 bytes up to
    // the first zero one (for most names, the first letter), then the first free number.
    // (noxcpp: of the name as the game stores it, strings::toWire, and each byte back as the
    // character it is there: a Russian install's "П" gives "П00.plr", as its game's does on a
    // Russian Windows; elsewhere as before.)
    std::u16string stem;
    const std::u16string stored = nox::strings::toWire(name);
    // The name's UTF-16 bytes, low then high, up to the first zero byte (6 at most).
    for (std::size_t i = 0; i < stored.size() * 2 && stem.size() < 6; ++i) {
        const auto byte = static_cast<char16_t>(i % 2 == 0 ? stored[i / 2] & 0xFF : stored[i / 2] >> 8);
        if (byte == 0) {
            break;
        }
        stem.push_back(byte);
    }
    nox::strings::fromWireInPlace(stem);
    std::error_code ec;
    std::filesystem::create_directories(saveDir_, ec);
    if (ec) {
        characterSaveFailed(saveDir_, ec.message());
        return std::nullopt;
    }
    std::filesystem::path path;
    for (int n = 0; n < 100; ++n) {  // the first free number, 00-99
        const std::u16string number{static_cast<char16_t>(u'0' + n / 10), static_cast<char16_t>(u'0' + n % 10)};
        const auto candidate = saveDir_ / std::filesystem::path(stem + number + u".plr");
        if (!std::filesystem::exists(candidate, ec)) {
            path = candidate;
            break;
        }
    }
    if (path.empty()) {
        characterSaveFailed(saveDir_, "No free character filename (all 100 slots used)");
        return std::nullopt;
    }
    // (A Russian install's path as its game's 8-bit text: path.string() would need Windows' own
    // code page to hold the Cyrillic.)
    info.savePath = nox::strings::wireCodepage() == nox::strings::LegacyCodepage::Cp1251
                        ? nox::strings::utf8ToWire8(reinterpret_cast<const char*>(path.u8string().c_str()))
                        : path.string();

    // The client sections, as the exe writes them for a new character: the spell bars (one of
    // the class's starting sets at random, the set picker with 0, from the class screen; for a
    // quest the picker with 1, every slot empty), the file info, the music.
    nox::player::PlayerFile file;
    nox::player::Gui bars = nox::client::SpellBars{}.toGui(info.characterClass);
    if (things_ && !questGame_) {
        std::random_device entropy;
        const int presets = nox::client::SpellBars::presetCount(info.characterClass);
        const int preset = nox::util::uniform_int_distribution<int>(0, std::max(presets - 1, 0))(entropy);
        bars = nox::client::SpellBars::defaults(info.characterClass, preset, *things_).toGui(info.characterClass);
    }
    file.sections.push_back({static_cast<std::uint32_t>(nox::player::SectionId::Gui), bars.serialize()});
    file.sections.push_back({static_cast<std::uint32_t>(nox::player::SectionId::FileInfo), info.serialize()});
    file.sections.push_back(
        {static_cast<std::uint32_t>(nox::player::SectionId::Music), nox::player::Music{}.serialize()});
    try {
        nox::player::savePlayerFile(path, file);
    } catch (const std::exception& ex) {
        characterSaveFailed(path, ex.what());
        return std::nullopt;
    }
    SDL_Log("menus: saved %s", nox::pathUtf8(path).c_str());
    characterFile_ = path;

    // The profile to join with, from the same looks: 5 colours (RGB each) and 5 clothing picks.
    return profileOf(info);
}

void Menus::draw(SDL_Renderer* renderer, int width, int height)
{
    if (const StartUpShown shown = startUpShown(startUpBlack_, dialog_ != nullptr, false); !shown.menus) {
        // (noxcpp) The start-up's black: the updater's box alone, if it's up.
        if (shown.dialog) {
            gui_.drawOnly(renderer, width, height, *dialog_);
        }
        return;
    }
    // The credits' screen in place of the hidden menu.
    if (creditsUp()) {
        credits_->drawScreens(renderer, width, height);
        return;
    }
    gui_.draw(renderer, width, height);
}

void Menus::drawNotice(SDL_Renderer* renderer, int width, int height, const std::string& text, const std::string& steady)
{
    gui::Painter p(renderer, gui_.resources(), width, height);
    const int w = p.textWidth(steady, true);
    p.text(text, (640 - w) / 2, (480 - p.fontHeight(true)) / 2, true, nox::gui::Color{240, 180, 42});
}

void Menus::drawOverAll(SDL_Renderer* renderer, int width, int height) const
{
    if (credits_) {
        credits_->drawOverAll(renderer, width, height);
    }
}

void Menus::handleEvent(const SDL_Event& event, int width, int height, std::uint64_t nowMs)
{
    nowMs_ = nowMs;
    outputSize_ = {width, height};
    // The mouse kept in layout units (640 x 480) for the picker and the test steps.
    if (event.type == SDL_EVENT_MOUSE_MOTION || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
        event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        const float x = event.type == SDL_EVENT_MOUSE_MOTION ? event.motion.x : event.button.x;
        const float y = event.type == SDL_EVENT_MOUSE_MOTION ? event.motion.y : event.button.y;
        const SDL_FPoint at = gui::Painter(nullptr, gui_.resources(), width, height).toLayout(x, y);
        mouse_ = {static_cast<int>(std::floor(at.x)), static_cast<int>(std::floor(at.y))};
    }
    if (event.type == SDL_EVENT_KEY_DOWN && gui_.composition().composing()) {
        return; // (noxcpp) Enter, Escape and Backspace are the input method's while it composes
    }
    if (!startUpTakesInput(startUpBlack_, dialog_ != nullptr)) {
        return; // (noxcpp) the start-up's black: the windows not drawn take no clicks, keys or pad
    }
    if (creditsUp()) {
        // The credits' window is modal with the input (Escape too: any key or click skips them).
        credits_->handleEvent(event, width, height);
        return;
    }
    if (picker_ && !picker_->hidden() && event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        // A press outside the picker closes it.
        const SDL_Rect r = picker_->rect;
        if (mouse_.x < r.x || mouse_.y < r.y || mouse_.x >= r.x + r.w || mouse_.y >= r.y + r.h) {
            pick(0xDEAD);  // an index of 32 or more only closes it
            return;
        }
    }
    if (dialog_ && dialog_ == dialogKeysOf_ && dialogEvents_ && !gui_.sliding() && dialogEvents_(event)) {
        return;
    }
    if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE && !event.key.repeat) {
        if (picker_ && !picker_->hidden()) {
            pick(0xDEAD);
            return;
        }
        if (dialog_ && dialogEscape_) {
            // (the join's dialog: Escape is its Cancel, or its OK once it says why the join
            // failed; none while it has no buttons)
            gui_.resources().sound(0x399);
            deferred_.push_back(dialogEscape_);
            return;
        }
        if (dialog_) {
            closeDialog(); // Escape closes a message box
            if (wolLoggingIn_) {
                wol_.reset(); // (and gives up a login under "Connecting...")
                wolLoggingIn_ = false;
            }
            return;
        }
        if (infoServer_ && gui::padEscape(event)) {
            closeGameInfo(); // ((noxcpp) the game controller's Back shuts the description box alone)
            return;
        }
        // Escape is Back (on the game list: the description box shut first).
        closeGameInfo();
        back();
        return;
    }
    if (event.type == SDL_EVENT_KEY_DOWN && dialog_ && dialog_ == dialogKeysOf_ && dialogKeys_ && !gui_.sliding() &&
        dialogKeys_(event.key)) {
        return; // (noxcpp's mode lists' arrows and Enter)
    }
    const bool onBrowserScreen = !stack_.empty() && stack_.back() == State::Browser && !leaving_;
    if (onBrowserScreen && !dialog_ && infoServer_ && event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        // (noxcpp: a press outside the description box shuts it, and does nothing else; the exe's
        // box is modal till Join or Escape)
        if (gui::Window* box = screen_ ? screen_->find(kWorldListPanel) : nullptr) {
            const SDL_FPoint m = gui::Painter(nullptr, gui_.resources(), width, height).toLayout(event.button.x, event.button.y);
            const SDL_Point pos = box->screenPos();
            if (m.x < static_cast<float>(pos.x) || m.y < static_cast<float>(pos.y) || m.x >= static_cast<float>(pos.x + box->rect.w) ||
                m.y >= static_cast<float>(pos.y + box->rect.h)) {
                closeGameInfo();
                return;
            }
        }
    }
    if (onBrowserScreen && !dialog_ && !infoServer_) { // (the description box has the mouse while it's up)
        if (const auto host = browser_.handleEvent(event, nowMs)) {
            chooseCharacter(*host);
            return;
        }
        if (const auto clicked = browser_.takeClicked()) {
            showGameInfo(clicked->entry, clicked->at, width, height); // (the game list's 0x4010)
            return;
        }
    }
    // No clicks reach the screens while one slides.
    if (!gui_.sliding()) {
        gui_.handleEvent(event, width, height);
    }
}

} // namespace noxsdl

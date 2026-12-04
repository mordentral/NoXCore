// (noxcpp) Replays in the menus (noxcore client/replay_file.hpp): "Replays" under the main menu's
// buttons, and the screen it opens, the character screen's own window file listing the replays in
// the game folder's replays\, newest first: each one's date, time, map, mode, length and players.
// Watch plays the selected one; Keep marks it kept (never rotated out: the rotation deletes only
// the oldest of the rest) or not; Delete asks, then deletes it.
#include "menus.hpp"

#include "campaign_line.hpp"
#include "console.hpp"
#include "replay_list.hpp"
#include "text_fit.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/strings/l10n.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <string>

namespace noxsdl {

namespace {

// SelChar.wnd
constexpr std::int32_t kKeep = 501, kWatch = 502, kDelete = 503, kLabel = 509, kLists = 510, kKind = 511, kName = 512;
// The main menu's button (in its bottom half, MainMenu.wnd's 120: under Play Intro, left of Credits'
// hanger) and the screen's line above the lists (the strip the character screen shows
// places in). No game window file uses the ids.
constexpr std::int32_t kMainBottom = 120, kCredits = 122, kReplaysButton = 4296, kReplaysLine = 4297;
constexpr SDL_Point kButtonAt{125, 104}; // (in the bottom half: it starts 270 down)
// Credits' picture is the art round its button too (its hanger below): the bar and its end caps alone.
constexpr SDL_Rect kButtonArt{-42, -8, 248, 49};
constexpr SDL_Rect kLineRect{108, 92, 400, 14};

namespace replay = nox::client::replay;
namespace fs = std::filesystem;

} // namespace

void Menus::addReplaysButton(nox::gui::WindowDef& def)
{
    // A copy of Credits' button (its pictures and font), in the bottom half's free corner.
    for (auto& child : def.children) {
        if (child.id != kMainBottom) {
            continue;
        }
        if (const nox::gui::WindowDef* credits = child.find(kCredits)) {
            nox::gui::WindowDef b = *credits;
            b.id = kReplaysButton;
            b.x = kButtonAt.x;
            b.y = kButtonAt.y;
            b.text.clear();
            b.tooltip.clear();
            // (First: drawn last, over the other buttons' rods and hangers it crosses.)
            child.children.insert(child.children.begin(), std::move(b));
        }
        return;
    }
}

void Menus::drawReplaysButton()
{
    if (gui::Window* w = screen_ ? screen_->find(kReplaysButton) : nullptr) {
        w->text = NOX_TR("menus.replays.button", "Replays");
        w->imageClip = kButtonArt; // (Credits' bar and end caps alone: not its hanger)
    }
}

void Menus::showReplays()
{
    nowMs_ = SDL_GetTicks(); // (the clock stood still through the replay)
    reset();
    showLoading(false);
    stack_ = {State::MainMenu};
    enter(State::Replays);
}

void Menus::enterReplays()
{
    nox::gui::WindowDef def = nox::gui::loadWindowFile(windowDir_ / "SelChar.wnd");
    addUserWindow(def, kReplaysLine, kLineRect.x, kLineRect.y, kLineRect.w, kLineRect.h, false);
    screen_ = gui_.load(def, [this](gui::Window&, int message, gui::Window& from) {
        if (message == gui::PadScrolled) {
            for (const auto id : {kLists, kKind, kName}) {
                if (gui::Window* l = screen_->find(id)) {
                    l->scroll = from.scroll;
                }
            }
            return true;
        }
        return shellSound(message) && message == gui::Clicked && onReplays(from);
    });
    slides_.push_back(gui_.slideIn(screen_, {0, -440}, {0, 20}, {0, -40}));
    if (gui::Window* lists = screen_->find(kLists)) {
        lists->proc = screen_->proc;
        lists->nav = gui::Window::Nav::On;
        for (const auto id : {kKind, kName}) {
            if (gui::Window* l = lists->find(id)) {
                l->nav = gui::Window::Nav::Off;
            }
        }
    }
    if (gui::Window* label = screen_->find(kLabel)) {
        label->text = NOX_TR("menus.replays.title", "Replays");
    }
    if (gui::Window* line = screen_->find(kReplaysLine)) {
        // The selected replay's players and what recorded it; with none, how to make some. (Made
        // when the selection or its Keep changes, each frame only drawn.)
        line->draw = [this, shown = std::string(), from = std::array<std::size_t, 3>{}, made = false](gui::Window& self, gui::Painter& p) mutable {
            // (What it was made for: the selection, its Keep, the list's length after a Delete.)
            const int sel = selectedReplay();
            const std::array<std::size_t, 3> key{static_cast<std::size_t>(sel + 1),
                                                 sel >= 0 && replays_[static_cast<std::size_t>(sel)].header.kept() ? 1u : 0u, replays_.size()};
            if (key != from || !made) {
                from = key;
                made = true;
                if (replays_.empty()) {
                    shown = fitToList(NOX_TR("menus.replays.none", "No replays yet: turn on Record Games in Options (More)."), self);
                } else if (sel >= 0) {
                    gui::Painter measure(nullptr, gui_.resources(), 2.0f, 0.0f, 0.0f);
                    measure.setLargeScale(self.largeScale);
                    const auto width = [&](const std::string& t) { return measure.textWidth(t, self.largeFont); };
                    const int room = self.rect.w - 7 - 6; // (as fitToList's)
                    shown = replay_list::selectedText(replays_[static_cast<std::size_t>(sel)], room,
                                                      [&](const std::string& t, int r) { return fitText(t, std::max(r, 0), width, true); }, width);
                    shown = fitToList(shown, self);
                } else {
                    shown.clear();
                }
            }
            if (!shown.empty()) {
                drawGoldLine(self, p, shown);
            }
        };
    }
    if (gui::Window* w = screen_->find(kWatch)) {
        w->text = NOX_TR("menus.replays.watch", "Watch");
    }
    if (gui::Window* w = screen_->find(kDelete)) {
        w->text = NOX_TR("menus.replays.delete", "Delete");
    }
    optsBack_->show(true);
    fillReplaysList();
}

int Menus::selectedReplay() const
{
    const gui::Window* kind = screen_ ? screen_->find(kKind) : nullptr;
    const int sel = kind ? kind->selectedLine : -1;
    return sel >= 0 && sel < static_cast<int>(replays_.size()) ? sel : -1;
}

void Menus::fillReplaysList()
{
    // Each replay a line: its date in the narrow column, its time, map, mode, length and players in
    // the wide one; a kept one in white. The selection kept on the same file when the list is made
    // again (after a Keep), else the first.
    gui::Window* lists = screen_ ? screen_->find(kLists) : nullptr;
    gui::Window* kind = screen_ ? screen_->find(kKind) : nullptr;
    gui::Window* name = screen_ ? screen_->find(kName) : nullptr;
    if (!lists || !kind || !name) {
        return;
    }
    const int was = selectedReplay();
    const fs::path wasPath = was >= 0 ? replays_[static_cast<std::size_t>(was)].path : fs::path();
    replays_ = replay::list(replay::folderOf(saveRoot_));
    lists->lines.clear();
    kind->lines.clear();
    name->lines.clear();
    const nox::gui::Color color = paletteWindowColor(14);
    const nox::gui::Color kept{255, 255, 255}; // (a kept one in white)
    int selected = replays_.empty() ? -1 : 0;
    for (std::size_t i = 0; i < replays_.size(); ++i) {
        const replay::Info& r = replays_[i];
        const auto [date, time] = r.header.startUtc ? replay_list::whenText(r.header.startUtc) : std::pair<std::string, std::string>{"?", ""};
        const nox::gui::Color c = r.header.kept() ? kept : color;
        lists->lines.push_back({" ", c});
        kind->lines.push_back({fitToList(date, *kind), c});
        name->lines.push_back({fitToList((time.empty() ? std::string() : time + "  ") + replay_list::detailText(r), *name), c});
        if (!wasPath.empty() && r.path == wasPath) {
            selected = static_cast<int>(i);
        }
    }
    lists->selectedLine = kind->selectedLine = name->selectedLine = selected;
    // Keep reads "Don't Keep" for a kept one.
    if (gui::Window* keep = screen_->find(kKeep)) {
        const bool isKept = selected >= 0 && replays_[static_cast<std::size_t>(selected)].header.kept();
        keep->text = isKept ? NOX_TR("menus.replays.unkeep", "Don't Keep") : NOX_TR("menus.replays.keep", "Keep");
    }
    enable(screen_, kWatch, selected >= 0);
    enable(screen_, kKeep, selected >= 0);
    enable(screen_, kDelete, selected >= 0);
}

bool Menus::onReplays(gui::Window& from)
{
    gui::Window* lists = screen_->find(kLists);
    gui::Window* kind = screen_->find(kKind);
    gui::Window* name = screen_->find(kName);
    const int sel = selectedReplay();
    switch (from.id) {
    case kLists:
    case kKind:
    case kName: {
        for (gui::Window* l : {lists, kind, name}) {
            if (l) {
                l->selectedLine = from.selectedLine;
            }
        }
        if (gui::Window* keep = screen_->find(kKeep)) {
            const int now = selectedReplay();
            keep->text = now >= 0 && replays_[static_cast<std::size_t>(now)].header.kept() ? NOX_TR("menus.replays.unkeep", "Don't Keep")
                                                                                             : NOX_TR("menus.replays.keep", "Keep");
        }
        return true;
    }
    case kWatch: {
        if (sel < 0 || !callbacks_.playReplay) {
            gui_.resources().sound(0x39D); // NoCanDo
            return true;
        }
        const fs::path path = replays_[static_cast<std::size_t>(sel)].path;
        if (const auto why = callbacks_.playReplay(path)) {
            dialog(NOX_TR("menus.replays.title", "Replays"), *why, 0x21, {});
        }
        return true;
    }
    case kKeep: {
        if (sel < 0) {
            gui_.resources().sound(0x39D);
            return true;
        }
        const replay::Info& r = replays_[static_cast<std::size_t>(sel)];
        const bool done = replay::setKept(r.path, !r.header.kept());
        SDL_Log("replays: %s %s", done ? (r.header.kept() ? "no longer keeping" : "keeping") : "couldn't change", nox::pathUtf8(r.path).c_str());
        fillReplaysList();
        return true;
    }
    case kDelete: {
        if (sel < 0) {
            gui_.resources().sound(0x39D);
            return true;
        }
        const fs::path path = replays_[static_cast<std::size_t>(sel)].path;
        dialog(NOX_TR("menus.replays.title", "Replays"), NOX_TR("menus.replays.confirm_delete", "Delete this replay? It can't be brought back."),
               8 | 0x10, [this, path] {
                   const bool done = replay::remove(path);
                   SDL_Log("replays: %s %s", done ? "deleted" : "couldn't delete", nox::pathUtf8(path).c_str());
                   fillReplaysList();
               });
        return true;
    }
    default:
        return false;
    }
}

} // namespace noxsdl

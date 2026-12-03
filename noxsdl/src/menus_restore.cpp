// (noxcpp) The saves' copies (noxcore player/save_backups.hpp) in the menus: "Restore backup..."
// under the character screen's buttons (the network characters', and the solo screens' saved games:
// the load-game list), and the screen it opens, the character screen's own window file listing the
// chosen save's copies, newest first, with their time, character, level and place, then (the
// network characters') the copies of characters deleted since. Its Restore asks, then puts the copy
// in place (the save as it was kept as a copy first) and goes back.
#include "menus.hpp"

#include "campaign_line.hpp"
#include "campaign_text.hpp"
#include "console.hpp"
#include "text_fit.hpp"

#include "noxcore/client/solo_menu.hpp"
#include "noxcore/client/solo_saves.hpp"
#include "noxcore/client/text_fields.hpp"
#include "noxcore/io/file.hpp"
#include "noxcore/player/save_backups.hpp"
#include "noxcore/strings/l10n.hpp"
#include "noxcore/strings/string_table.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <string>

namespace noxsdl {

namespace {

// SelChar.wnd
constexpr std::int32_t kNew = 501, kLoad = 502, kDelete = 503, kLabel = 509, kLists = 510, kKind = 511, kName = 512;
// The restore button (a user window; no game window file uses the id) and the restore screen's
// title line (in the strip the character screen shows places in).
constexpr std::int32_t kRestoreButton = 4294, kRestoreTitle = 4295;
constexpr SDL_Rect kTitleRect{108, 92, 400, 14};
/// Under the buttons; under the switch when the character screen has one.
constexpr SDL_Rect kButtonRect{140, 399, 336, 15}, kButtonBelowSwitch{140, 417, 336, 15};

namespace backups = nox::player::save_backups;
namespace saves = nox::client::solo_saves;
namespace fs = std::filesystem;

} // namespace

void Menus::addRestoreButton(nox::gui::WindowDef& def, bool belowSwitch)
{
    const SDL_Rect r = belowSwitch ? kButtonBelowSwitch : kButtonRect;
    addUserWindow(def, kRestoreButton, r.x, r.y, r.w, r.h, true);
}

void Menus::drawRestoreButton()
{
    // A dark strip, as the switch's, "Restore backup..." in the menus' gold when the selected save
    // has copies, dim when it has none.
    gui::Window* w = screen_ ? screen_->find(kRestoreButton) : nullptr;
    gui::Window* kind = screen_ ? screen_->find(kKind) : nullptr;
    if (!w || !kind) {
        return;
    }
    w->draw = [this, kind, text = NOX_TR("menus.restore.button", "Restore backup...")](gui::Window& self, gui::Painter& p) {
        const SDL_Point pos = self.screenPos();
        const bool lit = (self.state & gui::kLit) != 0;
        const int sel = kind->selectedLine;
        const bool any = (sel >= 0 && sel < static_cast<int>(hasCopies_.size()) && hasCopies_[static_cast<std::size_t>(sel)]) ||
                         !goneCharacters_.empty();
        p.fillAlpha(pos.x, pos.y, self.rect.w, self.rect.h, SDL_Color{0, 0, 0, static_cast<std::uint8_t>(lit && any ? 200 : 160)});
        const int tw = p.textWidth(text, false);
        p.text(text, pos.x + (self.rect.w - tw) / 2, pos.y + (self.rect.h - p.fontHeight(false)) / 2, false,
               any ? nox::gui::Color{240, 180, 42} : nox::gui::Color{150, 132, 100});
    };
}

std::optional<Menus::RestoreTarget> Menus::restoreTargetOf(int line) const
{
    if (line < 0) {
        return std::nullopt;
    }
    const auto i = static_cast<std::size_t>(line);
    RestoreTarget t;
    if (solo_) {
        if (i >= soloSlots_.size()) {
            return std::nullopt;
        }
        const auto& slot = soloSlots_[i];
        t.game = true;
        t.path = slot.plr.parent_path(); // (the slot's folder)
        t.title = slot.name == "AUTOSAVE" ? gui_.text("AutoSaveLabel", "GUISave.c")
                                          : nox::l10n::format(NOX_TR("menus.restore.slot", "Saved game {slot}"),
                                                              {{"slot", std::to_string(i)}});
        return t;
    }
    if (i >= shown_.size()) {
        return std::nullopt;
    }
    const Character& c = shownCharacter(i);
    if (c.path.empty()) {
        return std::nullopt;
    }
    t.path = c.path;
    t.title = nox::strings::toUtf8(c.info.name);
    return t;
}

void Menus::markCopies()
{
    // Whether each line's save has copies, and the screen's deleted characters with copies, looked
    // up once as the list is made (the button's draw only reads them). A deleted character is the
    // screen's when its newest copy is of the screen's kind (a quest character for a quest game).
    const gui::Window* kind = screen_ ? screen_->find(kKind) : nullptr;
    hasCopies_.assign(kind ? kind->lines.size() : 0, false);
    for (std::size_t i = 0; i < hasCopies_.size(); ++i) {
        if (const auto t = restoreTargetOf(static_cast<int>(i))) {
            hasCopies_[i] = !backups::list(t->game ? backups::gameFolder(t->path) : backups::characterFolder(t->path)).empty();
        }
    }
    goneCharacters_.clear();
    if (!solo_) {
        for (fs::path& plr : backups::goneCharacters(saveDir_)) {
            const auto copies = backups::list(backups::characterFolder(plr));
            const saves::Slot read = copies.empty() ? saves::Slot{} : saves::readPlr(copies.front().path);
            if (read.exists && nox::client::solo_menu::listedForGame(read.infoRead ? read.info.flags : 0u, questGame_)) {
                goneCharacters_.push_back(std::move(plr));
            }
        }
    }
}

void Menus::openRestore()
{
    // The button: the selected save's copies on a screen of their own; none, NoCanDo.
    const gui::Window* kind = screen_ ? screen_->find(kKind) : nullptr;
    // (A network character screen with deleted characters' copies: their list, after the selected
    // character's copies if it has any.)
    const int line = kind ? kind->selectedLine : -1;
    auto target = restoreTargetOf(line);
    if (!target || line >= static_cast<int>(hasCopies_.size()) || !hasCopies_[static_cast<std::size_t>(line)]) {
        target.reset();
    }
    if (!target && !solo_ && !goneCharacters_.empty()) {
        target = RestoreTarget{false, {}, NOX_TR("menus.restore.deleted", "Deleted characters")};
    }
    if (!target) {
        gui_.resources().sound(0x39D); // NoCanDo
        return;
    }
    restore_ = *target;
    // The character screen's pick, for its return.
    optionstrip::SelCharKept kept;
    for (const auto id : {kLists, kKind, kName}) {
        if (const gui::Window* list = screen_->find(id)) {
            kept.lists.push_back({id, list->selectedLine, list->scroll});
        }
    }
    restoreReturn_ = std::move(kept);
    leave([this] { enter(State::Restore); });
}

void Menus::enterRestore()
{
    nox::gui::WindowDef def = nox::gui::loadWindowFile(windowDir_ / "SelChar.wnd");
    addUserWindow(def, kRestoreTitle, kTitleRect.x, kTitleRect.y, kTitleRect.w, kTitleRect.h, false);
    screen_ = gui_.load(def, [this](gui::Window&, int message, gui::Window& from) {
        if (message == gui::PadScrolled) {
            for (const auto id : {kLists, kKind, kName}) {
                if (gui::Window* l = screen_->find(id)) {
                    l->scroll = from.scroll;
                }
            }
            return true;
        }
        return shellSound(message) && message == gui::Clicked && onRestore(from);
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
        label->text = NOX_TR("menus.restore.label", "Restore Backup");
    }
    if (gui::Window* title = screen_->find(kRestoreTitle)) {
        title->draw = [text = restore_.title](gui::Window& self, gui::Painter& p) { drawGoldLine(self, p, text); };
    }
    for (const auto id : {kNew, kDelete}) {
        if (gui::Window* w = screen_->find(id)) {
            w->show(false);
        }
    }
    if (gui::Window* load = screen_->find(kLoad)) {
        load->text = NOX_TR("menus.restore.restore", "Restore");
    }
    optsBack_->show(true);
    fillRestoreList();
}

void Menus::fillRestoreList()
{
    // Each copy: its save's own date and time (the copy's when its File Info doesn't read), the
    // character and class, its level, and for a saved game the place it was saved at.
    gui::Window* lists = screen_ ? screen_->find(kLists) : nullptr;
    gui::Window* kind = screen_ ? screen_->find(kKind) : nullptr;
    gui::Window* name = screen_ ? screen_->find(kName) : nullptr;
    if (!lists || !kind || !name) {
        return;
    }
    lists->lines.clear();
    kind->lines.clear();
    name->lines.clear();
    restoreCopies_.clear();
    restoreTargets_.clear();
    const auto addCopies = [this](const fs::path& save, std::vector<backups::Copy> copies) {
        for (backups::Copy& c : copies) {
            restoreCopies_.push_back(std::move(c));
            restoreTargets_.push_back(save);
        }
    };
    if (!restore_.path.empty()) {
        addCopies(restore_.path, backups::list(restore_.game ? backups::gameFolder(restore_.path) : backups::characterFolder(restore_.path)));
    }
    if (!restore_.game) {
        for (const fs::path& plr : goneCharacters_) {
            addCopies(plr, backups::list(backups::characterFolder(plr)));
        }
    }
    const nox::gui::Color color = paletteWindowColor(14);
    const std::string campaign = solo_ ? soloCampaignTitle() : std::string();
    for (const auto& copy : restoreCopies_) {
        const saves::Slot read = saves::readPlr(backups::plrOf(copy));
        // (The date in the narrow column, the time before the rest: each copy one line. The save's own
        // time, else the copy's: "2026-12-03 14:25".)
        const std::string copied = backups::whenText(copy.when);
        std::string date = copied.substr(0, copied.find(' '));
        std::string time = copied.find(' ') == std::string::npos ? std::string() : copied.substr(copied.find(' ') + 1);
        std::string line = "?";
        if (read.exists && read.infoRead) {
            const int cls = static_cast<int>(read.info.characterClass);
            const std::string className = gui_.text("nox.str:" + std::string(saves::className(cls)));
            const std::string saved = saves::whenText(read.info.time); // ("%S, %S ")
            if (const auto comma = saved.find(", "); comma != std::string::npos && read.info.time[0] != 0) {
                date = saved.substr(0, comma);
                time = saved.substr(comma + 2, saved.find_last_not_of(' ') + 1 - (comma + 2));
            }
            line = format(restore_.game ? "GUISave.c:the" : "GuiInv.c:ElaborateNameFormat",
                          {nox::strings::toUtf8(read.info.name), className});
            line += " - " + nox::l10n::format(NOX_TR("menus.restore.level", "level {level}"), {{"level", std::to_string(read.info.level)}});
            if (restore_.game) {
                line += " - " + campaignSavePlace(gui_.text(std::string(saves::stageLabel(read.info.questStage, cls))), read.info.mapName, campaign);
            }
        }
        lists->lines.push_back({" ", color});
        kind->lines.push_back({fitToList(date, *kind), color});
        name->lines.push_back({fitToList(time.empty() ? line : time + "  " + line, *name), color});
    }
    const int selected = restoreCopies_.empty() ? -1 : 0;
    lists->selectedLine = kind->selectedLine = name->selectedLine = selected;
    enable(screen_, kLoad, !restoreCopies_.empty());
}

bool Menus::onRestore(gui::Window& from)
{
    gui::Window* lists = screen_->find(kLists);
    gui::Window* kind = screen_->find(kKind);
    gui::Window* name = screen_->find(kName);
    switch (from.id) {
    case kLists:
    case kKind:
    case kName:
        for (gui::Window* l : {lists, kind, name}) {
            if (l) {
                l->selectedLine = from.selectedLine;
            }
        }
        return true;
    case kLoad: {
        const int sel = kind ? kind->selectedLine : -1;
        if (sel < 0 || sel >= static_cast<int>(restoreCopies_.size())) {
            gui_.resources().sound(0x39D);
            return true;
        }
        const backups::Copy copy = restoreCopies_[static_cast<std::size_t>(sel)];
        const fs::path save = restoreTargets_[static_cast<std::size_t>(sel)];
        dialog(NOX_TR("menus.restore.label", "Restore Backup"),
               NOX_TR("menus.restore.confirm", "Put this copy in place of the save? The save as it is now is kept as a copy first."),
               8 | 0x10, [this, copy, save] {
                   const bool done = restore_.game ? backups::restoreGame(save, copy) : backups::restoreCharacter(save, copy);
                   SDL_Log("menus: %s %s from %s", done ? "restored" : "couldn't restore", nox::pathUtf8(save).c_str(),
                           nox::pathUtf8(copy.path).c_str());
                   if (!done) {
                       dialog(NOX_TR("menus.restore.label", "Restore Backup"),
                              NOX_TR("menus.restore.failed", "The copy couldn't be restored. The save is as it was."), 0x21, {});
                       return;
                   }
                   back();
               });
        return true;
    }
    default:
        return false;
    }
}

} // namespace noxsdl

// (noxcpp) What's New in the program (whats_new.hpp): whether this start shows it, its window over the
// main menu (the menus' message box, made as tall as its points), and noxcore.cfg's note of the build.
#include "app.hpp"
#include "exe_dir.hpp"
#include "backend_hooks.hpp"
#include "menus.hpp"
#include "whats_new.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/strings/l10n.hpp"
#include "noxcore/update/update.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <fstream>
#include <span>
#include <sstream>

namespace noxsdl {

namespace fs = std::filesystem;

namespace {

/// A small text file whole; empty when it isn't there, can't be read or is larger than `most`.
std::string readSmallText(const fs::path& file, std::size_t most)
{
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    if (ec || size > most) {
        return {};
    }
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

/// `build` noted: noxcore.cfg's WhatsNewSeen line set (its other lines as they are), and the App's
/// copy, so the Options' next save keeps it.
void remember(App& app, const std::string& build)
{
    app.whatsNew.seen = build;
    writeSettingLine(app, whatsnew::kSetting, build);
}

// dlg.wnd (the menus' message box)
constexpr std::int32_t kDlgOk = 4001, kDlgCancel = 4002, kDlgText = 4004, kDlgTitle = 4005, kDlgNo = 4006, kDlgYes = 4007;

} // namespace

void writeSettingLine(const App& app, const char* name, const std::string& value)
{
    const fs::path file = backend::settingsDirectory(app.gameDir) / "noxcore.cfg";
    const std::string text = whatsnew::withSetting(readSmallText(file, 1024 * 1024), name, value);
    if (!nox::tryReplaceFileBytes(file, std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()))) {
        SDL_Log("couldn't write %s = %s to noxcore.cfg", name, value.c_str());
    }
}

void readWhatsNewFlags(App& app, int argc, char* argv[])
{
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i] ? argv[i] : "";
        if (a == "--no-whats-new") {
            app.whatsNew.off = true;
#ifndef NOX_NO_TEST_COMMANDS
        } else if (a == "--whats-new") {
            app.whatsNew.forced = true;
#endif
        }
    }
}

void noteWhatsNewSettings(App& app, const fs::path& settingsDir)
{
    std::error_code ec;
    app.whatsNew.settingsExisted = fs::exists(settingsDir / "noxcore.cfg", ec) || fs::exists(settingsDir / "noxsdl.cfg", ec);
}

void armWhatsNew(App& app, bool playerStart)
{
    whatsnew::State& s = app.whatsNew;
    s.pending = false;
    // The warning about old game files (patch_warning.hpp) comes on the same starts.
    app.patchWarning.pending = !app.patchWarning.missing.empty() && (s.forced || (playerStart && !app.patchWarning.hidden));
    if (!s.forced && (s.off || !playerStart)) {
        return; // (a test's or the command line's start: nothing shown, nothing noted)
    }
    const fs::path exeDir = exeFolder();
    if (exeDir.empty()) {
        return;
    }
    const std::string build = whatsnew::buildOf(readSmallText(exeDir / nox::update::kLocationFile, whatsnew::kMostBytes));
    const whatsnew::Action action = s.forced ? whatsnew::Action::Show : whatsnew::decide(build, s.settingsExisted, s.seen);
    if (action == whatsnew::Action::None) {
        return;
    }
    if (action == whatsnew::Action::Remember) {
        SDL_Log("what's new: a new install: build %s noted, nothing shown", build.c_str());
        remember(app, build);
        return;
    }
    const auto notes = whatsnew::parse(readSmallText(exeDir / whatsnew::kFile, whatsnew::kMostBytes));
    const whatsnew::Section* section = notes ? whatsnew::sectionFor(*notes, nox::l10n::language()) : nullptr;
    if (!section) {
        SDL_Log("what's new: %s has nothing to show", whatsnew::kFile);
        if (!s.forced) {
            remember(app, build);
        }
        return;
    }
    if (!notes->build.empty() && !build.empty() && notes->build != build) {
        SDL_Log("what's new: %s is for build %s, this is %s (shown all the same)", whatsnew::kFile, notes->build.c_str(), build.c_str());
    }
    s.title = NOX_TR("whatsnew.title", "What's New");
    s.text = whatsnew::body(*section);
    s.build = s.forced ? std::string() : build;
    s.pending = true;
}

void showWhatsNew(App& app)
{
    whatsnew::State& s = app.whatsNew;
    if (!s.pending || !app.menus) {
        return;
    }
    s.pending = false;
    if (!s.build.empty()) {
        remember(app, s.build); // (noted as it's shown: never again for this build)
    }
    SDL_Log("what's new: shown%s%s", s.build.empty() ? "" : " for build ", s.build.c_str());
    app.menus->wideDialog(s.title, s.text, NOX_TR("whatsnew.patch_notes", "Patch Notes"), [] {
        if (!SDL_OpenURL(whatsnew::kPatchNotesUrl)) {
            SDL_Log("what's new: couldn't open %s: %s", whatsnew::kPatchNotesUrl, SDL_GetError());
        }
    });
}

void Menus::wideDialog(const std::string& title, const std::string& text, const std::string& linkText, std::function<void()> onLink,
                       std::function<void()> onOk)
{
    dialog(title, text, 1 | 0x10, onOk, std::move(onLink), {}, linkText);
    // The box made wider than dlg.wnd's and as tall as the points (up to the screen's height), its
    // text from the left, OK left of the middle and the link's button right of it.
    constexpr int kW = 420, kTextW = kW - 28, kTextY = 28, kButtonsH = 36, kMostH = 470;
    gui::Painter p(nullptr, gui_.resources(), 640, 480);
    const int textH = std::min(p.textHeight(text, false, kTextW), kMostH - kTextY - kButtonsH - 8);
    const int h = std::max(160, kTextY + textH + 8 + kButtonsH);
    dialog_->rect.w = kW;
    dialog_->rect.h = h;
    if (gui::Window* t = dialog_->find(kDlgTitle)) {
        t->rect = {5, 4, kW - 10, 15};
        p.setLargeScale(t->largeScale);
        t->rect.h = std::max(t->rect.h, p.textHeight(t->text, t->largeFont, t->rect.w * 19 / 20));
    }
    if (gui::Window* t = dialog_->find(kDlgText)) {
        t->rect = {14, kTextY, kTextW, h - kTextY - kButtonsH};
        if (auto* st = std::get_if<nox::gui::StaticTextData>(&t->data)) {
            st->center = false;
        }
    }
    const int buttonY = h - kButtonsH + 6;
    gui::Window* ok = dialog_->find(kDlgOk);
    gui::Window* link = dialog_->find(kDlgNo);
    if (ok) {
        ok->rect.x = kW / 2 - ok->rect.w - 12;
        ok->rect.y = buttonY;
    }
    if (link) {
        // As wide as its label in the large font needs (the game's button holds a short word):
        // its art widened, never squeezed.
        p.setLargeScale(link->largeScale);
        const int need = p.textWidth(link->text, true) + 20;
        if (need > link->rect.w) {
            link->imageWiden = need - link->rect.w;
            link->rect.w = need;
        }
        link->rect.x = kW / 2 + 12;
        link->rect.y = buttonY;
    }
    for (const auto id : {kDlgYes, kDlgCancel}) {
        if (gui::Window* b = dialog_->find(id)) {
            b->show(false);
        }
    }
    gui::centreOnScreen(*dialog_);
    gui_.setNavDefault(ok); // (the pad starts on OK, not on the link)
    // Escape (the pad's B) and Enter: OK's, the box closed.
    const auto close = [this, onOk = std::move(onOk)] {
        const auto then = onOk; // (closing drops this)
        closeDialog();
        if (then) {
            then();
        }
    };
    dialogEscape_ = close;
    dialogKeys_ = [this, close](const SDL_KeyboardEvent& key) {
        if (key.key != SDLK_RETURN && key.key != SDLK_KP_ENTER) {
            return false;
        }
        if (!key.repeat) {
            gui_.resources().sound(0x399);
            deferred_.push_back(close);
        }
        return true;
    };
    dialogKeysOf_ = dialog_;
}

} // namespace noxsdl

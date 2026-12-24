// Dynamic shadows' masks found, or asked for and made (shadow_setup.hpp).
#include "shadow_setup.hpp"

#include "app.hpp"
#include "backend_hooks.hpp"
#include "choice_box.hpp"
#include "map_cache_dir.hpp"
#include "exe_dir.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/strings/l10n.hpp"
#include "noxcore/video/image_pack.hpp"

#include <algorithm>
#include <map>
#include <span>
#include <utility>

namespace noxsdl {

namespace fs = std::filesystem;

namespace {

namespace st = nox::gui::status;

constexpr std::int32_t kBar = 4090; // (ours)
// The box's layout (the 640 x 480 screen's units).
constexpr int kWidth = 360, kHeight = 206;
constexpr int kButtonWidth = 132, kButtonHeight = 24, kButtonY = kHeight - kButtonHeight - 12;
constexpr int kBarX = 50, kBarY = kButtonY - 22, kBarHeight = 10;

std::uint32_t videoIdxCrc(App& app)
{
    auto& crc = app.shadowSetup.videoIdx;
    if (!crc) {
        crc = nox::video::packCrc(nox::readFileBytes(app.gameDir / "video.idx"));
    }
    return *crc;
}

/// The HD packs there are, in use or not: the images' and the animations'.
std::vector<fs::path> hdPacks(const App& app)
{
    std::vector<fs::path> packs;
    for (const fs::path& pack : {app.imagePack, app.animationPack}) {
        if (!pack.empty()) {
            packs.push_back(pack);
        }
    }
    return packs;
}

/// An HD pack's id.
std::uint32_t idOf(App& app, const fs::path& pack)
{
    const auto [at, fresh] = app.shadowSetup.packIds.try_emplace(pack, 0);
    if (fresh) {
        try {
            at->second = nox::video::imagePackId(pack);
        } catch (const std::exception& ex) {
            SDL_Log("image pack %s: %s", nox::pathUtf8(pack).c_str(), ex.what());
        }
    }
    return at->second;
}

/// The HD pack whose pictures the masks read from `file` are of: the one they were made from, else the one
/// they're named after, else the images'. Empty: there's no pack.
fs::path packOf(App& app, const nox::video::ShadowPack& masks, const fs::path& file)
{
    const std::vector<fs::path> packs = hdPacks(app);
    for (const fs::path& pack : packs) {
        if (masks.imagePack() == idOf(app, pack)) {
            return pack;
        }
    }
    for (const fs::path& pack : packs) {
        if (nox::video::hdShadowPackFile(pack).filename() == file.filename()) {
            return pack;
        }
    }
    return app.imagePack;
}

/// The cache draws by these from now on, `pack`'s own or (empty) the game's pictures'; what it made by others is
/// made again.
void use(App& app, std::unique_ptr<nox::video::ShadowPack> masks, const fs::path& pack)
{
    ShadowSetup& s = app.shadowSetup;
    const bool right = masks->rules() >= nox::video::kShadowRules;
    if (!pack.empty()) {
        const bool same = masks->imagePack() == idOf(app, pack);
        if (same && right) {
            s.hdStale.erase(pack);
        } else {
            s.hdStale.insert(pack);
        }
        app.sprites->setHdShadowMasks(pack, std::move(masks), !same);
    } else {
        const bool same = masks->sourceIdxCrc() == videoIdxCrc(app);
        s.any = true;
        s.fits = same && right;
        app.sprites->setShadowMasks(std::move(masks), !same);
    }
}

/// Looks for the files: of each kind the first that fits, or else the first there is.
void look(App& app)
{
    ShadowSetup& s = app.shadowSetup;
    s.looked = true;
    std::vector<fs::path> files = s.only;
    if (files.empty()) {
        for (const fs::path& dir : {exeFolder(), app.gameDir, prefFolder()}) {
            files.push_back(dir / nox::video::kShadowPackFile);
        }
        for (const fs::path& pack : hdPacks(app)) {
            const fs::path hd = nox::video::hdShadowPackFile(pack);
            files.push_back(hd);
            files.push_back(prefFolder() / hd.filename());
        }
        if (!hdPacks(app).empty()) {
            files.push_back(exeFolder() / nox::video::kNewerHdShadowFile);
        }
    }
    struct Found {
        std::unique_ptr<nox::video::ShadowPack> masks;
        bool fitting = false;
    };
    std::map<fs::path, Found> found; // (by the pack they're of, none for the game's own pictures)
    for (const fs::path& file : files) {
        std::error_code ec;
        if (!fs::is_regular_file(file, ec)) {
            continue;
        }
        try {
            auto masks = std::make_unique<nox::video::ShadowPack>(file);
            const bool ofHd = masks->imagePack() != 0;
            const fs::path pack = ofHd ? packOf(app, *masks, file) : fs::path();
            const bool fitting = masks->rules() >= nox::video::kShadowRules &&
                                 (!ofHd ? masks->sourceIdxCrc() == videoIdxCrc(app) : !pack.empty() && masks->imagePack() == idOf(app, pack));
            SDL_Log("shadow masks %s: %zu, of %s%s", nox::pathUtf8(file).c_str(), masks->size(),
                    ofHd ? "an HD image pack's pictures" : "the game's own pictures",
                    fitting ? "" : "; not made from the ones there are now: each picture checked before its mask is used");
            if (ofHd && pack.empty()) {
                continue;
            }
            Found& to = found[pack];
            if (!to.masks || (fitting && !to.fitting)) {
                to = {std::move(masks), fitting};
            }
        } catch (const std::exception& ex) {
            SDL_Log("shadow masks %s: %s", nox::pathUtf8(file).c_str(), ex.what());
        }
    }
    for (auto& [pack, best] : found) {
        use(app, std::move(best.masks), pack);
    }
}

/// A game's world is on, and the box beside it: while the masks are made it goes on being played, and a question
/// waits at the top for the mouse. (With one of the game's menus up a question has the input as in the menus.)
bool besideGame(const App& app)
{
    return app.live && inWorld(app) && (app.shadowSetup.job || !gameMenuUp(app));
}

/// Whether the box may come up now: over the menus or a game's world, with nothing else asking or being shown (and the
/// input the game's: not the map editor's). A pad can't get at a box beside the game: there it waits for a menu.
bool mayAsk(const App& app)
{
    if (editorHasInput(app) || app.legal || (app.movie && app.movie->active()) || app.joinWaiting || app.view3d.active() || app.padModeThen ||
        app.padModeWaitUntilMs != 0 || padModeAsking(app) || app.updateGateState.step != UpdateGateState::Step::None) {
        return false;
    }
    if (app.live) {
        return inWorld(app) && !(app.cinematics && app.cinematics->screenUp()) && !(app.pads.padInUse() && besideGame(app));
    }
    return !app.menus || (!app.menus->startUpBlack() && !app.menus->dialogUp());
}

/// The answer was no, or there are no masks after all (`without`).
void giveUp(App& app, bool without)
{
    ShadowSetup& s = app.shadowSetup;
    s.job.reset();
    s.due = ShadowSetup::Ask::None;
    s.without = without;
    s.notNow = true;
    if (!std::exchange(s.waiting, false)) {
        return;
    }
    OptionsWindow::Extras e = currentExtras(app);
    if (without) {
        e.lighting = e.kLightShadows;
    } else {
        // (Where they weren't for this run alone, by the console or the command line: the next start doesn't ask.)
        if (loadExtras(backend::settingsDirectory(app.gameDir)).lighting == e.kLightShadows) {
            rememberSetting(app, "DynamicShadows", "0");
        }
        if (app.options) {
            app.options->lightingChanged(e.lighting);
        }
    }
    applyExtras(app, e);
}

/// What the box says while it's worked on: what's being done, and how far it is.
std::string workText(bool hdPack, int percent)
{
    const std::string what =
        hdPack ? NOX_TR("shadow_setup.working_hd", "Finding the shadows painted into the HD image pack's pictures, so that dynamic ones can be drawn "
                                                   "instead.\n\nThis can take a minute. {percent}% done.")
               : NOX_TR("shadow_setup.working_game", "Finding the shadows painted into the game's pictures, so that dynamic ones can be drawn "
                                                     "instead.\n\nThis can take a minute. {percent}% done.");
    return nox::l10n::format(what, {{"percent", std::to_string(percent)}});
}

void start(App& app)
{
    ShadowSetup& s = app.shadowSetup;
    const auto writable = [](const fs::path& dir) { return !dir.empty() && canWriteIn(dir) ? dir : prefFolder(); };
    std::vector<ShadowJob::Task> tasks;
    if (!s.fits) {
        // (never beside noxcore.exe, where an update puts the one that comes with the game)
        tasks.push_back({{}, prefFolder() / nox::video::kShadowPackFile, {}});
    }
    for (const fs::path& pack : s.hdStale) {
        const fs::path hd = nox::video::hdShadowPackFile(pack);
        tasks.push_back({pack, writable(hd.parent_path()) / hd.filename(), {}});
    }
    const bool hdFirst = !tasks.empty() && !tasks.front().hdPack.empty();
    s.job = std::make_unique<ShadowJob>(nox::shadows::GameArt{app.gameDir / "video.bag", app.gameDir / "video.idx", app.gameDir / "thing.bin"},
                                        std::move(tasks), app.live != nullptr);
    s.box->open(NOX_TR("shadow_setup.title", "Dynamic Shadows"), workText(hdFirst, 0), {}, NOX_TR("shadow_setup.cancel", "Cancel"), {},
                [&app] { giveUp(app, false); });
    s.box->show(workText(hdFirst, 0), 0);
}

void ask(App& app)
{
    ShadowSetup& s = app.shadowSetup;
    if (!s.box) {
        s.box = std::make_unique<ShadowBox>(guiResources(app), app.gameDir / "window");
    }
    s.box->standAside(besideGame(app));
    if (app.input && !s.box->aside()) {
        app.input->releaseAll(); // (what's held down is let go: the box has the input)
    }
    if (app.options && app.options->isOpen()) {
        SDL_Event away{}; // (the mouse is the box's now: no tooltip left under it)
        away.type = SDL_EVENT_MOUSE_MOTION;
        away.motion.x = away.motion.y = -1;
        app.options->handleEvent(away, app.camera.viewWidth, app.camera.viewHeight);
    }
    const bool first = s.due == ShadowSetup::Ask::First;
    s.due = ShadowSetup::Ask::None;
    SDL_Log("shadow masks: asked whether to make them%s", first ? "" : " again");
    s.box->open(NOX_TR("shadow_setup.title", "Dynamic Shadows"),
                first ? NOX_TR("shadow_setup.first",
                               "The game's pictures have shadows painted into them. To draw real ones instead, NoX Core has to find those "
                               "first.\n\nThis is done once, and may take some time.")
                      : NOX_TR("shadow_setup.again", "The HD image pack or the game's pictures have changed. Find the shadows painted into them "
                                                     "again?\n\nThis may take some time."),
                NOX_TR("shadow_setup.start", "Start"), NOX_TR("shadow_setup.not_now", "Not Now"), [&app] { start(app); },
                [&app] { giveUp(app, false); });
}

void finish(App& app)
{
    ShadowSetup& s = app.shadowSetup;
    const auto job = std::move(s.job);
    if (job->error().empty()) {
        s.box->close();
        const bool others = s.any || app.light.shadows(); // (or by none: with dynamic shadows on all the same)
        for (auto& task : job->tasks()) {
            if (task.masks) {
                use(app, std::move(task.masks), task.hdPack);
            }
        }
        if (others) {
            remakePictures(app, app.sprites->usingPack(app.imagePack), app.sprites->usingPack(app.animationPack));
        }
        if (s.waiting) {
            const OptionsWindow::Extras e = currentExtras(app); // (with dynamic shadows, as wanted)
            s.waiting = false;
            applyExtras(app, e);
        }
        return;
    }
    s.box->open(NOX_TR("shadow_setup.title", "Dynamic Shadows"),
                nox::l10n::format(NOX_TR("shadow_setup.failed", "The painted shadows couldn't be found: {why}\n\nThe pictures keep them."),
                                  {{"why", job->error()}}),
                NOX_TR("shadow_setup.ok", "OK"), {}, [&app] { giveUp(app, true); }, [&app] { giveUp(app, true); }); // (no box to say it in: No)
}

} // namespace

// ---------------------------------------------------------------------------------- ShadowBox

ShadowBox::ShadowBox(gui::Resources res, fs::path windowDir) : gui_(std::move(res)), windowDir_(std::move(windowDir)) {}

void ShadowBox::open(const std::string& title, const std::string& text, const std::string& yes, const std::string& no,
                     std::function<void()> onYes, std::function<void()> onNo)
{
    close();
    answered_ = false;
    onYes_ = std::move(onYes);
    onNo_ = std::move(onNo);
    ChoiceBox parts;
    try {
        parts = loadChoiceBox(windowDir_, kWidth, kHeight, kButtonWidth, kButtonHeight);
    } catch (const std::exception& ex) {
        SDL_Log("shadow masks: no box to ask in: %s", ex.what());
        answer(false);
        return;
    }
    auto& [def, button] = parts;
    for (auto& c : def.children) {
        const bool top = c.id == kDlgTitle;
        c.x = top ? 5 : 20;
        c.y = top ? 4 : 24;
        c.width = kWidth - 2 * c.x;
        c.height = top ? c.height : kBarY - 26;
    }
    button.y = kButtonY;
    const bool two = !yes.empty() && !no.empty();
    for (const auto& [id, words] : {std::pair{kDlgYes, &yes}, std::pair{kDlgNo, &no}}) {
        if (!words->empty()) {
            button.id = id;
            button.x = !two ? (kWidth - kButtonWidth) / 2 : id == kDlgYes ? kWidth / 2 - kButtonWidth - 22 : kWidth / 2 + 22; // (its knobs stand out)
            def.children.push_back(button);
        }
    }
    nox::gui::WindowDef bar;
    bar.id = kBar;
    bar.type = nox::gui::WindowType::User;
    bar.typeName = "USER";
    bar.status = st::Enabled;
    bar.x = kBarX;
    bar.y = kBarY;
    bar.width = kWidth - 2 * kBarX;
    bar.height = kBarHeight;
    def.children.push_back(bar);

    dialog_ = gui_.load(def, [this](gui::Window&, int message, gui::Window& from) {
        if (message != gui::Clicked || (from.id != kDlgYes && from.id != kDlgNo)) {
            return false;
        }
        gui_.resources().sound(0x2FE); // ButtonPress
        answer(from.id == kDlgYes);
        return true;
    });
    place();
    dialog_->status |= st::Above;
    for (const auto& [id, words] : {std::pair{kDlgTitle, &title}, std::pair{kDlgText, &text}, std::pair{kDlgYes, &yes}, std::pair{kDlgNo, &no}}) {
        if (gui::Window* w = dialog_->find(id)) {
            w->text = *words;
        }
    }
    if (gui::Window* w = dialog_->find(kBar)) {
        w->nav = gui::Window::Nav::Off;
        w->draw = [this](gui::Window& self, gui::Painter& p) {
            if (percent_ < 0) {
                return;
            }
            const SDL_Point at = self.screenPos();
            p.fill(at.x, at.y, self.rect.w, self.rect.h, {20, 20, 20});
            p.fill(at.x, at.y, self.rect.w * std::clamp(percent_, 0, 100) / 100, self.rect.h, {200, 150, 50});
            p.outline(at.x, at.y, self.rect.w, self.rect.h, {110, 90, 50});
        };
    }
    gui_.setNavDefault(dialog_->find(yes.empty() ? kDlgNo : kDlgYes));
}

void ShadowBox::place()
{
    gui::centreOnScreen(*dialog_);
    if (aside_) {
        dialog_->rect.y = 6;
    }
    gui_.setModal(aside_ ? nullptr : dialog_);
    gui_.setPadNavigation(!aside_);
}

void ShadowBox::standAside(bool aside)
{
    if (std::exchange(aside_, aside) != aside && dialog_) {
        place();
    }
}

void ShadowBox::show(const std::string& text, int percent)
{
    percent_ = percent;
    if (gui::Window* w = dialog_ ? dialog_->find(kDlgText) : nullptr) {
        w->text = text;
    }
}

void ShadowBox::answer(bool yes)
{
    if (std::exchange(answered_, true)) {
        return;
    }
    // (Once no event is being handled: update.)
    deferred_.push_back([this, yes] {
        const auto then = yes ? std::move(onYes_) : std::move(onNo_);
        close();
        if (then) {
            then();
        }
    });
}

void ShadowBox::close()
{
    deferred_.clear();
    percent_ = -1;
    if (!dialog_) {
        return;
    }
    gui_.setModal(nullptr);
    gui_.destroyAll();
    dialog_ = nullptr;
}

void ShadowBox::update(std::uint64_t nowMs)
{
    if (dialog_) {
        gui_.update(nowMs);
    }
    gui::runQueued(deferred_);
}

void ShadowBox::draw(SDL_Renderer* renderer, int width, int height)
{
    if (dialog_) {
        gui_.draw(renderer, width, height);
    }
}

bool ShadowBox::handleEvent(const SDL_Event& event, int width, int height)
{
    if (!dialog_) {
        return false;
    }
    if (aside_) {
        switch (event.type) {
        case SDL_EVENT_MOUSE_MOTION: gui_.handleEvent(event, width, height); return false; // (its buttons light up)
        case SDL_EVENT_MOUSE_BUTTON_DOWN: return gui_.handleEvent(event, width, height);
        case SDL_EVENT_MOUSE_BUTTON_UP: return gui_.pressed() && gui_.handleEvent(event, width, height);
        default: return false;
        }
    }
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
        const bool escape = event.key.key == SDLK_ESCAPE;
        if (escape || event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER) {
            answer(dialog_->find(escape ? kDlgNo : kDlgYes) ? !escape : escape);
            return true;
        }
    }
    gui_.handleEvent(event, width, height);
    return true;
}

// ---------------------------------------------------------------------------------- ShadowJob

ShadowJob::ShadowJob(nox::shadows::GameArt game, std::vector<Task> tasks, bool inGame)
    : game_(std::move(game)), tasks_(std::move(tasks)),
      threads_(static_cast<int>(std::max(1u, std::thread::hardware_concurrency() / (inGame ? 4 : 2)))), thread_([this] { run(); })
{
}

ShadowJob::~ShadowJob() { progress_.cancel = true; }

int ShadowJob::percent() const
{
    const std::size_t total = progress_.total;
    return total == 0 ? 0 : static_cast<int>(std::min<std::size_t>(100, progress_.done * 100 / total));
}

void ShadowJob::run()
{
    try {
        for (Task& task : tasks_) {
            const std::uint64_t from = SDL_GetTicks();
            progress_.total = 0;
            progress_.done = 0;
            atHdPack_ = !task.hdPack.empty();
            auto made = nox::shadows::makeMasks(game_, nox::shadows::builtInTables(), threads_, false, &progress_, task.hdPack);
            if (progress_.cancel) {
                break;
            }
            for (const std::string& warning : made.warnings) {
                SDL_Log("shadow masks: %s", warning.c_str());
            }
            const auto bytes = nox::video::writeShadowPack(std::move(made.masks), {made.imageCount, made.sourceIdxCrc, made.imagePack},
                                                           nox::video::ShadowPress::Quick);
            task.masks = std::make_unique<nox::video::ShadowPack>(std::span<const std::uint8_t>(bytes));
            const bool written = nox::tryReplaceFileBytes(task.file, bytes);
            SDL_Log("shadow masks: made in %llu ms on %d threads, of %s, %s %s", static_cast<unsigned long long>(SDL_GetTicks() - from), threads_,
                    atHdPack_ ? "the HD image pack's pictures" : "the game's own pictures",
                    written ? "kept in" : "but they couldn't be written to", nox::pathUtf8(task.file).c_str());
        }
    } catch (const std::exception& ex) {
        error_ = ex.what();
        SDL_Log("shadow masks: couldn't be made: %s", ex.what());
    }
    finished_ = true;
}

// ---------------------------------------------------------------------------------- the App's

bool shadowMasksReady(App& app, bool hdImages, bool hdAnimations)
{
    ShadowSetup& s = app.shadowSetup;
    if (!app.sprites) {
        return true;
    }
    if (!s.looked) {
        look(app);
    }
    s.due = ShadowSetup::Ask::None;
    s.waiting = false;
    if (s.fits && !(hdImages && s.hdStale.contains(app.imagePack)) && !(hdAnimations && s.hdStale.contains(app.animationPack))) {
        return true;
    }
    const bool asks = s.only.empty() && (!s.testRun || s.askForced);
    if (s.any || s.without || !asks) {
        if (!s.any) {
            SDL_Log("shadow masks: none (%s): with dynamic shadows the pictures keep their painted ones too", nox::video::kShadowPackFile);
        }
        s.due = asks && !s.notNow ? ShadowSetup::Ask::Again : ShadowSetup::Ask::None;
        return true;
    }
    s.due = ShadowSetup::Ask::First;
    s.waiting = true;
    return false;
}

void shadowMasksNotWanted(App& app)
{
    app.shadowSetup.due = ShadowSetup::Ask::None;
    app.shadowSetup.waiting = false;
}

void shadowSetupFrame(App& app)
{
    ShadowSetup& s = app.shadowSetup;
    if (s.job) {
        if (s.job->finished()) {
            finish(app);
        } else {
            s.box->show(workText(s.job->atHdPack(), s.job->percent()), s.job->percent());
        }
    } else if (s.due != ShadowSetup::Ask::None && !shadowSetupAsking(app) && mayAsk(app)) {
        ask(app);
    }
    if (s.box) {
        s.box->standAside(besideGame(app));
        s.box->update(SDL_GetTicks());
    }
}

bool shadowSetupAsking(const App& app) { return app.shadowSetup.box && app.shadowSetup.box->isOpen(); }

bool shadowSetupHasInput(const App& app) { return shadowSetupAsking(app) && !app.shadowSetup.box->aside(); }

bool shadowSetupEvent(App& app, const SDL_Event& event)
{
    if (!shadowSetupAsking(app) || editorHasInput(app)) { // (the editor in front again: it waits for the game)
        return false;
    }
    // (All but what isn't the player's doing: the window's own, a keyboard or a pad coming or going.)
    switch (event.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_KEYMAP_CHANGED:
    case SDL_EVENT_GAMEPAD_ADDED:
    case SDL_EVENT_GAMEPAD_REMOVED:
    case SDL_EVENT_RENDER_TARGETS_RESET:
    case SDL_EVENT_RENDER_DEVICE_RESET: return false;
    default: break;
    }
    if (event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST) {
        return false;
    }
    return app.shadowSetup.box->handleEvent(eventInGameArea(app, event), app.camera.viewWidth, app.camera.viewHeight);
}

void drawShadowSetup(App& app)
{
    if (shadowSetupAsking(app)) {
        app.shadowSetup.box->draw(app.renderer, app.camera.viewWidth, app.camera.viewHeight);
    }
}

} // namespace noxsdl

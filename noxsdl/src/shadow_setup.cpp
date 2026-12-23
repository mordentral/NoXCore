// Dynamic shadows' masks found, or asked for and made (shadow_setup.hpp).
#include "shadow_setup.hpp"

#include "app.hpp"
#include "backend_hooks.hpp"
#include "map_cache_dir.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/strings/l10n.hpp"
#include "noxcore/video/image_pack.hpp"

#include <algorithm>
#include <span>
#include <utility>

namespace noxsdl {

namespace fs = std::filesystem;

namespace {

namespace st = nox::gui::status;

// QuitMenu.wnd's large button: dlg.wnd's own hold a short word, and their art doesn't stretch.
constexpr std::int32_t kQuitButton = 9001;
// dlg.wnd's
constexpr std::int32_t kDlgText = 4004, kDlgTitle = 4005, kDlgNo = 4006, kDlgYes = 4007;
constexpr std::int32_t kBar = 4090; // (ours)
// The box's layout (the 640 x 480 screen's units).
constexpr int kWidth = 360, kHeight = 206;
constexpr int kButtonWidth = 132, kButtonHeight = 24, kButtonY = kHeight - kButtonHeight - 12;
constexpr int kBarX = 50, kBarY = kButtonY - 22, kBarHeight = 10;

fs::path besideProgram()
{
    const char* base = SDL_GetBasePath();
    return base ? fs::path(reinterpret_cast<const char8_t*>(base)) : fs::path();
}

fs::path settingsFolder()
{
    fs::path dir;
    if (char* pref = SDL_GetPrefPath("noxcpp", "noxsdl")) {
        dir = fs::path(reinterpret_cast<const char8_t*>(pref));
        SDL_free(pref);
    }
    return dir;
}

std::uint32_t videoIdxCrc(App& app)
{
    auto& crc = app.shadowSetup.videoIdx;
    if (!crc) {
        crc = nox::video::packCrc(nox::readFileBytes(app.gameDir / "video.idx"));
    }
    return *crc;
}

/// The HD image pack there is, in use or not.
std::uint32_t imagePackOf(App& app)
{
    auto& id = app.shadowSetup.imagePack;
    if (!id) {
        id = 0;
        if (!app.imagePack.empty()) {
            try {
                id = nox::video::imagePackId(app.imagePack);
            } catch (const std::exception& ex) {
                SDL_Log("image pack %s: %s", nox::pathUtf8(app.imagePack).c_str(), ex.what());
            }
        }
    }
    return *id;
}

/// The cache draws by these from now on; what it made by others is made again.
void use(App& app, std::unique_ptr<nox::video::ShadowPack> masks)
{
    ShadowSetup& s = app.shadowSetup;
    const bool others = s.made.has_value();
    s.made = ShadowSetup::Made{masks->sourceIdxCrc(), masks->imagePack()};
    app.sprites->setShadowMasks(std::move(masks), s.made->videoIdx != videoIdxCrc(app));
    if (others || app.light.shadows()) { // (or by none: with dynamic shadows on all the same)
        remakePictures(app, app.sprites->usingPack());
    }
}

/// Whether masks made so are right for the game's pictures, and for the HD pack `wanted` (0: any).
bool fits(App& app, const ShadowSetup::Made& made, std::uint32_t wanted)
{
    return made.videoIdx == videoIdxCrc(app) && (wanted == 0 || made.imagePack == wanted);
}

/// Looks through the files for one that fits, and else, with none in use yet, takes the first there is.
void look(App& app, std::uint32_t wanted)
{
    ShadowSetup& s = app.shadowSetup;
    std::unique_ptr<nox::video::ShadowPack> other;
    std::vector<fs::path> files{s.only};
    if (s.only.empty()) {
        files = {besideProgram(), app.gameDir, settingsFolder()};
        for (fs::path& f : files) {
            f /= nox::video::kShadowPackFile;
        }
        std::erase_if(files, [](const fs::path& f) {
            std::error_code ec;
            return !fs::is_regular_file(f, ec);
        });
    }
    for (const fs::path& file : files) {
        try {
            auto masks = std::make_unique<nox::video::ShadowPack>(file);
            const bool fitting = fits(app, {masks->sourceIdxCrc(), masks->imagePack()}, wanted);
            SDL_Log("shadow masks %s: of %zu images, for HD image pack %08X%s", nox::pathUtf8(file).c_str(), masks->size(), masks->imagePack(),
                    fitting                                     ? ""
                    : masks->sourceIdxCrc() != videoIdxCrc(app) ? "; made from another video.idx: each picture checked before its mask is used"
                                                                : ", which isn't the one there is");
            if (fitting) {
                use(app, std::move(masks));
                return;
            }
            if (!other) {
                other = std::move(masks);
            }
        } catch (const std::exception& ex) {
            SDL_Log("shadow masks %s: %s", nox::pathUtf8(file).c_str(), ex.what());
        }
    }
    if (other && !s.made) {
        use(app, std::move(other));
    }
}

/// Whether the box may come up now: over the menus or a game's world, with nothing else asking or being shown (and the
/// input the game's: not the map editor's).
bool mayAsk(const App& app)
{
    if (editorHasInput(app) || app.legal || (app.movie && app.movie->active()) || app.joinWaiting || app.view3d.active() || app.padModeThen ||
        app.padModeWaitUntilMs != 0 || padModeAsking(app) || app.updateGateState.step != UpdateGateState::Step::None) {
        return false;
    }
    if (app.live) {
        return inWorld(app) && !(app.cinematics && app.cinematics->screenUp());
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

std::string workText(int percent)
{
    return nox::l10n::format(NOX_TR("shadow_setup.working", "Finding the painted shadows: {percent}%"), {{"percent", std::to_string(percent)}});
}

void start(App& app)
{
    ShadowSetup& s = app.shadowSetup;
    const fs::path beside = besideProgram();
    const fs::path file = (!beside.empty() && canWriteIn(beside) ? beside : settingsFolder()) / nox::video::kShadowPackFile;
    s.job = std::make_unique<ShadowJob>(nox::shadows::GameArt{app.gameDir / "video.bag", app.gameDir / "video.idx", app.gameDir / "thing.bin"},
                                        imagePackOf(app), file);
    s.box->open(NOX_TR("shadow_setup.title", "Dynamic Shadows"), workText(0), {}, NOX_TR("shadow_setup.cancel", "Cancel"), {},
                [&app] { giveUp(app, false); });
    s.box->show(workText(0), 0);
}

void ask(App& app)
{
    ShadowSetup& s = app.shadowSetup;
    if (!s.box) {
        s.box = std::make_unique<ShadowBox>(guiResources(app), app.gameDir / "window");
    }
    if (app.input) {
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
    if (auto masks = job->takeMasks()) {
        s.box->close();
        use(app, std::move(masks));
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
    nox::gui::WindowDef def, button;
    try {
        def = nox::gui::loadWindowFile(windowDir_ / "dlg.wnd");
        const auto quit = nox::gui::loadWindowFile(windowDir_ / "QuitMenu.wnd");
        if (const auto* b = quit.find(kQuitButton)) {
            button = *b;
        }
    } catch (const std::exception& ex) {
        SDL_Log("shadow masks: no box to ask in: %s", ex.what());
        answer(false);
        return;
    }
    def.width = kWidth;
    def.height = kHeight;
    std::erase_if(def.children, [](const nox::gui::WindowDef& c) { return c.id != kDlgTitle && c.id != kDlgText; });
    for (auto& c : def.children) {
        const bool top = c.id == kDlgTitle;
        c.x = top ? 5 : 20;
        c.y = top ? 4 : 24;
        c.width = kWidth - 2 * c.x;
        c.height = top ? c.height : kBarY - 26;
    }
    button.status = (button.status | st::Enabled) & ~st::Hidden;
    button.y = kButtonY;
    button.width = kButtonWidth;
    button.height = kButtonHeight;
    button.tooltip.clear();
    button.children.clear();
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
    gui::centreOnScreen(*dialog_);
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
    gui_.setModal(dialog_);
    gui_.setNavDefault(dialog_->find(yes.empty() ? kDlgNo : kDlgYes));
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

void ShadowBox::handleEvent(const SDL_Event& event, int width, int height)
{
    if (!dialog_) {
        return;
    }
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
        const bool escape = event.key.key == SDLK_ESCAPE;
        if (escape || event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER) {
            answer(dialog_->find(escape ? kDlgNo : kDlgYes) ? !escape : escape);
            return;
        }
    }
    gui_.handleEvent(event, width, height);
}

// ---------------------------------------------------------------------------------- ShadowJob

ShadowJob::ShadowJob(nox::shadows::GameArt game, std::uint32_t imagePack, fs::path file)
    : game_(std::move(game)), imagePack_(imagePack), file_(std::move(file)), thread_([this] { run(); })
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
        const std::uint64_t from = SDL_GetTicks();
        const int threads = static_cast<int>(std::max(1u, std::thread::hardware_concurrency() / 2));
        auto made = nox::shadows::makeMasks(game_, nox::shadows::builtInTables(), threads, false, &progress_);
        if (!progress_.cancel) {
            const auto bytes = nox::video::writeShadowPack(std::move(made.masks), {made.imageCount, made.sourceIdxCrc, imagePack_},
                                                           nox::video::ShadowPress::Quick);
            masks_ = std::make_unique<nox::video::ShadowPack>(std::span<const std::uint8_t>(bytes));
            const bool written = nox::tryReplaceFileBytes(file_, bytes);
            SDL_Log("shadow masks: made in %llu ms on %d threads, for HD image pack %08X, %s %s", static_cast<unsigned long long>(SDL_GetTicks() - from),
                    threads, imagePack_, written ? "kept in" : "but they couldn't be written to", nox::pathUtf8(file_).c_str());
        }
    } catch (const std::exception& ex) {
        error_ = ex.what();
        SDL_Log("shadow masks: couldn't be made: %s", ex.what());
    }
    finished_ = true;
}

// ---------------------------------------------------------------------------------- the App's

bool shadowMasksReady(App& app, bool hdImages)
{
    ShadowSetup& s = app.shadowSetup;
    if (!app.sprites) {
        return true;
    }
    const std::uint32_t wanted = hdImages ? imagePackOf(app) : 0;
    if (!(s.made && fits(app, *s.made, wanted)) && s.lookedFor != wanted) {
        s.lookedFor = wanted;
        look(app, wanted);
    }
    s.due = ShadowSetup::Ask::None;
    s.waiting = false;
    if (s.made && fits(app, *s.made, wanted)) {
        return true;
    }
    const bool asks = s.only.empty() && (!s.testRun || s.askForced);
    if (s.made || s.without || !asks) {
        if (!s.made) {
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
            s.box->show(workText(s.job->percent()), s.job->percent());
        }
    } else if (s.due != ShadowSetup::Ask::None && !shadowSetupAsking(app) && mayAsk(app)) {
        ask(app);
    }
    if (s.box) {
        s.box->update(SDL_GetTicks());
    }
}

bool shadowSetupAsking(const App& app) { return app.shadowSetup.box && app.shadowSetup.box->isOpen(); }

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
    app.shadowSetup.box->handleEvent(eventInGameArea(app, event), app.camera.viewWidth, app.camera.viewHeight);
    return true;
}

void drawShadowSetup(App& app)
{
    if (shadowSetupAsking(app)) {
        app.shadowSetup.box->draw(app.renderer, app.camera.viewWidth, app.camera.viewHeight);
    }
}

} // namespace noxsdl

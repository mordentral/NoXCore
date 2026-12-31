// The in-client updater (updater.hpp).
#include "updater.hpp"

#include "app.hpp"
#include "startup_black.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/strings/l10n.hpp"
#include "noxcore/util/text.hpp"
#include "noxcore/video/shadow_pack.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <spawn.h>
#include <unistd.h>
extern char** environ;
#endif

namespace noxsdl {

namespace fs = std::filesystem;
namespace up = nox::update;

namespace {

std::optional<std::string> readText(const fs::path& p, std::size_t most)
{
    std::error_code ec;
    if (!fs::is_regular_file(p, ec) || fs::file_size(p, ec) > most) {
        return std::nullopt;
    }
    std::ifstream in(p, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    return std::string(std::istreambuf_iterator<char>(in), {});
}

std::string megabytes(std::uint64_t bytes)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.1f", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return buf;
}

/// Where the shadow masks that come with an HD pack go: beside it.
fs::path shadowMasksOf(const fs::path& pack) { return nox::video::hdShadowPackFile(pack); }

} // namespace

// ------------------------------------------------------------------------------------ Updater

void Updater::beforeStart(const fs::path& exeDir, const std::vector<fs::path>& packs)
{
    for (const fs::path& pack : packs) {
        if (pack.empty()) {
            continue;
        }
        if (up::applyStagedPack(pack)) {
            SDL_Log("update: the new pack put in place: %s", nox::pathUtf8(pack).c_str());
        }
        if (const fs::path masks = shadowMasksOf(pack); up::applyStagedPack(masks)) {
            SDL_Log("update: its shadow masks put in place: %s", nox::pathUtf8(masks).c_str());
        }
        if (const std::uint64_t bytes = up::cleanPackDownload(pack) + up::cleanPackDownload(shadowMasksOf(pack))) {
            SDL_Log("update: an unfinished pack download removed (%s bytes): %s", std::to_string(bytes).c_str(), nox::pathUtf8(pack).c_str());
        }
    }
    if (!exeDir.empty() && !up::cleanWorkFolder(exeDir)) {
        SDL_Log("update: %s couldn't all be removed (tried again at the next start)", nox::pathUtf8(exeDir / up::kWorkFolder).c_str());
    }
}

std::unique_ptr<Updater> Updater::start(const fs::path& exeDir, const PackFiles& packs, std::uint64_t nowMs)
{
    const std::optional<std::string> text = readText(exeDir / up::kLocationFile, 16 * 1024);
    if (!text) {
        return nullptr; // (a build from source: no check, nothing asked)
    }
    std::string why;
    const std::optional<up::Location> loc = up::parseLocation(*text, &why);
    if (!loc) {
        SDL_Log("update: %s doesn't read (%s): no update check", up::kLocationFile, why.c_str());
        return nullptr;
    }
    if (loc->platform != up::thisPlatform()) {
        SDL_Log("update: %s is for %s: no update check", up::kLocationFile, loc->platform.c_str());
        return nullptr;
    }
    std::unique_ptr<Updater> u(new Updater);
    u->exeDir_ = exeDir;
    u->packs_ = packs;
    u->location_ = *loc;
    u->startedMs_ = nowMs;
#ifdef _WIN32
    wchar_t self[MAX_PATH * 4]{};
    const DWORD n = GetModuleFileNameW(nullptr, self, static_cast<DWORD>(std::size(self)));
    u->selfPath_ = fs::path(std::wstring(self, n));
    u->commandLine_ = GetCommandLineW();
#else
    std::error_code ec;
    u->selfPath_ = fs::read_symlink("/proc/self/exe", ec);
    if (const auto cmd = readText("/proc/self/cmdline", 64 * 1024)) {
        std::string arg;
        for (const char c : *cmd) {
            if (c == '\0') {
                u->args_.push_back(std::move(arg));
                arg.clear();
            } else {
                arg += c;
            }
        }
    }
#endif
    SDL_Log("update: package %s, asking %s", loc->package.c_str(), loc->url.c_str());
    u->thread_ = std::thread([p = u.get()] { p->check(); });
    return u;
}

Updater::~Updater()
{
    // Joined, never let go: the thread works on this object (a detached one would write into it
    // once freed, and a swap cut off by the program's end would leave the install half new).
    // Cancelled, a get ends at once (WinHTTP's handle closed by its watchdog; libcurl's progress
    // call), a download or an unpacking at its next piece; a swap is only renames.
    cancel_ = true;
    join();
}

void Updater::join()
{
    if (thread_.joinable()) {
        thread_.join();
    }
}

void Updater::check()
{
    std::string body;
    up::http::Options o;
    o.connectTimeoutMs = 3000;
    o.stallTimeoutMs = 3000;
    o.totalTimeoutMs = static_cast<int>(kGateMs);
    o.maxBytes = 64 * 1024;
    o.cancel = &cancel_;
    const up::http::Result r = up::http::get(location_.url, o, [&](std::span<const std::uint8_t> data, std::uint64_t) {
        body.append(reinterpret_cast<const char*>(data.data()), data.size());
        return true;
    });
    if (!r.ok) {
        SDL_Log("update check: skipped (%s)", r.error.c_str());
    } else {
        std::vector<up::Release> releases = up::parseLatest(body);
        std::string seen;
        for (const up::Release& rel : releases) {
            seen += " " + rel.kind + "=" + rel.name;
        }
        SDL_Log("update check: this package %s; the site's:%s", location_.package.c_str(), seen.empty() ? " none" : seen.c_str());
        std::lock_guard lock(mutex_);
        releases_ = std::move(releases);
    }
    checked_ = true;
}

const up::Release* Updater::programOffer() const
{
    if (!checked()) {
        return nullptr;
    }
    std::lock_guard lock(mutex_);
    const up::Release* r = up::findRelease(releases_, location_.platform);
    return r && r->version > location_.version ? r : nullptr;
}

const up::Release* Updater::packOffer(Pack pack) const
{
    const fs::path& file = packs_[static_cast<std::size_t>(pack)];
    if (!checked() || file.empty()) {
        return nullptr;
    }
    std::error_code ec;
    fs::path ready = up::stagedPack(file);
    ready += ".ok";
    if (fs::exists(ready, ec)) {
        return nullptr; // (one downloaded already, waiting for the next start)
    }
    std::lock_guard lock(mutex_);
    constexpr std::array<std::string_view, kPacks> kKinds{"hd", "hdanim", "models"};
    const up::Release* r = up::findRelease(releases_, kKinds[static_cast<std::size_t>(pack)]);
    const std::optional<up::Version> have = up::packVersion(file);
    // (One made for a newer program waits till that's in: it's offered at the start after.)
    return r && have && r->version > *have && !(r->needs.valid() && r->needs > location_.version) ? r : nullptr;
}

std::string Updater::error() const
{
    std::lock_guard lock(mutex_);
    return error_;
}

void Updater::fail(std::string why)
{
    {
        std::lock_guard lock(mutex_);
        error_ = cancel_ ? std::string("cancelled") : std::move(why);
    }
    SDL_Log("update: failed: %s", error().c_str());
    stage_ = static_cast<int>(Stage::Failed);
}

void Updater::beginProgram()
{
    join(); // (the check's thread: over by now)
    cancel_ = false;
    stage_ = static_cast<int>(Stage::Downloading);
    thread_ = std::thread([this] { runProgram(); });
}

void Updater::beginPack(Pack pack)
{
    join();
    cancel_ = false;
    stage_ = static_cast<int>(Stage::Downloading);
    thread_ = std::thread([this, pack] { runPack(pack); });
}

void Updater::runProgram()
{
    const up::Release* offer = programOffer();
    if (!offer) {
        fail("no newer package");
        return;
    }
    const up::Release release = *offer;
    const fs::path work = exeDir_ / up::kWorkFolder;
    std::error_code ec;
    fs::remove_all(work / "staging", ec);
    fs::remove_all(work / "old", ec);
    const bool tarball = release.url.ends_with(".tar.gz") || release.url.ends_with(".tgz");
    const fs::path archive = work / (release.name + (tarball ? ".tar.gz" : ".zip"));
    up::http::Options o;
    o.connectTimeoutMs = 10000;
    o.stallTimeoutMs = 30000;
    o.cancel = &cancel_;
    std::string why;
    SDL_Log("update: downloading %s (%s bytes)", release.url.c_str(), std::to_string(release.size).c_str());
    if (!up::download(release, archive, o, &progress_, why)) {
        fail(why);
        return;
    }
    stage_ = static_cast<int>(Stage::Unpacking);
    const std::optional<up::PackageArchive> pkg = up::openPackage(archive, why);
    if (!pkg) {
        fail(why);
        return;
    }
    std::optional<std::vector<std::string>> installed;
    if (const auto list = readText(exeDir_ / up::kFileList, 1024 * 1024)) {
        installed = up::parseFileList(*list);
    }
    const up::Plan plan = up::planInstall(pkg->files, installed, exeDir_);
    const std::string self = nox::pathUtf8(selfPath_.filename());
    if (std::ranges::none_of(plan.install, [&](const std::string& f) { return nox::util::equalsNoCase(f, self); })) {
        fail("the package doesn't hold " + self);
        return;
    }
    for (const std::string& f : plan.left) {
        SDL_Log("update: left as it is: %s", f.c_str());
    }
    progress_.done = 0;
    progress_.total = 0;
    if (!up::extractPackage(*pkg, plan.install, work / "staging", &cancel_, &progress_, why)) {
        fail(why);
        return;
    }
    if (cancel_) {
        fail("cancelled");
        return;
    }
    stage_ = static_cast<int>(Stage::Installing); // (no cancel from here: the swap is whole or undone)
    if (!up::swapIn(work / "staging", plan.install, exeDir_, work / "old", why)) {
        fail(why);
        return;
    }
    // The package's own name as the new one's: a package whose updateloc.txt wasn't put in place (or
    // names an older one) would be offered the same update again.
    const auto loc = readText(exeDir_ / up::kLocationFile, 16 * 1024);
    const auto now = loc ? up::parseLocation(*loc) : std::nullopt;
    if (!now || now->version < release.version) {
        const std::string text = up::locationText(release.name, location_.platform, location_.url);
        nox::tryReplaceFileBytes(exeDir_ / up::kLocationFile, std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
    }
    fs::remove(archive, ec);
    fs::remove_all(work / "staging", ec);
    SDL_Log("update: %s installed (%zu files; %zu left as they were)", release.name.c_str(), plan.install.size(), plan.left.size());
    stage_ = static_cast<int>(Stage::Done);
}

void Updater::runPack(Pack pack)
{
    const up::Release* offer = packOffer(pack);
    if (!offer) {
        fail("no newer pack");
        return;
    }
    const up::Release release = *offer;
    const fs::path& file = packs_[static_cast<std::size_t>(pack)];
    const fs::path dir = file.parent_path();
    std::error_code ec;
    const fs::space_info space = fs::space(dir, ec);
    const std::uint64_t need = release.size * 2 + 64ull * 1024 * 1024;
    if (!ec && space.available < need) {
        fail(nox::l10n::format(NOX_TR("update.no_space", "not enough free disk space ({size} MB needed)"), {{"size", megabytes(need)}}));
        return;
    }
    fs::path zip = file;
    zip += ".zip";
    up::http::Options o;
    o.connectTimeoutMs = 10000;
    o.stallTimeoutMs = 30000;
    o.cancel = &cancel_;
    std::string why;
    SDL_Log("update: downloading %s (%s bytes)", release.url.c_str(), std::to_string(release.size).c_str());
    if (!up::download(release, zip, o, &progress_, why)) {
        fail(why);
        return;
    }
    stage_ = static_cast<int>(Stage::Unpacking);
    const fs::path staged = up::stagedPack(file);
    fs::path part = staged;
    part += ".part";
    const bool unpacked = up::extractEntry(zip, nox::pathUtf8(file.filename()), part, &cancel_, &progress_, why);
    // The shadow masks made for it, where the release has them (without them its pictures go by the originals' masks).
    const fs::path masks = up::stagedPack(shadowMasksOf(file));
    fs::path masksPart = masks;
    masksPart += ".part";
    std::string whyNoMasks;
    const bool hasMasks = unpacked && up::extractEntry(zip, nox::pathUtf8(shadowMasksOf(file).filename()), masksPart, &cancel_, nullptr, whyNoMasks);
    fs::remove(zip, ec);
    if (!unpacked || cancel_) {
        fs::remove(part, ec);
        fs::remove(masksPart, ec);
        fail(unpacked ? "cancelled" : why);
        return;
    }
    up::dateAsReleased(part, release.version);
    // (A file unpacked as `from` waits for the next start as `to`, by the mark beside it.)
    const auto waits = [&release](const fs::path& from, const fs::path& to) {
        std::error_code e;
        fs::remove(to, e);
        fs::rename(from, to, e);
        fs::path ok = to;
        ok += ".ok";
        const std::string mark = release.name + "\n";
        if (!e && nox::tryReplaceFileBytes(ok, std::span(reinterpret_cast<const std::uint8_t*>(mark.data()), mark.size()))) {
            return true;
        }
        fs::remove(from, e);
        fs::remove(to, e);
        return false;
    };
    if (!waits(part, staged)) {
        fs::remove(masksPart, ec);
        fail("can't write " + nox::pathUtf8(staged));
        return;
    }
    if (!hasMasks) {
        SDL_Log("update: no shadow masks with it: %s", whyNoMasks.c_str());
    } else if (!waits(masksPart, masks)) {
        SDL_Log("update: can't write %s", nox::pathUtf8(masks).c_str());
    }
    SDL_Log("update: %s downloaded; it's used from the next start", release.name.c_str());
    stage_ = static_cast<int>(Stage::Done);
}

void Updater::restartIfAsked()
{
    if (!restart_ || selfPath_.empty()) {
        return;
    }
#ifdef _WIN32
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = commandLine_;
    if (CreateProcessW(selfPath_.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
#else
    std::vector<char*> argv;
    for (std::string& a : args_) {
        argv.push_back(a.data());
    }
    std::string self = selfPath_.string();
    if (argv.empty()) {
        argv.push_back(self.data());
    }
    argv.push_back(nullptr);
    pid_t pid = 0;
    posix_spawn(&pid, self.c_str(), nullptr, nullptr, argv.data(), environ);
#endif
}

// ---------------------------------------------------------------------------------- the gate

namespace {

void proceed(App& app)
{
    UpdateGateState& g = app.updateGateState;
    g.step = UpdateGateState::Step::None;
    if (auto then = std::exchange(g.then, {})) {
        then();
    }
}

std::string stageText(const Updater& u, const std::string& name)
{
    const auto& p = u.progress();
    const std::uint64_t done = p.done.load(), total = p.total.load();
    switch (u.stage()) {
    case Updater::Stage::Downloading:
        return nox::l10n::format(NOX_TR("update.downloading", "Downloading {name}:\n{done} of {total} MB ({percent}%)"),
                                 {{"name", name},
                                  {"done", megabytes(done)},
                                  {"total", megabytes(total)},
                                  {"percent", std::to_string(total ? std::min<std::uint64_t>(100, done * 100 / total) : 0)}});
    case Updater::Stage::Unpacking:
        return nox::l10n::format(NOX_TR("update.unpacking", "Unpacking {name}: {done} MB"), {{"name", name}, {"done", megabytes(done)}});
    default:
        return NOX_TR("update.installing", "Putting the new files in place...");
    }
}

void offerPack(App& app, Updater::Pack pack);

void working(App& app, std::optional<Updater::Pack> pack, const std::string& name)
{
    UpdateGateState& g = app.updateGateState;
    g.step = UpdateGateState::Step::Working;
    g.pack = pack;
    g.name = name;
    g.shownKey = ~0ull;
    app.menus->updaterDialog(NOX_TR("update.title", "Update"), stageText(*app.updater, name), 2, {}, [&app] {
        // Cancel: the work stops as soon as it can; the gate goes on once it has.
        app.updater->cancel();
        app.updateGateState.step = UpdateGateState::Step::Stopping;
        app.menus->updaterDialog(NOX_TR("update.title", "Update"), NOX_TR("update.stopping", "Stopping..."), 0, {}, {});
    });
}

void offerProgram(App& app, const nox::update::Release& r)
{
    app.updateGateState.step = UpdateGateState::Step::Asking;
    const std::string text = nox::l10n::format(
        NOX_TR("update.program", "A newer NoX Core is available: {new} (this one is {old}).\n\nUpdate now? It's downloaded and checked, then "
                                 "NoX Core starts again. Your saves, settings, HD images and your own mods are left as they are."),
        {{"new", up::versionText(r.version)}, {"old", up::versionText(app.updater->location().version)}});
    const std::string name = r.name;
    app.menus->updaterDialog(NOX_TR("update.title_available", "Update Available"), text, 8 | 0x10,
                             [&app, name] {
                                 app.updater->beginProgram();
                                 working(app, std::nullopt, name);
                             },
                             [&app] { offerPack(app, Updater::Pack::Images); }, NOX_TR("update.now", "Update Now"), NOX_TR("update.skip", "Skip"));
}

/// The offer after this pack's: the next pack's, or the gate is over.
void afterPack(App& app, Updater::Pack pack)
{
    if (const std::size_t next = static_cast<std::size_t>(pack) + 1; next < Updater::kPacks) {
        offerPack(app, static_cast<Updater::Pack>(next));
    } else {
        proceed(app);
    }
}

/// The one of three texts that is the pack's.
std::string ofPack(Updater::Pack pack, std::string images, std::string animations, std::string models)
{
    return pack == Updater::Pack::Images ? std::move(images) : pack == Updater::Pack::Animations ? std::move(animations) : std::move(models);
}

std::string packTitle(Updater::Pack pack)
{
    return ofPack(pack, NOX_TR("update.title_hd", "HD Images"), NOX_TR("update.title_animations", "HD Animations"),
                  NOX_TR("update.title_models", "3D Models"));
}

void offerPack(App& app, Updater::Pack pack)
{
    const nox::update::Release* r = app.updater->packOffer(pack);
    if (!r) {
        afterPack(app, pack);
        return;
    }
    app.updateGateState.step = UpdateGateState::Step::Asking;
    const std::string text = nox::l10n::format(
        ofPack(pack, NOX_TR("update.hd", "New HD images are available: {new} ({size} MB).\n\nDownload them now? They're used from the next start."),
               NOX_TR("update.animations", "New HD animations are available: {new} ({size} MB).\n\nDownload them now? They're used from the next start."),
               NOX_TR("update.models", "New 3D models are available: {new} ({size} MB).\n\nDownload them now? They're used from the next start.")),
        {{"new", up::versionText(r->version)}, {"size", std::to_string((r->size + 512 * 1024) / (1024 * 1024))}});
    const std::string name = r->name;
    app.menus->updaterDialog(packTitle(pack), text, 8 | 0x10,
                             [&app, name, pack] {
                                 app.updater->beginPack(pack);
                                 working(app, pack, name);
                             },
                             [&app, pack] { afterPack(app, pack); }, NOX_TR("update.download", "Download"), NOX_TR("update.skip", "Skip"));
}

void restartNow(App& app)
{
    SDL_Log("update: starting again");
    app.updater->askRestart();
    app.quitRequested = true;
}

} // namespace

void updateGate(App& app, std::function<void()> then)
{
    if (!app.updater || !app.menus) {
        then();
        return;
    }
    app.updateGateState.then = std::move(then);
    app.updateGateState.step = UpdateGateState::Step::Waiting;
    app.updateGateState.waitSinceMs = SDL_GetTicks();
}

std::optional<UpdateWaitNotice> updateWaitNotice(const App& app, std::uint64_t nowMs)
{
    const UpdateGateState& g = app.updateGateState;
    if (!app.updater || g.step != UpdateGateState::Step::Waiting) {
        return std::nullopt;
    }
    const int dots = updateNoticeDots(nowMs - std::min(nowMs, g.waitSinceMs));
    if (dots < 0) {
        return std::nullopt;
    }
    const std::string line = NOX_TR("update.checking", "Checking for updates");
    return UpdateWaitNotice{line + std::string(static_cast<std::size_t>(dots), '.'), line + "..."};
}

bool updateWaitSkips(const App& app, const SDL_Event& event)
{
    if (!app.updater || app.updateGateState.step != UpdateGateState::Step::Waiting) {
        return false;
    }
    if (event.type == SDL_EVENT_KEY_DOWN) {
        return event.key.key == SDLK_ESCAPE && !event.key.repeat;
    }
    return event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
           (event.gbutton.button == SDL_GAMEPAD_BUTTON_EAST || event.gbutton.button == SDL_GAMEPAD_BUTTON_START);
}

void skipUpdateWait(App& app)
{
    if (app.updateGateState.step != UpdateGateState::Step::Waiting) {
        return;
    }
    SDL_Log("update check: skipped by the player after %llu ms",
            static_cast<unsigned long long>(SDL_GetTicks() - app.updateGateState.waitSinceMs));
    proceed(app);
}

void updateFrame(App& app)
{
    UpdateGateState& g = app.updateGateState;
    Updater* u = app.updater.get();
    if (!u || !app.menus || g.step == UpdateGateState::Step::None) {
        return;
    }
    switch (g.step) {
    case UpdateGateState::Step::Waiting:
        if (u->checked()) {
            if (const nox::update::Release* r = u->programOffer()) {
                offerProgram(app, *r);
            } else {
                offerPack(app, Updater::Pack::Images);
            }
        } else if (SDL_GetTicks() - u->startedMs() >= Updater::kGateMs) {
            SDL_Log("update check: no answer in %llu ms: skipped", static_cast<unsigned long long>(Updater::kGateMs));
            proceed(app);
        }
        break;
    case UpdateGateState::Step::Working: {
        const Updater::Stage stage = u->stage();
        if (stage == Updater::Stage::Done) {
            g.step = UpdateGateState::Step::Asking;
            if (!g.pack) {
                app.menus->updaterDialog(NOX_TR("update.title", "Update"), NOX_TR("update.restarting", "Updated. NoX Core starts again..."), 0, {}, {});
                restartNow(app);
            } else {
                app.menus->updaterDialog(
                    packTitle(*g.pack),
                    ofPack(*g.pack, NOX_TR("update.hd_ready", "The new HD images are ready. They're used from the next start.\n\nStart again now?"),
                           NOX_TR("update.animations_ready", "The new HD animations are ready. They're used from the next start.\n\nStart again now?"),
                           NOX_TR("update.models_ready", "The new 3D models are ready. They're used from the next start.\n\nStart again now?")),
                                         8 | 0x10, [&app] { restartNow(app); }, [&app, pack = *g.pack] { afterPack(app, pack); },
                                         NOX_TR("update.restart", "Restart Now"), NOX_TR("update.later", "Later"));
            }
        } else if (stage == Updater::Stage::Failed) {
            g.step = UpdateGateState::Step::Asking;
            const std::optional<Updater::Pack> pack = g.pack;
            const std::string text =
                pack ? nox::l10n::format(ofPack(*pack, NOX_TR("update.hd_failed", "The HD images didn't download: {why}\n\nThe ones you have are kept."),
                                                NOX_TR("update.animations_failed", "The HD animations didn't download: {why}\n\nThe ones you have are kept."),
                                                NOX_TR("update.models_failed", "The 3D models didn't download: {why}\n\nThe ones you have are kept.")),
                                         {{"why", u->error()}})
                     : nox::l10n::format(NOX_TR("update.failed", "The update didn't go through: {why}\n\nNoX Core is as it was."),
                                       {{"why", u->error()}});
            app.menus->updaterDialog(NOX_TR("update.title", "Update"), text, 1, [&app, pack] { pack ? afterPack(app, *pack) : offerPack(app, Updater::Pack::Images); },
                                     [&app] { proceed(app); });
        } else {
            // (the text made again only when it reads differently: each tenth of a megabyte)
            const std::uint64_t key = (static_cast<std::uint64_t>(stage) << 48) | (u->progress().done.load() / (1024 * 1024 / 10));
            if (key != g.shownKey) {
                g.shownKey = key;
                app.menus->updaterText(stageText(*u, g.name));
            }
        }
        break;
    }
    case UpdateGateState::Step::Stopping:
        if (u->stage() == Updater::Stage::Done || u->stage() == Updater::Stage::Failed) {
            app.menus->closeUpdaterDialog();
            if (u->stage() == Updater::Stage::Done && !g.pack) {
                restartNow(app); // (the swap had begun: it went through)
            } else {
                proceed(app);
            }
        }
        break;
    default:
        break;
    }
}

} // namespace noxsdl

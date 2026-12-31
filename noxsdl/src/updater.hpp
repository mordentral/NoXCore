// (noxcpp) The in-client updater (noxcore update/update.hpp, install.hpp): with updateloc.txt beside
// noxcore.exe (a release package's: a build from source has none and never asks anything) and
// Options' "Check for updates at start" on, the site's latest.txt is fetched on a thread of its own
// as the program loads. Before the start-up's movies and the main menu, the menus wait for it a
// moment at most (kGateMs from the check's start; no network or no answer: skipped, said in the log
// only; a wait past a moment says "Checking for updates" on the start-up's black, and Escape or the
// pad's B or Start skips it as the time running out does); a newer program is offered in the game's message box: Update Now downloads it (progress,
// Cancel), checks its size and SHA-256, unpacks the files the package's list names (never the
// player's: update.hpp's protectedPath) to a staging folder, swaps them in (the old ones moved aside,
// every move undone if one fails) and starts the new program; or Skip. Then, with the HD images pack
// installed, a newer pack is offered the same way (its size said), and after it the HD animations' pack
// (latest.txt's "hdanim", as "hd" is the images') and the 3D models' ("models"), each on its own, and none that needs a
// newer program than this one (its line's "needs="; the program's own offer comes first): downloaded beside the pack in
// use and put in its place at the next start (Restart Now, or Later), and with it the shadow masks made
// for it (video_hd_shadows.nxs: noxcore/video/shadow_pack.hpp), where its release has them.
#pragma once

#include "noxcore/update/install.hpp"
#include "noxcore/update/update.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

union SDL_Event;

namespace noxsdl {

struct App;

class Updater {
public:
    /// The packs updated apart from the program, each only where the player has it: the HD images',
    /// the HD animations' and the 3D models'. In the order they're offered.
    enum class Pack : std::uint8_t { Images, Animations, Models };
    static constexpr std::size_t kPacks = 3;
    using PackFiles = std::array<std::filesystem::path, kPacks>; ///< by Pack; empty: none

    /// How long the menus wait for the check at most, from its start.
    static constexpr std::uint64_t kGateMs = 4000;

    /// At start, before anything opens the HD pack: a pack staged by an update put in place (each of
    /// `packs`), what a download of one cut off left beside it removed, and the last update's
    /// leftovers removed from `exeDir`.
    static void beforeStart(const std::filesystem::path& exeDir, const std::vector<std::filesystem::path>& packs);
    /// The check started, for the package in `exeDir` (its updateloc.txt) and the packs there are
    /// (none of a kind: no offer of it); null without an updateloc.txt that reads.
    static std::unique_ptr<Updater> start(const std::filesystem::path& exeDir, const PackFiles& packs, std::uint64_t nowMs);
    ~Updater();
    Updater(const Updater&) = delete;
    Updater& operator=(const Updater&) = delete;

    const nox::update::Location& location() const { return location_; }
    std::uint64_t startedMs() const { return startedMs_; }
    /// latest.txt read, or given up on.
    bool checked() const { return checked_.load(); }
    /// After checked: a newer program, a newer pack (null: none).
    const nox::update::Release* programOffer() const;
    const nox::update::Release* packOffer(Pack pack) const;

    enum class Stage : int { Idle, Downloading, Checking, Unpacking, Installing, Done, Failed };
    /// The program's update, or a pack's, begun on a thread (one at a time).
    void beginProgram();
    void beginPack(Pack pack);
    void cancel() { cancel_ = true; }
    Stage stage() const { return static_cast<Stage>(stage_.load()); }
    const nox::update::Progress& progress() const { return progress_; }
    std::string error() const;
    /// After a program update's Done: the program started again as it was started (its file now the
    /// new one), once this one has ended (SDL_AppQuit's last step: restartIfAsked).
    void askRestart() { restart_ = true; }
    /// SDL_AppQuit's end: the restart asked for, if any.
    void restartIfAsked();

private:
    Updater() = default;
    void check();
    void runProgram();
    void runPack(Pack pack);
    void fail(std::string why);
    void join();

    std::filesystem::path exeDir_;
    PackFiles packs_;
    nox::update::Location location_;
    std::uint64_t startedMs_ = 0;
    std::atomic<bool> checked_{false};
    std::vector<nox::update::Release> releases_;
    std::thread thread_;
    std::atomic<bool> cancel_{false};
    std::atomic<int> stage_{static_cast<int>(Stage::Idle)};
    nox::update::Progress progress_;
    mutable std::mutex mutex_;
    std::string error_;
    bool restart_ = false;
    /// How this program was started (its file, its arguments), read at start: after an update its
    /// file is the new program's.
    std::filesystem::path selfPath_;
#ifdef _WIN32
    std::wstring commandLine_;
#else
    std::vector<std::string> args_;
#endif
};

/// Where the gate is (App's): its step, what follows it, and the progress text shown.
struct UpdateGateState {
    enum class Step : std::uint8_t {
        None,     ///< no gate (none, or over)
        Waiting,  ///< for the check
        Asking,   ///< a message box up
        Working,  ///< a download, its progress shown
        Stopping, ///< cancelled: till the work has stopped
    };
    Step step = Step::None;
    std::function<void()> then;
    std::uint64_t waitSinceMs = 0; ///< when the gate began waiting (its notice comes a moment after)
    std::optional<Updater::Pack> pack; ///< the pack the work is of, else the program's
    std::string name;  ///< the release's name
    std::uint64_t shownKey = ~0ull; ///< the progress the box's text shows (its stage and tenths of a megabyte)
};

/// The start-up's first screen `then` (the movies and legal screen, or the main menu) once the
/// update check is over: at once without an updater, else after its offers (updateFrame).
void updateGate(App& app, std::function<void()> then);
/// Each menus frame: the gate's waiting, its offers and their progress.
void updateFrame(App& app);
/// While the gate waits for the check, once it has waited kUpdateNoticeAfterMs (startup_black.hpp):
/// "Checking for updates" and its moving dots, for the start-up's black; none otherwise. `steady`:
/// the line with all its dots (where it's placed, so it doesn't shift).
struct UpdateWaitNotice {
    std::string text;
    std::string steady;
};
std::optional<UpdateWaitNotice> updateWaitNotice(const App& app, std::uint64_t nowMs);
/// Whether `event` (as SDL gave it) skips the wait: Escape, or the pad's B or Start, while it waits.
bool updateWaitSkips(const App& app, const SDL_Event& event);
/// The wait given up, as its time running out does (said in the log).
void skipUpdateWait(App& app);

} // namespace noxsdl

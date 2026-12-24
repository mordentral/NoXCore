// The shadow masks dynamic shadows draw the pictures by (noxcore/video/shadow_pack.hpp), found, or made here from the
// player's own files. There are these files:
//   video_shadows.nxs      the game's own pictures', which comes with the game. Looked for beside noxcore.exe, in the
//                          game folder and in the user's settings folder. It fits when it was made from the game's
//                          video.idx, by rules no older than this program's.
//   video_hd_shadows.nxs   the HD image pack's, which comes with that pack: beside it, or in the settings folder
//                          (the HD animations' pack has its own likewise: video_hd_animations_shadows.nxs).
//                          It fits when it was made from that very pack. With none, the HD pictures go by their
//                          originals' masks.
// So nothing is made or asked, but, with dynamic shadows on:
//   - with no file of the game's own pictures, the player is asked first (it may take some time), and the lighting
//     stays Pixel Light till it's made. Not Now: it stays so, and turning dynamic shadows on asks again;
//   - with a file that doesn't fit (the player has changed the HD pack, or the game's pictures), the pictures that are
//     still the same are drawn by it meanwhile. Not Now: it goes on so, and the next start asks again.
// They're made on a thread of its own, a box saying what's being done and how far it is: the game's own into
// the settings folder, an HD pack's beside it or, where that can't be written, in the settings folder too. A test run is never asked (but with
// --ask-shadow-masks) and draws with what it finds.
#pragma once

#include "gui.hpp"

#include "noxcore/video/shadow_pack.hpp"
#include "noxcore/video/shadows/make_masks.hpp"

#include <SDL3/SDL.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace noxsdl {

/// The game's message box (dlg.wnd) with one or two buttons, and a bar while something is worked on. Over
/// everything, in the menus or a game. It has all the input while it's up, or stands aside: at the top, where
/// it only takes the clicks on it, and what's under it goes on (a game doesn't wait for an answer).
class ShadowBox {
public:
    ShadowBox(gui::Resources res, std::filesystem::path windowDir);

    bool isOpen() const { return dialog_ != nullptr; }
    /// Up (instead of the one there was): `yes` and `no` its buttons' texts, an empty one not shown. Enter is
    /// yes and Escape no, each the other without a button of its own. The box is gone before either runs. With no box
    /// to be had (the game's window files are missing) it's no.
    void open(const std::string& title, const std::string& text, const std::string& yes, const std::string& no,
              std::function<void()> onYes, std::function<void()> onNo);
    /// Its text now, and its bar's percent (less than 0: no bar).
    void show(const std::string& text, int percent);
    void close();
    void standAside(bool aside);
    bool aside() const { return aside_; }

    void update(std::uint64_t nowMs);
    void draw(SDL_Renderer* renderer, int width, int height);
    /// Whether it took it (aside: only a click on it).
    bool handleEvent(const SDL_Event& event, int width, int height);

private:
    void answer(bool yes);
    void place();

    gui::Gui gui_;
    std::filesystem::path windowDir_;
    gui::Window* dialog_ = nullptr;
    int percent_ = -1;
    bool aside_ = false;
    bool answered_ = false; ///< a button was pressed: the next press is nobody's
    std::function<void()> onYes_, onNo_;
    std::vector<std::function<void()>> deferred_;
};

/// The files made, one after the other, on a thread of its own and as many more as half the processor has (a
/// quarter with a game going on meanwhile).
class ShadowJob {
public:
    struct Task {
        std::filesystem::path hdPack; ///< whose pictures: this pack's, or (empty) the game's own
        std::filesystem::path file;   ///< where it's written
        /// Once it's finished, the masks (they're good also when the file couldn't be written).
        std::unique_ptr<nox::video::ShadowPack> masks;
    };
    ShadowJob(nox::shadows::GameArt game, std::vector<Task> tasks, bool inGame);
    /// Stops it, if it's still at it.
    ~ShadowJob();

    bool finished() const { return finished_; }
    int percent() const; ///< of the one it's at
    bool atHdPack() const { return atHdPack_; }
    // Once it's finished:
    std::vector<Task>& tasks() { return tasks_; }
    /// Why it stopped (then not every task has its masks); empty: it didn't.
    const std::string& error() const { return error_; }

private:
    void run();

    nox::shadows::GameArt game_;
    std::vector<Task> tasks_;
    int threads_ = 1;
    nox::shadows::Progress progress_;
    std::atomic<bool> atHdPack_{false};
    std::string error_;
    std::atomic<bool> finished_{false};
    std::jthread thread_; // (last: it's over before what it works on goes)
};

/// The App's.
struct ShadowSetup {
    enum class Ask : std::uint8_t { None, First, Again };
    /// --shadow-masks, once for each file: these and no others (none: the two files, found or made).
    std::vector<std::filesystem::path> only;
    Ask due = Ask::None;    ///< to be asked as soon as nothing else is up
    bool askForced = false; ///< --ask-shadow-masks: also in a test run
    bool testRun = false;   ///< a screenshot's or a script's: never asked
    bool waiting = false;   ///< dynamic shadows are wanted, and held back till there are masks
    bool without = false;   ///< making them failed: dynamic shadows go on, the pictures as they are
    bool notNow = false;    ///< not to be made again this run
    bool looked = false;    ///< the files have been looked for
    // Those in use:
    bool any = false;       ///< there are some of the game's own pictures
    bool fits = false;      ///< and they fit
    std::set<std::filesystem::path> hdStale; ///< the HD packs whose own don't: they were changed since
    std::optional<std::uint32_t> videoIdx;  ///< the game's video.idx's CRC-32, once read
    std::map<std::filesystem::path, std::uint32_t> packIds; ///< the HD packs' ids, once read (0: it doesn't read)
    std::unique_ptr<ShadowJob> job;
    std::unique_ptr<ShadowBox> box;
};

} // namespace noxsdl

// The shadow masks dynamic shadows draw the pictures by (video_shadows.nxs: noxcore/video/shadow_pack.hpp),
// found, or made here from the game's own files.
//
// The file is looked for beside noxcore.exe, in the game folder and in the user's own settings folder. It fits
// when it was made from the game's video.idx and, while the HD images are in use, for the HD image pack there
// is. An HD pack's release can bring its own, and then nothing is asked. Else, once dynamic shadows are on:
//   - with no file at all, the player is asked first (it may take some time), and the lighting stays Pixel
//     Light till the file is made. Not Now: it stays so, and turning dynamic shadows on asks again;
//   - with one that doesn't fit (another HD pack, other pictures), that one is used meanwhile. Not Now: it
//     goes on being used, and the next start asks again.
// It's made on a thread of its own, its progress shown, beside noxcore.exe or, where that can't be written, in
// the settings folder. A test run is never asked (but with --ask-shadow-masks) and draws with what it finds.
#pragma once

#include "gui.hpp"

#include "noxcore/video/shadow_pack.hpp"
#include "noxcore/video/shadows/make_masks.hpp"

#include <SDL3/SDL.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace noxsdl {

/// The game's message box (dlg.wnd) with one or two buttons, and a bar while something is worked on. Over
/// everything, in the menus or a game, and it has all the input while it's up.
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

    void update(std::uint64_t nowMs);
    void draw(SDL_Renderer* renderer, int width, int height);
    void handleEvent(const SDL_Event& event, int width, int height);

private:
    void answer(bool yes);

    gui::Gui gui_;
    std::filesystem::path windowDir_;
    gui::Window* dialog_ = nullptr;
    int percent_ = -1;
    bool answered_ = false; ///< a button was pressed: the next press is nobody's
    std::function<void()> onYes_, onNo_;
    std::vector<std::function<void()>> deferred_;
};

/// The file made, on a thread of its own and as many more as half the processor has.
class ShadowJob {
public:
    /// `imagePack`: the HD pack it's for (imagePackId, 0 none); `file`: where it's written.
    ShadowJob(nox::shadows::GameArt game, std::uint32_t imagePack, std::filesystem::path file);
    /// Stops it, if it's still at it.
    ~ShadowJob();

    bool finished() const { return finished_; }
    int percent() const;
    // Once it's finished:
    /// The masks (they're good also when the file couldn't be written); null: it failed.
    std::unique_ptr<nox::video::ShadowPack> takeMasks() { return std::move(masks_); }
    const std::string& error() const { return error_; }

private:
    void run();

    nox::shadows::GameArt game_;
    std::uint32_t imagePack_ = 0;
    std::filesystem::path file_;
    nox::shadows::Progress progress_;
    std::unique_ptr<nox::video::ShadowPack> masks_;
    std::string error_;
    std::atomic<bool> finished_{false};
    std::jthread thread_; // (last: it's over before what it works on goes)
};

/// The App's.
struct ShadowSetup {
    enum class Ask : std::uint8_t { None, First, Again };
    /// --shadow-masks: these and no others (empty: video_shadows.nxs, found or made).
    std::filesystem::path only;
    Ask due = Ask::None;    ///< to be asked as soon as nothing else is up
    bool askForced = false; ///< --ask-shadow-masks: also in a test run
    bool testRun = false;   ///< a screenshot's or a script's: never asked
    bool waiting = false;   ///< dynamic shadows are wanted, and held back till there are masks
    bool without = false;   ///< making them failed: dynamic shadows go on, the pictures as they are
    bool notNow = false;    ///< not to be made again this run
    /// What the masks in use were made from and for; none: there are none.
    struct Made {
        std::uint32_t videoIdx = 0, imagePack = 0;
    };
    std::optional<Made> made;
    std::optional<std::uint32_t> lookedFor; ///< the HD pack the files were last looked through for
    std::optional<std::uint32_t> videoIdx;  ///< the game's video.idx's CRC-32, once read
    std::optional<std::uint32_t> imagePack; ///< the HD image pack's id, once read (0: there's none)
    std::unique_ptr<ShadowJob> job;
    std::unique_ptr<ShadowBox> box;
};

} // namespace noxsdl

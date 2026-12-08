// (noxcpp) The start-up's black (Menus::setStartUpBlack): from launch till the legal screen, the
// screen is black but for what asks the player something. The original goes from its logo movies to
// the legal screen and then the main menu; before the movies here come the update check's wait and
// offers (updater.hpp) and the question which to play with (pad/pad_mode.cpp), and the menus' own
// background must not show through them, nor for a frame as one movie hands over to the next. The
// update check's wait has a notice of its own on the black, so it doesn't look stuck. Kept
// apart from SDL so the tests can run it.
#pragma once

#include <cstdint>

namespace noxsdl {

/// The update check's wait (updater.hpp's gate) says "Checking for updates" once it has lasted this
/// long (a quick answer shows nothing), its dots moving on each kUpdateNoticeDotMs.
inline constexpr std::uint64_t kUpdateNoticeAfterMs = 300;
inline constexpr std::uint64_t kUpdateNoticeDotMs = 400;

/// The dots after the notice `waitedMs` into the wait (0, 1, 2, 3, 0...), or -1 while it isn't
/// shown yet.
constexpr int updateNoticeDots(std::uint64_t waitedMs)
{
    if (waitedMs < kUpdateNoticeAfterMs) {
        return -1;
    }
    return static_cast<int>((waitedMs - kUpdateNoticeAfterMs) / kUpdateNoticeDotMs % 4);
}

/// What a menus frame draws of the menus and over them.
struct StartUpShown {
    bool menus = true;   ///< the menus' windows (the background, the Options / Back bar, a screen)
    bool dialog = true;  ///< the menus' message box (at start-up the updater's), when one is up
    bool pointer = true; ///< the pointer and its sparks
};

/// While `black` (the start-up before its legal screen): only a message box that's up (the update
/// offers, a download's progress) and, with it or the question which to play with, the pointer to
/// answer it; nothing at all while nothing asks. Otherwise everything, as before.
constexpr StartUpShown startUpShown(bool black, bool dialogUp, bool padModeAsking)
{
    if (!black) {
        return {};
    }
    return {false, dialogUp, dialogUp || padModeAsking};
}

/// Whether the menus take the player's input: while black, only with a message box up (the windows
/// that aren't drawn take no clicks).
constexpr bool startUpTakesInput(bool black, bool dialogUp)
{
    return !black || dialogUp;
}

} // namespace noxsdl

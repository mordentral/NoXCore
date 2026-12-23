// What times a movie (movie_player.cpp), kept apart from SDL so the tests can run it.
#pragma once

#include <cstdint>

namespace noxsdl {

/// Whether a movie's sound can time it: there is some, at a rate above 0. A sound with no rate (a
/// damaged file's header) would make the time heard infinite, and the frame due an int made of it:
/// the movie plays as one without sound, by the clock.
constexpr bool movieSoundTimes(bool hasSound, std::uint32_t rate)
{
    return hasSound && rate > 0;
}

/// How long the display is given to come back after a switch to full screen: a monitor can show black
/// for a few seconds while its mode is set, even to the desktop's own, and nothing says when it's done.
inline constexpr std::uint64_t kScreenSwitchMs = 3000;

/// Whether a movie still waits to begin at `nowMs` for the display last switched at `switchedMs` (0: never).
/// The start-up's first movie comes right after the switch: its start would play unseen.
constexpr bool movieAwaitsScreen(std::uint64_t switchedMs, std::uint64_t nowMs)
{
    return switchedMs != 0 && nowMs < switchedMs + kScreenSwitchMs;
}

} // namespace noxsdl

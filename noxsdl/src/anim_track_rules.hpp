// How a drawable's animation track (AnimTrack) starts and ends, as the game's draw functions
// keep a drawable's animation start. (Plain functions, no SDL: the tests use them.)
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace noxsdl {

/// AnimateStateDraw goes by the object's xStatus, not its state: while it's whole (xStatus 2) its
/// animation's start is moved to every frame it's drawn, so the breaking or opening animation
/// (xStatus 4) plays from when that came. Anything else keeps `start`.
inline double stateDrawStart(std::uint32_t xStatus, double start, double time)
{
    return (xStatus & 2u) ? time : start;
}

/// A OneShotRemove animation of `frames` frames, each `frameDelay` + 1 game frames, started at
/// `start`: whether at `time` its frame count is past the last frame (the game deletes the
/// drawable then, without drawing it).
inline bool oneShotRemoveEnded(std::size_t frames, std::uint8_t frameDelay, double start, double time)
{
    return std::floor((time - start) / (frameDelay + 1.0)) >= static_cast<double>(frames);
}

} // namespace noxsdl

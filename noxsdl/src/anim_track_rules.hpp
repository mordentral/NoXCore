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

/// How an animation the server steps (its frame in every report of the drawable) goes, as its
/// frames are seen: what tells how far it is from one to the next (thing_art.hpp's animationStep).
struct FrameSteps {
    int frame = -1;   ///< the last frame seen (-1: none yet)
    int way = 1;      ///< 1: its frames go up; -1: down (a shield lowered plays its raising backwards)
    double since = 0; ///< the game frame it was first seen
};

/// The server's `frame` of it at `time`. A new one a step below the last goes down; any other goes up
/// (a later one skipped to, or the first again: the animation over again).
inline void noteFrame(FrameSteps& steps, int frame, double time)
{
    if (frame == steps.frame) {
        return;
    }
    steps.way = steps.frame > 0 && frame == steps.frame - 1 ? -1 : 1;
    steps.frame = frame;
    steps.since = time;
}

} // namespace noxsdl

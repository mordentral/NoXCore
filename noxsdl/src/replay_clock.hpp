// (noxcpp) A replay's clock (replay_view.hpp): the time in the recorded game, moved on by the wall
// clock at the chosen speed (0.25x to 8x), stopped while paused and at the end. Everything of the
// game's that keeps time while a replay plays (the payloads' feed, the interpolator, the effects,
// the sounds' release) reads this. No SDL here (the tests use it).
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace noxsdl {

struct ReplayClock {
    static constexpr std::array<double, 6> kSpeeds{0.25, 0.5, 1, 2, 4, 8};
    /// Above this speed the sounds are muted (they'd pile up).
    static constexpr double kMuteAbove = 2;

    double ms = 0;          ///< the time in the game
    std::uint32_t lengthMs = 0;
    int speedIndex = 2;     ///< kSpeeds' (1x)
    bool paused = false;
    std::uint64_t lastWallMs = 0;
    bool started = false;

    double speed() const noexcept { return kSpeeds[static_cast<std::size_t>(speedIndex)]; }
    /// The wall clock now: the game's time moved on (not while paused; stopped at the end, paused
    /// there). The time, in whole ms.
    std::uint32_t advance(std::uint64_t wallMs) noexcept
    {
        if (!started) {
            started = true;
            lastWallMs = wallMs;
        }
        const double step = static_cast<double>(wallMs - lastWallMs);
        lastWallMs = wallMs;
        if (!paused) {
            ms = std::min(ms + step * speed(), static_cast<double>(lengthMs));
            if (ms >= lengthMs) {
                paused = true; // (the end: held there)
            }
        }
        return now();
    }
    std::uint32_t now() const noexcept { return static_cast<std::uint32_t>(ms); }
    void faster() noexcept { speedIndex = std::min<int>(speedIndex + 1, static_cast<int>(kSpeeds.size()) - 1); }
    void slower() noexcept { speedIndex = std::max(speedIndex - 1, 0); }
    /// Pause, or play on (from the start again when it's at the end).
    void togglePause() noexcept
    {
        if (paused && ms >= lengthMs) {
            ms = 0;
        }
        paused = !paused;
    }
    /// A seek's target time, clamped to the replay.
    std::uint32_t clampTo(std::int64_t t) const noexcept
    {
        return static_cast<std::uint32_t>(std::clamp<std::int64_t>(t, 0, lengthMs));
    }
    bool muted() const noexcept { return paused || speed() > kMuteAbove; }
};

} // namespace noxsdl

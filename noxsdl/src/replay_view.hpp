// (noxcpp) Watching a replay (noxcore client/replay_file.hpp, replay_player.hpp): the game's own
// screen as it was, fed from the file instead of a host.
//
// The session is a LiveSession of its own kind (no sockets, nothing sent): its client takes the
// recorded payloads at the replay clock's times (replay_clock.hpp), our own host's recorded calls go
// to the cinematics as they did, and everything else (the world, HUD, windows, sounds, a mode's UI)
// runs as in play. The game's controls do nothing; the replay's own keys and its bar at the bottom:
//
//   Space            pause / play (at the end: from the start)
//   Left / Right     5 s back / on (with Shift 30 s); Home / End the start / end
//   [ ]  - +         slower / faster (0.25x to 8x; above 2x no sounds)
//   C                chat hidden / shown (the players' lines and bubbles; the game's own notices stay)
//   H                the HUD hidden / shown (as F11's ToggleGUI)
//   B                the bar hidden / shown
//   F                the free camera on / off
//   Tab              the camera follows the next player (back to the recorded one after the last)
//   Escape           back to the Replays screen
//
// The free camera pans with W A S D or the right button held (the arrows seek), drawn over what the
// server sent the recorded player alone: past their view the world is empty or as last seen.
// A click on the bar's track seeks there.
#pragma once

#include "replay_clock.hpp"

#include "noxcore/client/replay_player.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace noxsdl {

struct App;

class ReplayView {
public:
    ReplayView(std::shared_ptr<nox::client::replay::Playback> playback, std::filesystem::path file);
    ~ReplayView();
    ReplayView(const ReplayView&) = delete;
    ReplayView& operator=(const ReplayView&) = delete;

    std::shared_ptr<nox::client::replay::Playback> playback;
    std::shared_ptr<ReplayClock> clock = std::make_shared<ReplayClock>();
    std::filesystem::path file;
    const nox::client::replay::Header& header() const { return playback->loaded().info.header; }

    bool chatHidden = false;
    bool barShown = true;
    bool freeCamera = false;
    std::optional<std::uint16_t> follow; ///< another player the camera follows (Tab)
    float camX = 0, camY = 0;            ///< the free camera's centre

    /// An embedded map of that name, as a file the client can read (written once, to a folder of
    /// the replay's own under the temp folder, removed with it); none: the replay has none.
    std::optional<std::filesystem::path> mapFile(std::string_view stem);
    /// An embedded game data file of that kind and CRC.
    std::optional<std::vector<std::uint8_t>> gameData(std::uint8_t kind, std::uint32_t crc) const;

    /// After the interpolator: the camera where the replay puts it (followed player, free).
    void camera(App& app);
    /// The bar at the bottom, over everything of the game's.
    void draw(App& app);
    /// A key or click: whether it was the replay's (every other game input goes nowhere).
    bool handleEvent(App& app, const SDL_Event& e);
    /// A line in the bar's middle for a couple of seconds ("Chat hidden").
    void note(std::string text);
    /// The bar's height as last drawn, in the output's pixels (0: hidden): the kill feed goes under it.
    float barHeight() const noexcept { return barShown ? barHeight_ : 0.0f; }

private:
    void seekBy(App& app, std::int64_t deltaMs);
    std::filesystem::path tempDir_;
    std::map<std::string, std::filesystem::path> written_;
    std::string note_;
    std::uint64_t noteUntil_ = 0;
    SDL_FRect track_{}; ///< the bar's track, as last drawn (clicks)
    float barHeight_ = 0;
    bool dragging_ = false;
    float dragX_ = 0, dragY_ = 0;
};

} // namespace noxsdl

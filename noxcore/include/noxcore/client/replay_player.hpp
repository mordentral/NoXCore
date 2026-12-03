// (noxcpp) A replay played into a client (replay_file.hpp): its records fed at their times, and the
// keyframes that make seeking quick.
//
// The stream has no keyframes of its own (the server sends what changed; walls, inventory and the
// like once), so it only decodes from the join on. The player makes its own as it goes: every
// kKeyframeMs of the game (kLateKeyframeMs past the first hour) the client's decoder state is copied
// (HeadlessClient::saveDecodeState). They live in memory only: the file holds wire data alone.
//
// A seek starts a fresh client at the nearest keyframe at or before the time (its state restored,
// then the NoX Core mode messages before it handed to their handlers again: a mode's client side and
// UI can't be copied, so they're rebuilt from their own messages, which are few) and decodes on to
// the time. A seek past the keyframes made so far decodes on from the last, making them.
#pragma once

#include "noxcore/client/headless_client.hpp"
#include "noxcore/client/replay_file.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace nox::client::replay {

class Playback {
public:
    static constexpr std::uint32_t kKeyframeMs = 10'000;
    static constexpr std::uint32_t kLateKeyframeMs = 60'000;
    static constexpr std::uint32_t kLateAfterMs = 3'600'000;

    explicit Playback(std::shared_ptr<const Loaded> loaded);

    const Loaded& loaded() const noexcept { return *loaded_; }
    std::uint32_t lengthMs() const noexcept { return loaded_->lengthMs; }

    /// `client` (just made, as for a join, its handlers set) plays the replay from `ms`: started as a
    /// replay's (startReplay), the nearest keyframe at or before `ms` restored with the mode messages
    /// before it, then decoded on to `ms`. The client must stay till detach or the next attach.
    void attach(HeadlessClient& client, std::uint32_t ms);
    void detach();
    /// The records due by `ms` (later than the last call's) fed to the client: payloads decoded, our
    /// host's calls to onHostCall, markers to onMarker; keyframes made as their times pass.
    void advanceTo(std::uint32_t ms);
    /// Where the playback is (the last advanceTo's time).
    std::uint32_t position() const noexcept { return at_; }
    /// All records fed (the replay's end reached).
    bool ended() const noexcept { return next_ >= loaded_->records.size(); }
    /// The keyframe a seek to `ms` would start from: its time (0: none, from the start).
    std::uint32_t keyframeFor(std::uint32_t ms) const;
    std::size_t keyframes() const noexcept { return keyframes_.size(); }
    /// The mode messages noted so far (handed again after a seek).
    std::size_t modeMessages() const noexcept { return modeLog_.size(); }

    std::function<void(std::span<const std::uint8_t> call)> onHostCall;
    std::function<void(std::uint32_t ms, std::string_view note)> onMarker;

private:
    struct Keyframe {
        std::uint32_t ms = 0;
        std::size_t next = 0; ///< the first record not in it
        std::shared_ptr<const HeadlessClient::DecodeState> state;
    };
    struct ModeMessage {
        std::size_t record = 0;
        std::vector<std::uint8_t> bytes;
    };
    std::uint32_t spacingAfter(std::uint32_t ms) const noexcept { return ms >= kLateAfterMs ? kLateKeyframeMs : kKeyframeMs; }

    std::shared_ptr<const Loaded> loaded_;
    HeadlessClient* client_ = nullptr;
    std::size_t next_ = 0;
    std::uint32_t at_ = 0;
    std::vector<Keyframe> keyframes_; ///< by time
    std::uint32_t nextKeyframeMs_ = kKeyframeMs;
    std::vector<ModeMessage> modeLog_;
    std::size_t loggedThrough_ = 0; ///< records whose mode messages are in modeLog_
    std::size_t feeding_ = 0;       ///< the record being fed
};

} // namespace nox::client::replay

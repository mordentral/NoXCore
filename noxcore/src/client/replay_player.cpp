// (noxcpp) A replay played into a client: replay_player.hpp.
#include "noxcore/client/replay_player.hpp"

#include <algorithm>

namespace nox::client::replay {

Playback::Playback(std::shared_ptr<const Loaded> loaded)
    : loaded_(std::move(loaded))
{
}

void Playback::detach()
{
    if (client_) {
        client_->setNoxcppTap({});
    }
    client_ = nullptr;
}

std::uint32_t Playback::keyframeFor(std::uint32_t ms) const
{
    const auto it = std::ranges::upper_bound(keyframes_, ms, {}, &Keyframe::ms);
    return it == keyframes_.begin() ? 0 : std::prev(it)->ms;
}

void Playback::attach(HeadlessClient& client, std::uint32_t ms)
{
    detach();
    client_ = &client;
    client.startReplay(0);
    next_ = 0;
    at_ = 0;
    const auto it = std::ranges::upper_bound(keyframes_, ms, {}, &Keyframe::ms);
    if (it != keyframes_.begin()) {
        const Keyframe& k = *std::prev(it);
        client.restoreDecodeState(*k.state);
        // The modes' sides rebuilt from their own messages before the keyframe.
        for (const ModeMessage& m : modeLog_) {
            if (m.record >= k.next) {
                break;
            }
            client.replayNoxcppMessage(m.bytes);
        }
        next_ = k.next;
        at_ = k.ms;
    }
    nextKeyframeMs_ = keyframes_.empty() ? kKeyframeMs : keyframes_.back().ms + spacingAfter(keyframes_.back().ms);
    client.setNoxcppTap([this](std::span<const std::uint8_t> m) {
        if (feeding_ >= loggedThrough_) {
            modeLog_.push_back({feeding_, {m.begin(), m.end()}});
        }
    });
    advanceTo(ms);
}

void Playback::advanceTo(std::uint32_t ms)
{
    if (!client_) {
        return;
    }
    const auto& records = loaded_->records;
    while (next_ < records.size() && records[next_].ms <= ms) {
        const Record& r = records[next_];
        // A keyframe as its time passes: the state before this record (every earlier one fed).
        if (r.ms >= nextKeyframeMs_) {
            if (keyframes_.empty() || next_ > keyframes_.back().next) {
                keyframes_.push_back({nextKeyframeMs_, next_, client_->saveDecodeState()});
            }
            while (nextKeyframeMs_ <= r.ms) {
                nextKeyframeMs_ += spacingAfter(nextKeyframeMs_);
            }
        }
        feeding_ = next_;
        const auto bytes = loaded_->bytes(r);
        switch (r.kind) {
        case Kind::PayloadIn:
            client_->replayPayload(bytes, r.ms);
            break;
        case Kind::HostCall:
            if (onHostCall) {
                onHostCall(bytes);
            }
            break;
        case Kind::Marker:
            if (onMarker) {
                Reader rd{bytes};
                onMarker(r.ms, rd.str());
            }
            break;
        default:
            break;
        }
        ++next_;
        loggedThrough_ = std::max(loggedThrough_, next_);
    }
    at_ = std::max(at_, ms);
    client_->tick(at_);
}

} // namespace nox::client::replay

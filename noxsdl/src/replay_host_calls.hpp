// (noxcpp) Our own host's direct calls into its client (server/host_client.hpp: fades, the wide
// screen, map intros, music, voices) in a replay (noxcore client/replay_file.hpp's HostCall records):
// recorded as the client runs them, played back to the client's own at the same moment of the
// stream. What the host only reads of its client (the inventory, the minimap's memory, a save's
// sections) needs no record: the stream has its outcome. No SDL here (the tests use it).
//
// A record: u8 the call, then its arguments (u8 flags, i32 numbers, a str for a voice's file).
#pragma once

#include "noxcore/client/headless_client.hpp"
#include "noxcore/client/replay_file.hpp"
#include "noxcore/io/file.hpp"
#include "noxcore/server/host_client.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace noxsdl::replay_calls {

enum class Call : std::uint8_t {
    Blind = 1,
    Unblind = 2,
    FadeToBlack = 3, ///< i32 frames, u8 over the menu
    MapDrawn = 4,    ///< u8 drawn
    WideScreen = 5,  ///< u8 on
    MapIntro = 6,    ///< u8 immediate
    EndGame = 7,     ///< i32 kind (not played back: the ending's movie and the leave are the game's)
    MusicPush = 8,
    MusicPop = 9,
    Music = 10,      ///< i32 track, i32 volume
    Voice = 11,      ///< str file, i32 volume
    StopFades = 12,
};

inline void putI32(std::vector<std::uint8_t>& out, int v)
{
    nox::client::replay::putU32(out, static_cast<std::uint32_t>(v));
}

/// The client's own host client, its calls recorded (`record`, with the call's bytes) as they're run.
class RecordingHostClient final : public nox::server::HostClient {
public:
    RecordingHostClient(nox::server::HostClient& inner, std::function<void(std::span<const std::uint8_t>)> record)
        : inner_(inner), record_(std::move(record))
    {
    }

    void blind() override
    {
        note(Call::Blind);
        inner_.blind();
    }
    void unblind() override
    {
        note(Call::Unblind);
        inner_.unblind();
    }
    void fadeToBlack(int frames, bool overMenu, std::function<void()> done) override
    {
        note(Call::FadeToBlack, frames, overMenu);
        inner_.fadeToBlack(frames, overMenu, std::move(done));
    }
    void setMapDrawn(bool drawn) override
    {
        note(Call::MapDrawn, std::nullopt, drawn);
        inner_.setMapDrawn(drawn);
    }
    bool wideScreenMoving() const override { return inner_.wideScreenMoving(); }
    void wideScreen(bool on) override
    {
        note(Call::WideScreen, std::nullopt, on);
        inner_.wideScreen(on);
    }
    void playMapIntro(bool immediate) override
    {
        note(Call::MapIntro, std::nullopt, immediate);
        inner_.playMapIntro(immediate);
    }
    void endGame(int kind) override
    {
        note(Call::EndGame, kind);
        inner_.endGame(kind);
    }
    void musicPush() override
    {
        note(Call::MusicPush);
        inner_.musicPush();
    }
    void musicPop() override
    {
        note(Call::MusicPop);
        inner_.musicPop();
    }
    void music(int track, int volume) override
    {
        std::vector<std::uint8_t> b{static_cast<std::uint8_t>(Call::Music)};
        putI32(b, track);
        putI32(b, volume);
        record_(b);
        inner_.music(track, volume);
    }
    void playVoice(std::string_view file, int volume) override
    {
        std::vector<std::uint8_t> b{static_cast<std::uint8_t>(Call::Voice)};
        nox::client::replay::putString(b, file);
        putI32(b, volume);
        record_(b);
        inner_.playVoice(file, volume);
    }
    void stopAllFades() override
    {
        note(Call::StopFades);
        inner_.stopAllFades();
    }
    bool wideScreenOn() const override { return inner_.wideScreenOn(); }
    bool briefingShown() const override { return inner_.briefingShown(); }
    bool bookFlying() const override { return inner_.bookFlying(); }
    int inventoryRoom(std::uint16_t typeId, int count) const override { return inner_.inventoryRoom(typeId, count); }
    InventoryWindow inventoryWindow() const override { return inner_.inventoryWindow(); }
    void setBarSlot(int slot, std::uint32_t id) override { inner_.setBarSlot(slot, id); }
    void clearInventoryWeapons() override { inner_.clearInventoryWeapons(); }
    bool wallDrawn(int x, int y) const override { return inner_.wallDrawn(x, y); }
    bool minimapMarked(std::uint16_t netCode) const override { return inner_.minimapMarked(netCode); }
    void saveStarting() override { inner_.saveStarting(); }
    std::optional<bool> saveClientSections(const std::filesystem::path& plr, const ClientSave& info) override
    {
        return inner_.saveClientSections(plr, info);
    }
    bool loadClientSections(const std::filesystem::path& plr, ClientLoad& out) override { return inner_.loadClientSections(plr, out); }
    void gameLoaded() override { inner_.gameLoaded(); }

private:
    void note(Call c, std::optional<int> n = std::nullopt, std::optional<bool> flag = std::nullopt)
    {
        std::vector<std::uint8_t> b{static_cast<std::uint8_t>(c)};
        if (n) {
            putI32(b, *n);
        }
        if (flag) {
            b.push_back(*flag ? 1 : 0);
        }
        record_(b);
    }

    nox::server::HostClient& inner_;
    std::function<void(std::span<const std::uint8_t>)> record_;
};

/// A recorded call run on `to` (a replay's client); false: not one this build knows, or one that
/// isn't played back (EndGame).
inline bool play(std::span<const std::uint8_t> bytes, nox::server::HostClient& to)
{
    nox::client::replay::Reader r{bytes};
    const auto call = static_cast<Call>(r.u8());
    const auto i32 = [&r] { return static_cast<int>(r.u32()); };
    switch (call) {
    case Call::Blind: to.blind(); return !r.bad;
    case Call::Unblind: to.unblind(); return !r.bad;
    case Call::FadeToBlack: {
        const int frames = i32();
        const bool over = r.u8() != 0;
        if (!r.bad) {
            to.fadeToBlack(frames, over, {});
        }
        return !r.bad;
    }
    case Call::MapDrawn: {
        const bool on = r.u8() != 0;
        if (!r.bad) {
            to.setMapDrawn(on);
        }
        return !r.bad;
    }
    case Call::WideScreen: {
        const bool on = r.u8() != 0;
        if (!r.bad) {
            to.wideScreen(on);
        }
        return !r.bad;
    }
    case Call::MapIntro: {
        const bool immediate = r.u8() != 0;
        if (!r.bad) {
            to.playMapIntro(immediate);
        }
        return !r.bad;
    }
    case Call::MusicPush: to.musicPush(); return true;
    case Call::MusicPop: to.musicPop(); return true;
    case Call::Music: {
        const int track = i32();
        const int volume = i32();
        if (!r.bad) {
            to.music(track, volume);
        }
        return !r.bad;
    }
    case Call::Voice: {
        const std::string file = r.str();
        const int volume = i32();
        // (A file of the game's dialog folder: a name that isn't plain would reach outside it.)
        if (r.bad || !nox::isPlainFileName(file)) {
            return false;
        }
        to.playVoice(file, volume);
        return true;
    }
    case Call::StopFades: to.stopAllFades(); return true;
    case Call::EndGame: return false;
    }
    return false;
}

/// Whether a replay shows a client event while its chat is hidden (the viewer's toggle): the
/// players' lines go, the server's own centred ones (a map's, the game's notices) stay.
inline bool shownWithChatHidden(const nox::client::ClientEvent& e)
{
    return !(e.kind == nox::client::ClientEvent::Kind::Chat && (e.netCode != 0 || (e.textFlags & 0x10)));
}

} // namespace noxsdl::replay_calls

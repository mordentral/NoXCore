// nox.particles, nox.stopParticles, nox.light, nox.removeLight, nox.clearEffects: a script mode's
// client-side effects (fx_proto.hpp), sent to the NoX Core clients of client level 17 that named
// ModeUi (uimsg::kFxLevel) and run and drawn by them alone: nothing in the game changes, a stock
// client or an older one sees none. The server keeps each map's live set (at most
// uimsg::kMaxFxEmitters emitters and kMaxFxLights lights: nil past them) only to tell a client that
// comes later (at its ready, with the frames each has run) and to forget each at its end; a map's
// load clears them all (every client that was told any told so). Nothing per frame but a flush
// while a client is owed some. (Internal to the script modes' sources.)
#pragma once

#include "noxcore/modes/script/fx_proto.hpp"
#include "noxcore/server/object_key.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

struct lua_State;

namespace nox::server {
class GameHost;
class World;
} // namespace nox::server

namespace nox::modes::script {

class ModFx {
public:
    /// Whether `peer` is told the effects: a player in the game, not held out, that named ModeUi,
    /// at uimsg::kFxLevel or above (asked each time).
    static bool reaches(const server::GameHost& host, std::uint8_t peer);

    /// A new emitter (its id given here; `follow` the thing it rides on, 0: none), told at once to
    /// every client it reaches; none when the map has kMaxFxEmitters live.
    std::optional<std::uint16_t> addEmitter(server::GameHost* host, server::World& world, uimsg::FxEmitter spec,
                                            server::ObjectKey follow);
    /// Emitter `id` makes no more (`now`: its particles gone too); false: none such.
    bool stopEmitter(server::GameHost* host, std::uint16_t id, bool now);
    /// A new light (as addEmitter); none past kMaxFxLights.
    std::optional<std::uint16_t> addLight(server::GameHost* host, server::World& world, uimsg::FxLightSpec spec,
                                          server::ObjectKey follow);
    /// Light `id` gone; false: none such.
    bool removeLight(server::GameHost* host, std::uint16_t id);
    /// Every emitter and light gone (nox.clearEffects, a map's load): each client told any told so.
    void clear(server::GameHost* host);

    /// A player's map loaded (CLIENT_READY): what it hasn't been told goes to it with the next flush.
    void ready(std::uint8_t peer);
    /// A player gone: forgotten (a new one on its peer is told afresh).
    void left(std::uint8_t peer);
    /// Once a frame, only while a client is owed some (cheap otherwise): the ended let go, the live
    /// told to whoever hasn't been.
    void flush(server::GameHost& host);
    bool owed() const noexcept { return dirty_; }
    /// The mode unloaded or reloaded: every client told any told none; everything forgotten.
    void reset(server::GameHost* host);

    std::size_t emitters() const noexcept { return emitters_.size(); }
    std::size_t lights() const noexcept { return lights_.size(); }

private:
    using Told = std::array<std::uint64_t, 4>; ///< (a bit a peer)
    static bool told(const Told& t, std::uint8_t peer) { return (t[peer >> 6] >> (peer & 63)) & 1u; }
    static void mark(Told& t, std::uint8_t peer) { t[peer >> 6] |= std::uint64_t{1} << (peer & 63); }
    struct Emitter {
        uimsg::FxEmitter spec;
        std::uint32_t start = 0;      ///< (frameNow when made)
        server::ObjectKey follow = 0; ///< (its thing: gone, the emitter ends)
        Told told{};
    };
    struct Light {
        uimsg::FxLightSpec spec;
        std::uint32_t start = 0;
        server::ObjectKey follow = 0;
        Told told{};
    };
    /// The ended let go (a burst once its particles are gone, a timed one after its time and theirs,
    /// one whose thing is gone: its clients told it's stopped).
    void sweep(server::GameHost* host, server::World& world);
    static std::uint16_t nextId(std::uint16_t& counter);

    std::vector<Emitter> emitters_;
    std::vector<Light> lights_;
    std::uint16_t nextEmitter_ = 1, nextLight_ = 1;
    Told everTold_{}; ///< (the peers told any: a clear goes to them)
    bool dirty_ = false;
};

/// nox.particles, nox.stopParticles, nox.light, nox.removeLight and nox.clearEffects set in the `nox`
/// table on top of L's stack.
void addFxToolbox(lua_State* L);

} // namespace nox::modes::script

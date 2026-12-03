// (Client level 17) A script mode's client-side effects as a client runs them (fx_proto.hpp's
// emitters and lights, told by the server): each emitter makes its particles from its spec (a burst
// at its start, then `rate` a second for its duration or till it's stopped), moves them (speed,
// rise, gravity; they rest on the ground), and lets them go at the end of their lives; an emitter
// that follows a thing makes them where the thing is while the client has it (none while it hasn't).
// A light the script made is where it was put or on the thing it follows, faded over its last second
// when asked, gone at its end. No drawing here: the program draws the particles (colour and size
// over their lives: colourAt, sizeAt) and adds the lights to its own.
//
// Bounded: at most uimsg::kMaxFxEmitters emitters and kMaxFxLights lights (a new one past them let
// go), uimsg::kMaxFxParticles particles (none made past it); the storage is made once, so a frame
// allocates nothing. Time goes by the program's clock (step's nowMs), a step at most 100 ms.
#pragma once

#include "noxcore/modes/script/fx_proto.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <span>
#include <utility>
#include <vector>

namespace nox::modes::script {

class FxSim {
public:
    /// Where a thing is now (its net code), for the emitters and lights that follow one; none: the
    /// client hasn't it.
    using Where = std::function<std::optional<std::pair<float, float>>(std::uint16_t netCode)>;

    struct Emitter {
        bool used = false;          ///< (a slot in use)
        uimsg::FxEmitter spec;
        std::uint64_t startMs = 0;  ///< (the clock when it began: the frames it had run taken off)
        bool stopped = false;       ///< (kFxStop, or its duration over: makes no more)
        float owed = 0;             ///< (the part of a particle its rate owes)
        int alive = 0;              ///< (its particles now)
        float x = 0, y = 0;         ///< (where it made its last: its point, or its thing's)
        bool placed = false;        ///< (its point known: false while it follows a thing the client hasn't)
        std::minstd_rand rng;
    };
    struct Particle {
        float x = 0, y = 0, z = 0;
        float vx = 0, vy = 0, vz = 0;
        float px = 0, py = 0, pz = 0; ///< (a step ago: a line's tail)
        float age = 0, life = 1;      ///< seconds
        std::uint8_t slot = 0;        ///< its emitter's slot (emitters()[slot])
        std::uint16_t seed = 0;
    };
    struct Light {
        uimsg::FxLightSpec spec;
        std::uint64_t startMs = 0;
    };
    /// A light as it is now, for the program to add to its own.
    struct LitPoint {
        float x = 0, y = 0;
        float intensity = 0; ///< (the game's light intensity, faded)
        float reach = 0;     ///< world units (0: the intensity's)
        std::uint8_t r = 255, g = 255, b = 255;
        bool flicker = false;
        std::uint16_t seed = 0;
    };

    FxSim();

    /// An emitter told (the same id replaces it, its particles kept), from `nowMs`; a burst only at
    /// its start (one told with frames run makes none).
    void emitter(const uimsg::FxEmitter& spec, std::uint64_t nowMs);
    /// Emitter `id` (0: every one) makes no more; `now`: its particles gone too.
    void stop(std::uint16_t id, bool now);
    /// A light told (the same id replaces it), from `nowMs`.
    void light(const uimsg::FxLightSpec& spec, std::uint64_t nowMs);
    /// Light `id` gone (0: every one).
    void lightOff(std::uint16_t id);
    /// Everything gone (a map's load, the game's end).
    void clear();

    /// The clock moved to `nowMs`: particles moved, aged and let go, emitters' new ones made, the
    /// spent emitters and lights let go. `where`: a followed thing's place (unset: none is there).
    void step(std::uint64_t nowMs, const Where& where);

    /// The emitters' slots (uimsg::kMaxFxEmitters of them; those in use `used`).
    const std::vector<Emitter>& emitters() const noexcept { return emitters_; }
    /// How many emitters are in use.
    std::size_t emitterCount() const noexcept;
    std::span<const Particle> particles() const noexcept { return particles_; }
    const std::vector<Light>& lights() const noexcept { return lights_; }
    /// The emitter of id `id`; null: none.
    const Emitter* find(std::uint16_t id) const noexcept;
    /// The lights now (the emitters' that light their point too), into `out` (cleared first).
    void litPoints(std::uint64_t nowMs, const Where& where, std::vector<LitPoint>& out) const;

    /// A particle's colour (r, g, b, a) and size (world units) at its age: from its emitter's birth
    /// values to its death values.
    static std::array<std::uint8_t, 4> colourAt(const uimsg::FxEmitter& e, const Particle& p);
    static float sizeAt(const uimsg::FxEmitter& e, const Particle& p);

private:
    void make(Emitter& e, int n);

    std::vector<Emitter> emitters_;
    std::vector<Particle> particles_;
    std::vector<Light> lights_;
    std::uint64_t lastMs_ = 0;
    bool stepped_ = false;
};

} // namespace nox::modes::script

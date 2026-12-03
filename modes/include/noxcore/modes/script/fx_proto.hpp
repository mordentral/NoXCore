// (Client level 17) A script mode's client-side effects on MSG_NOXCPP_MODEUI (ui_proto.hpp's
// kFxEmitter, kFxStop, kFxLight, kFxLightOff): particle emitters (nox.particles) and lights made at
// run time (nox.light), run and drawn by the client alone. The server sends a spec once (and the
// live set again to a client at its ready, with the frames each has run); nothing per frame.
//
// kFxEmitter's payload, 63 bytes (bytes past them left for later versions):
//   u16 id (1 on), u8 shape (FxShape), u8 look (FxLook), u16 asset (an image look's: its index in
//   the mod's set), u16 x, u16 y (world units), u16 follow (the net code it rides on; 0: none),
//   u16 z (its height, world units), u16 radius (the spread round its point; a ring's radius),
//   u16 direction, u16 arc (1/65536 of a turn, 0 east, clockwise on the screen; an arc of 0xFFFF
//   all round), u16 length (a line's), u16 count (made at once), u16 rate (made a second),
//   u16 duration (frames it makes them; 0: till stopped), u16 elapsed (frames it has run), u16 life
//   min, max (frames), u16 speed min, max (world units a second), i16 rise (upward speed), i16
//   gravity (world units a second squared, pulling down), u8 r, g, b, a at its birth, then at its
//   death, u16 size at its birth, at its death (world units), u8 flags (kFxAdditive, kFxLit),
//   u8 the light's r, g, b, intensity, u16 its reach (0: the intensity's), u16 seed.
// kFxLight's payload, 19 bytes: u16 id, u16 x, u16 y, u16 follow, u8 r, g, b, u8 intensity (1-63, as
//   the game's lights), u16 reach (world units it reaches; 0: the intensity's), u16 duration (frames;
//   0: till taken off), u16 elapsed, u8 flags (kFxFlicker, kFxFade).
// kFxStop's: u16 id (0: every one), u8 flags (kFxStopNow: its particles gone now too). kFxLightOff's:
// u16 id (0: every one).
// Every number is kept to its bounds on both sides (a script's or a server's: untrusted either way).
#pragma once

#include "noxcore/modes/script/ui_proto.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace nox::modes::script::uimsg {

/// A map's emitters and lights at most each (a server's; a client keeps no more), and the particles
/// a client runs at once (past it a new one isn't made).
inline constexpr std::size_t kMaxFxEmitters = 64;
inline constexpr std::size_t kMaxFxLights = 64;
inline constexpr std::size_t kMaxFxParticles = 2048;
/// An emitter's counts at most: made at once, made a second; a particle's life (frames: 20 s).
inline constexpr int kMaxFxCount = 256;
inline constexpr int kMaxFxRate = 512;
inline constexpr int kMaxFxLife = 600;
inline constexpr int kMaxFxSpeed = 2000;
inline constexpr int kMaxFxGravity = 4000;
inline constexpr int kMaxFxSize = 512;
inline constexpr int kMaxFxReach = 1024;
inline constexpr std::uint16_t kFxAllRound = 0xFFFF; ///< an arc all round

enum class FxShape : std::uint8_t { Point = 0, Ring = 1, Cone = 2, Line = 3 };
enum class FxLook : std::uint8_t { Glow = 0, Dot = 1, Puff = 2, Line = 3, Image = 4 };
inline constexpr std::uint8_t kFxAdditive = 1; ///< (a dot's, a puff's or an image's) added on, as a glow is
inline constexpr std::uint8_t kFxLit = 2;      ///< the emitter lights its point while it makes particles
inline constexpr std::uint8_t kFxFlicker = 1;  ///< (a light's) flickers as the game's FLICKER lights
inline constexpr std::uint8_t kFxFade = 2;     ///< (a light's) fades out over its last second
inline constexpr std::uint8_t kFxStopNow = 1;  ///< (kFxStop's) its particles gone now too

struct FxEmitter {
    std::uint16_t id = 0;
    FxShape shape = FxShape::Point;
    FxLook look = FxLook::Glow;
    std::uint16_t asset = 0;
    std::uint16_t x = 0, y = 0;
    std::uint16_t follow = 0;
    std::uint16_t z = 0;
    std::uint16_t radius = 0;
    std::uint16_t direction = 0;
    std::uint16_t arc = kFxAllRound;
    std::uint16_t length = 0;
    std::uint16_t count = 0;
    std::uint16_t rate = 0;
    std::uint16_t duration = 0;
    std::uint16_t elapsed = 0;
    std::uint16_t lifeMin = 30, lifeMax = 30;
    std::uint16_t speedMin = 0, speedMax = 0;
    std::int16_t rise = 0;
    std::int16_t gravity = 0;
    std::uint8_t r0 = 255, g0 = 255, b0 = 255, a0 = 255;
    std::uint8_t r1 = 255, g1 = 255, b1 = 255, a1 = 0;
    std::uint16_t size0 = 8, size1 = 8;
    std::uint8_t flags = 0;
    std::uint8_t lr = 255, lg = 255, lb = 255, lintensity = 0;
    std::uint16_t lreach = 0;
    std::uint16_t seed = 0;
    bool operator==(const FxEmitter&) const = default;
};

struct FxLightSpec {
    std::uint16_t id = 0;
    std::uint16_t x = 0, y = 0;
    std::uint16_t follow = 0;
    std::uint8_t r = 255, g = 255, b = 255;
    std::uint8_t intensity = 20;
    std::uint16_t reach = 0;
    std::uint16_t duration = 0;
    std::uint16_t elapsed = 0;
    std::uint8_t flags = 0;
    bool operator==(const FxLightSpec&) const = default;
};

/// An emitter's numbers kept to their bounds.
inline FxEmitter boundedFx(FxEmitter e)
{
    if (static_cast<std::uint8_t>(e.shape) > 3) {
        e.shape = FxShape::Point;
    }
    if (static_cast<std::uint8_t>(e.look) > 4) {
        e.look = FxLook::Glow;
    }
    e.z = std::min<std::uint16_t>(e.z, 1000);
    e.radius = std::min<std::uint16_t>(e.radius, 1024);
    e.length = std::min<std::uint16_t>(e.length, 2048);
    e.count = std::min<std::uint16_t>(e.count, kMaxFxCount);
    e.rate = std::min<std::uint16_t>(e.rate, kMaxFxRate);
    e.lifeMin = std::clamp<std::uint16_t>(e.lifeMin, 1, kMaxFxLife);
    e.lifeMax = std::clamp<std::uint16_t>(e.lifeMax, e.lifeMin, kMaxFxLife);
    e.speedMin = std::min<std::uint16_t>(e.speedMin, kMaxFxSpeed);
    e.speedMax = std::clamp<std::uint16_t>(e.speedMax, e.speedMin, kMaxFxSpeed);
    e.rise = std::clamp<std::int16_t>(e.rise, -kMaxFxSpeed, kMaxFxSpeed);
    e.gravity = std::clamp<std::int16_t>(e.gravity, -kMaxFxGravity, kMaxFxGravity);
    e.size0 = std::clamp<std::uint16_t>(e.size0, 1, kMaxFxSize);
    e.size1 = std::clamp<std::uint16_t>(e.size1, 1, kMaxFxSize);
    e.flags &= kFxAdditive | kFxLit;
    e.lintensity = std::min<std::uint8_t>(e.lintensity, 63);
    e.lreach = e.lreach == 0 ? 0 : std::clamp<std::uint16_t>(e.lreach, 16, kMaxFxReach);
    if (e.duration != 0) {
        e.elapsed = std::min(e.elapsed, e.duration);
    }
    return e;
}

/// A light's numbers kept to their bounds.
inline FxLightSpec boundedFx(FxLightSpec l)
{
    l.intensity = std::clamp<std::uint8_t>(l.intensity, 1, 63);
    l.reach = l.reach == 0 ? 0 : std::clamp<std::uint16_t>(l.reach, 16, kMaxFxReach);
    l.flags &= kFxFlicker | kFxFade;
    if (l.duration != 0) {
        l.elapsed = std::min(l.elapsed, l.duration);
    }
    return l;
}

inline std::vector<std::uint8_t> fxEmitterMessage(const FxEmitter& in)
{
    const FxEmitter e = boundedFx(in);
    Writer w;
    w.u16(e.id);
    w.u8(static_cast<std::uint8_t>(e.shape));
    w.u8(static_cast<std::uint8_t>(e.look));
    for (const std::uint16_t v : {e.asset, e.x, e.y, e.follow, e.z, e.radius, e.direction, e.arc, e.length, e.count, e.rate, e.duration,
                                  e.elapsed, e.lifeMin, e.lifeMax, e.speedMin, e.speedMax, static_cast<std::uint16_t>(e.rise),
                                  static_cast<std::uint16_t>(e.gravity)}) {
        w.u16(v);
    }
    for (const std::uint8_t v : {e.r0, e.g0, e.b0, e.a0, e.r1, e.g1, e.b1, e.a1}) {
        w.u8(v);
    }
    w.u16(e.size0);
    w.u16(e.size1);
    w.u8(e.flags);
    for (const std::uint8_t v : {e.lr, e.lg, e.lb, e.lintensity}) {
        w.u8(v);
    }
    w.u16(e.lreach);
    w.u16(e.seed);
    return message(kFxEmitter, w.out);
}

/// A kFxEmitter payload read, kept to its bounds; none: cut short, or id 0.
inline std::optional<FxEmitter> decodeFxEmitter(std::span<const std::uint8_t> payload)
{
    Reader r{payload};
    FxEmitter e;
    e.id = r.u16();
    e.shape = static_cast<FxShape>(r.u8());
    e.look = static_cast<FxLook>(r.u8());
    std::uint16_t* const u16s[] = {&e.asset,   &e.x,       &e.y,       &e.follow,   &e.z,        &e.radius,   &e.direction,
                                   &e.arc,     &e.length,  &e.count,   &e.rate,     &e.duration, &e.elapsed,  &e.lifeMin,
                                   &e.lifeMax, &e.speedMin, &e.speedMax};
    for (std::uint16_t* v : u16s) {
        *v = r.u16();
    }
    e.rise = static_cast<std::int16_t>(r.u16());
    e.gravity = static_cast<std::int16_t>(r.u16());
    std::uint8_t* const u8s[] = {&e.r0, &e.g0, &e.b0, &e.a0, &e.r1, &e.g1, &e.b1, &e.a1};
    for (std::uint8_t* v : u8s) {
        *v = r.u8();
    }
    e.size0 = r.u16();
    e.size1 = r.u16();
    e.flags = r.u8();
    e.lr = r.u8();
    e.lg = r.u8();
    e.lb = r.u8();
    e.lintensity = r.u8();
    e.lreach = r.u16();
    e.seed = r.u16();
    if (!r.ok || e.id == 0) {
        return std::nullopt;
    }
    return boundedFx(e);
}

inline std::vector<std::uint8_t> fxLightMessage(const FxLightSpec& in)
{
    const FxLightSpec l = boundedFx(in);
    Writer w;
    w.u16(l.id);
    w.u16(l.x);
    w.u16(l.y);
    w.u16(l.follow);
    w.u8(l.r);
    w.u8(l.g);
    w.u8(l.b);
    w.u8(l.intensity);
    w.u16(l.reach);
    w.u16(l.duration);
    w.u16(l.elapsed);
    w.u8(l.flags);
    return message(kFxLight, w.out);
}

/// A kFxLight payload read, kept to its bounds; none: cut short, or id 0.
inline std::optional<FxLightSpec> decodeFxLight(std::span<const std::uint8_t> payload)
{
    Reader r{payload};
    FxLightSpec l;
    l.id = r.u16();
    l.x = r.u16();
    l.y = r.u16();
    l.follow = r.u16();
    l.r = r.u8();
    l.g = r.u8();
    l.b = r.u8();
    l.intensity = r.u8();
    l.reach = r.u16();
    l.duration = r.u16();
    l.elapsed = r.u16();
    l.flags = r.u8();
    if (!r.ok || l.id == 0) {
        return std::nullopt;
    }
    return boundedFx(l);
}

/// kFxStop's message: emitter `id` (0: every one) makes no more; `now`: its particles gone too.
inline std::vector<std::uint8_t> fxStopMessage(std::uint16_t id, bool now)
{
    const std::uint8_t payload[3] = {static_cast<std::uint8_t>(id), static_cast<std::uint8_t>(id >> 8), now ? kFxStopNow : std::uint8_t{0}};
    return message(kFxStop, payload);
}

/// kFxLightOff's message: light `id` gone (0: every one).
inline std::vector<std::uint8_t> fxLightOffMessage(std::uint16_t id)
{
    const std::uint8_t payload[2] = {static_cast<std::uint8_t>(id), static_cast<std::uint8_t>(id >> 8)};
    return message(kFxLightOff, payload);
}

} // namespace nox::modes::script::uimsg

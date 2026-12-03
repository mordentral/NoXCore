// nox.particles, nox.light and what the server keeps of them (mod_fx.hpp).
#include "mod_fx.hpp"

#include "mod_parts.hpp"
#include "toolbox.hpp"

#include "noxcore/lobby/extended.hpp"
#include "noxcore/server/game_host.hpp"
#include "noxcore/server/world.hpp"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace nox::modes::script {

bool ModFx::reaches(const server::GameHost& host, std::uint8_t peer)
{
    return host.players().contains(peer) && !host.refused(peer) && (host.clientFeatures(peer) & lobby::ClientFeature::ModeUi) != 0 &&
           host.clientLevel(peer) >= uimsg::kFxLevel;
}

std::uint16_t ModFx::nextId(std::uint16_t& counter)
{
    const std::uint16_t id = counter++;
    if (counter == 0) {
        counter = 1;
    }
    return id;
}

void ModFx::sweep(server::GameHost* host, server::World& world)
{
    const std::uint32_t now = world.frameNow;
    std::erase_if(emitters_, [&](const Emitter& e) {
        const std::uint32_t ran = now - e.start;
        const bool spent = (e.spec.rate == 0 && ran >= e.spec.lifeMax) ||
                           (e.spec.duration != 0 && ran >= static_cast<std::uint32_t>(e.spec.duration) + e.spec.lifeMax);
        const bool thingGone = e.follow != 0 && !world.byExtent(e.follow);
        if (thingGone && !spent && host) {
            // (Its clients' copy would wait for the thing for ever: told it's done.)
            const auto m = uimsg::fxStopMessage(e.spec.id, false);
            for (const auto& [peer, p] : host->players()) {
                if (told(e.told, peer) && reaches(*host, peer)) {
                    host->sendToIdentified(peer, m);
                }
            }
        }
        return spent || thingGone;
    });
    std::erase_if(lights_, [&](const Light& l) {
        const bool spent = l.spec.duration != 0 && now - l.start >= l.spec.duration;
        const bool thingGone = l.follow != 0 && !world.byExtent(l.follow);
        if (thingGone && !spent && host) {
            const auto m = uimsg::fxLightOffMessage(l.spec.id);
            for (const auto& [peer, p] : host->players()) {
                if (told(l.told, peer) && reaches(*host, peer)) {
                    host->sendToIdentified(peer, m);
                }
            }
        }
        return spent || thingGone;
    });
}

std::optional<std::uint16_t> ModFx::addEmitter(server::GameHost* host, server::World& world, uimsg::FxEmitter spec,
                                               server::ObjectKey follow)
{
    sweep(host, world);
    if (emitters_.size() >= uimsg::kMaxFxEmitters) {
        return std::nullopt;
    }
    spec.id = nextId(nextEmitter_);
    spec.elapsed = 0;
    Emitter& e = emitters_.emplace_back(Emitter{uimsg::boundedFx(spec), world.frameNow, follow, {}});
    if (host) {
        const auto m = uimsg::fxEmitterMessage(e.spec);
        for (const auto& [peer, p] : host->players()) {
            if (reaches(*host, peer) && host->sendToIdentified(peer, m)) {
                mark(e.told, peer);
                mark(everTold_, peer);
            }
        }
    }
    return e.spec.id;
}

bool ModFx::stopEmitter(server::GameHost* host, std::uint16_t id, bool now)
{
    const auto it = std::ranges::find_if(emitters_, [&](const Emitter& e) { return e.spec.id == id; });
    if (it == emitters_.end()) {
        return false;
    }
    if (host) {
        const auto m = uimsg::fxStopMessage(id, now);
        for (const auto& [peer, p] : host->players()) {
            if (told(it->told, peer) && reaches(*host, peer)) {
                host->sendToIdentified(peer, m);
            }
        }
    }
    emitters_.erase(it);
    return true;
}

std::optional<std::uint16_t> ModFx::addLight(server::GameHost* host, server::World& world, uimsg::FxLightSpec spec,
                                             server::ObjectKey follow)
{
    sweep(host, world);
    if (lights_.size() >= uimsg::kMaxFxLights) {
        return std::nullopt;
    }
    spec.id = nextId(nextLight_);
    spec.elapsed = 0;
    Light& l = lights_.emplace_back(Light{uimsg::boundedFx(spec), world.frameNow, follow, {}});
    if (host) {
        const auto m = uimsg::fxLightMessage(l.spec);
        for (const auto& [peer, p] : host->players()) {
            if (reaches(*host, peer) && host->sendToIdentified(peer, m)) {
                mark(l.told, peer);
                mark(everTold_, peer);
            }
        }
    }
    return l.spec.id;
}

bool ModFx::removeLight(server::GameHost* host, std::uint16_t id)
{
    const auto it = std::ranges::find_if(lights_, [&](const Light& l) { return l.spec.id == id; });
    if (it == lights_.end()) {
        return false;
    }
    if (host) {
        const auto m = uimsg::fxLightOffMessage(id);
        for (const auto& [peer, p] : host->players()) {
            if (told(it->told, peer) && reaches(*host, peer)) {
                host->sendToIdentified(peer, m);
            }
        }
    }
    lights_.erase(it);
    return true;
}

void ModFx::clear(server::GameHost* host)
{
    if (host) {
        const auto stop = uimsg::fxStopMessage(0, true);
        const auto off = uimsg::fxLightOffMessage(0);
        for (const auto& [peer, p] : host->players()) {
            if (told(everTold_, peer) && reaches(*host, peer)) {
                host->sendToIdentified(peer, stop);
                host->sendToIdentified(peer, off);
            }
        }
    }
    emitters_.clear();
    lights_.clear();
    everTold_ = {};
    dirty_ = false;
}

void ModFx::ready(std::uint8_t peer)
{
    (void)peer; // (whoever hasn't been told is, at the flush)
    if (!emitters_.empty() || !lights_.empty()) {
        dirty_ = true;
    }
}

void ModFx::left(std::uint8_t peer)
{
    const auto forget = [peer](Told& t) { t[peer >> 6] &= ~(std::uint64_t{1} << (peer & 63)); };
    for (Emitter& e : emitters_) {
        forget(e.told);
    }
    for (Light& l : lights_) {
        forget(l.told);
    }
    forget(everTold_);
}

void ModFx::flush(server::GameHost& host)
{
    if (!dirty_) {
        return;
    }
    dirty_ = false;
    server::World& world = host.server().world();
    sweep(&host, world);
    for (const auto& [peer, p] : host.players()) {
        if (!reaches(host, peer)) {
            continue;
        }
        for (Emitter& e : emitters_) {
            if (told(e.told, peer)) {
                continue;
            }
            uimsg::FxEmitter spec = e.spec;
            spec.elapsed = static_cast<std::uint16_t>(std::min<std::uint32_t>(world.frameNow - e.start, 0xFFFF));
            if (host.sendToIdentified(peer, uimsg::fxEmitterMessage(spec))) {
                mark(e.told, peer);
                mark(everTold_, peer);
            } else {
                dirty_ = true; // (next frame)
            }
        }
        for (Light& l : lights_) {
            if (told(l.told, peer)) {
                continue;
            }
            uimsg::FxLightSpec spec = l.spec;
            spec.elapsed = static_cast<std::uint16_t>(std::min<std::uint32_t>(world.frameNow - l.start, 0xFFFF));
            if (host.sendToIdentified(peer, uimsg::fxLightMessage(spec))) {
                mark(l.told, peer);
                mark(everTold_, peer);
            } else {
                dirty_ = true;
            }
        }
    }
}

void ModFx::reset(server::GameHost* host)
{
    clear(host);
    *this = ModFx{};
}

namespace {

/// A number field of the table at `t` (absent: `fallback`); an error unless a number in [lo, hi].
double numberField(lua_State* L, const char* fn, int t, const char* key, double fallback, double lo, double hi, const char* what)
{
    lua_rawgetfield(L, t, key);
    double v = fallback;
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TNUMBER) {
            luaL_error(L, "%s: %s", fn, what);
        }
        v = lua_tonumber(L, -1);
        if (!(v >= lo && v <= hi)) { // (NaN too)
            luaL_error(L, "%s: %s", fn, what);
        }
    }
    lua_pop(L, 1);
    return v;
}

/// A field that is a number or a {min, max} pair (absent: fallback for both), each in [lo, hi].
std::pair<double, double> rangeField(lua_State* L, const char* fn, int t, const char* key, double fallback, double lo, double hi,
                                     const char* what)
{
    lua_rawgetfield(L, t, key);
    std::pair<double, double> v{fallback, fallback};
    if (lua_type(L, -1) == LUA_TNUMBER) {
        v.first = v.second = lua_tonumber(L, -1);
    } else if (lua_istable(L, -1)) {
        lua_rawgeti(L, -1, 1);
        lua_rawgeti(L, -2, 2);
        if (lua_type(L, -2) != LUA_TNUMBER || lua_type(L, -1) != LUA_TNUMBER) {
            luaL_error(L, "%s: %s", fn, what);
        }
        v = {lua_tonumber(L, -2), lua_tonumber(L, -1)};
        lua_pop(L, 2);
    } else if (!lua_isnil(L, -1)) {
        luaL_error(L, "%s: %s", fn, what);
    }
    lua_pop(L, 1);
    if (!(v.first >= lo && v.first <= hi && v.second >= lo && v.second <= hi)) {
        luaL_error(L, "%s: %s", fn, what);
    }
    if (v.second < v.first) {
        std::swap(v.first, v.second);
    }
    return v;
}

/// A colour field {r, g, b [, a]} (0-255 each) into r, g, b (and a); absent: false, left as they were.
bool colourField(lua_State* L, const char* fn, int t, const char* key, std::uint8_t* rgba, int parts)
{
    lua_rawgetfield(L, t, key);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        return false;
    }
    if (!lua_istable(L, -1)) {
        luaL_error(L, "%s: %s is {r, g, b [, a]}, each 0-255", fn, key);
    }
    for (int i = 0; i < parts; ++i) {
        lua_rawgeti(L, -1, i + 1);
        if (lua_type(L, -1) == LUA_TNUMBER) {
            const double v = lua_tonumber(L, -1);
            if (!(v >= 0 && v <= 255)) {
                luaL_error(L, "%s: %s is {r, g, b [, a]}, each 0-255", fn, key);
            }
            rgba[i] = static_cast<std::uint8_t>(v + 0.5);
        } else if (!lua_isnil(L, -1) || i < 3) {
            luaL_error(L, "%s: %s is {r, g, b [, a]}, each 0-255", fn, key);
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return true;
}

bool boolField(lua_State* L, int t, const char* key)
{
    lua_rawgetfield(L, t, key);
    const bool v = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    return v;
}

/// Degrees (clockwise on the screen, 0 east) as 1/65536 of a turn.
std::uint16_t turnOf(double degrees)
{
    double d = std::fmod(degrees, 360.0);
    if (d < 0) {
        d += 360.0;
    }
    return static_cast<std::uint16_t>(static_cast<std::uint32_t>(d / 360.0 * 65536.0 + 0.5) & 0xFFFF);
}

std::uint16_t framesOf(double seconds)
{
    return static_cast<std::uint16_t>(std::clamp(seconds * 30.0 + 0.5, 0.0, 65535.0));
}

/// Where an effect goes: (x, y) at `idx` and idx + 1, or a thing's id at `idx` alone (it rides on
/// it): its point now, its net code, its key.
struct Place {
    float x = 0, y = 0;
    std::uint16_t netCode = 0;
    server::ObjectKey follow = 0;
};
Place placeArgs(lua_State* L, int idx)
{
    Place p;
    if (lua_isnoneornil(L, idx + 1)) {
        const server::ServerObject& o = toolbox::objectArg(L, idx);
        p.x = o.x;
        p.y = o.y;
        p.netCode = server::netCodeOf(o);
        p.follow = o.extent;
        return p;
    }
    p.x = toolbox::coordArg(L, idx);
    p.y = toolbox::coordArg(L, idx + 1);
    return p;
}

std::uint16_t coord16(float v)
{
    return static_cast<std::uint16_t>(std::clamp(v, 0.0f, 65535.0f));
}

int noxParticles(lua_State* L)
{
    // nox.particles(spec, x, y) or nox.particles(spec, thing) -> id | nil: a particle emitter the
    // level 17 NoX Core clients run (fx_proto.hpp); nil past kMaxFxEmitters a map. Its spec:
    // shape ("point", "ring", "cone", "line"), radius, direction (degrees, 0 east, clockwise on the
    // screen), arc (degrees: their spread round it; 360 all round, a cone's 30 by default), length
    // (a line's), count (at once), rate (a second), duration (s; 0 till stopped), life (s, or
    // {min, max}), speed (world units a second, or {min, max}), rise, gravity, z, colour, endColour
    // ({r, g, b [, a]}), size, endSize (world units), look ("glow", "dot", "puff", "line"), image (a
    // mod picture's name: drawn as it), additive, light ({colour, intensity 1-63, reach}).
    constexpr const char* fn = "nox.particles";
    luaL_checktype(L, 1, LUA_TTABLE);
    uimsg::FxEmitter e;
    lua_rawgetfield(L, 1, "shape");
    const std::string_view shape = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : (lua_isnil(L, -1) ? "point" : "");
    if (shape == "point") {
        e.shape = uimsg::FxShape::Point;
    } else if (shape == "ring") {
        e.shape = uimsg::FxShape::Ring;
    } else if (shape == "cone") {
        e.shape = uimsg::FxShape::Cone;
    } else if (shape == "line") {
        e.shape = uimsg::FxShape::Line;
    } else {
        luaL_error(L, "%s: shape is \"point\", \"ring\", \"cone\" or \"line\"", fn);
    }
    lua_pop(L, 1);
    lua_rawgetfield(L, 1, "look");
    const std::string_view look = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : (lua_isnil(L, -1) ? "glow" : "");
    if (look == "glow") {
        e.look = uimsg::FxLook::Glow;
    } else if (look == "dot") {
        e.look = uimsg::FxLook::Dot;
    } else if (look == "puff") {
        e.look = uimsg::FxLook::Puff;
    } else if (look == "line") {
        e.look = uimsg::FxLook::Line;
    } else {
        luaL_error(L, "%s: look is \"glow\", \"dot\", \"puff\" or \"line\" (or image = a picture's name)", fn);
    }
    lua_pop(L, 1);
    lua_rawgetfield(L, 1, "image");
    if (!lua_isnil(L, -1)) {
        size_t n = 0;
        const char* name = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &n) : nullptr;
        const std::optional<std::uint16_t> index = name ? toolbox::imageAsset(L, std::string_view(name, n)) : std::nullopt;
        if (!index) {
            luaL_error(L, "%s: image is the name of one of the mod's pictures (assets\\, a UI of API 2 or above)", fn);
        }
        e.look = uimsg::FxLook::Image;
        e.asset = *index;
    }
    lua_pop(L, 1);
    e.radius = static_cast<std::uint16_t>(numberField(L, fn, 1, "radius", 0, 0, 1024, "radius is 0-1024 world units"));
    e.direction = turnOf(numberField(L, fn, 1, "direction", 0, -1e6, 1e6, "direction is a number of degrees"));
    const double arc = numberField(L, fn, 1, "arc", e.shape == uimsg::FxShape::Cone ? 30 : 360, 0, 360, "arc is 0-360 degrees");
    e.arc = arc >= 360 ? uimsg::kFxAllRound : static_cast<std::uint16_t>(arc / 360.0 * 65536.0 + 0.5);
    e.length = static_cast<std::uint16_t>(numberField(L, fn, 1, "length", 0, 0, 2048, "length is 0-2048 world units"));
    e.count = static_cast<std::uint16_t>(numberField(L, fn, 1, "count", 0, 0, uimsg::kMaxFxCount, "count is 0-256"));
    e.rate = static_cast<std::uint16_t>(numberField(L, fn, 1, "rate", 0, 0, uimsg::kMaxFxRate, "rate is 0-512 a second"));
    if (e.count == 0 && e.rate == 0) {
        luaL_error(L, "%s: give a count (made at once) or a rate (made a second)", fn);
    }
    e.duration = framesOf(numberField(L, fn, 1, "duration", 0, 0, 2000, "duration is 0-2000 seconds (0: till stopped)"));
    const auto life = rangeField(L, fn, 1, "life", 1, 1.0 / 30, uimsg::kMaxFxLife / 30.0, "life is 1/30-20 seconds, or {min, max}");
    e.lifeMin = std::max<std::uint16_t>(1, framesOf(life.first));
    e.lifeMax = std::max<std::uint16_t>(e.lifeMin, framesOf(life.second));
    const auto speed = rangeField(L, fn, 1, "speed", 0, 0, uimsg::kMaxFxSpeed, "speed is 0-2000 world units a second, or {min, max}");
    e.speedMin = static_cast<std::uint16_t>(speed.first + 0.5);
    e.speedMax = static_cast<std::uint16_t>(speed.second + 0.5);
    e.rise = static_cast<std::int16_t>(std::lround(numberField(L, fn, 1, "rise", 0, -uimsg::kMaxFxSpeed, uimsg::kMaxFxSpeed, "rise is -2000-2000")));
    e.gravity = static_cast<std::int16_t>(
        std::lround(numberField(L, fn, 1, "gravity", 0, -uimsg::kMaxFxGravity, uimsg::kMaxFxGravity, "gravity is -4000-4000")));
    e.z = static_cast<std::uint16_t>(numberField(L, fn, 1, "z", 0, 0, 1000, "z is 0-1000 world units"));
    std::uint8_t c0[4] = {255, 255, 255, 255};
    colourField(L, fn, 1, "colour", c0, 4);
    std::uint8_t c1[4] = {c0[0], c0[1], c0[2], 0};
    colourField(L, fn, 1, "endColour", c1, 4);
    e.r0 = c0[0], e.g0 = c0[1], e.b0 = c0[2], e.a0 = c0[3];
    e.r1 = c1[0], e.g1 = c1[1], e.b1 = c1[2], e.a1 = c1[3];
    const double size = numberField(L, fn, 1, "size", 8, 1, uimsg::kMaxFxSize, "size is 1-512 world units");
    e.size0 = static_cast<std::uint16_t>(size + 0.5);
    e.size1 = static_cast<std::uint16_t>(numberField(L, fn, 1, "endSize", size, 1, uimsg::kMaxFxSize, "endSize is 1-512 world units") + 0.5);
    if (boolField(L, 1, "additive")) {
        e.flags |= uimsg::kFxAdditive;
    }
    lua_rawgetfield(L, 1, "light");
    if (lua_istable(L, -1)) {
        const int t = lua_gettop(L);
        std::uint8_t lc[4] = {255, 255, 255, 255};
        colourField(L, fn, t, "colour", lc, 3);
        e.lr = lc[0], e.lg = lc[1], e.lb = lc[2];
        e.lintensity = static_cast<std::uint8_t>(numberField(L, fn, t, "intensity", 20, 1, 63, "light.intensity is 1-63"));
        e.lreach = static_cast<std::uint16_t>(numberField(L, fn, t, "reach", 0, 0, uimsg::kMaxFxReach, "light.reach is 16-1024 world units"));
        e.flags |= uimsg::kFxLit;
    } else if (!lua_isnil(L, -1)) {
        luaL_error(L, "%s: light is {colour, intensity, reach}", fn);
    }
    lua_pop(L, 1);
    const Place at = placeArgs(L, 2);
    e.x = coord16(at.x);
    e.y = coord16(at.y);
    e.follow = at.netCode;
    e.seed = static_cast<std::uint16_t>(toolbox::worldOf(L).frameNow * 2654435761u >> 16);
    const auto id = toolbox::partsOf(L).fx.addEmitter(toolbox::hostOf(L), toolbox::worldOf(L), e, at.follow);
    id ? lua_pushnumber(L, *id) : lua_pushnil(L);
    return 1;
}

int noxStopParticles(lua_State* L)
{
    // nox.stopParticles(id [, now]): that emitter makes no more (now: its particles gone too);
    // nothing for one not there (or ended).
    const double id = luaL_checknumber(L, 1);
    luaL_argcheck(L, id >= 1 && id <= 65535 && id == std::floor(id), 1, "an emitter's id");
    toolbox::partsOf(L).fx.stopEmitter(toolbox::hostOf(L), static_cast<std::uint16_t>(id), lua_toboolean(L, 2) != 0);
    return 0;
}

int noxLight(lua_State* L)
{
    // nox.light(spec, x, y) or nox.light(spec, thing) -> id | nil: a light the level 17 NoX Core
    // clients add to their own (the game's light, worked out as its lights are); nil past
    // kMaxFxLights a map. Its spec: colour {r, g, b}, intensity (1-63, 20), reach (16-1024 world
    // units: how far it lights; none: as far as its intensity takes it), duration (s; 0 till taken
    // off), flicker, fade (out over its last second).
    constexpr const char* fn = "nox.light";
    luaL_checktype(L, 1, LUA_TTABLE);
    uimsg::FxLightSpec l;
    std::uint8_t c[4] = {255, 255, 255, 255};
    colourField(L, fn, 1, "colour", c, 3);
    l.r = c[0], l.g = c[1], l.b = c[2];
    l.intensity = static_cast<std::uint8_t>(numberField(L, fn, 1, "intensity", 20, 1, 63, "intensity is 1-63"));
    const double reach = numberField(L, fn, 1, "reach", 0, 0, uimsg::kMaxFxReach, "reach is 16-1024 world units");
    l.reach = static_cast<std::uint16_t>(reach + 0.5);
    l.duration = framesOf(numberField(L, fn, 1, "duration", 0, 0, 2000, "duration is 0-2000 seconds (0: till taken off)"));
    if (boolField(L, 1, "flicker")) {
        l.flags |= uimsg::kFxFlicker;
    }
    if (boolField(L, 1, "fade")) {
        l.flags |= uimsg::kFxFade;
    }
    const Place at = placeArgs(L, 2);
    l.x = coord16(at.x);
    l.y = coord16(at.y);
    l.follow = at.netCode;
    const auto id = toolbox::partsOf(L).fx.addLight(toolbox::hostOf(L), toolbox::worldOf(L), l, at.follow);
    id ? lua_pushnumber(L, *id) : lua_pushnil(L);
    return 1;
}

int noxRemoveLight(lua_State* L)
{
    // nox.removeLight(id): that light gone (nothing for one not there).
    const double id = luaL_checknumber(L, 1);
    luaL_argcheck(L, id >= 1 && id <= 65535 && id == std::floor(id), 1, "a light's id");
    toolbox::partsOf(L).fx.removeLight(toolbox::hostOf(L), static_cast<std::uint16_t>(id));
    return 0;
}

int noxClearEffects(lua_State* L)
{
    // nox.clearEffects(): every emitter (its particles too) and light of the map gone.
    toolbox::partsOf(L).fx.clear(toolbox::hostOf(L));
    return 0;
}

} // namespace

void addFxToolbox(lua_State* L)
{
    static constexpr std::pair<const char*, lua_CFunction> kFns[] = {
        {"particles", noxParticles}, {"stopParticles", noxStopParticles}, {"light", noxLight},
        {"removeLight", noxRemoveLight}, {"clearEffects", noxClearEffects},
    };
    for (const auto& [name, f] : kFns) {
        lua_pushcfunction(L, f, name);
        lua_setfield(L, -2, name);
    }
}

} // namespace nox::modes::script

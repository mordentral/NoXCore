// A script mode's abilities and their toolbox (mod_abilities.hpp).
#include "mod_abilities.hpp"

#include "mod_parts.hpp"
#include "toolbox.hpp"

#include "noxcore/lobby/extended.hpp"
#include "noxcore/server/game_host.hpp"
#include "noxcore/server/world.hpp"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace nox::modes::script {

bool ModAbilities::reaches(const server::GameHost& host, std::uint8_t peer)
{
    return host.players().contains(peer) && !host.refused(peer) && (host.clientFeatures(peer) & lobby::ClientFeature::ModeUi) != 0 &&
           host.clientLevel(peer) >= uimsg::kAbilityLevel;
}

bool ModAbilities::define(Def d)
{
    if (const int i = defIndex(d.id); i >= 0) {
        defs_[static_cast<std::size_t>(i)] = std::move(d);
        for (auto& [peer, p] : players_) {
            for (std::size_t s = 0; s < p.slots.size(); ++s) {
                if (p.slots[s].def == i) {
                    p.changed |= 1u << s;
                }
            }
        }
        return true;
    }
    if (defs_.size() >= kMaxDefs) {
        return false;
    }
    defs_.push_back(std::move(d));
    return true;
}

int ModAbilities::defIndex(std::string_view id) const
{
    for (std::size_t i = 0; i < defs_.size(); ++i) {
        if (defs_[i].id == id) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

ModAbilities::Player* ModAbilities::player(std::uint8_t peer)
{
    const auto it = players_.find(peer);
    return it == players_.end() ? nullptr : &it->second;
}

ModAbilities::Slot* ModAbilities::slotOf(std::uint8_t peer, int def)
{
    Player* p = player(peer);
    if (!p) {
        return nullptr;
    }
    for (Slot& s : p->slots) {
        if (s.def == def) {
            return &s;
        }
    }
    return nullptr;
}

std::optional<int> ModAbilities::grant(std::uint8_t peer, int def, std::size_t most, std::uint8_t barSet, std::uint8_t barSlot)
{
    Player& p = players_[peer];
    for (std::size_t i = 0; i < p.slots.size(); ++i) {
        if (p.slots[i].def == def) {
            return static_cast<int>(i);
        }
    }
    most = std::min(most, p.slots.size());
    for (std::size_t i = 0; i < most; ++i) {
        if (p.slots[i].def < 0) {
            p.slots[i] = {def, 0, barSet, barSlot};
            p.changed |= 1u << i;
            return static_cast<int>(i);
        }
    }
    return std::nullopt;
}

bool ModAbilities::revoke(std::uint8_t peer, int def)
{
    Player* p = player(peer);
    if (!p) {
        return false;
    }
    for (std::size_t i = 0; i < p->slots.size(); ++i) {
        if (p->slots[i].def == def) {
            p->slots[i] = {};
            if (p->holding == static_cast<int>(i)) {
                p->holding = -1;
            }
            p->changed |= 1u << i;
            return true;
        }
    }
    return false;
}

std::optional<ModAbilities::Asked> ModAbilities::heard(std::uint8_t peer, const uimsg::AbilityUse& use, std::uint32_t frame)
{
    Player* p = player(peer);
    if (!p || use.slot >= uimsg::kAbilitySlots) {
        return std::nullopt;
    }
    return heardSlot(*p, use.slot, use.release, frame);
}

std::optional<ModAbilities::Asked> ModAbilities::heard(std::uint8_t peer, const uimsg::AbilityUseId& use, std::uint32_t frame)
{
    Player* p = player(peer);
    if (!p) {
        return std::nullopt;
    }
    const int def = defIndex(use.id);
    for (std::size_t i = 0; def >= 0 && i < p->slots.size(); ++i) {
        if (p->slots[i].def == def) {
            return heardSlot(*p, i, use.release, frame);
        }
    }
    (void)rated(*p, frame); // (an id not granted counts towards the rate too)
    return std::nullopt;
}

bool ModAbilities::rated(Player& p, std::uint32_t frame)
{
    // (kUsesPerSecond a second at most: a modified client can't hold the server's thread with them.)
    if (frame - p.usesFrom >= 30) {
        p.usesFrom = frame;
        p.uses = 0;
    }
    return ++p.uses <= kUsesPerSecond;
}

std::optional<ModAbilities::Asked> ModAbilities::heardSlot(Player& p, std::size_t slot, bool release, std::uint32_t frame)
{
    if (!rated(p, frame)) {
        return std::nullopt;
    }
    const Slot& s = p.slots[slot];
    if (s.def < 0) {
        return std::nullopt;
    }
    const int at = static_cast<int>(slot);
    if (release) {
        if (p.holding != at) {
            return std::nullopt; // (nothing of it held: a press refused, or ended already)
        }
        return Asked{at, s.def, true};
    }
    if (s.left > 0 || p.holding >= 0) {
        return std::nullopt; // (its cooldown runs; or one's held)
    }
    return Asked{at, s.def, false};
}

void ModAbilities::setOwn(std::uint8_t peer, bool own)
{
    Player& p = players_[peer];
    if (p.own != own) {
        p.own = own;
        p.ownChanged = true;
    }
}

void ModAbilities::pressed(std::uint8_t peer, int slot)
{
    Player* p = player(peer);
    if (!p) {
        return;
    }
    Slot& s = p->slots[static_cast<std::size_t>(slot)];
    const Def& d = def(s.def);
    s.left = d.cooldown;
    if (d.target == uimsg::AbilityTarget::Hold) {
        p->holding = slot;
        p->holdLeft = d.hold;
    }
    p->changed |= 1u << slot;
}

void ModAbilities::letGo(std::uint8_t peer)
{
    if (Player* p = player(peer)) {
        p->holding = -1;
    }
}

std::vector<std::pair<std::uint8_t, int>> ModAbilities::step(const std::function<bool(std::uint8_t peer)>& inPlay)
{
    std::vector<std::pair<std::uint8_t, int>> ended;
    for (auto& [peer, p] : players_) {
        for (Slot& s : p.slots) {
            if (s.left > 0) {
                --s.left; // (the client counts its own down from what it was sent)
            }
        }
        if (p.holding >= 0 && (--p.holdLeft <= 0 || !inPlay(peer))) {
            ended.emplace_back(peer, p.slots[static_cast<std::size_t>(p.holding)].def);
            p.holding = -1;
        }
    }
    return ended;
}

void ModAbilities::flush(server::GameHost& host, std::string_view modeId)
{
    server::World& world = host.server().world();
    for (auto& [peer, p] : players_) {
        if (p.changed == 0 && !p.ownChanged) {
            continue;
        }
        const std::uint32_t changed = std::exchange(p.changed, 0);
        const bool ownChanged = std::exchange(p.ownChanged, false);
        if (!reaches(host, peer)) {
            continue;
        }
        const std::uint32_t to = host.players().at(peer).extent;
        const auto entry = [&](std::size_t i) {
            const Slot& s = p.slots[i];
            const Def& d = def(s.def);
            return uimsg::AbilitySlot{static_cast<std::uint8_t>(i), d.target, static_cast<std::uint16_t>(d.cooldown),
                                      static_cast<std::uint16_t>(std::clamp(s.left, 0, 0xFFFF)), d.id, d.title, d.icon};
        };
        // (In order with the frame's other messages to it.)
        if (host.clientLevel(peer) >= uimsg::kModAbilityLevel) {
            if ((ownChanged || !p.told) && !modeId.empty()) {
                // (Before its first slot: what the client keeps them by, and whether it does.)
                world.broadcasts().push_back({uimsg::modCharacterMessage({p.own, std::string(modeId)}), true, to});
                p.told = true;
            }
            for (std::size_t i = 0; i < p.slots.size(); ++i) {
                if (!(changed & (1u << i))) {
                    continue;
                }
                const Slot& s = p.slots[i];
                world.broadcasts().push_back({s.def < 0 ? uimsg::abilityGoneMessage(static_cast<std::uint8_t>(i))
                                                        : uimsg::abilitySetMessage({entry(i), s.barSet, s.barSlot}),
                                              true, to});
            }
            continue;
        }
        if (!(changed & ((1u << uimsg::kAbilitySlots) - 1))) {
            continue; // (an older client's strip: only its first four)
        }
        std::vector<uimsg::AbilitySlot> bar;
        for (std::size_t i = 0; i < uimsg::kAbilitySlots; ++i) {
            if (p.slots[i].def >= 0) {
                bar.push_back(entry(i));
            }
        }
        world.broadcasts().push_back({uimsg::abilityBarMessage(bar), true, to});
    }
}

namespace {

int stockAbility(lua_State* L, int idx);

/// The peer of the player whose unit is at `idx` (not a held-out one); an error for anything else.
std::uint8_t peerArg(lua_State* L, int idx)
{
    const server::ServerObject& u = toolbox::playerUnitArg(L, idx);
    if (const auto peer = toolbox::peerOfUnit(L, u.extent)) {
        return *peer;
    }
    luaL_argerror(L, idx, "a player in the game");
    return 0;
}

int defArg(lua_State* L, int idx)
{
    size_t len = 0;
    const char* s = luaL_checklstring(L, idx, &len);
    const int i = toolbox::partsOf(L).abilities.defIndex(std::string_view(s, len));
    luaL_argcheck(L, i >= 0, idx, "no ability of that id (nox.defineAbility first)");
    return i;
}

std::string textField(lua_State* L, int t, const char* key, std::string fallback)
{
    lua_rawgetfield(L, t, key);
    if (!lua_isnil(L, -1)) {
        size_t len = 0;
        const char* s = lua_tolstring(L, -1, &len);
        luaL_argcheck(L, s && len <= uimsg::kMaxAbilityText, 2, (std::string(key) + ": text of 64 bytes at most").c_str());
        fallback.assign(s, len);
    }
    lua_pop(L, 1);
    return fallback;
}

int framesField(lua_State* L, int t, const char* key, int fallback, int most)
{
    lua_rawgetfield(L, t, key);
    if (!lua_isnil(L, -1)) {
        const double v = lua_tonumber(L, -1);
        luaL_argcheck(L, lua_isnumber(L, -1) && v >= 0 && v <= most && v == std::floor(v), 2,
                      (std::string(key) + ": whole frames 0-" + std::to_string(most)).c_str());
        fallback = static_cast<int>(v);
    }
    lua_pop(L, 1);
    return fallback;
}

int noxDefineAbility(lua_State* L)
{
    // nox.defineAbility(id, { title, icon, cooldown = frames, target = "point" | "none" | "hold",
    // hold = frames }): an ability the mode can grant (its strip button), or that one changed.
    size_t len = 0;
    const char* id = luaL_checklstring(L, 1, &len);
    luaL_argcheck(L, len >= 1 && len <= uimsg::kMaxAbilityText, 1, "an id of 1-64 bytes");
    luaL_argcheck(L, stockAbility(L, 1) == 0, 1, "a stock ability's name (nox.abilityCooldown's for the warrior's own)");
    luaL_checktype(L, 2, LUA_TTABLE);
    ModAbilities::Def d;
    d.id.assign(id, len);
    d.title = textField(L, 2, "title", d.id);
    d.icon = textField(L, 2, "icon", "");
    d.cooldown = framesField(L, 2, "cooldown", 0, ModAbilities::kMaxCooldown);
    d.hold = std::max(1, framesField(L, 2, "hold", 60, ModAbilities::kMaxHold));
    const std::string target = textField(L, 2, "target", "point");
    luaL_argcheck(L, target == "point" || target == "none" || target == "hold", 2, "target: \"point\", \"none\" or \"hold\"");
    d.target = target == "none" ? uimsg::AbilityTarget::None : target == "hold" ? uimsg::AbilityTarget::Hold : uimsg::AbilityTarget::Point;
    if (!toolbox::partsOf(L).abilities.define(std::move(d))) {
        luaL_error(L, "nox.defineAbility: %d abilities at most", static_cast<int>(ModAbilities::kMaxDefs));
    }
    return 0;
}

/// A bar place's number at `idx` (1-5) less one; nil: kNoBarPlace.
std::uint8_t barPlaceArg(lua_State* L, int idx, const char* what)
{
    if (lua_isnoneornil(L, idx)) {
        return uimsg::kNoBarPlace;
    }
    const double v = luaL_checknumber(L, idx);
    luaL_argcheck(L, v >= 1 && v <= 5 && v == std::floor(v), idx, what);
    return static_cast<std::uint8_t>(v - 1);
}

int noxGrantAbility(lua_State* L)
{
    // nox.grantAbility(unit, id [, set [, slot]]) -> its place (1-4 the strip's buttons; on a client
    // of client level 18 5-24 too, in its book's mod tab and on its bars); nil when they're full,
    // or the player's client can't show a strip (stock, older than client level 8, no ModeUi:
    // nothing granted). `set`, `slot` (1-5): where the mode puts it on the quickbar (level 18: when
    // the client has no slot holding it; `slot` nil: the set's first empty).
    const std::uint8_t peer = peerArg(L, 1);
    const int def = defArg(L, 2);
    const std::uint8_t barSet = barPlaceArg(L, 3, "a spell set 1-5");
    const std::uint8_t barSlot = barPlaceArg(L, 4, "a slot 1-5");
    luaL_argcheck(L, barSlot == uimsg::kNoBarPlace || barSet != uimsg::kNoBarPlace, 4, "a slot needs its set");
    const server::GameHost* host = toolbox::hostOf(L);
    if (!host || !ModAbilities::reaches(*host, peer)) {
        lua_pushnil(L);
        return 1;
    }
    const std::size_t most = host->clientLevel(peer) >= uimsg::kModAbilityLevel ? uimsg::kMaxGranted : uimsg::kAbilitySlots;
    if (const auto slot = toolbox::partsOf(L).abilities.grant(peer, def, most, barSet, barSlot)) {
        lua_pushnumber(L, *slot + 1);
    } else {
        lua_pushnil(L);
    }
    return 1;
}

int noxRevokeAbility(lua_State* L)
{
    // nox.revokeAbility(unit, id) -> whether it had it (a held use of it ends with no word).
    const std::uint8_t peer = peerArg(L, 1);
    const int def = defArg(L, 2);
    lua_pushboolean(L, toolbox::partsOf(L).abilities.revoke(peer, def));
    return 1;
}

/// A warrior's stock ability by its name (onAbility's): 1-5; 0: not one.
int stockAbility(lua_State* L, int idx)
{
    static constexpr std::string_view kNames[6] = {"", "BerserkerCharge", "WarCry", "Harpoon", "TreadLightly", "EyeOfTheWolf"};
    size_t len = 0;
    const char* s = lua_tolstring(L, idx, &len);
    if (!s) {
        return 0;
    }
    for (int i = 1; i < 6; ++i) {
        if (kNames[i] == std::string_view(s, len)) {
            return i;
        }
    }
    return 0;
}

/// The warrior's unit at `idx` (a player who uses abilities: a warrior, or a multiclass one).
server::ServerObject& warriorArg(lua_State* L, int idx)
{
    server::ServerObject& u = toolbox::playerUnitArg(L, idx);
    luaL_argcheck(L, u.player && u.player->usesAbilities(), idx, "a warrior (a player who uses abilities)");
    return u;
}

int noxAbilityCooldown(lua_State* L)
{
    // nox.abilityCooldown(unit, id) -> frames till it can be used again (0: ready, or not granted);
    // a stock ability by its name ("BerserkerCharge", "WarCry", "Harpoon", "TreadLightly",
    // "EyeOfTheWolf") is the warrior's own cool-down.
    if (const int stock = stockAbility(L, 2)) {
        const server::ServerObject& u = warriorArg(L, 1);
        lua_pushnumber(L, u.player->abilityCooldown[static_cast<std::size_t>(stock)]);
        return 1;
    }
    const std::uint8_t peer = peerArg(L, 1);
    const int def = defArg(L, 2);
    const ModAbilities::Slot* s = toolbox::partsOf(L).abilities.slotOf(peer, def);
    lua_pushnumber(L, s ? s->left : 0);
    return 1;
}

int noxSetAbilityCooldown(lua_State* L)
{
    // nox.setAbilityCooldown(unit, id, frames): its cooldown now (0: ready); whether it's granted.
    // A stock ability's (by its name): the warrior's own cool-down, its client told as the game
    // tells it (MSG_REPORT_ABILITY_STATE: ready at 0, else not ready; the bar's shading runs the
    // game's own delay from then); its records under way left alone.
    toolbox::refuseInsideAsked(L, "nox.setAbilityCooldown");
    const double frames = luaL_checknumber(L, 3);
    luaL_argcheck(L, frames >= 0 && frames <= ModAbilities::kMaxCooldown && frames == std::floor(frames), 3, "whole frames 0-18000");
    if (const int stock = stockAbility(L, 2)) {
        server::ServerObject& u = warriorArg(L, 1);
        u.player->abilityCooldown[static_cast<std::size_t>(stock)] = static_cast<int>(frames);
        toolbox::worldOf(L).broadcasts().push_back(
            {{0xCE, static_cast<std::uint8_t>(stock), static_cast<std::uint8_t>(frames == 0 ? 1 : 0)}, true, u.extent});
        lua_pushboolean(L, true);
        return 1;
    }
    const std::uint8_t peer = peerArg(L, 1);
    const int def = defArg(L, 2);
    ModAbilities& a = toolbox::partsOf(L).abilities;
    ModAbilities::Slot* s = a.slotOf(peer, def);
    if (s) {
        s->left = static_cast<int>(frames);
        ModAbilities::Player* p = a.player(peer);
        p->changed |= 1u << static_cast<std::size_t>(s - p->slots.data());
    }
    lua_pushboolean(L, s != nullptr);
    return 1;
}

int noxModCharacter(lua_State* L)
{
    // nox.modCharacter(unit, own) -> whether its client is told: the player's character is the
    // mod's own (one the mod keeps for itself, such as a run's hero): its client keeps the places
    // of the mod's abilities on its bars between games. False: a client below client level 18
    // (or a stock one), which keeps none.
    const std::uint8_t peer = peerArg(L, 1);
    luaL_checktype(L, 2, LUA_TBOOLEAN);
    const server::GameHost* host = toolbox::hostOf(L);
    if (!host || !ModAbilities::reaches(*host, peer) || host->clientLevel(peer) < uimsg::kModAbilityLevel) {
        lua_pushboolean(L, false);
        return 1;
    }
    toolbox::partsOf(L).abilities.setOwn(peer, lua_toboolean(L, 2) != 0);
    lua_pushboolean(L, true);
    return 1;
}

} // namespace

void addAbilityToolbox(lua_State* L)
{
    static constexpr std::pair<const char*, lua_CFunction> kFns[] = {
        {"defineAbility", noxDefineAbility}, {"grantAbility", noxGrantAbility}, {"revokeAbility", noxRevokeAbility},
        {"abilityCooldown", noxAbilityCooldown}, {"setAbilityCooldown", noxSetAbilityCooldown}, {"modCharacter", noxModCharacter},
    };
    for (const auto& [name, fn] : kFns) {
        lua_pushcfunction(L, fn, name);
        lua_setfield(L, -2, name);
    }
}

} // namespace nox::modes::script

// (noxcpp) A mod UI's global hotkeys (UI API 7: nox.hotkey) in noxcore.exe: which key or pad button
// a hotkey gets, never one the game or the player already uses, and where the player's own choice
// for one is kept (no SDL here).
//
//   a key      nox.cfg's name of one key (no combination). Refused when the player's nox.cfg binds
//              it in any binding (alone or in a combination), a console chat macro has it, the mod
//              ability strip's keys (ModAbilityKey1-4) have it, the client keeps it (Escape, Space,
//              Alt, Ctrl, Shift), or another of the mod's hotkeys took it first.
//   a button   "North" (a button alone) or "LT + North" (on the modifier's layer, whatever the
//              modifier is): refused when anything is bound there (a game control or a pad action
//              of the player's noxcore_controller.cfg), the button is the modifier or Guide, or
//              another hotkey took it first. (A button with nothing on the modifier's layer does
//              what it does alone there: a hotkey on that layer takes it from the alone one.)
//   the player's choice  noxcore.cfg's "ModHotkey.<mod>.<hotkey> = <key>" (None: no key): the key
//              Options' Input Config gives it (its section for the mod), in place of the mod's own;
//              it's the player's, so it's refused only when the game's bindings took the key since.
#pragma once

#include "pad/pad_bindings.hpp"

#include "noxcore/config/nox_config.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace noxsdl::modkeys {

/// What holds a key or button besides a control or pad action (keyUser's, padUser's; the program
/// words them for the player): the client keeps it, a chat macro, the ability strip, the modifier.
inline constexpr std::string_view kUserGame = "game";
inline constexpr std::string_view kUserMacro = "macro";
inline constexpr std::string_view kUserStrip = "strip";
inline constexpr std::string_view kUserModifier = "modifier";

/// What already uses the key of game code `code`: a control's name ("Jump"), kUserMacro, kUserStrip,
/// kUserGame (a key the client keeps, or a binding with no control); empty when nothing does.
std::string keyUser(std::uint32_t code, const nox::config::Config& config, const std::map<std::string, std::string>& macros,
                    std::span<const std::uint32_t> abilityKeys);

/// A pad button as nox.hotkey names it: the button and whether it's on the modifier's layer; none:
/// not a button's name ("LT + North": the second on the layer; Guide is never one).
std::optional<std::pair<pad::PadButton, bool>> padButtonOf(std::string_view spec);
/// What already uses `button` on that layer (`modifierLayer`): an action's name, kUserModifier;
/// empty when nothing does.
std::string padUser(pad::PadButton button, bool modifierLayer, const pad::PadConfig& config);
/// The name nox.hotkeyName gives a pad button ("North", "LT + North": the modifier as the file names it).
std::string padName(pad::PadButton button, bool modifierLayer, const pad::PadConfig& config);

/// noxcore.cfg's setting name for a mod's hotkey: "ModHotkey.<mod>.<hotkey>".
std::string settingName(std::string_view modId, std::string_view hotkeyId);
/// A setting's name read back: the mod and the hotkey; none: not one (each part 1-32 of a-z, 0-9
/// and _; only such a name is kept in noxcore.cfg).
std::optional<std::pair<std::string, std::string>> fromSettingName(std::string_view name);
/// The value kept for "no key".
inline constexpr std::string_view kNoKey = "None";

/// A hotkey as Options' Input Config lists it (its section for the running mod).
struct Row {
    std::string setting;  ///< settingName's (where the player's choice is kept)
    std::string section;  ///< the mod's name (the section's heading)
    std::string title;    ///< the hotkey's
    std::optional<std::uint32_t> key; ///< its key now (game code; none: no key)
    std::string pad;      ///< its pad button now ("": none)
    /// (noxcpp) The game control whose row this one follows, with no heading of its own (NoX Core's
    /// Select Spell Set 1-5 under Select Spell Set); empty: in its section, after the game's.
    std::string after;
    /// (noxcpp) A key that counts only where the game's own don't (the 3D view's, view3d_keys.hpp):
    /// it may be a key of theirs too, both cells take one, and Defaults gives it `usual`.
    struct Apart {
        std::string setting2;               ///< the second key's
        std::optional<std::uint32_t> key2;  ///< the second key now
        std::array<std::optional<std::uint32_t>, 2> usual;
        bool held = false;                  ///< read while held: no wheel step
    };
    std::optional<Apart> apart;
};

/// (noxcpp) The key that keeps this game's replay (replay_file.hpp): noxcore.cfg's setting (a key's
/// nox.cfg name, kNoKey for none), F8 unless the player gave another in Input Config (a row of its
/// own under "NoX Core").
inline constexpr std::string_view kReplayKeepSetting = "ReplayKeepKey";
inline constexpr std::string_view kReplayKeepDefault = "F8";
/// The replay keep key's game code by its setting's name; none for kNoKey, a name the game doesn't
/// know, or a key anything else uses (keyUser): it never takes a key already bound.
std::optional<std::uint32_t> replayKeepKey(std::string_view name, const nox::config::Config& config,
                                           const std::map<std::string, std::string>& macros, std::span<const std::uint32_t> abilityKeys);

} // namespace noxsdl::modkeys

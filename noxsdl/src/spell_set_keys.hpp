// (noxcpp) Select Spell Set 1-5: five controls NoX Core has that the original game doesn't, each
// picking its spell set at once (the game's Select Spell Set counts taps up to the set instead).
// No SDL here.
//
//   where kept   never in nox.cfg: the original game reads that file too and refuses one with a
//                control it doesn't know. A key for each is kept in noxcore.cfg
//                ("SelectSpellSet1Key = K"; None: no key), none by default, and set in Options'
//                Input Config (rows under Select Spell Set). A pad button for each is kept in
//                noxcore_controller.cfg like any pad action, none by default.
//   a key        works only while nothing else has it: a mod's hotkey or ability strip key, the
//                game's bindings and a chat macro come first, and a key the client keeps (Escape,
//                Space, Alt, Ctrl, Shift) is never one (setForKey).
//   a press      the set chosen as the game's own spell set controls choose it: nothing for a
//                warrior (one set) or while all five sets are shown; Select Spell Set's taps start
//                again from the first set (directPick).
#pragma once

#include "noxcore/config/nox_config.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace noxsdl::spellsetkeys {

inline constexpr std::size_t kCount = 5;
/// The controls' names (Input Config's rows, the pad's actions, liveControl's).
inline constexpr std::array<std::string_view, kCount> kControls{"SelectSpellSet1", "SelectSpellSet2", "SelectSpellSet3",
                                                                "SelectSpellSet4", "SelectSpellSet5"};
/// noxcore.cfg's settings for their keys.
inline constexpr std::array<std::string_view, kCount> kSettings{"SelectSpellSet1Key", "SelectSpellSet2Key", "SelectSpellSet3Key",
                                                                "SelectSpellSet4Key", "SelectSpellSet5Key"};
/// The value kept for "no key" (the default).
inline constexpr std::string_view kNoKey = "None";

/// Each set's key by nox.cfg's name of it, or kNoKey.
using KeyNames = std::array<std::string, kCount>;
inline KeyNames noKeys()
{
    KeyNames k;
    k.fill(std::string(kNoKey));
    return k;
}

/// The set (0-4) `control` picks; none: not one of these controls.
std::optional<int> setOf(std::string_view control);
/// The set (0-4) whose setting `setting` is; none: not one of these settings.
std::optional<int> setOfSetting(std::string_view setting);

/// A noxcore.cfg line read into `keys`: false when `name` isn't one of kSettings. A value that
/// names no key leaves that set's key as it was.
bool readSetting(std::string_view name, std::string_view value, KeyNames& keys);
/// noxcore.cfg's lines for the five, a line each (what readSetting reads back).
std::string settingLines(const KeyNames& keys);

/// The set (0-4) whose key is `code`; none when no set has that key, or the game's bindings, a chat
/// macro or the client (Escape, Space, Alt, Ctrl, Shift) has it.
std::optional<int> setForKey(std::uint32_t code, const KeyNames& keys, const nox::config::Config& config,
                             const std::map<std::string, std::string>& macros);

/// A Select Spell Set N press: whether the set is picked (not for a warrior, nor while all the sets
/// are shown). When it is, Select Spell Set's taps (their last time and set) start again, so its
/// next tap picks the first set.
bool directPick(bool warrior, bool barsExpanded, std::uint64_t& tapMs, int& tapped);

} // namespace noxsdl::spellsetkeys

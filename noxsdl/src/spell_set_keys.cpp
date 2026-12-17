// (noxcpp) Select Spell Set 1-5's names, noxcore.cfg's lines and their keys (spell_set_keys.hpp).
#include "spell_set_keys.hpp"

#include "mod_hotkeys.hpp"

#include <algorithm>
#include <span>

namespace noxsdl::spellsetkeys {

std::optional<int> setOf(std::string_view control)
{
    for (std::size_t i = 0; i < kCount; ++i) {
        if (kControls[i] == control) {
            return static_cast<int>(i);
        }
    }
    return std::nullopt;
}

std::optional<int> setOfSetting(std::string_view setting)
{
    for (std::size_t i = 0; i < kCount; ++i) {
        if (kSettings[i] == setting) {
            return static_cast<int>(i);
        }
    }
    return std::nullopt;
}

bool readSetting(std::string_view name, std::string_view value, KeyNames& keys)
{
    const auto set = setOfSetting(name);
    if (!set) {
        return false;
    }
    std::string key(value);
    std::erase_if(key, [](char c) { return c == ' ' || c == '\t' || c == '\r'; });
    if (key == kNoKey || nox::config::findKey(key)) {
        keys[static_cast<std::size_t>(*set)] = key;
    }
    return true;
}

std::string settingLines(const KeyNames& keys)
{
    std::string out;
    for (std::size_t i = 0; i < kCount; ++i) {
        const bool known = keys[i] != kNoKey && nox::config::findKey(keys[i]);
        out.append(kSettings[i]).append(" = ").append(known ? keys[i] : std::string(kNoKey)).append("\n");
    }
    return out;
}

std::optional<int> setForKey(std::uint32_t code, const KeyNames& keys, const nox::config::Config& config,
                             const std::map<std::string, std::string>& macros)
{
    for (std::size_t i = 0; i < kCount; ++i) {
        const nox::config::KeyName* key = keys[i] == kNoKey ? nullptr : nox::config::findKey(keys[i]);
        if (key && key->code == code) {
            // (The ability strip's keys aren't counted: a mod's strip, when it's shown, takes its
            // keys before the game's controls see them, and with no strip the key is free.)
            if (!modkeys::keyUser(code, config, macros, std::span<const std::uint32_t>{}).empty()) {
                return std::nullopt;
            }
            return static_cast<int>(i);
        }
    }
    return std::nullopt;
}

bool directPick(bool warrior, bool barsExpanded, std::uint64_t& tapMs, int& tapped)
{
    if (warrior || barsExpanded) {
        return false;
    }
    tapMs = 0;
    tapped = 0;
    return true;
}

} // namespace noxsdl::spellsetkeys

// A mod UI's global hotkeys: what uses a key or button already, and noxcore.cfg's names (mod_hotkeys.hpp).
#include "mod_hotkeys.hpp"

#include <algorithm>
#include <array>

namespace noxsdl::modkeys {

namespace {

/// The keys the client keeps whatever nox.cfg says: Escape (the game's menu), Space (back into the
/// game), and the modifiers (Alt shows the items' names; the bindings' combinations hold them).
constexpr std::array<std::string_view, 8> kKept = {"ESC", "SPACE", "LEFT_ALT", "RIGHT_ALT", "LEFT_CTRL", "RIGHT_CTRL", "LEFT_SHIFT", "RIGHT_SHIFT"};

} // namespace

std::string keyUser(std::uint32_t code, const nox::config::Config& config, const std::map<std::string, std::string>& macros,
                    std::span<const std::uint32_t> abilityKeys)
{
    for (const auto& b : config.bindings) {
        if (std::ranges::find(b.keys, code) != b.keys.end()) {
            return b.controls.empty() ? std::string(kUserGame) : b.controls.front();
        }
    }
    const nox::config::KeyName* key = nox::config::findKey(code);
    if (key && std::ranges::find(kKept, key->name) != kKept.end()) {
        return std::string(kUserGame);
    }
    if (key && macros.contains(std::string(key->name))) {
        return std::string(kUserMacro);
    }
    if (std::ranges::find(abilityKeys, code) != abilityKeys.end()) {
        return std::string(kUserStrip);
    }
    return {};
}

std::optional<std::pair<pad::PadButton, bool>> padButtonOf(std::string_view spec)
{
    bool layer = false;
    if (const auto plus = spec.find(" + "); plus != std::string_view::npos) {
        if (!pad::padButtonFromName(spec.substr(0, plus))) {
            return std::nullopt;
        }
        spec = spec.substr(plus + 3);
        layer = true;
    }
    const auto b = pad::padButtonFromName(spec);
    if (!b || *b == pad::PadButton::Guide) {
        return std::nullopt;
    }
    return std::pair{*b, layer};
}

std::string padUser(pad::PadButton button, bool modifierLayer, const pad::PadConfig& config)
{
    if (config.modifier() == button) {
        return std::string(kUserModifier);
    }
    for (const auto& b : config.bindings) {
        if (b.button != button || b.withModifier != modifierLayer) {
            continue;
        }
        if (const auto a = pad::padActionFromName(b.action); a && pad::menuAction(*a)) {
            continue; // (the menus' buttons are theirs only while a menu is up)
        }
        return b.action;
    }
    return {};
}

std::string padName(pad::PadButton button, bool modifierLayer, const pad::PadConfig& config)
{
    std::string name(pad::padButtonName(button));
    if (!modifierLayer) {
        return name;
    }
    const auto m = config.modifier();
    return std::string(m ? pad::padButtonName(*m) : std::string_view("Modifier")) + " + " + name;
}

std::string settingName(std::string_view modId, std::string_view hotkeyId)
{
    return "ModHotkey." + std::string(modId) + "." + std::string(hotkeyId);
}

std::optional<std::pair<std::string, std::string>> fromSettingName(std::string_view name)
{
    constexpr std::string_view kPrefix = "ModHotkey.";
    if (!name.starts_with(kPrefix)) {
        return std::nullopt;
    }
    name.remove_prefix(kPrefix.size());
    // A mode's id and a hotkey's are each 1-32 of a-z, 0-9 and _ (the server's and nox.hotkey's
    // rule): anything else (a server's id with a line break or '=' in it) is no setting's, so never
    // written to noxcore.cfg.
    const auto idPart = [](std::string_view s) {
        return !s.empty() && s.size() <= 32 && std::ranges::all_of(s, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
    };
    const auto dot = name.find('.');
    if (dot == std::string_view::npos || !idPart(name.substr(0, dot)) || !idPart(name.substr(dot + 1))) {
        return std::nullopt;
    }
    return std::pair{std::string(name.substr(0, dot)), std::string(name.substr(dot + 1))};
}

std::optional<std::uint32_t> replayKeepKey(std::string_view name, const nox::config::Config& config,
                                           const std::map<std::string, std::string>& macros, std::span<const std::uint32_t> abilityKeys)
{
    const nox::config::KeyName* key = name == kNoKey ? nullptr : nox::config::findKey(name);
    if (!key || !keyUser(key->code, config, macros, abilityKeys).empty()) {
        return std::nullopt;
    }
    return key->code;
}

} // namespace noxsdl::modkeys

// (noxcpp) The 3D view's own keys: their defaults and noxcore.cfg's lines (view3d_keys.hpp).
#include "view3d_keys.hpp"

#include "mod_hotkeys.hpp"

#include "noxcore/config/nox_config.hpp"

namespace noxsdl::view3dkeys {

namespace {

struct Entry {
    std::string_view setting;
    std::string_view control;
    std::array<std::string_view, 2> keys;
};
constexpr std::array<Entry, kCount> kEntries{{
    {"View3DForwardKey", "", {"W", "UP_ARROW"}},
    {"View3DBackKey", "", {"S", "DOWN_ARROW"}},
    {"View3DLeftKey", "", {"A", "LEFT_ARROW"}},
    {"View3DRightKey", "", {"D", "RIGHT_ARROW"}},
    {"View3DSlot1Key", "InvokeSlot1", {"1", ""}},
    {"View3DSlot2Key", "InvokeSlot2", {"2", ""}},
    {"View3DSlot3Key", "InvokeSlot3", {"3", ""}},
    {"View3DSlot4Key", "InvokeSlot4", {"4", ""}},
    {"View3DSlot5Key", "InvokeSlot5", {"5", ""}},
    {"View3DPreviousSetKey", "PreviousSpellSet", {"E", ""}},
    {"View3DNextSetKey", "NextSpellSet", {"R", ""}},
    {"View3DToggleKey", "", {"", ""}},
}};

} // namespace

const Keys& defaults()
{
    static const Keys keys = [] {
        Keys out;
        for (std::size_t i = 0; i < kCount; ++i) {
            for (std::size_t c = 0; c < out[i].size(); ++c) {
                if (const auto* key = kEntries[i].keys[c].empty() ? nullptr : nox::config::findKey(kEntries[i].keys[c])) {
                    out[i][c] = key->code;
                }
            }
        }
        return out;
    }();
    return keys;
}

std::string_view gameControl(std::size_t control)
{
    return kEntries[control].control;
}

std::optional<Place> find(const Keys& keys, std::uint32_t code)
{
    for (std::size_t i = 0; i < static_cast<std::size_t>(Control::Toggle); ++i) {
        for (std::size_t c = 0; c < keys[i].size(); ++c) {
            if (keys[i][c] == code) {
                return Place{i, c};
            }
        }
    }
    return std::nullopt;
}

std::string settingName(Place place)
{
    return std::string(kEntries[place.control].setting) + (place.cell == 0 ? "" : "2");
}

std::optional<Place> placeOfSetting(std::string_view setting)
{
    const std::size_t cell = setting.ends_with('2') ? 1 : 0;
    setting.remove_suffix(cell);
    for (std::size_t i = 0; i < kCount; ++i) {
        if (kEntries[i].setting == setting) {
            return Place{i, cell};
        }
    }
    return std::nullopt;
}

bool readSetting(std::string_view name, std::string_view value, Keys& keys)
{
    const auto place = placeOfSetting(name);
    if (!place) {
        return false;
    }
    std::string key(value);
    std::erase_if(key, [](char c) { return c == ' ' || c == '\t' || c == '\r'; });
    auto& cell = keys[place->control][place->cell];
    if (key == modkeys::kNoKey) {
        cell.reset();
    } else if (const auto* k = nox::config::findKey(key)) {
        cell = k->code;
    }
    return true;
}

std::string settingLines(const Keys& keys)
{
    std::string out;
    for (std::size_t i = 0; i < kCount; ++i) {
        for (std::size_t c = 0; c < keys[i].size(); ++c) {
            if (keys[i][c] == defaults()[i][c]) {
                continue;
            }
            const auto* k = keys[i][c] ? nox::config::findKey(*keys[i][c]) : nullptr;
            out.append(settingName({i, c})).append(" = ").append(k ? k->name : modkeys::kNoKey).append("\n");
        }
    }
    return out;
}

} // namespace noxsdl::view3dkeys

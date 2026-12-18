// (noxcpp) WASD Movement's keys, its overlay on the bindings and each frame's move (wasd_move.hpp).
#include "wasd_move.hpp"

#include "noxcore/server/update_writer.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace noxsdl::wasdmove {

Keys defaultKeys()
{
    // (1-5, - and =)
    constexpr std::array<std::uint32_t, kLaidCount> kDefault{0x02, 0x03, 0x04, 0x05, 0x06, 0x0C, 0x0D};
    Keys k{};
    for (std::size_t i = 0; i < kLaidCount; ++i) {
        k[i][0] = kDefault[i];
    }
    return k;
}

std::optional<std::size_t> laidIndex(std::string_view control)
{
    for (std::size_t i = 0; i < kLaidCount; ++i) {
        if (kLaidControls[i] == control) {
            return i;
        }
    }
    return std::nullopt;
}

std::string settingName(std::size_t laid)
{
    return "Wasd" + std::string(kLaidControls[laid]);
}

bool readSetting(std::string_view name, std::string_view value, Keys& keys)
{
    std::optional<std::size_t> laid;
    for (std::size_t i = 0; i < kLaidCount && !laid; ++i) {
        if (name == settingName(i)) {
            laid = i;
        }
    }
    if (!laid) {
        return false;
    }
    // Up to two names, spaces between (a key's name has none).
    std::vector<std::string_view> words;
    std::size_t at = 0;
    while (at < value.size()) {
        while (at < value.size() && (value[at] == ' ' || value[at] == '\t' || value[at] == '\r')) {
            ++at;
        }
        std::size_t end = at;
        while (end < value.size() && value[end] != ' ' && value[end] != '\t' && value[end] != '\r') {
            ++end;
        }
        if (end > at) {
            words.push_back(value.substr(at, end - at));
        }
        at = end;
    }
    KeyPair pair{};
    if (words.size() == 1 && words[0] == "None") {
        keys[*laid] = pair;
        return true;
    }
    if (words.empty() || words.size() > 2) {
        return true; // (not one: left as it was)
    }
    for (std::size_t i = 0; i < words.size(); ++i) {
        const nox::config::KeyName* k = nox::config::findKey(words[i]);
        if (!k) {
            return true;
        }
        pair[i] = k->code;
    }
    keys[*laid] = pair;
    return true;
}

std::string settingLines(const Keys& keys)
{
    const Keys d = defaultKeys();
    std::string out;
    for (std::size_t i = 0; i < kLaidCount; ++i) {
        if (keys[i] == d[i]) {
            continue;
        }
        std::string value;
        for (const auto& key : keys[i]) {
            const nox::config::KeyName* k = key ? nox::config::findKey(*key) : nullptr;
            if (k) {
                value += (value.empty() ? "" : " ") + std::string(k->name);
            }
        }
        out += settingName(i) + " = " + (value.empty() ? std::string("None") : value) + "\n";
    }
    return out;
}

bool moveKey(std::uint32_t code)
{
    return std::ranges::find(kMoveKeys, code) != kMoveKeys.end();
}

bool claims(std::uint32_t code, const Keys& keys)
{
    return moveKey(code) || std::ranges::any_of(keys, [code](const KeyPair& p) { return p[0] == code || p[1] == code; });
}

std::vector<nox::config::Binding> overlay(const std::vector<nox::config::Binding>& player, const Keys& keys)
{
    std::vector<nox::config::Binding> out;
    out.reserve(kMoveKeys.size() + 2 * kLaidCount + player.size());
    for (const std::uint32_t key : kMoveKeys) {
        out.push_back({{key}, {}}); // (the move's: no control)
    }
    for (std::size_t i = 0; i < kLaidCount; ++i) {
        for (const auto& key : keys[i]) {
            if (key && !moveKey(*key)) {
                out.push_back({{*key}, {std::string(kLaidControls[i])}});
            }
        }
    }
    for (const auto& b : player) {
        if (std::ranges::any_of(b.keys, [&](std::uint32_t k) { return claims(k, keys); })) {
            continue; // (a key the overlay has)
        }
        nox::config::Binding kept = b;
        // (The laid controls are on their own keys: their bindings here are left out.)
        std::erase_if(kept.controls, [](const std::string& c) { return laidIndex(c).has_value(); });
        if (kept.controls.empty() && !b.controls.empty()) {
            continue;
        }
        out.push_back(std::move(kept));
    }
    return out;
}

std::optional<std::uint32_t> shownKey(bool on, const KeyPair& own, std::optional<std::size_t> laid, int column, const Keys& keys)
{
    const auto c = static_cast<std::size_t>(column & 1);
    if (on && laid) {
        return keys[*laid][c];
    }
    if (on && own[c] && claims(*own[c], keys)) {
        return std::nullopt;
    }
    return own[c];
}

bool assignCell(bool on, std::uint32_t code, const std::vector<KeyPair*>& own, KeyPair& target, std::optional<std::size_t> laid,
                int column, Keys& keys)
{
    if (on && moveKey(code)) {
        return false;
    }
    const auto c = static_cast<std::size_t>(column & 1);
    const auto clear = [code](KeyPair& p) {
        for (auto& k : p) {
            if (k == code) {
                k.reset();
            }
        }
    };
    if (on) {
        std::ranges::for_each(keys, clear);
    }
    if (on && laid) {
        keys[*laid][c] = code;
        return true;
    }
    for (KeyPair* p : own) {
        clear(*p);
    }
    target[c] = code;
    return true;
}

Way way(bool up, bool left, bool down, bool right)
{
    return Way{(right ? 1 : 0) - (left ? 1 : 0), (down ? 1 : 0) - (up ? 1 : 0)};
}

std::uint8_t facing(Way w)
{
    // (The eight ways by their place in a 3 x 3 grid, x across and y down; the middle unused.)
    static constexpr std::array<std::uint8_t, 9> kFacing{160, 192, 224, 128, 0, 0, 96, 64, 32};
    const int x = std::clamp(w.x, -1, 1);
    const int y = std::clamp(w.y, -1, 1);
    return kFacing[static_cast<std::size_t>((y + 1) * 3 + (x + 1))];
}

std::pair<float, float> runPoint(float x, float y, Way w)
{
    if (w.none()) {
        return {x, y};
    }
    const auto dx = static_cast<float>(std::clamp(w.x, -1, 1));
    const auto dy = static_cast<float>(std::clamp(w.y, -1, 1));
    const float scale = kRunReach / std::hypot(dx, dy);
    return {x + dx * scale, y + dy * scale};
}

std::uint64_t aimMs(std::size_t phonemes)
{
    return std::max<std::uint64_t>(kAimMs, 400 + static_cast<std::uint64_t>(phonemes) * 100);
}

bool aimedAbility(std::uint8_t ability)
{
    return ability == 1 || ability == 3;
}

std::uint8_t shownDirection(std::uint8_t facing)
{
    const int dir = (nox::server::directionNibble(facing) >> 4) & 7;
    return static_cast<std::uint8_t>(dir > 3 ? dir + 1 : dir);
}

std::optional<std::uint8_t> decide(const Frame& f)
{
    if (!f.on || !f.mouseMode || !f.keysFree || f.moveForward || f.action || f.nowMs < f.aimUntilMs || f.keys.none()) {
        return std::nullopt;
    }
    return facing(f.keys);
}

} // namespace noxsdl::wasdmove

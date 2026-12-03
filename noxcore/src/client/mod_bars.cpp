// The mod abilities' places on a mod's own characters' bars (mod_bars.hpp).
#include "noxcore/client/mod_bars.hpp"

#include "noxcore/client/character_notes.hpp"
#include "noxcore/io/file.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <system_error>

namespace nox::client::modbars {

namespace {

constexpr std::string_view kHeader = "NoXCoreModBars 1";

/// A mod's id as a server's mode id is (1-32 of a-z, 0-9, _).
bool validMod(std::string_view id)
{
    return !id.empty() && id.size() <= 32 &&
           std::ranges::all_of(id, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

std::string clean(std::string_view text)
{
    // (cleanText drops the control characters, tabs among them, and cuts at a whole character.)
    return character_notes::cleanText(text, kMaxText);
}

std::string lower(std::string s)
{
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::optional<int> number(std::string_view s)
{
    int v = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || end != s.data() + s.size()) {
        return std::nullopt;
    }
    return v;
}

} // namespace

std::filesystem::path sidecarOf(const std::filesystem::path& character)
{
    std::filesystem::path p = character;
    p.replace_extension(".modbars");
    return p;
}

bool inFolder(const std::filesystem::path& character, const std::filesystem::path& folder)
{
    if (character.empty() || folder.empty()) {
        return false;
    }
    const std::string file = lower(character.lexically_normal().generic_string());
    std::string saves = lower(folder.lexically_normal().generic_string());
    if (!saves.ends_with('/')) {
        saves += '/';
    }
    return file.size() > saves.size() && file.starts_with(saves);
}

std::vector<ModBlock> decode(std::string_view text)
{
    std::vector<ModBlock> out;
    if (text.size() > kMaxFileBytes) {
        return out;
    }
    std::size_t at = 0;
    bool first = true;
    while (at < text.size()) {
        std::size_t end = text.find('\n', at);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view line = text.substr(at, end - at);
        at = end + 1;
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        if (first) {
            if (line != kHeader) {
                return {};
            }
            first = false;
            continue;
        }
        if (line.starts_with("mod ")) {
            const std::string_view id = line.substr(4);
            const bool again = std::ranges::any_of(out, [&](const ModBlock& b) { return b.mod == id; });
            if (validMod(id) && !again && out.size() < kMaxMods) {
                out.push_back({std::string(id), {}});
            } else {
                out.push_back({"", {}}); // (its slots passed over: an empty mod, dropped below)
            }
            continue;
        }
        if (!line.starts_with("slot ") || out.empty() || out.back().mod.empty() || out.back().slots.size() >= kMaxSlots) {
            continue;
        }
        // slot <set> <slot> <id> TAB <title> TAB <icon>
        line.remove_prefix(5);
        const std::size_t s1 = line.find(' ');
        const std::size_t s2 = s1 == std::string_view::npos ? s1 : line.find(' ', s1 + 1);
        if (s2 == std::string_view::npos) {
            continue;
        }
        const auto set = number(line.substr(0, s1));
        const auto slot = number(line.substr(s1 + 1, s2 - s1 - 1));
        std::string_view rest = line.substr(s2 + 1);
        const std::size_t t1 = rest.find('\t');
        const std::size_t t2 = t1 == std::string_view::npos ? t1 : rest.find('\t', t1 + 1);
        Placed p;
        p.id = clean(rest.substr(0, t1));
        if (t1 != std::string_view::npos) {
            p.title = clean(rest.substr(t1 + 1, t2 == std::string_view::npos ? std::string_view::npos : t2 - t1 - 1));
        }
        if (t2 != std::string_view::npos) {
            p.icon = clean(rest.substr(t2 + 1));
        }
        if (!set || !slot || *set < 1 || *set > 5 || *slot < 1 || *slot > 5 || p.id.empty()) {
            continue;
        }
        p.set = static_cast<std::uint8_t>(*set - 1);
        p.slot = static_cast<std::uint8_t>(*slot - 1);
        auto& slots = out.back().slots;
        if (std::ranges::any_of(slots, [&](const Placed& q) { return (q.set == p.set && q.slot == p.slot) || q.id == p.id; })) {
            continue; // (a place or an id once)
        }
        slots.push_back(std::move(p));
    }
    std::erase_if(out, [](const ModBlock& b) { return b.mod.empty(); });
    return out;
}

std::string encode(const std::vector<ModBlock>& blocks)
{
    std::string out(kHeader);
    out += '\n';
    std::size_t mods = 0;
    for (const ModBlock& b : blocks) {
        if (!validMod(b.mod) || b.slots.empty() || mods >= kMaxMods) {
            continue;
        }
        ++mods;
        out += "mod " + b.mod + '\n';
        std::size_t n = 0;
        for (const Placed& p : b.slots) {
            const std::string id = clean(p.id);
            if (id.empty() || p.set > 4 || p.slot > 4 || n >= kMaxSlots) {
                continue;
            }
            ++n;
            out += "slot " + std::to_string(p.set + 1) + ' ' + std::to_string(p.slot + 1) + ' ' + id + '\t' + clean(p.title) + '\t' +
                   clean(p.icon) + '\n';
        }
    }
    return out;
}

std::vector<Placed> read(const std::filesystem::path& character, std::string_view mod)
{
    std::error_code ec;
    const std::filesystem::path file = sidecarOf(character);
    if (character.empty() || !std::filesystem::is_regular_file(file, ec) || std::filesystem::file_size(file, ec) > kMaxFileBytes || ec) {
        return {};
    }
    try {
        const std::vector<std::uint8_t> bytes = readFileBytes(file);
        for (ModBlock& b : decode(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()))) {
            if (b.mod == mod) {
                return std::move(b.slots);
            }
        }
    } catch (const std::exception&) {
    }
    return {};
}

bool write(const std::filesystem::path& character, std::string_view mod, const std::vector<Placed>& slots)
{
    if (character.empty() || !validMod(mod)) {
        return false;
    }
    const std::filesystem::path file = sidecarOf(character);
    std::error_code ec;
    std::vector<ModBlock> blocks;
    if (std::filesystem::is_regular_file(file, ec) && std::filesystem::file_size(file, ec) <= kMaxFileBytes && !ec) {
        try {
            const std::vector<std::uint8_t> bytes = readFileBytes(file);
            blocks = decode(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        } catch (const std::exception&) {
        }
    }
    std::erase_if(blocks, [&](const ModBlock& b) { return b.mod == mod; });
    if (!slots.empty()) {
        blocks.insert(blocks.begin(), {std::string(mod), slots}); // (the latest first: the oldest go past kMaxMods)
    }
    if (blocks.empty()) {
        if (!std::filesystem::exists(file, ec)) {
            return true;
        }
        return std::filesystem::remove(file, ec) && !ec;
    }
    // (Within what decode reads, kMaxFileBytes: 32 mods of 25 long slots would be twice it, and
    // the whole file then read as none. The oldest mods go first.)
    std::string text = encode(blocks);
    while (text.size() > kMaxFileBytes && blocks.size() > 1) {
        blocks.pop_back();
        text = encode(blocks);
    }
    return tryReplaceFileBytes(file, std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

} // namespace nox::client::modbars

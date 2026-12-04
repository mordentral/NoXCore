// A mod's own sounds (mod_sounds.hpp).
#include "noxcore/things/mod_sounds.hpp"

#include "noxcore/audio/sound_names.hpp"
#include "noxcore/io/byte_reader.hpp"
#include "noxcore/io/file.hpp"
#include "noxcore/util/text.hpp"

#include <algorithm>
#include <cstring>
#include <map>
#include <stdexcept>
#include <system_error>

namespace nox::things {

namespace fs = std::filesystem;

namespace {

constexpr char kMagic[4] = {'N', 'X', 'S', 'B'};
constexpr std::uint32_t kVersion = 1;         ///< every sound the defaults
constexpr std::uint32_t kSettingsVersion = 2; ///< each sound's numbers in the index
constexpr std::string_view kPrefix = "mod:";

void put16(std::vector<std::uint8_t>& out, std::size_t v)
{
    out.push_back(static_cast<std::uint8_t>(v));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
}

void put32(std::vector<std::uint8_t>& out, std::size_t v)
{
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
}

/// A WAV's header read and checked; its decoded size (16-bit samples, from the header alone).
std::optional<audio::WavInfo> wavHeader(std::span<const std::uint8_t> wav, std::size_t& decoded, std::string& why)
{
    std::optional<audio::WavInfo> info;
    try {
        info = audio::parseWav(wav);
    } catch (const std::exception& ex) {
        why = std::string("a bad WAV (") + ex.what() + ")";
        return std::nullopt;
    }
    if (!info) {
        why = "not a WAV";
        return std::nullopt;
    }
    if (info->codec == audio::WavCodec::Mp3) {
        why = "a sound is PCM (8 or 16 bits) or IMA ADPCM, not MP3";
        return std::nullopt;
    }
    if (info->channels < 1 || info->channels > 2 || info->rate < 8000 || info->rate > 48000) {
        why = "a sound is mono or stereo, 8000-48000 Hz";
        return std::nullopt;
    }
    std::size_t frames = 0;
    const std::size_t data = info->dataSize;
    switch (info->codec) {
    case audio::WavCodec::Pcm8: frames = data / info->channels; break;
    case audio::WavCodec::Pcm16: frames = data / (2u * info->channels); break;
    default: {
        // (As decodeImaAdpcm counts its room: whole blocks, a short last one by its bytes.)
        const std::size_t perBlock = audio::imaAdpcmFramesPerBlock(info->channels, info->blockAlign);
        if (perBlock == 0) {
            why = "a bad IMA ADPCM block size";
            return std::nullopt;
        }
        const std::size_t rest = data % info->blockAlign;
        frames = data / info->blockAlign * perBlock + (rest ? std::min<std::size_t>(perBlock, rest * 2 + 1) : 0);
        break;
    }
    }
    if (frames == 0) {
        why = "a sound with no samples";
        return std::nullopt;
    }
    decoded = frames * info->channels * 2;
    if (decoded > kMaxModSoundDecodedBytes) {
        why = "a sound decodes to over " + std::to_string(kMaxModSoundDecodedBytes >> 20) + " MB (too long)";
        return std::nullopt;
    }
    return info;
}

bool nameByte(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
}

/// "" or why a sound's numbers can't be (as a sounds.txt or a bank gives them).
std::string checkSettings(const ModSoundSettings& s)
{
    if (s.range < 1 || s.range > kMaxModSoundRange) {
        return "RANGE is 1-" + std::to_string(kMaxModSoundRange) + " units";
    }
    if (s.volume < 0 || s.volume > 100) {
        return "VOLUME is 0-100";
    }
    if (!validModSoundHearing(s.hearing)) {
        return "not a hearing a sound can have";
    }
    return {};
}

/// A whole number of `word` in [lo, hi]; none: not one.
std::optional<int> wholeNumber(std::string_view word, int lo, int hi)
{
    if (word.empty() || word.size() > 6 || !std::ranges::all_of(word, [](char c) { return c >= '0' && c <= '9'; })) {
        return std::nullopt;
    }
    int v = 0;
    for (const char c : word) {
        v = v * 10 + (c - '0');
    }
    return lo <= v && v <= hi ? std::optional<int>(v) : std::nullopt;
}

} // namespace

bool validModSoundHearing(std::uint8_t hearing) noexcept
{
    if (hearing == 0) {
        return true;
    }
    return (hearing & 0x01u) != 0 && (hearing & ~0x71u) == 0 && (hearing & 0x60u) != 0x60u;
}

std::optional<ModSoundSettingsTable> parseModSoundSettings(std::string_view text, std::string& why)
{
    why.clear();
    if (text.size() > kMaxModSoundSettingsBytes) {
        why = "over " + std::to_string(kMaxModSoundSettingsBytes >> 10) + " KB";
        return std::nullopt;
    }
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3); // (a UTF-8 byte order mark)
    }
    // The words, each with its line: blanks between them, '#' (at a word's start) or "//" to the
    // line's end a comment.
    struct Word {
        std::string_view text;
        int line;
    };
    std::vector<Word> words;
    int line = 1;
    for (std::size_t p = 0; p < text.size();) {
        const char c = text[p];
        if (c == '\n') {
            ++line;
            ++p;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\0') {
            ++p;
            continue;
        }
        if (c == '#' || text.substr(p).starts_with("//")) {
            while (p < text.size() && text[p] != '\n') {
                ++p;
            }
            continue;
        }
        const std::size_t b = p;
        while (p < text.size() && text[p] != ' ' && text[p] != '\t' && text[p] != '\r' && text[p] != '\n' && text[p] != '\0' &&
               !text.substr(p).starts_with("//")) {
            ++p;
        }
        words.push_back({text.substr(b, p - b), line});
    }
    const auto at = [&](const Word& w) { return "line " + std::to_string(w.line) + ": "; };
    ModSoundSettingsTable out;
    for (std::size_t i = 0; i < words.size();) {
        const Word& nameWord = words[i++];
        std::string name = util::lowered(nameWord.text);
        if (isModSoundName(name)) {
            name.erase(0, kPrefix.size());
        }
        if (util::equalsNoCase(nameWord.text, "END")) {
            why = at(nameWord) + "an END without its sound";
            return std::nullopt;
        }
        if (std::string bad = checkModSoundName(name); !bad.empty()) {
            why = at(nameWord) + bad;
            return std::nullopt;
        }
        if (out.contains(name)) {
            why = at(nameWord) + name + " is given twice";
            return std::nullopt;
        }
        ModSoundSettings s;
        bool monsters = false;
        int hearAt = 50;
        bool ended = false;
        while (i < words.size()) {
            const Word& key = words[i++];
            if (util::equalsNoCase(key.text, "END")) {
                ended = true;
                break;
            }
            if (i >= words.size()) {
                why = at(key) + name + ": " + std::string(key.text) + " has no value";
                return std::nullopt;
            }
            const Word& value = words[i++];
            const std::string where = at(key) + name + ": ";
            if (util::equalsNoCase(key.text, "RANGE")) {
                const auto v = wholeNumber(value.text, 1, kMaxModSoundRange);
                if (!v) {
                    why = where + "RANGE is 1-" + std::to_string(kMaxModSoundRange) + " units";
                    return std::nullopt;
                }
                s.range = *v;
            } else if (util::equalsNoCase(key.text, "VOLUME")) {
                const auto v = wholeNumber(value.text, 0, 100);
                if (!v) {
                    why = where + "VOLUME is 0-100";
                    return std::nullopt;
                }
                s.volume = *v;
            } else if (util::equalsNoCase(key.text, "MONSTERS")) {
                if (util::equalsNoCase(value.text, "NONE")) {
                    s.hearing = 0;
                } else if (util::equalsNoCase(value.text, "ENEMIES")) {
                    s.hearing = 0x01;
                } else if (util::equalsNoCase(value.text, "ALL")) {
                    s.hearing = 0x11;
                } else {
                    why = where + "MONSTERS is NONE, ENEMIES or ALL";
                    return std::nullopt;
                }
                monsters = true;
            } else if (util::equalsNoCase(key.text, "MONSTERS_HEAR_AT")) {
                const auto v = wholeNumber(value.text, 0, 100);
                if (!v || (*v != 20 && *v != 50 && *v != 89)) {
                    why = where + "MONSTERS_HEAR_AT is 20, 50 or 89 (the game's three)";
                    return std::nullopt;
                }
                hearAt = *v;
            } else {
                why = where + "no key " + std::string(key.text) + " (RANGE, VOLUME, MONSTERS, MONSTERS_HEAR_AT)";
                return std::nullopt;
            }
        }
        if (!ended) {
            why = at(nameWord) + name + ": no END";
            return std::nullopt;
        }
        if (monsters && s.hearing != 0) {
            s.hearing |= hearAt == 89 ? 0x20u : hearAt == 20 ? 0x40u : 0u;
        }
        out.emplace(std::move(name), s);
    }
    return out;
}

bool isModSoundName(std::string_view name) noexcept
{
    return name.size() > kPrefix.size() && util::equalsNoCase(name.substr(0, kPrefix.size()), kPrefix);
}

std::string checkModSoundName(std::string_view name)
{
    if (name.empty() || name.size() > kMaxModSoundName) {
        return "a sound's name is 1-" + std::to_string(kMaxModSoundName) + " bytes";
    }
    std::size_t start = 0;
    while (start <= name.size()) {
        const std::size_t slash = std::min(name.find('/', start), name.size());
        const std::string_view part = name.substr(start, slash - start);
        if (part.empty() || part == "." || part == ".." || !std::ranges::all_of(part, nameByte)) {
            return "\"" + std::string(name) + "\": a sound's name is of a-z, 0-9, _, - and . in folders by /";
        }
        start = slash + 1;
    }
    return {};
}

int ModSoundBank::find(std::string_view name) const
{
    if (isModSoundName(name)) {
        name.remove_prefix(kPrefix.size());
    }
    const std::string key = util::lowered(name);
    const auto it = std::ranges::lower_bound(sounds, key, {}, &ModSoundEntry::name);
    return it != sounds.end() && it->name == key ? static_cast<int>(it - sounds.begin()) : -1;
}

std::optional<std::uint32_t> ModSoundBank::number(std::string_view modName) const
{
    if (!isModSoundName(modName)) {
        return std::nullopt;
    }
    const int i = find(modName);
    return i < 0 ? std::nullopt : std::optional<std::uint32_t>(audio::kModSoundBase + static_cast<std::uint32_t>(i));
}

std::string checkModSoundWav(std::span<const std::uint8_t> wav, std::size_t* decoded)
{
    if (wav.size() > kMaxModSoundFileBytes) {
        return "a sound's file is at most " + std::to_string(kMaxModSoundFileBytes >> 20) + " MB";
    }
    std::size_t n = 0;
    std::string why;
    if (!wavHeader(wav, n, why)) {
        return why;
    }
    if (decoded) {
        *decoded = n;
    }
    return {};
}

std::optional<ModSoundBank> readModSoundBank(std::span<const std::uint8_t> bytes, std::string& why)
{
    why.clear();
    if (bytes.size() > kMaxModSoundBankBytes) {
        why = "over " + std::to_string(kMaxModSoundBankBytes >> 20) + " MB";
        return std::nullopt;
    }
    try {
        ByteReader r(bytes, "sound bank");
        if (r.remaining() < 12 || std::memcmp(r.bytes(4).data(), kMagic, 4) != 0) {
            why = "not a sound bank";
            return std::nullopt;
        }
        const std::uint32_t version = r.u32();
        if (version != kVersion && version != kSettingsVersion) {
            why = "a sound bank of another version";
            return std::nullopt;
        }
        const std::uint32_t count = r.u32();
        if (count == 0 || count > kMaxModSounds) {
            why = "1-" + std::to_string(kMaxModSounds) + " sounds";
            return std::nullopt;
        }
        ModSoundBank bank;
        bank.sounds.reserve(count);
        std::size_t total = 0;
        for (std::uint32_t i = 0; i < count; ++i) {
            ModSoundEntry e;
            const std::uint8_t n = r.u8();
            e.name = r.rawString(n);
            e.size = r.u32();
            if (std::string bad = checkModSoundName(e.name); !bad.empty()) {
                why = bad;
                return std::nullopt;
            }
            if (version == kSettingsVersion) {
                e.settings.range = r.u16();
                e.settings.volume = r.u8();
                e.settings.hearing = r.u8();
                if (std::string bad = checkSettings(e.settings); !bad.empty()) {
                    why = e.name + ": " + bad;
                    return std::nullopt;
                }
            }
            if (!bank.sounds.empty() && !(bank.sounds.back().name < e.name)) {
                why = "its sounds aren't in name order, each once";
                return std::nullopt;
            }
            if (e.size == 0 || e.size > kMaxModSoundFileBytes) {
                why = e.name + ": a sound's file is 1 byte to " + std::to_string(kMaxModSoundFileBytes >> 20) + " MB";
                return std::nullopt;
            }
            total += e.size;
            bank.sounds.push_back(std::move(e));
        }
        if (total != r.remaining()) {
            why = "its files aren't the sizes its index says";
            return std::nullopt;
        }
        std::size_t at = r.offset();
        std::size_t decoded = 0;
        for (ModSoundEntry& e : bank.sounds) {
            e.offset = at;
            at += e.size;
            if (std::string bad = checkModSoundWav(bytes.subspan(e.offset, e.size), &e.decoded); !bad.empty()) {
                why = e.name + ": " + bad;
                return std::nullopt;
            }
            decoded += e.decoded;
        }
        if (decoded > kMaxModSoundsDecodedBytes) {
            why = "its sounds decode to over " + std::to_string(kMaxModSoundsDecodedBytes >> 20) + " MB together";
            return std::nullopt;
        }
        return bank;
    } catch (const std::exception&) {
        why = "a sound bank cut short";
        return std::nullopt;
    }
}

std::vector<std::uint8_t> writeModSoundBank(std::vector<std::pair<std::string, std::vector<std::uint8_t>>> sounds, std::string& why,
                                            const ModSoundSettingsTable& settings)
{
    why.clear();
    if (sounds.empty() || sounds.size() > kMaxModSounds) {
        why = "1-" + std::to_string(kMaxModSounds) + " sounds";
        return {};
    }
    std::ranges::sort(sounds, {}, &std::pair<std::string, std::vector<std::uint8_t>>::first);
    // Each sound's numbers: sounds.txt's, else the defaults; a sound sounds.txt names must be one of
    // them. Version 2 only when one isn't the defaults.
    bool own = false;
    for (const auto& [name, s] : settings) {
        if (!std::ranges::binary_search(sounds, name, {}, &std::pair<std::string, std::vector<std::uint8_t>>::first)) {
            why = std::string(kModSoundSettingsFile) + ": " + name + " isn't one of the sounds";
            return {};
        }
        if (std::string bad = checkSettings(s); !bad.empty()) {
            why = std::string(kModSoundSettingsFile) + ": " + name + ": " + bad;
            return {};
        }
        own = own || s != ModSoundSettings{};
    }
    const std::size_t perEntry = own ? 9 : 5;
    std::size_t total = 12;
    for (std::size_t i = 0; i < sounds.size(); ++i) {
        const auto& [name, wav] = sounds[i];
        if (std::string bad = checkModSoundName(name); !bad.empty()) {
            why = bad;
            return {};
        }
        if (i > 0 && sounds[i - 1].first == name) {
            why = "two sounds named " + name;
            return {};
        }
        if (wav.empty()) {
            why = name + ": an empty file";
            return {};
        }
        if (std::string bad = checkModSoundWav(wav); !bad.empty()) {
            why = name + ": " + bad;
            return {};
        }
        total += perEntry + name.size() + wav.size();
    }
    if (total > kMaxModSoundBankBytes) {
        why = "the sounds are over " + std::to_string(kMaxModSoundBankBytes >> 20) + " MB together";
        return {};
    }
    std::vector<std::uint8_t> out;
    out.reserve(total);
    out.insert(out.end(), std::begin(kMagic), std::end(kMagic));
    put32(out, own ? kSettingsVersion : kVersion);
    put32(out, sounds.size());
    for (const auto& [name, wav] : sounds) {
        out.push_back(static_cast<std::uint8_t>(name.size()));
        out.insert(out.end(), name.begin(), name.end());
        put32(out, wav.size());
        if (own) {
            const auto it = settings.find(name);
            const ModSoundSettings s = it != settings.end() ? it->second : ModSoundSettings{};
            put16(out, static_cast<std::size_t>(s.range));
            out.push_back(static_cast<std::uint8_t>(s.volume));
            out.push_back(s.hearing);
        }
    }
    for (const auto& [name, wav] : sounds) {
        out.insert(out.end(), wav.begin(), wav.end());
    }
    // (Read back as a client reads it: the decoded total, a bad header the write's checks missed.)
    if (!readModSoundBank(out, why)) {
        return {};
    }
    return out;
}

std::vector<std::uint8_t> buildModSoundBank(const fs::path& folder, std::string& why)
{
    why.clear();
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(folder, ec);
    if (ec || !fs::exists(st)) {
        return {};
    }
    if (isLinkStatus(st) || !fs::is_directory(st)) {
        why = "data\\sounds isn't a folder of the mod's own";
        return {};
    }
    const fs::path root = fs::canonical(folder, ec);
    if (ec) {
        why = "data\\sounds can't be read";
        return {};
    }
    std::vector<std::pair<std::string, std::vector<std::uint8_t>>> sounds;
    std::optional<ModSoundSettingsTable> settings;
    std::size_t total = 0;
    for (fs::recursive_directory_iterator it(folder, fs::directory_options::none, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::file_status s = it->symlink_status(ec);
        if (ec) {
            break;
        }
        std::string rel;
        try {
            rel = pathUtf8(fs::relative(it->path(), folder));
        } catch (const std::exception&) {
            rel = "?";
        }
        std::ranges::replace(rel, '\\', '/');
        if (isLinkStatus(s) || !resolvesInside(it->path(), root)) {
            why = "data\\sounds\\" + rel + " isn't the mod's own (a link)";
            return {};
        }
        if (fs::is_directory(s)) {
            if (it.depth() + 1 > kMaxModSoundDepth) {
                why = "data\\sounds\\" + rel + ": folders go at most " + std::to_string(kMaxModSoundDepth) + " deep";
                return {};
            }
            continue;
        }
        const std::string leaf = util::lowered(pathUtf8(it->path().filename()));
        if (it.depth() == 0 && leaf == kModSoundSettingsFile && fs::is_regular_file(s)) {
            // Its numbers file, read once here. (Two of it, in two cases where names have case: which
            // one is meant isn't known, so neither.)
            if (settings) {
                why = "data\\sounds\\" + rel + ": a second " + std::string(kModSoundSettingsFile) + " (names differing in case only)";
                return {};
            }
            const std::uintmax_t size = fs::file_size(it->path(), ec);
            if (ec || size > kMaxModSoundSettingsBytes) {
                why = "data\\sounds\\" + rel + (ec ? std::string(" can't be read") : ": over " + std::to_string(kMaxModSoundSettingsBytes >> 10) + " KB");
                return {};
            }
            std::vector<std::uint8_t> bytes;
            try {
                bytes = readFileBytes(it->path());
            } catch (const std::exception&) {
                why = "data\\sounds\\" + rel + " can't be read";
                return {};
            }
            settings = parseModSoundSettings(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), why);
            if (!settings) {
                why = "data\\sounds\\" + rel + ": " + why;
                return {};
            }
            continue;
        }
        if (!fs::is_regular_file(s) || leaf.size() < 5 || !leaf.ends_with(".wav")) {
            continue; // (a .txt of the author's, desktop.ini...: not a sound)
        }
        if (sounds.size() >= kMaxModSounds) {
            why = "data\\sounds: more than " + std::to_string(kMaxModSounds) + " sounds";
            return {};
        }
        const std::uintmax_t size = fs::file_size(it->path(), ec);
        if (ec || size > kMaxModSoundFileBytes) {
            why = "data\\sounds\\" + rel + (ec ? std::string(" can't be read") : ": over " + std::to_string(kMaxModSoundFileBytes >> 20) + " MB");
            return {};
        }
        total += static_cast<std::size_t>(size);
        if (total > kMaxModSoundBankBytes) {
            why = "data\\sounds: over " + std::to_string(kMaxModSoundBankBytes >> 20) + " MB of sounds";
            return {};
        }
        std::string name = util::lowered(rel.substr(0, rel.size() - 4));
        if (std::string bad = checkModSoundName(name); !bad.empty()) {
            why = "data\\sounds\\" + rel + ": " + bad;
            return {};
        }
        std::vector<std::uint8_t> bytes;
        try {
            bytes = readFileBytes(it->path());
        } catch (const std::exception&) {
            why = "data\\sounds\\" + rel + " can't be read";
            return {};
        }
        if (std::string bad = checkModSoundWav(bytes); !bad.empty()) {
            why = "data\\sounds\\" + rel + ": " + bad;
            return {};
        }
        sounds.emplace_back(std::move(name), std::move(bytes));
    }
    if (ec) {
        why = "data\\sounds can't be read";
        return {};
    }
    if (sounds.empty()) {
        if (settings && !settings->empty()) {
            why = "data\\sounds\\" + std::string(kModSoundSettingsFile) + ": " + settings->begin()->first + " isn't one of the sounds (the folder has none)";
        }
        return {};
    }
    std::vector<std::uint8_t> bank = writeModSoundBank(std::move(sounds), why, settings ? *settings : ModSoundSettingsTable{});
    if (!why.empty()) {
        why = "data\\sounds: " + why;
    }
    return bank;
}

audio::Pcm decodeModSound(std::span<const std::uint8_t> wav)
{
    std::size_t decoded = 0;
    std::string why;
    const auto info = wav.size() <= kMaxModSoundFileBytes ? wavHeader(wav, decoded, why) : std::nullopt;
    if (!info) {
        throw std::runtime_error(why.empty() ? "a sound's file is too big" : why);
    }
    const auto data = wav.subspan(info->dataOffset, info->dataSize);
    audio::Pcm pcm;
    pcm.rate = info->rate;
    pcm.channels = info->channels;
    pcm.samples.reserve(decoded / 2);
    switch (info->codec) {
    case audio::WavCodec::Pcm8:
        for (const std::uint8_t b : data) {
            pcm.samples.push_back(static_cast<std::int16_t>((static_cast<int>(b) - 128) * 256));
        }
        break;
    case audio::WavCodec::Pcm16:
        for (std::size_t i = 0; i + 1 < data.size(); i += 2) {
            pcm.samples.push_back(static_cast<std::int16_t>(data[i] | data[i + 1] << 8));
        }
        break;
    default:
        audio::decodeImaAdpcm(data, info->channels, info->blockAlign, pcm.samples);
        break;
    }
    pcm.samples.resize(pcm.samples.size() - pcm.samples.size() % pcm.channels); // (whole frames)
    if (pcm.samples.empty()) {
        throw std::runtime_error("a sound with no samples");
    }
    return pcm;
}

} // namespace nox::things

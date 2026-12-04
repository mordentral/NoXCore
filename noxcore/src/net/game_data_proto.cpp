// MSG_NOXCPP_GAMEDATA (game_data_proto.hpp).
#include "noxcore/net/game_data_proto.hpp"

#include "noxcore/net/messages.hpp"
#include "noxcore/util/bytes.hpp"

#include <algorithm>

namespace nox::net::gamedata {

namespace {

using util::putU16;
using util::putU32;
using util::u32At;

/// {0xF9, sub, u16 length, body}.
std::vector<std::uint8_t> frame(std::uint8_t sub, const std::vector<std::uint8_t>& body)
{
    std::vector<std::uint8_t> out;
    out.reserve(4 + body.size());
    out.push_back(static_cast<std::uint8_t>(Op::NoxcppGameData));
    out.push_back(sub);
    putU16(out, static_cast<std::uint16_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

std::optional<things::DataFile> kindOf(std::uint8_t b)
{
    if (b >= things::kDataFileCount) {
        return std::nullopt;
    }
    return static_cast<things::DataFile>(b);
}

} // namespace

std::vector<std::uint8_t> encodeSet(const Set& set)
{
    std::vector<std::uint8_t> body;
    putU32(body, set.hash);
    body.push_back(static_cast<std::uint8_t>(set.files.size()));
    for (const SetEntry& f : set.files) {
        body.push_back(static_cast<std::uint8_t>(f.kind));
        putU32(body, f.size);
        putU32(body, f.crc);
        putU32(body, f.merged);
        body.insert(body.end(), f.digest.begin(), f.digest.end());
    }
    return frame(kSet, body);
}

std::vector<std::uint8_t> encodeWant(std::span<const things::DataFile> kinds)
{
    std::vector<std::uint8_t> body;
    body.push_back(static_cast<std::uint8_t>(kinds.size()));
    for (const things::DataFile k : kinds) {
        body.push_back(static_cast<std::uint8_t>(k));
    }
    return frame(kWant, body);
}

std::vector<std::uint8_t> encodeChunk(things::DataFile kind, std::uint32_t offset, std::span<const std::uint8_t> bytes)
{
    std::vector<std::uint8_t> body;
    body.reserve(5 + bytes.size());
    body.push_back(static_cast<std::uint8_t>(kind));
    putU32(body, offset);
    body.insert(body.end(), bytes.begin(), bytes.end());
    return frame(kChunk, body);
}

std::optional<Framed> unframe(std::span<const std::uint8_t> m)
{
    if (m.size() < 4 || m[0] != static_cast<std::uint8_t>(Op::NoxcppGameData)) {
        return std::nullopt;
    }
    const std::size_t length = static_cast<std::size_t>(m[2]) | (static_cast<std::size_t>(m[3]) << 8);
    if (m.size() < 4 + length) {
        return std::nullopt;
    }
    return Framed{m[1], m.subspan(4, length)};
}

std::optional<Set> decodeSet(std::span<const std::uint8_t> rest)
{
    if (rest.size() < 5) {
        return std::nullopt;
    }
    Set s;
    s.hash = u32At(rest, 0);
    const std::size_t count = rest[4];
    constexpr std::size_t kEntry = 13 + 32; // (kind, size, CRC, merged, SHA-256)
    if (count == 0 || count > things::kDataFileCount || rest.size() != 5 + kEntry * count) {
        return std::nullopt;
    }
    std::size_t total = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t at = 5 + kEntry * i;
        const auto kind = kindOf(rest[at]);
        // (Each table once: a whole file or its override, never both.)
        if (!kind || std::ranges::any_of(s.files, [&](const SetEntry& e) { return things::dataTableOf(e.kind) == things::dataTableOf(*kind); })) {
            return std::nullopt;
        }
        SetEntry e{*kind, u32At(rest, at + 1), u32At(rest, at + 5), u32At(rest, at + 9), {}};
        std::copy_n(rest.begin() + static_cast<std::ptrdiff_t>(at + 13), e.digest.size(), e.digest.begin());
        if (e.size == 0 || e.size > things::dataFileMaxBytes(e.kind)) {
            return std::nullopt;
        }
        total += e.kind == things::DataFile::Sounds ? 0 : e.size; // (the sounds: their own cap)
        s.files.push_back(e);
    }
    if (total > things::kMaxDataFilesBytes) {
        return std::nullopt;
    }
    return s;
}

std::optional<std::vector<things::DataFile>> decodeWant(std::span<const std::uint8_t> rest)
{
    if (rest.empty() || rest.size() != 1u + rest[0] || rest[0] > things::kDataFileCount) {
        return std::nullopt;
    }
    std::vector<things::DataFile> out;
    for (std::size_t i = 1; i < rest.size(); ++i) {
        const auto kind = kindOf(rest[i]);
        if (!kind || std::ranges::find(out, *kind) != out.end()) {
            return std::nullopt;
        }
        out.push_back(*kind);
    }
    return out;
}

std::vector<std::uint8_t> encodeWantFrom(std::span<const WantFrom> files)
{
    std::vector<std::uint8_t> body;
    body.push_back(static_cast<std::uint8_t>(files.size()));
    for (const WantFrom& f : files) {
        body.push_back(static_cast<std::uint8_t>(f.kind));
        putU32(body, f.offset);
    }
    return frame(kWantFrom, body);
}

std::optional<std::vector<WantFrom>> decodeWantFrom(std::span<const std::uint8_t> rest)
{
    if (rest.empty() || rest.size() != 1u + 5u * rest[0] || rest[0] > things::kDataFileCount) {
        return std::nullopt;
    }
    std::vector<WantFrom> out;
    for (std::size_t i = 0; i < rest[0]; ++i) {
        const auto kind = kindOf(rest[1 + 5 * i]);
        if (!kind || std::ranges::any_of(out, [&](const WantFrom& w) { return w.kind == *kind; })) {
            return std::nullopt;
        }
        out.push_back({*kind, u32At(rest, 2 + 5 * i)});
    }
    return out;
}

std::optional<Chunk> decodeChunk(std::span<const std::uint8_t> rest)
{
    if (rest.size() < 6 || rest.size() > 5 + kChunkBytes) {
        return std::nullopt;
    }
    const auto kind = kindOf(rest[0]);
    if (!kind) {
        return std::nullopt;
    }
    return Chunk{*kind, u32At(rest, 1), rest.subspan(5)};
}

std::vector<std::uint8_t> encodeSound(const Sound& sound)
{
    const std::vector<std::uint8_t> body = {static_cast<std::uint8_t>(sound.index), static_cast<std::uint8_t>(sound.index >> 8),
                                            sound.volume, static_cast<std::uint8_t>(sound.pan), static_cast<std::uint8_t>(sound.own ? 1 : 0)};
    return frame(kSound, body);
}

void appendSound(std::vector<std::uint8_t>& out, const Sound& sound)
{
    // (encodeSound's bytes, put after what's there: a frame's sounds in one send, no vector each)
    out.insert(out.end(), {static_cast<std::uint8_t>(Op::NoxcppGameData), kSound, kSoundBytes, 0, static_cast<std::uint8_t>(sound.index),
                           static_cast<std::uint8_t>(sound.index >> 8), sound.volume, static_cast<std::uint8_t>(sound.pan),
                           static_cast<std::uint8_t>(sound.own ? 1 : 0)});
}

std::optional<Sound> decodeSound(std::span<const std::uint8_t> rest)
{
    if (rest.size() != kSoundBytes) {
        return std::nullopt;
    }
    Sound s;
    s.index = static_cast<std::uint16_t>(rest[0] | rest[1] << 8);
    s.volume = rest[2];
    s.pan = static_cast<std::int8_t>(rest[3]);
    s.own = (rest[4] & 1) != 0;
    // (The sounds a bank can hold; the loudness and pan the game's own sends can carry.)
    if (s.index >= things::kMaxModSounds || s.volume > 50 || s.pan < -50 || s.pan > 50 || (rest[4] & ~1u) != 0) {
        return std::nullopt;
    }
    return s;
}

} // namespace nox::net::gamedata

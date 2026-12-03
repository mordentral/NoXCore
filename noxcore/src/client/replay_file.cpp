// (noxcpp) Replays' files (replay_file.hpp): the header, the blocks and the trailer; the reader, the
// folder's rotation and the recorder's writer thread.
#include "noxcore/client/replay_file.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/map/map_file.hpp"

#include <zstd.h>

#include <algorithm>
#include <cstring>
#include <ctime>
#include <fstream>
#include <system_error>

namespace nox::client::replay {

namespace fs = std::filesystem;

namespace {

constexpr char kMagic[4] = {'N', 'X', 'R', 'P'};
constexpr char kBlockMagic[4] = {'N', 'X', 'R', 'B'};
constexpr char kIndexMagic[4] = {'N', 'X', 'R', 'I'};
constexpr char kEndMagic[4] = {'N', 'X', 'R', 'E'};
constexpr std::size_t kBlockHead = 20; // "NXRB" + 4 u32
constexpr std::size_t kFixedHead = 12; // "NXRP" u16 u16 u32
constexpr std::uint32_t kMaxHeader = 1u << 20;
// zstd's level for the blocks: measured on a 3-minute, 8-player arena game at 60 updates a second,
// 15 stores 14% less than 9 and 1% more than 19, a few ms a block on the writer's thread.
constexpr int kLevel = 15;
// What comes before the first map and the embedded files (a level 18 mod's game data: up to 80 MB,
// twice, as payloads and as files) at zstd's quick level: 15 takes about 2 s a 64 MB video.bag, a
// wait for the game's thread when the session ends soon after.
constexpr int kFastLevel = 3;

void putU8(std::vector<std::uint8_t>& out, std::uint8_t v)
{
    out.push_back(v);
}

void putU64(std::vector<std::uint8_t>& out, std::uint64_t v)
{
    for (int i = 0; i < 8; ++i) {
        out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
}

void putBytes(std::vector<std::uint8_t>& out, std::span<const std::uint8_t> b)
{
    putU16(out, static_cast<std::uint16_t>(std::min<std::size_t>(b.size(), 0xFFFF)));
    out.insert(out.end(), b.begin(), b.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(b.size(), 0xFFFF)));
}

void putVarint(std::vector<std::uint8_t>& out, std::uint32_t v)
{
    while (v >= 0x80) {
        out.push_back(static_cast<std::uint8_t>(v | 0x80));
        v >>= 7;
    }
    out.push_back(static_cast<std::uint8_t>(v));
}

std::uint32_t u32le(const std::uint8_t* p)
{
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) | (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint64_t u64le(const std::uint8_t* p)
{
    return static_cast<std::uint64_t>(u32le(p)) | (static_cast<std::uint64_t>(u32le(p + 4)) << 32);
}

std::vector<std::uint8_t> headerBytes(const Header& h)
{
    std::vector<std::uint8_t> rest;
    putU16(rest, h.clientLevel);
    putString(rest, h.build);
    putU64(rest, h.startUtc);
    putString(rest, h.player);
    putU16(rest, h.screenW);
    putU16(rest, h.screenH);
    putString(rest, h.host);
    putU8(rest, static_cast<std::uint8_t>(h.game));
    putBytes(rest, h.extended);
    putString(rest, h.map);
    putU32(rest, h.mapCrc);
    putU64(rest, h.typesHash);
    putString(rest, h.modeName);
    putU32(rest, h.gameFlags);
    putString(rest, h.language);
    std::vector<std::uint8_t> out(kMagic, kMagic + 4);
    putU16(out, h.format);
    putU16(out, h.flags);
    putU32(out, static_cast<std::uint32_t>(rest.size()));
    out.insert(out.end(), rest.begin(), rest.end());
    return out;
}

/// The header from a file's first bytes (`head`: at least kFixedHead); `size` its whole size.
std::optional<Header> parseHeader(std::span<const std::uint8_t> head, std::uint32_t& size, Problem& problem)
{
    problem = Problem::NotReplay;
    if (head.size() < kFixedHead || std::memcmp(head.data(), kMagic, 4) != 0) {
        return std::nullopt;
    }
    Header h;
    h.format = static_cast<std::uint16_t>(head[4] | (head[5] << 8));
    h.flags = static_cast<std::uint16_t>(head[6] | (head[7] << 8));
    const std::uint32_t rest = u32le(head.data() + 8);
    if (h.format > kFormat) {
        problem = Problem::NewerFormat;
        return std::nullopt;
    }
    if (h.format == 0 || rest > kMaxHeader || head.size() < kFixedHead + rest) {
        return std::nullopt;
    }
    size = static_cast<std::uint32_t>(kFixedHead + rest);
    Reader r{head.subspan(kFixedHead, rest)};
    h.clientLevel = r.u16();
    h.build = r.str();
    h.startUtc = r.u64();
    h.player = r.str();
    h.screenW = r.u16();
    h.screenH = r.u16();
    h.host = r.str();
    h.game = static_cast<GameKind>(r.u8());
    const std::uint16_t ext = r.u16();
    for (std::uint16_t i = 0; i < ext; ++i) {
        h.extended.push_back(r.u8());
    }
    h.map = r.str();
    h.mapCrc = r.u32();
    h.typesHash = r.u64();
    h.modeName = r.str();
    h.gameFlags = r.u32();
    h.language = r.str();
    if (r.bad) {
        return std::nullopt;
    }
    problem = Problem::None;
    return h;
}

/// Decompresses one block's stored bytes; false: damaged.
bool unpack(std::span<const std::uint8_t> stored, std::uint32_t rawSize, std::vector<std::uint8_t>& out)
{
    if (rawSize > kMaxBlockBytes) {
        return false;
    }
    out.resize(rawSize);
    const std::size_t got = ZSTD_decompress(out.data(), out.size(), stored.data(), stored.size());
    return !ZSTD_isError(got) && got == rawSize;
}

/// Each record of a raw block: fn(ms, kind, bytes). False: the block's records don't add up.
template <typename Fn>
bool eachRecord(std::span<const std::uint8_t> raw, Fn&& fn)
{
    std::size_t at = 0;
    while (at < raw.size()) {
        if (raw.size() - at < 6) {
            return false;
        }
        const std::uint32_t ms = u32le(raw.data() + at);
        const auto kind = static_cast<Kind>(raw[at + 4]);
        at += 5;
        std::uint32_t len = 0;
        int shift = 0;
        for (;;) {
            if (at >= raw.size() || shift > 28) {
                return false;
            }
            const std::uint8_t b = raw[at++];
            len |= static_cast<std::uint32_t>(b & 0x7F) << shift;
            shift += 7;
            if (!(b & 0x80)) {
                break;
            }
        }
        if (len > raw.size() - at) {
            return false;
        }
        fn(ms, kind, raw.subspan(at, len));
        at += len;
    }
    return true;
}

/// The whole file, or none.
std::optional<std::vector<std::uint8_t>> readAll(const fs::path& path)
{
    try {
        return readFileBytes(path);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

/// The blocks after the header, found by walking them; `end` where the walk stopped (the trailer,
/// or a damaged or cut-off block).
std::vector<BlockRef> walkBlocks(std::span<const std::uint8_t> file, std::size_t from, bool& damaged)
{
    std::vector<BlockRef> blocks;
    std::size_t at = from;
    damaged = false;
    while (at + kBlockHead <= file.size() && std::memcmp(file.data() + at, kBlockMagic, 4) == 0) {
        const std::uint32_t stored = u32le(file.data() + at + 8);
        if (stored > file.size() - at - kBlockHead) {
            damaged = true; // (cut off: the game ended while it was being written)
            break;
        }
        blocks.push_back({at, u32le(file.data() + at + 12), u32le(file.data() + at + 16)});
        at += kBlockHead + stored;
    }
    if (at + 4 <= file.size() && std::memcmp(file.data() + at, kIndexMagic, 4) != 0 && std::memcmp(file.data() + at, kBlockMagic, 4) != 0) {
        damaged = true;
    }
    return blocks;
}

void addPlayers(std::vector<std::string>& all, const std::vector<std::string>& now)
{
    for (const auto& n : now) {
        if (!n.empty() && std::ranges::find(all, n) == all.end()) {
            all.push_back(n);
        }
    }
}

void addMap(std::vector<MapRef>& maps, const MapRef& m)
{
    if (maps.empty() || !(maps.back() == m)) {
        maps.push_back(m);
    }
}

std::FILE* openFile(const fs::path& path, const char* mode)
{
#ifdef _WIN32
    std::wstring wmode(mode, mode + std::strlen(mode));
    return _wfopen(path.c_str(), wmode.c_str());
#else
    return std::fopen(path.c_str(), mode);
#endif
}

} // namespace

// ------------------------------------------------------------------------------------ bytes

void putU16(std::vector<std::uint8_t>& out, std::uint16_t v)
{
    out.push_back(static_cast<std::uint8_t>(v));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
}

void putU32(std::vector<std::uint8_t>& out, std::uint32_t v)
{
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
}

void putString(std::vector<std::uint8_t>& out, std::string_view s)
{
    putBytes(out, {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()});
}

std::uint8_t Reader::u8()
{
    if (at + 1 > b.size()) {
        bad = true;
        at = b.size();
        return 0;
    }
    return b[at++];
}

std::uint16_t Reader::u16()
{
    const std::uint16_t lo = u8();
    return static_cast<std::uint16_t>(lo | (u8() << 8));
}

std::uint32_t Reader::u32()
{
    const std::uint32_t lo = u16();
    return lo | (static_cast<std::uint32_t>(u16()) << 16);
}

std::uint64_t Reader::u64()
{
    const std::uint64_t lo = u32();
    return lo | (static_cast<std::uint64_t>(u32()) << 32);
}

std::string Reader::str()
{
    const std::uint16_t n = u16();
    if (at + n > b.size()) {
        bad = true;
        at = b.size();
        return {};
    }
    std::string s(reinterpret_cast<const char*>(b.data() + at), n);
    at += n;
    return s;
}

std::span<const std::uint8_t> Reader::rest()
{
    const auto r = b.subspan(at);
    at = b.size();
    return r;
}

std::vector<std::uint8_t> mapChangeBytes(const MapRef& map)
{
    std::vector<std::uint8_t> out;
    putString(out, map.name);
    putU32(out, map.crc);
    return out;
}

std::optional<MapRef> readMapChange(std::span<const std::uint8_t> bytes)
{
    Reader r{bytes};
    MapRef m;
    m.name = r.str();
    m.crc = r.u32();
    return r.bad ? std::nullopt : std::optional<MapRef>(m);
}

std::vector<std::uint8_t> playersBytes(std::span<const std::string> names)
{
    std::vector<std::uint8_t> out;
    putU16(out, static_cast<std::uint16_t>(names.size()));
    for (const auto& n : names) {
        putString(out, n);
    }
    return out;
}

std::vector<std::string> readPlayers(std::span<const std::uint8_t> bytes)
{
    Reader r{bytes};
    std::vector<std::string> names(r.u16());
    for (auto& n : names) {
        n = r.str();
    }
    if (r.bad) {
        names.clear();
    }
    return names;
}

// ------------------------------------------------------------------------------------ reading

Problem playable(const Header& h, std::uint16_t ourClientLevel, std::uint64_t ourTypesHash)
{
    if (h.format > kFormat) {
        return Problem::NewerFormat;
    }
    if (h.clientLevel > ourClientLevel) {
        return Problem::NewerClient;
    }
    if (h.typesHash != ourTypesHash) {
        return Problem::OtherTypes;
    }
    return Problem::None;
}

std::optional<Info> readInfo(const fs::path& path, Problem* problem, bool scan)
{
    Problem p = Problem::NotReplay;
    const auto setProblem = [&] {
        if (problem) {
            *problem = p;
        }
    };
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        setProblem();
        return std::nullopt;
    }
    in.seekg(0, std::ios::end);
    const std::uint64_t size = static_cast<std::uint64_t>(in.tellg());
    in.seekg(0);
    std::vector<std::uint8_t> head(static_cast<std::size_t>(std::min<std::uint64_t>(size, kFixedHead)));
    in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
    if (head.size() == kFixedHead && std::memcmp(head.data(), kMagic, 4) == 0) {
        const std::uint32_t rest = u32le(head.data() + 8);
        if (rest <= kMaxHeader && kFixedHead + rest <= size) {
            head.resize(kFixedHead + rest);
            in.read(reinterpret_cast<char*>(head.data() + kFixedHead), rest);
        }
    }
    std::uint32_t headSize = 0;
    auto header = parseHeader(head, headSize, p);
    if (!header) {
        setProblem();
        return std::nullopt;
    }
    Info info;
    info.path = path;
    info.header = std::move(*header);
    info.bytes = size;
    // The trailer: its offset and "NXRE" at the end.
    bool fromTrailer = false;
    if (size >= headSize + 12) {
        std::uint8_t end[12];
        in.seekg(static_cast<std::streamoff>(size - 12));
        in.read(reinterpret_cast<char*>(end), 12);
        const std::uint64_t at = u64le(end);
        if (in && std::memcmp(end + 8, kEndMagic, 4) == 0 && at >= headSize && at < size - 12 && size - 12 - at <= kMaxTrailerBytes) {
            std::vector<std::uint8_t> trailer(static_cast<std::size_t>(size - 12 - at));
            in.seekg(static_cast<std::streamoff>(at));
            in.read(reinterpret_cast<char*>(trailer.data()), static_cast<std::streamsize>(trailer.size()));
            Reader r{trailer};
            if (in && trailer.size() >= 4 && std::memcmp(trailer.data(), kIndexMagic, 4) == 0) {
                r.at = 4;
                const std::uint32_t n = r.u32();
                for (std::uint32_t i = 0; i < n && !r.bad; ++i) {
                    r.u64();
                    r.u32();
                    r.u32();
                }
                info.summary.lengthMs = r.u32();
                const std::uint16_t players = r.u16();
                for (std::uint16_t i = 0; i < players; ++i) {
                    info.summary.players.push_back(r.str());
                }
                const std::uint16_t maps = r.u16();
                for (std::uint16_t i = 0; i < maps; ++i) {
                    MapRef m;
                    m.name = r.str();
                    m.crc = r.u32();
                    info.summary.maps.push_back(m);
                }
                fromTrailer = !r.bad;
                info.summary.closed = fromTrailer;
            }
        }
    }
    if (!fromTrailer) {
        info.summary = {};
        if (scan) {
            // No trailer (the game ended without one): the blocks walked and read for it.
            in.close();
            if (const auto loaded = load(path)) {
                info.summary.lengthMs = loaded->lengthMs;
                for (const Record& r : loaded->records) {
                    if (r.kind == Kind::Players) {
                        addPlayers(info.summary.players, readPlayers(loaded->bytes(r)));
                    } else if (r.kind == Kind::MapChange) {
                        if (const auto m = readMapChange(loaded->bytes(r))) {
                            addMap(info.summary.maps, *m);
                        }
                    }
                }
                info.problem = loaded->problem;
            }
        }
        if (info.summary.maps.empty() && !info.header.map.empty()) {
            info.summary.maps.push_back({info.header.map, info.header.mapCrc});
        }
    }
    setProblem();
    return info;
}

const EmbeddedFile* Loaded::find(EmbeddedKind kind, std::string_view name, std::uint32_t crc, std::uint8_t dataKind) const
{
    for (const auto& f : files) {
        if (f.kind == kind && f.crc == crc && f.dataKind == dataKind && (name.empty() || f.name == name)) {
            return &f;
        }
    }
    return nullptr;
}

std::optional<Loaded> load(const fs::path& path, Problem* problem, std::uint64_t maxRawBytes, std::size_t maxRecords)
{
    Problem p = Problem::NotReplay;
    std::error_code ec;
    const std::uintmax_t fileSize = fs::file_size(path, ec);
    // (Bigger than any replay can be: never read whole.)
    const auto file = !ec && fileSize <= kMaxFileBytes ? readAll(path) : std::nullopt;
    if (!file) {
        if (problem) {
            *problem = p;
        }
        return std::nullopt;
    }
    std::uint32_t headSize = 0;
    auto header = parseHeader(*file, headSize, p);
    if (problem) {
        *problem = p;
    }
    if (!header) {
        return std::nullopt;
    }
    Loaded out;
    out.info.path = path;
    out.info.header = std::move(*header);
    out.info.bytes = file->size();
    bool damaged = false;
    const auto blocks = walkBlocks(*file, headSize, damaged);
    std::vector<std::uint8_t> raw;
    std::uint64_t rawTotal = 0; // (the records and the embedded files: a few bytes of zstd can claim gigabytes)
    for (const BlockRef& b : blocks) {
        const std::uint8_t* at = file->data() + b.offset;
        const std::uint32_t rawSize = u32le(at + 4);
        const std::uint32_t stored = u32le(at + 8);
        rawTotal += rawSize;
        if (rawTotal > maxRawBytes || !unpack({at + kBlockHead, stored}, rawSize, raw)) {
            damaged = true;
            break;
        }
        bool tooMany = false;
        const bool whole = eachRecord(raw, [&](std::uint32_t ms, Kind kind, std::span<const std::uint8_t> bytes) {
            if (tooMany || (kind == Kind::Embedded ? out.files.size() >= kMaxEmbedded : out.records.size() >= maxRecords)) {
                tooMany = true;
                return;
            }
            if (kind == Kind::Embedded) {
                Reader r{bytes};
                EmbeddedFile f;
                f.kind = static_cast<EmbeddedKind>(r.u8());
                f.name = r.str();
                f.crc = r.u32();
                f.dataKind = r.u8();
                const auto rest = r.rest();
                if (!r.bad) {
                    f.bytes.assign(rest.begin(), rest.end());
                    out.files.push_back(std::move(f));
                }
                return;
            }
            out.records.push_back({ms, kind, static_cast<std::uint32_t>(out.data.size()), static_cast<std::uint32_t>(bytes.size())});
            out.data.insert(out.data.end(), bytes.begin(), bytes.end());
            out.lengthMs = std::max(out.lengthMs, ms);
        });
        if (!whole || tooMany) {
            damaged = true;
            break;
        }
    }
    // (Records come in time order; a block's own order is kept as written.)
    out.problem = damaged ? Problem::Damaged : Problem::None;
    out.info.problem = out.problem;
    return out;
}

// ------------------------------------------------------------------------------------ the folder

fs::path folderOf(const fs::path& gameDir)
{
    return gameDir / kFolder;
}

std::vector<Info> list(const fs::path& folder, bool scan)
{
    std::vector<Info> out;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->path().extension() != kExtension) {
            continue;
        }
        Problem p = Problem::None;
        if (auto info = readInfo(it->path(), &p, scan)) {
            out.push_back(std::move(*info));
        } else {
            Info bad;
            bad.path = it->path();
            bad.problem = p;
            bad.bytes = it->file_size(ec);
            out.push_back(std::move(bad));
        }
    }
    std::ranges::sort(out, [](const Info& a, const Info& b) {
        if (a.header.startUtc != b.header.startUtc) {
            return a.header.startUtc > b.header.startUtc;
        }
        return a.path.filename() > b.path.filename();
    });
    return out;
}

bool setKept(const fs::path& path, bool kept)
{
    std::FILE* f = openFile(path, "r+b");
    if (!f) {
        return false;
    }
    std::uint8_t head[kFixedHead];
    bool ok = std::fread(head, 1, kFixedHead, f) == kFixedHead && std::memcmp(head, kMagic, 4) == 0;
    if (ok) {
        std::uint16_t flags = static_cast<std::uint16_t>(head[6] | (head[7] << 8));
        flags = kept ? static_cast<std::uint16_t>(flags | kKept) : static_cast<std::uint16_t>(flags & ~kKept);
        const std::uint8_t b[2] = {static_cast<std::uint8_t>(flags), static_cast<std::uint8_t>(flags >> 8)};
        ok = std::fseek(f, 6, SEEK_SET) == 0 && std::fwrite(b, 1, 2, f) == 2;
    }
    ok = std::fclose(f) == 0 && ok;
    return ok;
}

bool remove(const fs::path& path)
{
    std::error_code ec;
    return fs::remove(path, ec) && !ec;
}

int rotate(const fs::path& folder, int keepLast, std::uint64_t keepBytes, const fs::path& except)
{
    // (Newest first; a file without its trailer isn't walked: its header says all the rotation needs.)
    std::vector<Info> all = list(folder, false);
    int count = 0;
    std::uint64_t bytes = 0;
    int removed = 0;
    std::error_code ec;
    for (const Info& i : all) {
        // (Kept ones stay, and files this build can't read: not a replay, or a newer NoX Core's.)
        if (i.header.kept() || i.problem == Problem::NotReplay || i.problem == Problem::NewerFormat) {
            continue;
        }
        const bool current = !except.empty() && fs::equivalent(i.path, except, ec);
        if (!current && (count >= keepLast || bytes + i.bytes > keepBytes)) {
            removed += replay::remove(i.path) ? 1 : 0;
            continue;
        }
        ++count;
        bytes += i.bytes;
    }
    return removed;
}

std::string fileNameFor(std::uint64_t startUtc, std::string_view map)
{
    const auto tt = static_cast<std::time_t>(startUtc);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &tt);
#else
    localtime_r(&tt, &tm);
#endif
    char when[32];
    std::strftime(when, sizeof(when), "%Y-%m-%d_%H-%M-%S", &tm);
    std::string name = when;
    std::string stem;
    for (const char c : map) {
        if (stem.size() >= 40) {
            break;
        }
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        stem.push_back(plain ? c : '_');
    }
    if (!stem.empty()) {
        name += "_" + stem;
    }
    return name + kExtension;
}

// ------------------------------------------------------------------------------------ the writer

Writer::Writer(Options options)
    : options_(std::move(options))
{
    current_.reserve(kBlockBytes + 8192);
    options_.header.format = kFormat;
    thread_ = std::thread([this] { run(); });
}

Writer::~Writer()
{
    close(lastMs_);
    {
        std::lock_guard lock(mutex_);
        quit_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) {
        thread_.join();
    }
}

void Writer::add(std::uint32_t ms, Kind kind, std::span<const std::uint8_t> bytes)
{
    if (closed_ || stopped_.load(std::memory_order_relaxed)) {
        return;
    }
    if (current_.empty()) {
        currentFirst_ = ms;
    }
    lastMs_ = currentLast_ = ms;
    const std::size_t before = current_.size();
    putU32(current_, ms);
    current_.push_back(static_cast<std::uint8_t>(kind));
    putVarint(current_, static_cast<std::uint32_t>(bytes.size()));
    current_.insert(current_.end(), bytes.begin(), bytes.end());
    raw_ += current_.size() - before;
    if (!started_) {
        if (earlyBytes_ + current_.size() > kMaxUnstarted) {
            stopped_ = true; // (no map in all that: let go)
            current_.clear();
            early_.clear();
            earlyBytes_ = 0;
            return;
        }
        if (current_.size() >= kBlockBytes) {
            // (Held as a block of its own, written after the header: no block past the reader's
            // kMaxBlockBytes, whatever comes before the first map.)
            Job job;
            job.type = Job::Block;
            job.firstMs = currentFirst_;
            job.lastMs = currentLast_;
            job.bytes.swap(current_);
            job.fast = true;
            earlyBytes_ += job.bytes.size();
            early_.push_back(std::move(job));
            current_.reserve(kBlockBytes + 8192);
        }
        return;
    }
    if (current_.size() >= kBlockBytes) {
        handOver();
    }
}

void Writer::tick(std::uint32_t ms)
{
    if (started_ && !closed_ && !current_.empty() && ms - currentFirst_ >= kFlushMs) {
        handOver();
    }
}

void Writer::handOver()
{
    if (current_.empty()) {
        return;
    }
    Job job;
    job.type = Job::Block;
    job.firstMs = currentFirst_;
    job.lastMs = currentLast_;
    job.bytes.swap(current_);
    {
        std::lock_guard lock(mutex_);
        if (pending_ + job.bytes.size() > kMaxPending) {
            stopped_ = true; // (the writer thread fell far behind: the recording ends here)
            job.bytes.clear();
            current_.swap(job.bytes);
            return;
        }
        if (!spare_.empty()) {
            current_.swap(spare_.back());
            spare_.pop_back();
        }
        pending_ += job.bytes.size();
        job.counted = true;
        jobs_.push_back(std::move(job));
    }
    if (current_.capacity() < kBlockBytes) {
        current_.reserve(kBlockBytes + 8192);
    }
    cv_.notify_one();
}

void Writer::push(Job job)
{
    // (The header, the blocks from before the first map, embedded files, the trailer: outside
    // kMaxPending, which is for the game's blocks: each of these has its own bound.)
    {
        std::lock_guard lock(mutex_);
        jobs_.push_back(std::move(job));
    }
    cv_.notify_one();
}

void Writer::mapChanged(std::uint32_t ms, MapLoaded loaded)
{
    if (closed_ || stopped_.load()) {
        return;
    }
    if (!started_) {
        // The file made with this map, ahead of everything recorded so far.
        started_ = true;
        options_.header.map = loaded.map.name;
        options_.header.mapCrc = loaded.map.crc;
        options_.header.modeName = loaded.modeName;
        options_.header.gameFlags = loaded.gameFlags;
        options_.header.extended = loaded.extended;
        if (kept_) {
            options_.header.flags |= kKept;
        }
        Job open;
        open.type = Job::Open;
        open.bytes = headerBytes(options_.header);
        {
            std::lock_guard lock(mutex_);
            const std::string name = fileNameFor(options_.header.startUtc, loaded.map.name);
            file_ = options_.folder / name;
            std::error_code ec;
            for (int n = 2; fs::exists(file_, ec) && n < 100; ++n) {
                file_ = options_.folder / (fs::path(name).stem().string() + "-" + std::to_string(n) + kExtension);
            }
        }
        push(std::move(open));
        for (Job& early : early_) {
            push(std::move(early));
        }
        early_.clear();
        earlyBytes_ = 0;
    }
    addMap(maps_, loaded.map);
    add(ms, Kind::MapChange, mapChangeBytes(loaded.map));
    if (!loaded.file.empty()) {
        Job job;
        job.type = Job::EmbedMap;
        job.map = loaded.map;
        job.file = std::move(loaded.file);
        job.stockFile = std::move(loaded.stockFile);
        push(std::move(job));
    }
}

void Writer::embed(EmbeddedKind kind, std::string name, std::uint32_t crc, std::uint8_t dataKind, std::vector<std::uint8_t> bytes)
{
    if (closed_ || stopped_.load()) {
        return;
    }
    Job job;
    job.type = Job::Embed;
    job.fast = true;
    std::vector<std::uint8_t> head;
    head.push_back(static_cast<std::uint8_t>(kind));
    putString(head, name);
    putU32(head, crc);
    head.push_back(dataKind);
    // (one record of its own, at 0 ms: the player looks embedded files up, wherever they are)
    putU32(job.bytes, 0);
    job.bytes.push_back(static_cast<std::uint8_t>(Kind::Embedded));
    putVarint(job.bytes, static_cast<std::uint32_t>(head.size() + bytes.size()));
    job.bytes.insert(job.bytes.end(), head.begin(), head.end());
    job.bytes.insert(job.bytes.end(), bytes.begin(), bytes.end());
    raw_ += job.bytes.size();
    if (!started_) {
        early_.push_back(std::move(job)); // (written after the header: mapChanged)
        return;
    }
    push(std::move(job));
}

void Writer::players(std::uint32_t ms, std::span<const std::string> names)
{
    auto bytes = playersBytes(names);
    if (bytes == lastPlayers_) {
        return;
    }
    lastPlayers_ = bytes;
    addPlayers(allPlayers_, {names.begin(), names.end()});
    add(ms, Kind::Players, bytes);
}

void Writer::setKept(bool kept)
{
    kept_ = kept;
    if (started_) {
        Job job;
        job.type = Job::Kept;
        job.flag = kept;
        push(std::move(job));
    }
}

void Writer::close(std::uint32_t ms)
{
    if (closed_) {
        return;
    }
    if (started_ && !stopped_.load()) {
        handOver();
    }
    closed_ = true;
    if (!started_) {
        early_.clear(); // (no map ever: nothing on disk)
        earlyBytes_ = 0;
        return;
    }
    Job job;
    job.type = Job::Close;
    putU32(job.bytes, std::max(ms, lastMs_));
    putU16(job.bytes, static_cast<std::uint16_t>(std::min<std::size_t>(allPlayers_.size(), 0xFFFF)));
    for (const auto& n : allPlayers_) {
        putString(job.bytes, n);
    }
    putU16(job.bytes, static_cast<std::uint16_t>(std::min<std::size_t>(maps_.size(), 0xFFFF)));
    for (const auto& m : maps_) {
        putString(job.bytes, m.name);
        putU32(job.bytes, m.crc);
    }
    push(std::move(job));
}

fs::path Writer::file() const
{
    std::lock_guard lock(mutex_);
    return file_;
}

void Writer::run()
{
    zstd_ = ZSTD_createCCtx();
    std::unique_lock lock(mutex_);
    for (;;) {
        cv_.wait(lock, [this] { return quit_ || !jobs_.empty(); });
        if (jobs_.empty()) {
            break; // (quit, everything done)
        }
        Job job = std::move(jobs_.front());
        jobs_.pop_front();
        const fs::path file = file_;
        lock.unlock();
        bool failed = false;
        switch (job.type) {
        case Job::Open: {
            std::error_code ec;
            fs::create_directories(options_.folder, ec);
            out_ = openFile(file, "wb");
            failed = !out_ || std::fwrite(job.bytes.data(), 1, job.bytes.size(), out_) != job.bytes.size() || std::fflush(out_) != 0;
            at_ = job.bytes.size();
            written_ = at_;
            if (!failed) {
                rotate(options_.folder, options_.keepLast, options_.keepBytes, file);
            }
            break;
        }
        case Job::Block:
        case Job::Embed:
            if (out_) {
                writeBlock(job.bytes, job.firstMs, job.lastMs, job.fast);
                failed = std::ferror(out_) != 0;
            }
            break;
        case Job::EmbedMap:
            // A stock map whose game file has the CRC is named only; any other map goes in whole.
            if (out_) {
                bool stock = false;
                if (!job.stockFile.empty()) {
                    try {
                        stock = map::loadMapFile(resolveNoCase(job.stockFile)).crc == job.map.crc;
                    } catch (const std::exception&) {
                    }
                }
                if (!stock) {
                    try {
                        const std::vector<std::uint8_t> bytes = readFileBytes(job.file);
                        std::vector<std::uint8_t> raw;
                        putU32(raw, 0);
                        raw.push_back(static_cast<std::uint8_t>(Kind::Embedded));
                        std::vector<std::uint8_t> head;
                        head.push_back(static_cast<std::uint8_t>(EmbeddedKind::Map));
                        putString(head, job.map.name);
                        putU32(head, job.map.crc);
                        head.push_back(0);
                        putVarint(raw, static_cast<std::uint32_t>(head.size() + bytes.size()));
                        raw.insert(raw.end(), head.begin(), head.end());
                        raw.insert(raw.end(), bytes.begin(), bytes.end());
                        writeBlock(raw, 0, 0, true);
                        failed = std::ferror(out_) != 0;
                    } catch (const std::exception&) {
                        // (the file gone: the replay then names the map only)
                    }
                }
            }
            break;
        case Job::Kept:
            if (out_) {
                const std::uint16_t flags = job.flag ? kKept : 0;
                const std::uint8_t b[2] = {static_cast<std::uint8_t>(flags), static_cast<std::uint8_t>(flags >> 8)};
                failed = std::fflush(out_) != 0 || std::fseek(out_, 6, SEEK_SET) != 0 || std::fwrite(b, 1, 2, out_) != 2 ||
                         std::fseek(out_, 0, SEEK_END) != 0;
            }
            break;
        case Job::Close:
            if (out_) {
                std::fflush(out_);
                std::vector<std::uint8_t> t(kIndexMagic, kIndexMagic + 4);
                putU32(t, static_cast<std::uint32_t>(index_.size()));
                for (const BlockRef& b : index_) {
                    putU64(t, b.offset);
                    putU32(t, b.firstMs);
                    putU32(t, b.lastMs);
                }
                t.insert(t.end(), job.bytes.begin(), job.bytes.end());
                putU64(t, at_);
                t.insert(t.end(), kEndMagic, kEndMagic + 4);
                std::fwrite(t.data(), 1, t.size(), out_);
                written_ = at_ + t.size();
                std::fclose(out_);
                out_ = nullptr;
            }
            break;
        }
        if (failed && out_) {
            std::fclose(out_);
            out_ = nullptr;
        }
        lock.lock();
        if (failed) {
            stopped_ = true;
        }
        if (job.counted) {
            pending_ -= std::min(pending_, job.bytes.size());
        }
        if (job.type == Job::Block && spare_.size() < 4) {
            job.bytes.clear();
            spare_.push_back(std::move(job.bytes));
        }
    }
    lock.unlock();
    if (out_) {
        std::fclose(out_);
        out_ = nullptr;
    }
    ZSTD_freeCCtx(static_cast<ZSTD_CCtx*>(zstd_));
    zstd_ = nullptr;
}

void Writer::writeBlock(std::span<const std::uint8_t> raw, std::uint32_t firstMs, std::uint32_t lastMs, bool fast)
{
    packed_.resize(ZSTD_compressBound(raw.size()));
    const std::size_t stored = ZSTD_compressCCtx(static_cast<ZSTD_CCtx*>(zstd_), packed_.data(), packed_.size(), raw.data(), raw.size(),
                                                 fast ? kFastLevel : kLevel);
    if (ZSTD_isError(stored)) {
        stopped_ = true;
        return;
    }
    std::vector<std::uint8_t> head(kBlockMagic, kBlockMagic + 4);
    putU32(head, static_cast<std::uint32_t>(raw.size()));
    putU32(head, static_cast<std::uint32_t>(stored));
    putU32(head, firstMs);
    putU32(head, lastMs);
    std::fwrite(head.data(), 1, head.size(), out_);
    std::fwrite(packed_.data(), 1, stored, out_);
    std::fflush(out_); // (in the system's hands: a crash of ours loses nothing written)
    index_.push_back({at_, firstMs, lastMs});
    at_ += head.size() + stored;
    written_ = at_;
}

} // namespace nox::client::replay

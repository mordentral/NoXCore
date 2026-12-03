// (noxcpp) Replays: a game as our client received it, kept in a file to watch again (noxsdl's Replays
// screen, --replay). What's kept is wire data: the payloads the transport hands the client's decoder
// (decrypted, in order, each once), so a replay plays on any later client that can still decode that
// protocol, whatever its internals. Recording is the client's own business: nothing new on the wire.
//
// The file (.nxrp), little-endian:
//
//   header   "NXRP"  u16 format (kFormat)  u16 flags (kKept: never rotated out; rewritten in place)
//            u32 the header's remaining size, then: u16 client level  str build  u64 UTC start
//            str player  u16 screen w, h  str host  u8 game kind (GameKind)  str extended reply
//            (lobby::encodeExtendedReply's bytes; empty: a stock host)  str first map  u32 its CRC
//            u64 types hash  str mode name  u32 game flags  str language
//            (str: u16 length, UTF-8. A later format may add fields at the header's end.)
//   blocks   "NXRB" u32 raw size  u32 stored size  u32 first ms  u32 last ms, then a zstd frame of
//            the raw bytes: records, each u32 ms since the start, u8 kind (Kind), varint length,
//            the bytes. A block is about kBlockBytes, or what came in kFlushMs.
//   trailer  "NXRI" u32 blocks, each u64 offset u32 first ms u32 last ms; u32 length (ms);
//            u16 players, each a str; u16 maps, each a str and u32 CRC; then u64 the trailer's
//            offset and "NXRE".
//
// A game that ends without the trailer (the program killed, a crash) loses at most kFlushMs: the
// blocks delimit themselves, and the reader finds them by walking the file (scanning).
//
// Maps are named by name and CRC: a stock map's file is the game's; any other (a custom map, a
// download, a mod's or a solo save's own copy) travels inside as an Embedded record, as do a mod's
// own game data files (the client may have them from its cache or its host, not the wire). A mode's
// UI scripts and pictures come over the wire: they're in the payloads already.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace nox::client::replay {

inline constexpr std::uint16_t kFormat = 1;
inline constexpr std::uint16_t kKept = 1; ///< header flag: never rotated out
inline constexpr const char* kExtension = ".nxrp";
inline constexpr const char* kFolder = "replays"; ///< beside Save\ in the game's folder
/// A block's raw size before it's handed to the writer's thread.
inline constexpr std::size_t kBlockBytes = 64 * 1024;
/// The longest a record waits in memory before its block is written (what a crash loses).
inline constexpr std::uint32_t kFlushMs = 10'000;
/// Rotation (see rotate): the newest kKeepLast replays that aren't kept, and of those at most
/// kKeepBytes together.
inline constexpr int kKeepLast = 20;
inline constexpr std::uint64_t kKeepBytes = 256ull << 20;
/// The most a reader decompresses of one replay (its records and embedded files together), and of
/// one block (a mod's video.bag, 64 MB at most, is one embedded record: its block a little more).
inline constexpr std::uint64_t kMaxRawBytes = 512ull << 20;
inline constexpr std::uint32_t kMaxBlockBytes = (64u << 20) + (1u << 20);
/// The biggest file a reader takes for a replay (its blocks can't come to much more than their raw
/// bytes), and the most a trailer may have.
inline constexpr std::uint64_t kMaxFileBytes = kMaxRawBytes + (kMaxRawBytes >> 3);
inline constexpr std::uint64_t kMaxTrailerBytes = 16u << 20;
/// The most records and embedded files a reader takes (a day of a 60 Hz game is about 5 million
/// records; a record can be 6 bytes, so the raw cap alone would allow tens of millions).
inline constexpr std::size_t kMaxRecords = 8u << 20;
inline constexpr std::size_t kMaxEmbedded = 4096;

enum class Kind : std::uint8_t {
    PayloadIn = 1, ///< a payload from the server, as the decoder takes it
    PayloadOut = 2, ///< (kept for later: our own messages; not written now)
    HostCall = 3,  ///< a direct call from our own host into its client (noxsdl encodes them)
    MapChange = 4, ///< str name, u32 CRC: the client loaded that map
    Marker = 5,    ///< str note (a moment marked)
    Embedded = 6,  ///< an embedded file: u8 EmbeddedKind, str name, u32 CRC, u8 data kind, bytes
    Players = 7,   ///< u16 count, each a str: the game's players as they are now
};

enum class EmbeddedKind : std::uint8_t {
    Map = 1,      ///< a .map file (name: its stem)
    GameData = 2, ///< a mod's game data file (things::DataFile in the data kind)
};

enum class GameKind : std::uint8_t {
    Joined = 0, ///< a game on another host (NoX Core's or GAME.EXE's)
    Hosted = 1, ///< a game this program hosts (Host, co-op host)
    Solo = 2,   ///< a solo game
};

struct Header {
    std::uint16_t format = kFormat;
    std::uint16_t flags = 0;
    std::uint16_t clientLevel = 0;
    std::string build;            ///< the package's name, or "source build"
    std::uint64_t startUtc = 0;   ///< seconds since 1970
    std::string player;           ///< our name
    std::uint16_t screenW = 0, screenH = 0;
    std::string host;             ///< the address joined ("" for our own game)
    GameKind game = GameKind::Joined;
    std::vector<std::uint8_t> extended; ///< the host's extended reply, encoded (empty: a stock host)
    std::string map;              ///< the first map
    std::uint32_t mapCrc = 0;
    std::uint64_t typesHash = 0;  ///< our content packs' added object types when recorded (0: none)
    std::string modeName;         ///< a NoX Core host's mode name ("" none: gameFlags says)
    std::uint32_t gameFlags = 0;
    std::string language;
    bool kept() const noexcept { return (flags & kKept) != 0; }
};

struct MapRef {
    std::string name;
    std::uint32_t crc = 0;
    bool operator==(const MapRef&) const = default;
};

/// What the list shows of a replay without decoding it: its trailer's, or a scan's.
struct Summary {
    std::uint32_t lengthMs = 0;
    std::vector<std::string> players;
    std::vector<MapRef> maps;
    bool closed = false; ///< it had its trailer (false: the game ended without one: scanned)
};

struct BlockRef {
    std::uint64_t offset = 0; ///< of its "NXRB"
    std::uint32_t firstMs = 0, lastMs = 0;
};

/// Why a replay can't be played (None: it can).
enum class Problem : std::uint8_t {
    None,
    NotReplay,   ///< not a replay, or its header is damaged
    NewerFormat, ///< written by a newer NoX Core (a later file format)
    NewerClient, ///< recorded by a newer NoX Core (a later client level)
    OtherTypes,  ///< recorded with content packs that add other object types than ours
    Damaged,     ///< a block couldn't be read (what came before it plays)
};

struct Info {
    std::filesystem::path path;
    Header header;
    Summary summary;
    std::uint64_t bytes = 0;
    Problem problem = Problem::None;
};

/// A replay's header (and blocks, summary) read; none (with `problem` NotReplay or NewerFormat) when
/// it isn't one we can read. `scan`: a file without its trailer is walked for its blocks and
/// summary (decompressing them); off, its summary is left empty.
std::optional<Info> readInfo(const std::filesystem::path& path, Problem* problem = nullptr, bool scan = true);
/// Whether a replay of this header plays here: our format, client level and object types.
Problem playable(const Header& h, std::uint16_t ourClientLevel, std::uint64_t ourTypesHash);

/// One record in a loaded replay.
struct Record {
    std::uint32_t ms = 0;
    Kind kind = Kind::PayloadIn;
    std::uint32_t offset = 0; ///< in Loaded::data
    std::uint32_t size = 0;
};

struct EmbeddedFile {
    EmbeddedKind kind = EmbeddedKind::Map;
    std::string name;
    std::uint32_t crc = 0;
    std::uint8_t dataKind = 0;
    std::vector<std::uint8_t> bytes;
};

/// A whole replay in memory (records in order; embedded files apart from them).
struct Loaded {
    Info info;
    std::vector<std::uint8_t> data;
    std::vector<Record> records;
    std::vector<EmbeddedFile> files;
    std::uint32_t lengthMs = 0;
    Problem problem = Problem::None; ///< Damaged: a block couldn't be read (records end there)
    std::span<const std::uint8_t> bytes(const Record& r) const { return {data.data() + r.offset, r.size}; }
    const EmbeddedFile* find(EmbeddedKind kind, std::string_view name, std::uint32_t crc, std::uint8_t dataKind = 0) const;
};

/// Reads every block of a replay; none when it isn't a replay (`problem` says, NotReplay or
/// NewerFormat). A damaged block ends the records there (problem Damaged, the rest kept), as does
/// one past `maxRawBytes` of records and embedded files together, `maxRecords` records or
/// kMaxEmbedded embedded files.
std::optional<Loaded> load(const std::filesystem::path& path, Problem* problem = nullptr, std::uint64_t maxRawBytes = kMaxRawBytes,
                           std::size_t maxRecords = kMaxRecords);

// ---- record bytes
void putU16(std::vector<std::uint8_t>& out, std::uint16_t v);
void putU32(std::vector<std::uint8_t>& out, std::uint32_t v);
void putString(std::vector<std::uint8_t>& out, std::string_view s);
/// A reader over a record's bytes: values past its end read 0 / "" and set `bad`.
struct Reader {
    std::span<const std::uint8_t> b;
    std::size_t at = 0;
    bool bad = false;
    std::uint8_t u8();
    std::uint16_t u16();
    std::uint32_t u32();
    std::uint64_t u64();
    std::string str();
    std::span<const std::uint8_t> rest();
};
/// A MapChange record's bytes, and back.
std::vector<std::uint8_t> mapChangeBytes(const MapRef& map);
std::optional<MapRef> readMapChange(std::span<const std::uint8_t> bytes);
std::vector<std::uint8_t> playersBytes(std::span<const std::string> names);
std::vector<std::string> readPlayers(std::span<const std::uint8_t> bytes);

// ---- the folder
/// The replays' folder for the game folder `gameDir`.
std::filesystem::path folderOf(const std::filesystem::path& gameDir);
/// The replays there, newest first (by their start), with their summaries (a file without its
/// trailer scanned, unless `scan` is off). Unreadable ones are listed too, their problem set.
std::vector<Info> list(const std::filesystem::path& folder, bool scan = true);
/// Marks a replay kept (never rotated out) or not: its header's flag, in place. False: it couldn't.
bool setKept(const std::filesystem::path& path, bool kept);
/// Deletes a replay. False: it couldn't.
bool remove(const std::filesystem::path& path);
/// The rotation: replays that aren't kept, oldest first, deleted till at most `keepLast` and
/// `keepBytes` of them are left; `except` (the one being written) never. How many went.
int rotate(const std::filesystem::path& folder, int keepLast = kKeepLast, std::uint64_t keepBytes = kKeepBytes,
           const std::filesystem::path& except = {});
/// "2026-12-03_14-25-01_<map>.nxrp" for a start (local time) and a map.
std::string fileNameFor(std::uint64_t startUtc, std::string_view map);

/// The recorder: records added on the game's thread go to the file on a thread of its own.
///
/// Nothing reaches the disk before the game's first map is known (begin): a join that never gets
/// into a game leaves no file. Then the file is made (its header, the rotation run), and each block
/// is handed over as it fills to kBlockBytes or kFlushMs after its first record (tick). The game's
/// thread only appends to a buffer kept from block to block (no allocation once it has grown);
/// compression and writing are the writer thread's. At most kMaxPending bytes of the game's blocks
/// wait for it (more: the recording stops, with a log line). Before the first map the records are
/// held in blocks of kBlockBytes, at most kMaxUnstarted of them (a level 18 mod's game data comes
/// then, up to things::kMaxDataFilesBytes over the wire); they and the embedded files go to the
/// writer with the header, outside kMaxPending (each bounded by its own cap).
class Writer {
public:
    static constexpr std::size_t kMaxPending = 16u << 20;
    static constexpr std::size_t kMaxUnstarted = 96u << 20;
    struct Options {
        std::filesystem::path folder;
        Header header; ///< all but the map, mode and game flags (begin's)
        int keepLast = kKeepLast;
        std::uint64_t keepBytes = kKeepBytes;
    };
    explicit Writer(Options options);
    /// The file closed (its trailer written), if it was made.
    ~Writer();
    Writer(const Writer&) = delete;
    Writer& operator=(const Writer&) = delete;

    /// A record at `ms` since the start (the game's thread).
    void add(std::uint32_t ms, Kind kind, std::span<const std::uint8_t> bytes);
    /// A map the client loaded (mapChanged).
    struct MapLoaded {
        MapRef map;
        std::filesystem::path file;      ///< the file the client read (the maps folder's, a download, a solo or mod copy)
        std::filesystem::path stockFile; ///< the game's own file of that name, for a stock map's name (else empty)
        std::string modeName;            ///< the header's, the first time (a NoX Core host's mode)
        std::uint32_t gameFlags = 0;
        std::vector<std::uint8_t> extended; ///< the host's extended reply, encoded (empty: a stock host)
    };
    /// The client loaded a map: a MapChange record, and the first time, the file made with it as the
    /// header's map (and the mode, the host's reply). The map's file is embedded unless the game's own
    /// stock file of its name has its CRC (checked on the writer's thread).
    void mapChanged(std::uint32_t ms, MapLoaded loaded);
    /// A file embedded (a mod's game data file), on the writer's thread.
    void embed(EmbeddedKind kind, std::string name, std::uint32_t crc, std::uint8_t dataKind, std::vector<std::uint8_t> bytes);
    /// The players now (a Players record when they changed).
    void players(std::uint32_t ms, std::span<const std::string> names);
    /// Each frame: the block handed over once it's kFlushMs old.
    void tick(std::uint32_t ms);
    /// Kept or not (the header's flag, now or once the file is made).
    void setKept(bool kept);
    bool kept() const noexcept { return kept_; }
    /// The file closed now (later records are dropped).
    void close(std::uint32_t ms);
    /// The file (empty till the first map).
    std::filesystem::path file() const;
    /// Recording stopped (the writer thread fell behind, or the disk refused).
    bool stopped() const noexcept { return stopped_.load(); }
    /// What was written so far (for the log): bytes on disk, raw bytes recorded.
    std::uint64_t writtenBytes() const noexcept { return written_.load(); }
    std::uint64_t rawBytes() const noexcept { return raw_; }

private:
    struct Job {
        enum Type : std::uint8_t { Open, Block, Embed, EmbedMap, Kept, Close } type = Block;
        std::vector<std::uint8_t> bytes;
        MapRef map;                                  ///< EmbedMap's
        std::filesystem::path file, stockFile;       ///< EmbedMap's
        std::uint32_t firstMs = 0, lastMs = 0;
        bool flag = false;
        bool counted = false; ///< a game's block, in pending_ (kMaxPending)
        bool fast = false;    ///< what came before the first map: compressed quickly (it can be tens of MB)
    };
    void handOver();
    void push(Job job);
    void run();
    void writeBlock(std::span<const std::uint8_t> raw, std::uint32_t firstMs, std::uint32_t lastMs, bool fast = false);

    Options options_;
    std::vector<std::uint8_t> current_; ///< the block being filled (its capacity kept)
    std::uint32_t currentFirst_ = 0, currentLast_ = 0;
    bool started_ = false; ///< the file asked for (the first map)
    bool closed_ = false;
    bool kept_ = false;
    std::uint64_t raw_ = 0;
    std::vector<std::uint8_t> lastPlayers_;
    std::vector<std::string> allPlayers_;
    std::vector<MapRef> maps_;
    std::uint32_t lastMs_ = 0;
    std::vector<Job> early_; ///< blocks and files embedded before the first map: written after the header
    std::size_t earlyBytes_ = 0; ///< early_'s blocks' bytes (kMaxUnstarted, with current_)

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Job> jobs_;
    std::vector<std::vector<std::uint8_t>> spare_; ///< blocks' buffers back from the thread
    std::size_t pending_ = 0;
    bool quit_ = false;
    std::atomic<bool> stopped_{false};
    std::atomic<std::uint64_t> written_{0};
    std::filesystem::path file_;
    // The writer thread's own.
    std::FILE* out_ = nullptr;
    std::vector<BlockRef> index_;
    std::vector<std::uint8_t> packed_;
    void* zstd_ = nullptr;
    std::uint64_t at_ = 0;
    std::thread thread_;
};

} // namespace nox::client::replay

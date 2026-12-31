// The image pack (.nxp): video.bag's images kept for fast random access and for higher
// resolutions, beside video.bag, which stays what the stock client (and for now noxsdl) reads.
// The server never reads images, so a pack changes nothing on the wire.
//
// What it fixes in video.bag: images there are packed into NXZ segments, so reading one
// decompresses its whole segment; colour is 16-bit; and one image pixel is one world unit, so a
// bigger image would draw bigger instead of sharper. Here every image is compressed on its own
// (zstd, which decompresses at GB/s), stored as 8-bit RGBA with its material and edge planes,
// and carries its size in original pixels (logical) apart from the stored resolution, so an
// image upscaled 2x or 4x drops in over the original with the same metadata.
//
// Slots are video.idx's image indexes (thing.bin and the maps name images by that index), so a
// pack built from video.bag has a slot for every image, and a tool replacing images (the
// upscaler) writes a new pack copying the untouched slots' bytes as they are
// (ImagePackWriter::putStored).
//
// File, little endian:
//   header (64 bytes)
//     char[8] magic "NOXPACK" 0x1A
//     u32 version (4; readers take the earlier ones too: version 2 added kCodecZstdGradient, 3
//                  kCodecBc7, 4 kCodecGrey and kCodecMotion; the writer stamps what the entries need)
//     u32 imageCount       slots, one per video.idx image
//     u64 indexOffset      imageCount entries of 64 bytes
//     u64 namesOffset      the images' names back to back (entries point into them)
//     u32 namesSize
//     u32 sourceImages     video.idx's image count when built (0 if unknown)
//     u32 sourceIdxCrc     CRC-32 of the video.idx it was built from (0 if unknown)
//     u32 flags            kPackSourceKeys: the entries carry sourceKey; kPackSourceBoxes: the
//                          source boxes below are there; kPackInBetweens: the in-betweens below
//                          are there; kPackRates: the in-betweens with an odd `at` are only for
//                          60 pictures a second, those with an even one for 30 too; kPackDictionary: the dictionary
//                          below is there; else 0
//     u64 boxesOffset      with kPackSourceBoxes or kPackInBetweens: the source boxes, then the
//                          in-betweens; else 0
//     u32 boxesCount       with kPackSourceBoxes: how many; else 0
//     u32 inBetweens       with kPackInBetweens: how many; else 0 (reserved, zero, before them)
//   image data: each image's stored bytes, anywhere after the header
//   names, then the index (the writer streams the data and ends with these), then the source
//   boxes and the in-betweens if any
//
//   entry (64 bytes)
//     u64 offset           stored bytes' file offset
//     u32 storedSize       as stored (compressed)
//     u32 rawSize          once decompressed
//     u32 crc              CRC-32 of the raw bytes
//     u32 nameOffset       into the names
//     u16 nameLength
//     u8  type             video.bag's image type (video/sprite.hpp)
//     u8  headerByte       byte 16 of the sprite header (meaning unknown; kept)
//     i32 width, height    in original pixels (logical)
//     i32 offsetX, offsetY draw offset, in original pixels
//     u32 pixelWidth, pixelHeight   stored resolution (width x scale ...)
//     u8  planes           kPlaneRgba | kPlaneMaterial | kPlaneEdge
//     u8  codec            kCodecStored, kCodecZstd, kCodecZstdGradient, kCodecBc7, kCodecGrey or
//                          kCodecMotion
//     u16 flags            kEntryPresent
//     u8  levels           kCodecBc7 and after: the colour mip levels (level 0 included); else 0
//     u32 sourceKey        with kPackSourceKeys: the video.idx entry the slot was made from
//                          (bagSourceKey: its name, type and sizes), 0 if unknown; else 0
//     u8[3] reserved
//
//   source box (20 bytes, in slot order, one a slot at most)
//     u32 slot
//     i32 offsetX, offsetY, width, height   the box of the video.bag image the slot replaces,
//                          in original pixels, where it isn't the entry's own (an HD frame with a
//                          crop of its own). A slot without one: the entry's own box is the
//                          original's (every slot of a pack from before they were kept).
//   The HD image is drawn at its own box; noxsdl cuts a thing sunk into the floor at the
//   original's bottom (Sprite::original, game_box.hpp), where the figure's feet are.
//   Readers that don't know them never look past the index; the version is unchanged.
//
//   in-between (16 bytes, right after the source boxes, by from, to, at)
//     u32 from, to         the slots of two original frames an animation shows one after the other
//                          (a loop's last and first too)
//     u32 slot             the image shown between them (a slot past video.idx's images), or
//                          kNoImage: nothing drawn (an item hidden behind the figure just then)
//     u32 at               when, as a share of the time between the two in 1/65536ths (1-65535):
//                          it's shown from then until the next one, or `to`
//   What makes an animation smoother than the game's 30 Hz: the originals stay the key frames, each
//   shown at the moment the game shows it, and these only fill the time from one to the next. Any
//   number a gap, none for most (those play as the game plays them), found by the pair of images,
//   not by the animation: noxsdl's in_between.hpp. Played backwards they're found by the pair the
//   other way round. Readers that don't know them never look past the index (version unchanged).
//
//   dictionary (after the in-betweens): u32 bytes, then those: a zstd dictionary what's kept as motion maps was
//   compressed with (they're small, and much alike).
//
//   A pack whose sourceIdxCrc isn't the game's video.idx's (a mod's or a translation's changed
//   images) is refused as a whole, unless it has source keys: then each slot whose key differs
//   from the game's image there is drawn from video.bag and the rest from the pack (noxsdl's
//   SpriteCache::setPack). The keys see a redraw by its sizes, which a picture redrawn with other
//   words almost always changes; a floor tile (always the same size) can't be told.
//
//   raw bytes (pixelWidth x pixelHeight = n): planar, R[n] G[n] B[n] A[n] (straight alpha), then
//   material[n] if kPlaneMaterial (0 plain colour, k = material slot k - 1: those pixels hold a
//   grey intensity the object's colour shades), then edge[n] if kPlaneEdge (0 leave what's
//   there, 1 the edge's own colour, 2 the floor being blended in). Planar compresses better than
//   interleaved RGBA for this art.
//
//   kCodecZstdGradient: before zstd, each of the R, G, B and A planes holds, per pixel, its value
//   minus the gradient prediction left + up - upleft (mod 256, 0 outside the image); the material
//   and edge planes are as they are. Undoing it is a running sum along each row, then adding the
//   row above. About a quarter smaller than plain zstd on the HD art; the writer keeps whichever
//   of the two is smaller. The CRC is of the raw bytes, as for the other codecs.
//
//   kCodecBc7: the colour as BC7 blocks, ready for the GPU (a quarter of RGBA's memory, nothing to
//   decode), with its mip chain, so a renderer uploads each level as a texture of its own. Raw
//   bytes, zstd-compressed as one frame: level 0's blocks, then level 1's ... (`levels` of them),
//   then material[n] if kPlaneMaterial and edge[n] if kPlaneEdge, at the full stored size, lossless
//   (no mips: they're labels). Level 0 is pixelWidth x pixelHeight; each next level is
//   ((w + 1) / 2) x ((h + 1) / 2), each pixel the alpha-weighted average of its 2x2 block (as
//   noxsdl's mips). A level's blocks cover it padded to multiples of 4 (the padding clear), in
//   rows of 4x4 blocks, 16 bytes each: bc7Levels() gives every level's sizes and offset.
//   Readers decode level 0 to RGBA on the CPU (bcdec) unless asked for the blocks only.
//
//   kCodecGrey: a picture with nothing but greys in it (material pixels and the painted shadow: what
//   the player wears). As kCodecBc7, but each level is its greys as BC4 blocks (8 bytes each), then
//   its alpha as BC4 blocks: truer than BC7 at little over half the size once compressed. Reading it
//   gives BC7 levels all the same (bc7_quick.hpp).
//
//   kCodecMotion: a picture between two others, kept as how the two move into it (motion_map.hpp);
//   its raw bytes are the map. Reading it reads the two and gives BC7 levels as any other.
#pragma once

#include "noxcore/util/text.hpp"
#include "noxcore/video/sprite.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace nox::video {

inline constexpr std::uint32_t kPackVersion = 4;
inline constexpr std::uint8_t kPlaneRgba = 1;
inline constexpr std::uint8_t kPlaneMaterial = 2;
inline constexpr std::uint8_t kPlaneEdge = 4;
inline constexpr std::uint8_t kCodecStored = 0;
inline constexpr std::uint8_t kCodecZstd = 1;
inline constexpr std::uint8_t kCodecZstdGradient = 2;
inline constexpr std::uint8_t kCodecBc7 = 3;
inline constexpr std::uint8_t kCodecGrey = 4;
inline constexpr std::uint8_t kCodecMotion = 5;
/// Whether a slot of this codec reads as BC7 levels (ImagePackReader::read's blocksOnly).
constexpr bool readsAsBc7(std::uint8_t codec) { return codec == kCodecBc7 || codec == kCodecGrey || codec == kCodecMotion; }
inline constexpr std::uint16_t kEntryPresent = 1;
inline constexpr std::uint32_t kPackSourceKeys = 1; ///< header flag: the entries carry sourceKey
inline constexpr std::uint32_t kPackSourceBoxes = 2; ///< header flag: source boxes after the index
inline constexpr std::uint32_t kPackInBetweens = 4; ///< header flag: in-betweens after the source boxes
inline constexpr std::uint32_t kPackRates = 8;      ///< header flag: an in-between with an odd `at` is one of the 60 a second alone
inline constexpr std::uint32_t kPackDictionary = 16; ///< header flag: a dictionary after the in-betweens
inline constexpr std::uint32_t kNoImage = 0xFFFFFFFFu; ///< PackInBetween::slot: nothing drawn

/// An image's box in original pixels: its draw offset and logical size.
struct PackBox {
    std::int32_t offsetX = 0;
    std::int32_t offsetY = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;

    bool operator==(const PackBox&) const = default;
};

/// An image shown between two original frames (see the file comment's in-between).
struct PackInBetween {
    static constexpr std::uint32_t kWhole = 65536; ///< `at`'s unit: this many to the whole gap

    std::uint32_t from = 0; ///< the original frame before it (its slot)
    std::uint32_t to = 0;   ///< and after it
    std::uint32_t slot = kNoImage;
    std::uint32_t at = 0;   ///< when it's first shown: 1 to kWhole - 1, of kWhole

    bool operator==(const PackInBetween&) const = default;
};

/// The order they're kept in: by pair, then as they're shown.
struct InBetweenOrder {
    bool operator()(const PackInBetween& a, const PackInBetween& b) const
    {
        return std::tie(a.from, a.to, a.at) < std::tie(b.from, b.to, b.at);
    }
};

/// A video.idx entry's fingerprint (FNV-1a over its name, type and the image's 16- and 8-bit
/// sizes; never 0): what a slot's sourceKey holds.
std::uint32_t bagSourceKey(std::string_view name, std::uint8_t type, std::uint32_t size16, std::uint32_t size8);

/// One BC7 mip level: its size in pixels, padded to whole 4x4 blocks, and where its blocks start
/// in the entry's raw bytes.
struct Bc7Level {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t paddedWidth = 0;
    std::uint32_t paddedHeight = 0;
    std::size_t offset = 0;
    std::size_t size = 0; ///< (paddedWidth / 4) * (paddedHeight / 4) * 16
};

/// The levels of a w x h image's BC7 mip chain (see the file comment), level 0 first.
std::vector<Bc7Level> bc7Levels(std::uint32_t width, std::uint32_t height, std::uint32_t levels);

/// BC7 blocks of a level to RGBA (paddedWidth x paddedHeight blocks, cropped to width x height).
std::vector<std::uint8_t> decodeBc7(std::span<const std::uint8_t> blocks, const Bc7Level& level);

/// One image as the pack keeps it.
struct PackImage {
    std::string name;
    std::uint8_t type = 0;
    std::uint8_t headerByte = 0;
    std::int32_t width = 0;   ///< original pixels (where and how big it draws)
    std::int32_t height = 0;
    std::int32_t offsetX = 0; ///< draw offset, original pixels
    std::int32_t offsetY = 0;
    std::int32_t pixelWidth = 0;  ///< stored resolution
    std::int32_t pixelHeight = 0;
    std::vector<std::uint8_t> rgba;     ///< pixelWidth * pixelHeight * 4, straight alpha
    std::vector<std::uint8_t> material; ///< empty, or one byte a pixel (see the file comment)
    std::vector<std::uint8_t> edgeMask; ///< empty, or one byte a pixel
    /// BC7 colour, level 0 first, each level's blocks as bc7Levels lays them out. Writing: set
    /// these (encoded by the caller) to store the image as kCodecBc7; `rgba` is then not stored.
    /// Reading a kCodecBc7 entry: filled, and `rgba` is level 0 decoded unless the read asked for
    /// the blocks only. Empty for the other codecs.
    std::vector<std::vector<std::uint8_t>> bc7;
    /// The box of the video.bag image this one replaces, where it isn't this one's own (see the
    /// file comment's source box); unset: this one's own box is the original's.
    std::optional<PackBox> original;

    /// A video.bag image at its own resolution.
    static PackImage fromDecoded(const DecodedImage& image, std::string name);
};

/// An index entry (see the file comment).
struct PackEntry {
    std::uint64_t offset = 0;
    std::uint32_t storedSize = 0;
    std::uint32_t rawSize = 0;
    std::uint32_t crc = 0;
    std::uint32_t nameOffset = 0;
    std::uint16_t nameLength = 0;
    std::uint8_t type = 0;
    std::uint8_t headerByte = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
    std::int32_t offsetX = 0;
    std::int32_t offsetY = 0;
    std::uint32_t pixelWidth = 0;
    std::uint32_t pixelHeight = 0;
    std::uint8_t planes = 0;
    std::uint8_t codec = 0;
    std::uint16_t flags = 0;
    std::uint8_t levels = 0; ///< kCodecBc7: mip levels stored
    std::uint32_t sourceKey = 0; ///< the video.idx entry it was made from (bagSourceKey), 0 unknown
    /// Which of the index's files has it (ImagePackIndex::files), and its slot there: its own number,
    /// but for the extra slots of packs laid over another (layerPacks). Not in the 64 bytes.
    std::uint8_t file = 0;
    std::uint32_t slot = 0;
    /// The box of the video.bag image the slot replaces, where it isn't the entry's own (the
    /// file comment's source box; not in the 64 bytes); unset: the entry's own box is the original's.
    std::optional<PackBox> sourceBox;

    bool present() const { return (flags & kEntryPresent) != 0; }
    /// Its own box: where and how big the image is drawn.
    PackBox box() const { return {offsetX, offsetY, width, height}; }
    /// The original (video.bag) image's box: what the game's own logic goes by.
    PackBox originalBox() const { return sourceBox.value_or(box()); }
};

/// An image compressed and ready to write: its entry (offset and name fields aside) and bytes.
/// Encoding is the slow part and needs no writer, so tools can encode on many threads and write
/// the results in order.
struct EncodedImage {
    PackEntry entry;
    std::string name;
    std::vector<std::uint8_t> stored;
};

/// Compresses an image (zstd at `level`, 1-22; 0 stores it uncompressed). With `gradient`, it is
/// also compressed through the gradient filter and the smaller of the two is kept (twice the
/// encoding time). An image with `bc7` levels is stored as kCodecBc7 (zstd at `level`, at least 1).
/// Throws FormatError if its planes or levels don't match its size.
EncodedImage encodePackImage(const PackImage& image, int level = 19, bool gradient = true);

struct MotionKey; // (motion_map.hpp)

/// What a pack says of its images: the index, the names, the source boxes and the in-betweens, read
/// once and never changed after, so any number of readers on any threads share one (ImagePackReader).
struct ImagePackIndex {
    struct File {
        std::filesystem::path path;
        std::array<std::uint8_t, 64> header{}; ///< as in the file (what tells another reader it's the same one)
        std::uint64_t size = 0; ///< (what its entries' offsets and sizes are checked against)
        std::vector<std::uint8_t> dictionary; ///< (kPackDictionary)
    };
    std::vector<File> files; ///< one; more from layerPacks, the undermost first
    std::uint32_t sourceImages = 0;
    std::uint32_t sourceIdxCrc = 0;
    std::uint32_t flags = 0;
    std::vector<PackEntry> entries;
    std::vector<PackInBetween> inBetweens;
    std::string names;

    std::string_view name(std::size_t index) const;
    long find(std::string_view name) const;

private:
    mutable std::once_flag named_;
    mutable std::unordered_map<std::string, std::uint32_t, util::ImageNameHash, util::ImageNameEqual> byName_; ///< (find's)
};

/// The most packs laid over one another.
inline constexpr std::size_t kMaxPackLayers = 16;

/// Packs laid over one another, the undermost first, read as if they were one: each video.idx image is the
/// uppermost pack's that has it, and what the packs have past video.idx's (named images, in-betweens' frames)
/// follows, numbered anew. Between two images only a pack's in-betweens that nothing over it replaces an end
/// of; a name two packs give is the upper one's. Nothing but the indexes is made: the images are read from
/// each pack's own file. Throws FormatError when they aren't of the same number of video.idx's images.
std::shared_ptr<const ImagePackIndex> layerPacks(std::span<const std::shared_ptr<const ImagePackIndex>> packs);

/// Reads a pack. Opening reads the header, index and names; each image is one read and one
/// decompression. Not thread-safe (one file handle): give each thread its own, on the first one's
/// index (index()), so there's one copy of it.
class ImagePackReader {
public:
    /// Throws FormatError / std::system_error.
    explicit ImagePackReader(const std::filesystem::path& path);
    /// Another reader of the index's file, or files (layerPacks), the index not read again. Throws
    /// FormatError when one isn't what it was read from any more (its header or size differs), and as above.
    explicit ImagePackReader(std::shared_ptr<const ImagePackIndex> index);

    /// Its index, for more readers of the same.
    std::shared_ptr<const ImagePackIndex> index() const { return index_; }

    std::uint32_t size() const { return static_cast<std::uint32_t>(index_->entries.size()); }
    std::uint32_t sourceImages() const { return index_->sourceImages; }
    std::uint32_t sourceIdxCrc() const { return index_->sourceIdxCrc; }
    /// Whether its entries carry sourceKey (kPackSourceKeys).
    bool sourceKeys() const { return (index_->flags & kPackSourceKeys) != 0; }
    /// Whether it keeps source boxes (kPackSourceBoxes): the entries' sourceBox where they have one.
    bool sourceBoxes() const { return (index_->flags & kPackSourceBoxes) != 0; }
    const PackEntry& entry(std::size_t index) const { return index_->entries.at(index); }
    /// Whether its in-betweens say which of them are for 60 pictures a second alone (kPackRates).
    bool rates() const { return (index_->flags & kPackRates) != 0; }
    /// Its in-betweens (kPackInBetweens), by from, to and at; and those from one image to another,
    /// in the order they're shown (none for most pairs).
    std::span<const PackInBetween> inBetweens() const { return index_->inBetweens; }
    std::span<const PackInBetween> inBetweens(std::uint32_t from, std::uint32_t to) const;
    std::string_view name(std::size_t index) const { return index_->name(index); }

    /// The image in slot `index`, or nullopt if the slot is empty. With `verify`, checks the
    /// CRC. A kCodecBc7 image comes with its `bc7` levels, and with level 0 decoded into `rgba`
    /// unless `blocksOnly` (a renderer that uploads the blocks as they are). Throws FormatError on
    /// corrupt data.
    std::optional<PackImage> read(std::size_t index, bool verify = false, bool blocksOnly = false);
    /// The slot's bytes as stored (for copying into another pack unchanged).
    std::vector<std::uint8_t> readStored(std::size_t index);

    /// Slot by name, case-insensitive and ignoring the extension, as VideoBag::findImage; or -1;
    /// the first filled slot of a name. (By an index of the names made at the first call.)
    long find(std::string_view name) const { return index_->find(name); }

private:
    /// (kCodecMotion) One of the two pictures an in-between is made of, its level 0 decoded: the last few are kept, as
    /// the next in-between is most often of the same two.
    std::shared_ptr<const MotionKey> keyImage(std::uint32_t index, const std::array<std::uint8_t, 3>& shadow);
    PackImage readMotion(std::size_t index, std::span<const std::uint8_t> raw, bool blocksOnly);

    std::vector<std::ifstream> files_; ///< the index's, in its order
    struct Dictionaries; ///< its files', ready for use
    std::shared_ptr<Dictionaries> dictionaries_;
    std::vector<std::pair<std::uint32_t, std::shared_ptr<const MotionKey>>> keys_; ///< keyImage's, the last used last
    std::shared_ptr<const ImagePackIndex> index_; ///< (never null)
};

/// Writes a pack: images in any order into their slots, then finish() writes the names and the
/// index. Slots never written are left empty. The file is complete only after finish().
class ImagePackWriter {
public:
    /// Throws std::system_error if the file can't be created.
    ImagePackWriter(const std::filesystem::path& path, std::uint32_t imageCount, std::uint32_t sourceImages = 0,
                    std::uint32_t sourceIdxCrc = 0);

    /// Compresses and writes an image into slot `index`.
    void put(std::uint32_t index, const PackImage& image, int level = 19);
    /// Writes an already encoded image.
    void put(std::uint32_t index, const EncodedImage& image);
    /// Copies a slot as stored: `entry` from another pack's index, `stored` its bytes.
    void putStored(std::uint32_t index, const PackEntry& entry, std::string_view name,
                   std::span<const std::uint8_t> stored);
    /// A filled slot's sourceKey (bagSourceKey of the video.idx entry it was made from), after its
    /// put (an empty slot's is ignored); any key set marks the pack kPackSourceKeys.
    void setSourceKey(std::uint32_t index, std::uint32_t key);
    /// A filled slot's original (video.bag) box, after its put (an empty slot's is ignored). Kept
    /// only where it isn't the entry's own box (the same box clears it): a pack whose images all
    /// keep the original's box is written as before. put/putStored keep the image's or entry's.
    void setSourceBox(std::uint32_t index, const PackBox& box);
    /// An in-between, in any order (finish() sorts them). Its slots must be this pack's (`slot`
    /// may be kNoImage), its images two different ones, its `at` within the gap, and no other of
    /// the same pair at the same time: throws FormatError. A pack with none is written as before.
    void addInBetween(const PackInBetween& between);
    /// Its in-betweens' `at` says which of them are for 60 pictures a second alone (kPackRates).
    void setRates() { rates_ = true; }

    /// Writes the names and the index and closes the file. Throws std::system_error.
    void finish();

private:
    std::ofstream file_;
    std::filesystem::path path_;
    std::vector<PackEntry> entries_;
    std::set<PackInBetween, InBetweenOrder> inBetweens_;
    std::string names_;
    std::uint64_t offset_ = 0;
    std::uint32_t sourceImages_ = 0;
    std::uint32_t sourceIdxCrc_ = 0;
    bool finished_ = false;
    bool rates_ = false;
};

/// What tells a pack from any other: the CRC-32 of its index, which has each image's own CRC, size and place
/// in the file. Never 0. Reads no more than the index. Throws FormatError / std::system_error.
std::uint32_t imagePackId(const std::filesystem::path& pack);

/// CRC-32 (the standard reflected one) of `data`.
std::uint32_t packCrc(std::span<const std::uint8_t> data);

} // namespace nox::video

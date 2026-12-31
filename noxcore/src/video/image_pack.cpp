// The image pack (.nxp) reader and writer; the file layout and codecs are described in image_pack.hpp.
#include "noxcore/video/image_pack.hpp"

#include "noxcore/crypto/crc.hpp"
#include "noxcore/io/byte_reader.hpp"
#include "noxcore/io/byte_writer.hpp"
#include "noxcore/io/file.hpp"
#include "noxcore/util/text.hpp"
#include "noxcore/video/bc7_quick.hpp"
#include "noxcore/video/motion_map.hpp"

#include <zstd.h>

// bcdec: kCodecBc7's CPU decode (the implementation is compiled here, the one user).
#define BCDEC_IMPLEMENTATION
#define BCDEC_STATIC
#include <bcdec.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <format>
#include <limits>
#include <system_error>

namespace nox::video {

namespace {

constexpr std::array<char, 8> kMagic{'N', 'O', 'X', 'P', 'A', 'C', 'K', '\x1A'};
constexpr std::size_t kHeaderSize = 64;
constexpr std::size_t kEntrySize = 64;
constexpr std::size_t kSourceBoxSize = 20;
constexpr std::size_t kInBetweenSize = 16;

/// Whether an in-between can be in a pack of `slots` slots.
bool goodInBetween(const PackInBetween& b, std::uint32_t slots)
{
    return b.from < slots && b.to < slots && b.from != b.to && (b.slot < slots || b.slot == kNoImage) && b.at > 0 &&
           b.at < PackInBetween::kWhole;
}

/// The largest side and raw size a pack's image may have (the reader refuses bigger entries).
constexpr std::uint32_t kMaxPackSide = 16384;
constexpr std::uint32_t kMaxPackRaw = 256u << 20;

// As VideoBag::findImage: case-insensitive, without the extension.
using util::normalizeName;

std::size_t pixelsOf(std::uint32_t w, std::uint32_t h)
{
    return static_cast<std::size_t>(w) * h;
}

/// Raw size for an entry's planes at its stored resolution (kCodecBc7 and kCodecGrey: its levels' blocks
/// instead of RGBA; a kCodecMotion one's is its own map's).
std::size_t rawSizeOf(std::uint32_t w, std::uint32_t h, std::uint8_t planes, std::uint8_t codec = 0,
                      std::uint8_t levels = 0)
{
    const std::size_t n = pixelsOf(w, h);
    std::size_t colour = planes & kPlaneRgba ? n * 4 : 0;
    if (codec == kCodecBc7 || codec == kCodecGrey) {
        colour = 0;
        for (const auto& l : bc7Levels(w, h, levels)) {
            colour += l.size;
        }
    }
    return colour + n * ((planes & kPlaneMaterial ? 1 : 0) + (planes & kPlaneEdge ? 1 : 0));
}

// One 64-byte index entry, in the field order image_pack.hpp lists.
void writeEntry(ByteWriter& w, const PackEntry& e)
{
    w.u64(e.offset);
    w.u32(e.storedSize);
    w.u32(e.rawSize);
    w.u32(e.crc);
    w.u32(e.nameOffset);
    w.u16(e.nameLength);
    w.u8(e.type);
    w.u8(e.headerByte);
    w.i32(e.width);
    w.i32(e.height);
    w.i32(e.offsetX);
    w.i32(e.offsetY);
    w.u32(e.pixelWidth);
    w.u32(e.pixelHeight);
    w.u8(e.planes);
    w.u8(e.codec);
    w.u16(e.flags);
    w.u8(e.levels);
    w.u32(e.sourceKey);
    w.zeros(3);
}

PackEntry readEntry(ByteReader& r)
{
    PackEntry e;
    e.offset = r.u64();
    e.storedSize = r.u32();
    e.rawSize = r.u32();
    e.crc = r.u32();
    e.nameOffset = r.u32();
    e.nameLength = r.u16();
    e.type = r.u8();
    e.headerByte = r.u8();
    e.width = r.i32();
    e.height = r.i32();
    e.offsetX = r.i32();
    e.offsetY = r.i32();
    e.pixelWidth = r.u32();
    e.pixelHeight = r.u32();
    e.planes = r.u8();
    e.codec = r.u8();
    e.flags = r.u16();
    e.levels = r.u8(); // 0 in packs before version 3 (reserved, written as zero)
    e.sourceKey = r.u32(); // 0 in packs without kPackSourceKeys (reserved, written as zero)
    r.skip(3);
    return e;
}

/// The gradient filter on one w x h plane, in place: each byte becomes itself minus
/// left + up - upleft (mod 256, 0 outside the plane). Backwards, so the neighbours are still raw.
void gradientFilter(std::uint8_t* p, std::size_t w, std::size_t h)
{
    for (std::size_t y = h; y-- > 0;) {
        std::uint8_t* row = p + y * w;
        const std::uint8_t* up = y > 0 ? row - w : nullptr;
        for (std::size_t x = w; x-- > 0;) {
            const unsigned left = x > 0 ? row[x - 1] : 0;
            const unsigned above = up ? up[x] : 0;
            const unsigned upLeft = up && x > 0 ? up[x - 1] : 0;
            row[x] = static_cast<std::uint8_t>(row[x] - left - above + upLeft);
        }
    }
}

/// Undoes gradientFilter: a running sum along each row gives each byte minus the one above,
/// then the row above (already undone) is added.
void gradientUnfilter(std::uint8_t* p, std::size_t w, std::size_t h)
{
    for (std::size_t y = 0; y < h; ++y) {
        std::uint8_t* row = p + y * w;
        std::uint8_t sum = 0;
        for (std::size_t x = 0; x < w; ++x) {
            sum = static_cast<std::uint8_t>(sum + row[x]);
            row[x] = sum;
        }
        if (y > 0) {
            const std::uint8_t* up = row - w;
            for (std::size_t x = 0; x < w; ++x) {
                row[x] = static_cast<std::uint8_t>(row[x] + up[x]);
            }
        }
    }
}

/// gradientUnfilter on the R, G, B and A planes and interleaving them into `rgba`, in one pass:
/// the four running sums are independent, so they go through the CPU side by side.
void gradientUnfilterInterleave(const std::uint8_t* planes, std::size_t w, std::size_t h, std::uint8_t* rgba)
{
    const std::size_t n = w * h;
    const std::uint8_t* pr = planes;
    const std::uint8_t* pg = planes + n;
    const std::uint8_t* pb = planes + 2 * n;
    const std::uint8_t* pa = planes + 3 * n;
    for (std::size_t y = 0; y < h; ++y) {
        std::uint8_t* out = rgba + y * w * 4;
        const std::size_t at = y * w;
        std::uint8_t r = 0, g = 0, b = 0, a = 0;
        for (std::size_t x = 0; x < w; ++x) {
            r = static_cast<std::uint8_t>(r + pr[at + x]);
            g = static_cast<std::uint8_t>(g + pg[at + x]);
            b = static_cast<std::uint8_t>(b + pb[at + x]);
            a = static_cast<std::uint8_t>(a + pa[at + x]);
            out[x * 4 + 0] = r;
            out[x * 4 + 1] = g;
            out[x * 4 + 2] = b;
            out[x * 4 + 3] = a;
        }
        if (y > 0) {
            const std::uint8_t* up = out - w * 4;
            for (std::size_t i = 0; i < w * 4; ++i) {
                out[i] = static_cast<std::uint8_t>(out[i] + up[i]);
            }
        }
    }
}

std::vector<std::uint8_t> zstdCompress(std::span<const std::uint8_t> raw, int level)
{
    std::vector<std::uint8_t> out(ZSTD_compressBound(raw.size()));
    const std::size_t size = ZSTD_compress(out.data(), out.size(), raw.data(), raw.size(), level);
    if (ZSTD_isError(size)) {
        throw FormatError(std::string("image pack: zstd: ") + ZSTD_getErrorName(size));
    }
    out.resize(size);
    return out;
}

// Reads exactly out.size() bytes at `offset`; throws FormatError on a short read.
void readAt(std::ifstream& file, std::uint64_t offset, std::span<std::uint8_t> out)
{
    file.clear();
    file.seekg(static_cast<std::streamoff>(offset));
    file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    if (!file || static_cast<std::size_t>(file.gcount()) != out.size()) {
        throw FormatError("image pack: read past the end of the file");
    }
}

} // namespace

std::uint32_t packCrc(std::span<const std::uint8_t> data)
{
    return crypto::updateCrc(crypto::kCrcInit, data);
}

std::vector<Bc7Level> bc7Levels(std::uint32_t width, std::uint32_t height, std::uint32_t levels)
{
    std::vector<Bc7Level> out;
    out.reserve(levels);
    std::size_t offset = 0;
    for (std::uint32_t i = 0; i < levels; ++i) {
        Bc7Level l;
        l.width = width;
        l.height = height;
        l.paddedWidth = (width + 3) / 4 * 4;
        l.paddedHeight = (height + 3) / 4 * 4;
        l.offset = offset;
        l.size = static_cast<std::size_t>(l.paddedWidth / 4) * (l.paddedHeight / 4) * 16;
        offset += l.size;
        out.push_back(l);
        width = (width + 1) / 2; // as noxsdl's halve()
        height = (height + 1) / 2;
    }
    return out;
}

std::vector<std::uint8_t> decodeBc7(std::span<const std::uint8_t> blocks, const Bc7Level& level)
{
    if (blocks.size() != level.size) {
        throw FormatError("image pack: BC7 blocks don't match their level's size");
    }
    std::vector<std::uint8_t> out(static_cast<std::size_t>(level.width) * level.height * 4);
    std::array<std::uint8_t, 4 * 4 * 4> block{};
    const std::uint32_t bx = level.paddedWidth / 4;
    for (std::uint32_t by = 0; by < level.paddedHeight / 4; ++by) {
        for (std::uint32_t x4 = 0; x4 < bx; ++x4) {
            bcdec_bc7(blocks.data() + (static_cast<std::size_t>(by) * bx + x4) * 16, block.data(), 4 * 4);
            // The block's pixels inside the level (the padding is dropped).
            for (std::uint32_t y = 0; y < 4 && by * 4 + y < level.height; ++y) {
                const std::uint32_t w = std::min<std::uint32_t>(4, level.width - x4 * 4);
                std::memcpy(out.data() + ((static_cast<std::size_t>(by) * 4 + y) * level.width + x4 * 4) * 4,
                            block.data() + y * 16, static_cast<std::size_t>(w) * 4);
            }
        }
    }
    return out;
}

// Copies a decoded video.bag image; the stored resolution equals the logical size.
PackImage PackImage::fromDecoded(const DecodedImage& image, std::string name)
{
    PackImage p;
    p.name = std::move(name);
    p.type = image.type;
    p.headerByte = image.unknown;
    p.width = image.width;
    p.height = image.height;
    p.offsetX = image.offsetX;
    p.offsetY = image.offsetY;
    p.pixelWidth = image.width;
    p.pixelHeight = image.height;
    p.rgba = image.rgba;
    p.material = image.material;
    p.edgeMask = image.edgeMask;
    return p;
}

EncodedImage encodePackImage(const PackImage& image, int level, bool gradient)
{
    // Check the sizes first: RGBA must be exactly pixelWidth x pixelHeight x 4, the optional planes one byte a pixel.
    if (image.pixelWidth < 0 || image.pixelHeight < 0 || image.width < 0 || image.height < 0) {
        throw FormatError("image pack: negative size for " + image.name);
    }
    const auto pw = static_cast<std::uint32_t>(image.pixelWidth);
    const auto ph = static_cast<std::uint32_t>(image.pixelHeight);
    const std::size_t n = pixelsOf(pw, ph);
    const bool bc7 = !image.bc7.empty();
    if ((!bc7 && image.rgba.size() != n * 4) || (!image.material.empty() && image.material.size() != n) ||
        (!image.edgeMask.empty() && image.edgeMask.size() != n)) {
        throw FormatError("image pack: planes don't match the size of " + image.name);
    }
    if (image.name.size() > std::numeric_limits<std::uint16_t>::max()) {
        throw FormatError("image pack: name too long");
    }

    // Copy the descriptive fields into the index entry; the plane bits record which optional planes exist.
    EncodedImage out;
    out.name = image.name;
    PackEntry& e = out.entry;
    e.type = image.type;
    e.headerByte = image.headerByte;
    e.width = image.width;
    e.height = image.height;
    e.offsetX = image.offsetX;
    e.offsetY = image.offsetY;
    e.pixelWidth = pw;
    e.pixelHeight = ph;
    e.planes = static_cast<std::uint8_t>(kPlaneRgba | (image.material.empty() ? 0 : kPlaneMaterial) |
                                         (image.edgeMask.empty() ? 0 : kPlaneEdge));
    e.flags = kEntryPresent;
    if (image.original && *image.original != e.box()) {
        e.sourceBox = image.original;
    }

    // BC7 colour: the levels' blocks back to back, then the material and edge planes, one zstd frame.
    if (bc7) {
        if (image.bc7.size() > 255) {
            throw FormatError("image pack: too many BC7 levels for " + image.name);
        }
        const auto levels = bc7Levels(pw, ph, static_cast<std::uint32_t>(image.bc7.size()));
        std::vector<std::uint8_t> raw;
        raw.reserve(rawSizeOf(pw, ph, e.planes, kCodecBc7, static_cast<std::uint8_t>(levels.size())));
        for (std::size_t i = 0; i < levels.size(); ++i) {
            if (image.bc7[i].size() != levels[i].size) {
                throw FormatError("image pack: BC7 level " + std::to_string(i) + " doesn't match the size of " + image.name);
            }
            raw.insert(raw.end(), image.bc7[i].begin(), image.bc7[i].end());
        }
        raw.insert(raw.end(), image.material.begin(), image.material.end());
        raw.insert(raw.end(), image.edgeMask.begin(), image.edgeMask.end());
        if (raw.size() > std::numeric_limits<std::uint32_t>::max()) {
            throw FormatError("image pack: image too large: " + image.name);
        }
        e.codec = kCodecBc7;
        e.levels = static_cast<std::uint8_t>(levels.size());
        e.rawSize = static_cast<std::uint32_t>(raw.size());
        e.crc = packCrc(raw);
        out.stored = zstdCompress(raw, std::max(level, 1));
        e.storedSize = static_cast<std::uint32_t>(out.stored.size());
        return out;
    }

    // Planar: R, G, B, A, then the material and edge planes.
    std::vector<std::uint8_t> raw(rawSizeOf(pw, ph, e.planes));
    for (std::size_t c = 0; c < 4; ++c) {
        std::uint8_t* plane = raw.data() + c * n;
        for (std::size_t i = 0; i < n; ++i) {
            plane[i] = image.rgba[i * 4 + c];
        }
    }
    std::size_t at = n * 4;
    if (!image.material.empty()) {
        std::memcpy(raw.data() + at, image.material.data(), n);
        at += n;
    }
    if (!image.edgeMask.empty()) {
        std::memcpy(raw.data() + at, image.edgeMask.data(), n);
    }
    if (raw.size() > std::numeric_limits<std::uint32_t>::max()) {
        throw FormatError("image pack: image too large: " + image.name);
    }
    // The CRC is always of the raw, unfiltered planes, whatever codec ends up storing them.
    e.rawSize = static_cast<std::uint32_t>(raw.size());
    e.crc = packCrc(raw);

    // Level 0 (or an empty image) stores the planes uncompressed.
    if (level <= 0 || raw.empty()) {
        e.codec = kCodecStored;
        out.stored = std::move(raw);
    } else {
        out.stored = zstdCompress(raw, level);
        e.codec = kCodecZstd;
        // Try the gradient-filtered planes too and keep whichever compresses smaller.
        if (gradient) {
            std::vector<std::uint8_t> filtered = raw;
            // Only the R, G, B and A planes are filtered; material and edge stay as they are.
            for (std::size_t c = 0; c < 4; ++c) {
                gradientFilter(filtered.data() + c * n, pw, ph);
            }
            std::vector<std::uint8_t> g = zstdCompress(filtered, level);
            if (g.size() < out.stored.size()) {
                out.stored = std::move(g);
                e.codec = kCodecZstdGradient;
            }
        }
        if (out.stored.size() >= raw.size()) {
            e.codec = kCodecStored; // incompressible: keep it plain
            out.stored = std::move(raw);
        }
    }
    e.storedSize = static_cast<std::uint32_t>(out.stored.size());
    return out;
}

// ------------------------------------------------------------------------------------ reader

// Reads the 64-byte header, then the names and the 64-byte index entries; image data is read on demand.
namespace {

/// A pack's header, its magic and version checked, and its file's size.
std::array<std::uint8_t, kHeaderSize> openHeader(std::ifstream& file, const std::filesystem::path& path, std::uint64_t& fileSize)
{
    if (!file) {
        throw std::system_error(errno, std::generic_category(), "cannot open " + pathUtf8(path));
    }
    file.seekg(0, std::ios::end);
    fileSize = static_cast<std::uint64_t>(std::max<std::streamoff>(0, file.tellg()));
    std::array<std::uint8_t, kHeaderSize> header{};
    readAt(file, 0, header);
    ByteReader h(header, "image pack header");
    const auto magic = h.bytes(kMagic.size());
    if (std::memcmp(magic.data(), kMagic.data(), kMagic.size()) != 0) {
        throw FormatError(pathUtf8(path) + " is not an image pack");
    }
    // Version 1 packs have no gradient codec but are otherwise the same.
    const std::uint32_t version = h.u32();
    if (version < 1 || version > kPackVersion) {
        throw FormatError("image pack version " + std::to_string(version) + " (this reads " +
                          std::to_string(kPackVersion) + ")");
    }
    return header;
}

} // namespace

std::uint32_t imagePackId(const std::filesystem::path& pack)
{
    std::ifstream file(pack, std::ios::binary);
    std::uint64_t fileSize = 0;
    const auto header = openHeader(file, pack, fileSize);
    ByteReader h(std::span<const std::uint8_t>(header).subspan(kMagic.size() + 4), "image pack header");
    const std::uint64_t size = std::uint64_t{h.u32()} * kEntrySize;
    const std::uint64_t offset = h.u64();
    if (offset > fileSize || size > fileSize - offset) {
        throw FormatError("image pack: index past the end of the file");
    }
    std::vector<std::uint8_t> index(static_cast<std::size_t>(size));
    readAt(file, offset, index);
    return std::max(packCrc(index), std::uint32_t{1});
}

/// Each file's dictionary made ready the first time it's wanted, and the state that decompresses with it.
struct ImagePackReader::Dictionaries {
    std::unique_ptr<ZSTD_DCtx, std::size_t (*)(ZSTD_DCtx*)> context{ZSTD_createDCtx(), &ZSTD_freeDCtx};
    std::vector<std::unique_ptr<ZSTD_DDict, std::size_t (*)(ZSTD_DDict*)>> made;

    std::size_t decompress(const ImagePackIndex& index, std::size_t file, std::span<std::uint8_t> out, std::span<const std::uint8_t> in)
    {
        while (made.size() < index.files.size()) {
            const auto& d = index.files[made.size()].dictionary;
            made.emplace_back(d.empty() ? nullptr : ZSTD_createDDict(d.data(), d.size()), &ZSTD_freeDDict);
        }
        if (!made[file]) {
            return static_cast<std::size_t>(-1); // (an error's size, as zstd's own)
        }
        return ZSTD_decompress_usingDDict(context.get(), out.data(), out.size(), in.data(), in.size(), made[file].get());
    }
};

ImagePackReader::ImagePackReader(const std::filesystem::path& path)
    : dictionaries_(std::make_shared<Dictionaries>())
{
    std::ifstream& file = files_.emplace_back(path, std::ios::binary);
    auto made = std::make_shared<ImagePackIndex>();
    ImagePackIndex& x = *made;
    ImagePackIndex::File& own = x.files.emplace_back();
    own.path = path;
    own.header = openHeader(file, path, own.size);
    ByteReader h(std::span<const std::uint8_t>(own.header).subspan(kMagic.size() + 4), "image pack header"); // (past its magic and version)
    const std::uint32_t count = h.u32();
    const std::uint64_t indexOffset = h.u64();
    const std::uint64_t namesOffset = h.u64();
    const std::uint32_t namesSize = h.u32();
    x.sourceImages = h.u32();
    x.sourceIdxCrc = h.u32();
    x.flags = h.u32();
    const std::uint64_t boxesOffset = h.u64();
    const std::uint32_t boxesCount = h.u32();
    const std::uint32_t inBetweensCount = h.u32();

    // (The names and the index checked against the file before their buffers are made: the
    // header's counts are a u32 and the offsets a u64 each.)
    const auto within = [&](std::uint64_t offset, std::uint64_t size) { return offset <= own.size && size <= own.size - offset; };
    if (!within(namesOffset, namesSize) || !within(indexOffset, std::uint64_t{count} * kEntrySize)) {
        throw FormatError("image pack: index or names past the end of the file");
    }
    x.names.resize(namesSize);
    readAt(file, namesOffset, {reinterpret_cast<std::uint8_t*>(x.names.data()), x.names.size()});
    std::vector<std::uint8_t> index(static_cast<std::size_t>(count) * kEntrySize);
    readAt(file, indexOffset, index);
    ByteReader r(index, "image pack index");
    x.entries.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        x.entries.push_back(readEntry(r));
        x.entries.back().slot = i;
        const PackEntry& e = x.entries.back();
        // Present entries must name within the names block and match their plane sizes. (Their
        // sides at most kMaxPackSide and their raw bytes kMaxPackRaw: past those the sizes' product
        // wraps, or one image would want gigabytes; no image the game draws comes near.)
        if (e.present() && (static_cast<std::size_t>(e.nameOffset) + e.nameLength > x.names.size() ||
                            (readsAsBc7(e.codec) && e.levels == 0) || e.pixelWidth > kMaxPackSide ||
                            e.pixelHeight > kMaxPackSide || e.rawSize > kMaxPackRaw ||
                            (e.codec != kCodecMotion && e.rawSize != rawSizeOf(e.pixelWidth, e.pixelHeight, e.planes, e.codec, e.levels)))) {
            throw FormatError("image pack: bad index entry " + std::to_string(i));
        }
    }
    // The source boxes (kPackSourceBoxes): each on its slot's entry. (Before they were kept the
    // header's bytes there were reserved, zero.)
    if (x.flags & kPackSourceBoxes) {
        if (boxesCount > count || !within(boxesOffset, std::uint64_t{boxesCount} * kSourceBoxSize)) {
            throw FormatError("image pack: source boxes past the end of the file");
        }
        std::vector<std::uint8_t> boxes(static_cast<std::size_t>(boxesCount) * kSourceBoxSize);
        readAt(file, boxesOffset, boxes);
        ByteReader b(boxes, "image pack source boxes");
        for (std::uint32_t i = 0; i < boxesCount; ++i) {
            const std::uint32_t slot = b.u32();
            PackBox box;
            box.offsetX = b.i32();
            box.offsetY = b.i32();
            box.width = b.i32();
            box.height = b.i32();
            if (slot >= count || box.width < 0 || box.height < 0) {
                throw FormatError("image pack: bad source box " + std::to_string(i));
            }
            x.entries[slot].sourceBox = box;
        }
    }
    // The in-betweens (kPackInBetweens), after the source boxes. (Before they were kept the
    // header's bytes there were reserved, zero.)
    if (x.flags & kPackInBetweens) {
        const std::uint64_t boxesSize = (x.flags & kPackSourceBoxes) ? std::uint64_t{boxesCount} * kSourceBoxSize : 0;
        const std::uint64_t size = std::uint64_t{inBetweensCount} * kInBetweenSize;
        if (!within(boxesOffset, boxesSize) || !within(boxesOffset + boxesSize, size)) {
            throw FormatError("image pack: in-betweens past the end of the file");
        }
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        readAt(file, boxesOffset + boxesSize, bytes);
        ByteReader b(bytes, "image pack in-betweens");
        x.inBetweens.reserve(inBetweensCount);
        for (std::uint32_t i = 0; i < inBetweensCount; ++i) {
            PackInBetween between;
            between.from = b.u32();
            between.to = b.u32();
            between.slot = b.u32();
            between.at = b.u32();
            if (!goodInBetween(between, count)) {
                throw FormatError("image pack: bad in-between " + std::to_string(i));
            }
            x.inBetweens.push_back(between);
        }
        std::ranges::sort(x.inBetweens, InBetweenOrder{});
    }
    if (x.flags & kPackDictionary) {
        const std::uint64_t at = boxesOffset + ((x.flags & kPackSourceBoxes) ? std::uint64_t{boxesCount} * kSourceBoxSize : 0) +
                                 ((x.flags & kPackInBetweens) ? std::uint64_t{inBetweensCount} * kInBetweenSize : 0);
        constexpr std::uint32_t kMost = 1u << 20;
        std::array<std::uint8_t, 4> size{};
        if (!within(at, size.size())) {
            throw FormatError("image pack: its dictionary past the end of the file");
        }
        readAt(file, at, size);
        const std::uint32_t bytes = ByteReader(size, "image pack dictionary").u32();
        if (bytes > kMost || !within(at + size.size(), bytes)) {
            throw FormatError("image pack: its dictionary past the end of the file");
        }
        own.dictionary.resize(bytes);
        readAt(file, at + size.size(), own.dictionary);
    }
    index_ = std::move(made);
}

ImagePackReader::ImagePackReader(std::shared_ptr<const ImagePackIndex> index)
    : dictionaries_(std::make_shared<Dictionaries>()), index_(std::move(index))
{
    for (const ImagePackIndex::File& f : index_->files) {
        std::ifstream& file = files_.emplace_back(f.path, std::ios::binary);
        std::uint64_t size = 0;
        if (openHeader(file, f.path, size) != f.header || size != f.size) {
            throw FormatError(pathUtf8(f.path) + " isn't the image pack its index was read from any more");
        }
    }
}

std::shared_ptr<const ImagePackIndex> layerPacks(std::span<const std::shared_ptr<const ImagePackIndex>> packs)
{
    if (packs.empty()) {
        throw FormatError("image pack: none to lay over one another");
    }
    if (packs.size() == 1) {
        return packs.front();
    }
    const std::uint32_t source = packs.front()->sourceImages;
    std::size_t count = source, names = 0, files = 0;
    for (const auto& p : packs) {
        if (source == 0 || p->sourceImages != source) {
            throw FormatError("image pack: packs of different video.idx files can't be laid over one another");
        }
        count += p->entries.size() - std::min<std::size_t>(p->entries.size(), source);
        names += p->names.size();
        files += p->files.size();
    }
    if (files > kMaxPackLayers || count > kNoImage || names > 0xFFFFFFFFu) {
        throw FormatError("image pack: too much to lay over one another");
    }
    auto made = std::make_shared<ImagePackIndex>();
    ImagePackIndex& x = *made;
    x.sourceImages = source;
    x.sourceIdxCrc = packs.front()->sourceIdxCrc;
    x.files.reserve(files);
    x.names.reserve(names);
    x.entries.reserve(count);
    x.entries.resize(source);
    constexpr std::uint8_t kNone = 0xFF;
    std::vector<std::uint8_t> from(source, kNone); // which pack each of video.idx's images is of
    std::vector<std::uint32_t> firstExtra;         // where each pack's slots past those are now
    for (std::size_t n = 0; n < packs.size(); ++n) {
        const ImagePackIndex& p = *packs[n];
        const auto firstFile = static_cast<std::uint8_t>(x.files.size());
        const auto firstName = static_cast<std::uint32_t>(x.names.size());
        x.files.insert(x.files.end(), p.files.begin(), p.files.end());
        x.names += p.names;
        x.flags |= p.flags;
        firstExtra.push_back(static_cast<std::uint32_t>(x.entries.size()));
        for (std::size_t i = 0; i < p.entries.size(); ++i) {
            PackEntry e = p.entries[i];
            e.file = static_cast<std::uint8_t>(e.file + firstFile);
            e.nameOffset += firstName;
            if (i >= source) {
                x.entries.push_back(e);
            } else if (e.present()) {
                x.entries[i] = e;
                from[i] = static_cast<std::uint8_t>(n);
            }
        }
    }
    // The in-betweens, the uppermost pack's first: a pair's are one pack's, and only while no pack over it
    // has another picture for either end (they were made to go between that pack's own two).
    std::set<std::pair<std::uint32_t, std::uint32_t>> taken;
    for (std::size_t n = packs.size(); n-- > 0;) {
        const auto under = [&](std::uint32_t slot) { return slot >= source || from[slot] == kNone || from[slot] <= n; };
        const auto now = [&](std::uint32_t slot) { return slot == kNoImage || slot < source ? slot : slot - source + firstExtra[n]; };
        std::set<std::pair<std::uint32_t, std::uint32_t>> own;
        for (PackInBetween b : packs[n]->inBetweens) {
            if (!under(b.from) || !under(b.to)) {
                continue;
            }
            b.from = now(b.from);
            b.to = now(b.to);
            b.slot = now(b.slot);
            if (taken.contains({b.from, b.to})) {
                continue;
            }
            if (n > 0) {
                own.emplace_hint(own.end(), b.from, b.to);
            }
            x.inBetweens.push_back(b);
        }
        taken.merge(own);
    }
    std::ranges::sort(x.inBetweens, InBetweenOrder{});
    return made;
}

std::span<const PackInBetween> ImagePackReader::inBetweens(std::uint32_t from, std::uint32_t to) const
{
    const auto range = std::ranges::equal_range(index_->inBetweens, std::pair{from, to}, {},
                                                [](const PackInBetween& b) { return std::pair{b.from, b.to}; });
    return {range.begin(), range.end()};
}

std::string_view ImagePackIndex::name(std::size_t index) const
{
    const PackEntry& e = entries.at(index);
    return std::string_view(names).substr(e.nameOffset, e.nameLength);
}

std::vector<std::uint8_t> ImagePackReader::readStored(std::size_t index)
{
    const PackEntry& e = index_->entries.at(index);
    const std::uint64_t fileSize = index_->files[e.file].size;
    if (e.present() && (e.offset > fileSize || e.storedSize > fileSize - e.offset)) {
        throw FormatError("image pack: slot " + std::to_string(index) + " runs past the end of the file");
    }
    std::vector<std::uint8_t> stored(e.present() ? e.storedSize : 0);
    if (!stored.empty()) {
        readAt(files_[e.file], e.offset, stored);
    }
    return stored;
}

std::optional<PackImage> ImagePackReader::read(std::size_t index, bool verify, bool blocksOnly)
{
    const PackEntry& e = index_->entries.at(index);
    if (!e.present()) {
        return std::nullopt;
    }
    std::vector<std::uint8_t> stored = readStored(index);
    // Decompress (or take as it is) into the raw planar bytes, which must come out at exactly rawSize.
    std::vector<std::uint8_t> raw;
    if (e.codec == kCodecStored) {
        raw = std::move(stored);
    } else if (e.codec == kCodecZstd || e.codec == kCodecZstdGradient || readsAsBc7(e.codec)) {
        // (The frame says what it holds (the writer's ZSTD_compress always does): checked before
        // the buffer is made, as an entry's sizes can say gigabytes.)
        if (ZSTD_getFrameContentSize(stored.data(), stored.size()) != e.rawSize) {
            throw FormatError("image pack: slot " + std::to_string(index) + " doesn't decompress");
        }
        raw.resize(e.rawSize);
        const std::size_t size = ZSTD_getDictID_fromFrame(stored.data(), stored.size()) == 0
                                     ? ZSTD_decompress(raw.data(), raw.size(), stored.data(), stored.size())
                                     : dictionaries_->decompress(*index_, e.file, raw, stored);
        if (ZSTD_isError(size) || size != raw.size()) {
            throw FormatError("image pack: slot " + std::to_string(index) + " doesn't decompress");
        }
    } else {
        throw FormatError("image pack: unknown codec " + std::to_string(e.codec));
    }
    if (raw.size() != e.rawSize) {
        throw FormatError("image pack: slot " + std::to_string(index) + " has the wrong size");
    }
    const std::size_t n = pixelsOf(e.pixelWidth, e.pixelHeight);
    // Unverified gradient images are unfiltered straight into the interleaved RGBA (the fast path);
    // the CRC is of the raw planes, so verifying unfilters the planes first.
    const bool fused = e.codec == kCodecZstdGradient && !verify;
    if (e.codec == kCodecZstdGradient && verify) {
        for (std::size_t c = 0; c < 4; ++c) {
            gradientUnfilter(raw.data() + c * n, e.pixelWidth, e.pixelHeight);
        }
    }
    if (verify && packCrc(raw) != e.crc) {
        throw FormatError("image pack: slot " + std::to_string(index) + " fails its CRC");
    }

    if (e.codec == kCodecMotion) {
        return readMotion(index, raw, blocksOnly);
    }

    // Build the image: interleave R, G, B, A back into RGBA, then copy the optional planes that follow.
    PackImage p;
    p.name = std::string(name(index));
    p.type = e.type;
    p.headerByte = e.headerByte;
    p.width = e.width;
    p.height = e.height;
    p.offsetX = e.offsetX;
    p.offsetY = e.offsetY;
    p.pixelWidth = static_cast<std::int32_t>(e.pixelWidth);
    p.pixelHeight = static_cast<std::int32_t>(e.pixelHeight);
    p.original = e.sourceBox;
    // The optional planes after the colours, from `at`: the material plane, then the edge mask.
    const auto extraPlanes = [&](std::size_t at) {
        if (e.planes & kPlaneMaterial) {
            p.material.assign(raw.begin() + static_cast<std::ptrdiff_t>(at), raw.begin() + static_cast<std::ptrdiff_t>(at + n));
            at += n;
        }
        if (e.planes & kPlaneEdge) {
            p.edgeMask.assign(raw.begin() + static_cast<std::ptrdiff_t>(at), raw.begin() + static_cast<std::ptrdiff_t>(at + n));
        }
    };
    if (e.codec == kCodecGrey) {
        // (Each level's greys, then its alpha, 8 bytes a block each: together what its BC7 blocks take.)
        const auto levels = bc7Levels(e.pixelWidth, e.pixelHeight, e.levels);
        p.bc7.reserve(levels.size());
        std::size_t at = 0;
        for (const auto& l : levels) {
            std::vector<std::uint8_t>& out = p.bc7.emplace_back(l.size);
            const std::uint8_t* grey = raw.data() + l.offset;
            const std::uint8_t* alpha = grey + l.size / 2;
            for (std::size_t b = 0; b * 16 < l.size; ++b) {
                greyToBc7Block(grey + b * 8, alpha + b * 8, &out[b * 16]);
            }
            at = l.offset + l.size;
        }
        if (!blocksOnly) {
            p.rgba = decodeBc7(p.bc7.front(), levels.front());
        }
        extraPlanes(at);
        return p;
    }
    if (e.codec == kCodecBc7) {
        // The levels' blocks as stored, then the lossless planes; level 0 decoded unless not wanted.
        const auto levels = bc7Levels(e.pixelWidth, e.pixelHeight, e.levels);
        p.bc7.reserve(levels.size());
        std::size_t at = 0;
        for (const auto& l : levels) {
            p.bc7.emplace_back(raw.begin() + static_cast<std::ptrdiff_t>(l.offset),
                               raw.begin() + static_cast<std::ptrdiff_t>(l.offset + l.size));
            at = l.offset + l.size;
        }
        if (!blocksOnly) {
            p.rgba = decodeBc7(p.bc7.front(), levels.front());
        }
        extraPlanes(at);
        return p;
    }
    p.rgba.resize(n * 4);
    if (fused) {
        gradientUnfilterInterleave(raw.data(), e.pixelWidth, e.pixelHeight, p.rgba.data());
    } else {
        for (std::size_t c = 0; c < 4; ++c) {
            const std::uint8_t* plane = raw.data() + c * n;
            for (std::size_t i = 0; i < n; ++i) {
                p.rgba[i * 4 + c] = plane[i];
            }
        }
    }
    extraPlanes(n * 4);
    return p;
}

// Each normalised name's first filled slot, the uppermost file's, indexed once from the names as read.
std::shared_ptr<const MotionKey> ImagePackReader::keyImage(std::uint32_t index, const std::array<std::uint8_t, 3>& shadow)
{
    // (A dressed player's in-betweens go through two pictures a layer: enough for a few figures at once.)
    constexpr std::size_t kKeys = 48;
    const auto it = std::ranges::find(keys_, index, &std::pair<std::uint32_t, std::shared_ptr<const MotionKey>>::first);
    if (it != keys_.end()) {
        std::rotate(it, it + 1, keys_.end());
        return keys_.back().second;
    }
    std::shared_ptr<const MotionKey> image;
    if (index < size() && entry(index).codec != kCodecMotion) {
        if (auto read = this->read(index)) {
            read->bc7.clear();
            image = std::make_shared<const MotionKey>(motionKey(std::move(*read), shadow));
        }
    }
    if (keys_.size() >= kKeys) {
        keys_.erase(keys_.begin());
    }
    keys_.emplace_back(index, image);
    return image;
}

PackImage ImagePackReader::readMotion(std::size_t index, std::span<const std::uint8_t> raw, bool blocksOnly)
{
    const PackEntry& e = index_->entries.at(index);
    const MotionMap map = parseMotionMap(raw);
    PackImage p;
    p.name = std::string(name(index));
    p.type = e.type;
    p.headerByte = e.headerByte;
    p.width = e.width;
    p.height = e.height;
    p.offsetX = e.offsetX;
    p.offsetY = e.offsetY;
    p.pixelWidth = static_cast<std::int32_t>(e.pixelWidth);
    p.pixelHeight = static_cast<std::int32_t>(e.pixelHeight);
    p.original = e.sourceBox;
    // (One of the two may be empty: an item hidden behind the figure then.)
    static const MotionKey kNothing;
    const auto from = keyImage(map.from, map.shadow);
    const auto to = keyImage(map.to, map.shadow);
    composeBetween(from ? *from : kNothing, to ? *to : kNothing, map, p);
    if (!(e.planes & kPlaneMaterial)) {
        p.material.clear();
    } else if (p.material.empty()) {
        p.material.assign(pixelsOf(e.pixelWidth, e.pixelHeight), 0);
    }
    if (!blocksOnly) {
        return p;
    }
    std::vector<std::uint8_t> level = std::move(p.rgba);
    p.rgba.clear();
    int w = p.pixelWidth;
    int h = p.pixelHeight;
    for (std::uint8_t i = 0; i < e.levels; ++i) {
        if (i > 0) {
            int nw = 0;
            int nh = 0;
            level = halveRgba(level, w, h, nw, nh);
            w = nw;
            h = nh;
        }
        p.bc7.push_back(encodeBc7Quick(level, static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)));
    }
    return p;
}

long ImagePackIndex::find(std::string_view name) const
{
    std::call_once(named_, [&] {
        for (std::size_t file = files.size(); file-- > 0;) {
            for (std::size_t i = 0; i < entries.size(); ++i) {
                if (entries[i].present() && entries[i].file == file) {
                    byName_.try_emplace(normalizeName(this->name(i)), static_cast<std::uint32_t>(i));
                }
            }
        }
    });
    const auto it = byName_.find(util::RawImageName{name});
    return it == byName_.end() ? -1 : static_cast<long>(it->second);
}

// ------------------------------------------------------------------------------------ writer

ImagePackWriter::ImagePackWriter(const std::filesystem::path& path, std::uint32_t imageCount,
                                 std::uint32_t sourceImages, std::uint32_t sourceIdxCrc)
    : file_(path, std::ios::binary | std::ios::trunc)
    , path_(path)
    , entries_(imageCount)
    , sourceImages_(sourceImages)
    , sourceIdxCrc_(sourceIdxCrc)
{
    if (!file_) {
        throw std::system_error(errno, std::generic_category(), "cannot create " + pathUtf8(path));
    }
    // The header is rewritten by finish(); until then the file isn't a valid pack.
    const std::array<char, kHeaderSize> blank{};
    file_.write(blank.data(), blank.size());
    offset_ = kHeaderSize;
}

void ImagePackWriter::put(std::uint32_t index, const PackImage& image, int level)
{
    put(index, encodePackImage(image, level));
}

void ImagePackWriter::put(std::uint32_t index, const EncodedImage& image)
{
    putStored(index, image.entry, image.name, image.stored);
}

void ImagePackWriter::setSourceKey(std::uint32_t index, std::uint32_t key)
{
    if (index < entries_.size() && entries_[index].present()) {
        entries_[index].sourceKey = key;
    }
}

std::uint32_t bagSourceKey(std::string_view name, std::uint8_t type, std::uint32_t size16, std::uint32_t size8)
{
    std::uint32_t h = 2166136261u; // (FNV-1a)
    const auto add = [&h](std::uint8_t b) { h = (h ^ b) * 16777619u; };
    for (const char c : name) {
        add(static_cast<std::uint8_t>(c));
    }
    add(0);
    add(type);
    for (const std::uint32_t v : {size16, size8}) {
        for (int i = 0; i < 4; ++i) {
            add(static_cast<std::uint8_t>(v >> (8 * i)));
        }
    }
    return h != 0 ? h : 1;
}

void ImagePackWriter::setSourceBox(std::uint32_t index, const PackBox& box)
{
    if (index < entries_.size() && entries_[index].present()) {
        PackEntry& e = entries_[index];
        e.sourceBox = box != e.box() ? std::optional<PackBox>(box) : std::nullopt;
    }
}

void ImagePackWriter::addInBetween(const PackInBetween& between)
{
    if (!goodInBetween(between, static_cast<std::uint32_t>(entries_.size()))) {
        throw FormatError(std::format("image pack: an in-between of slots {} and {} (slot {}, at {}) can't be", between.from,
                                      between.to, between.slot, between.at));
    }
    if (!inBetweens_.insert(between).second) {
        throw FormatError(std::format("image pack: two in-betweens of slots {} and {} at {}", between.from, between.to, between.at));
    }
}

// Appends the stored bytes at the end of the data and records the entry; names go to names_ until finish().
void ImagePackWriter::putStored(std::uint32_t index, const PackEntry& entry, std::string_view name,
                                std::span<const std::uint8_t> stored)
{
    if (finished_) {
        throw FormatError("image pack: writing after finish()");
    }
    if (index >= entries_.size()) {
        throw FormatError("image pack: slot " + std::to_string(index) + " past the end");
    }
    if (stored.size() != entry.storedSize || name.size() > std::numeric_limits<std::uint16_t>::max()) {
        throw FormatError("image pack: slot " + std::to_string(index) + " doesn't match its entry");
    }
    PackEntry e = entry;
    e.offset = offset_;
    e.nameOffset = static_cast<std::uint32_t>(names_.size());
    e.nameLength = static_cast<std::uint16_t>(name.size());
    e.flags |= kEntryPresent;
    names_.append(name);
    file_.write(reinterpret_cast<const char*>(stored.data()), static_cast<std::streamsize>(stored.size()));
    offset_ += stored.size();
    entries_[index] = e;
}

// Writes names then the index after the image data, then rewrites the header at offset 0 to point at them.
void ImagePackWriter::finish()
{
    if (finished_) {
        return;
    }
    const std::uint64_t namesOffset = offset_;
    file_.write(names_.data(), static_cast<std::streamsize>(names_.size()));
    offset_ += names_.size();
    const std::uint64_t indexOffset = offset_;
    ByteWriter index;
    for (const auto& e : entries_) {
        writeEntry(index, e);
    }
    file_.write(reinterpret_cast<const char*>(index.data().data()), static_cast<std::streamsize>(index.size()));
    offset_ += index.size();
    // The source boxes, where a slot's original box isn't its own (none: the file as before them).
    const std::uint64_t boxesOffset = offset_;
    ByteWriter boxes;
    std::uint32_t boxesCount = 0;
    for (std::uint32_t i = 0; i < entries_.size(); ++i) {
        const PackEntry& e = entries_[i];
        if (e.present() && e.sourceBox && *e.sourceBox != e.box()) {
            boxes.u32(i);
            boxes.i32(e.sourceBox->offsetX);
            boxes.i32(e.sourceBox->offsetY);
            boxes.i32(e.sourceBox->width);
            boxes.i32(e.sourceBox->height);
            ++boxesCount;
        }
    }
    file_.write(reinterpret_cast<const char*>(boxes.data().data()), static_cast<std::streamsize>(boxes.size()));
    offset_ += boxes.size();
    // Then the in-betweens (none: the file as before them).
    ByteWriter betweens;
    for (const PackInBetween& b : inBetweens_) {
        betweens.u32(b.from);
        betweens.u32(b.to);
        betweens.u32(b.slot);
        betweens.u32(b.at);
    }
    file_.write(reinterpret_cast<const char*>(betweens.data().data()), static_cast<std::streamsize>(betweens.size()));
    offset_ += betweens.size();

    ByteWriter h;
    h.bytes({reinterpret_cast<const std::uint8_t*>(kMagic.data()), kMagic.size()});
    // The oldest version that reads it: a pack without the later codecs still opens in readers from before them.
    std::uint32_t version = 2;
    for (const PackEntry& e : entries_) {
        if (e.present() && readsAsBc7(e.codec)) {
            version = std::max(version, e.codec == kCodecBc7 ? 3u : 4u);
        }
    }
    h.u32(version);
    h.u32(static_cast<std::uint32_t>(entries_.size()));
    h.u64(indexOffset);
    h.u64(namesOffset);
    h.u32(static_cast<std::uint32_t>(names_.size()));
    h.u32(sourceImages_);
    h.u32(sourceIdxCrc_);
    const bool keys = std::ranges::any_of(entries_, [](const PackEntry& e) { return e.sourceKey != 0; });
    h.u32((keys ? kPackSourceKeys : 0) | (boxesCount ? kPackSourceBoxes : 0) | (inBetweens_.empty() ? 0 : kPackInBetweens) | (rates_ ? kPackRates : 0)); // flags
    h.u64(boxesCount || !inBetweens_.empty() ? boxesOffset : 0);
    h.u32(boxesCount);
    h.u32(static_cast<std::uint32_t>(inBetweens_.size()));
    h.zeros(kHeaderSize - h.size());
    file_.seekp(0);
    file_.write(reinterpret_cast<const char*>(h.data().data()), static_cast<std::streamsize>(h.size()));
    file_.close();
    if (!file_) {
        throw std::system_error(errno, std::generic_category(), "writing " + pathUtf8(path_));
    }
    finished_ = true;
}

} // namespace nox::video

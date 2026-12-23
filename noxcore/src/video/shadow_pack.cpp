// The shadow masks' pack (.nxs) reader and writer; the file is described in shadow_pack.hpp.
#include "noxcore/video/shadow_pack.hpp"

#include "noxcore/io/byte_reader.hpp"
#include "noxcore/io/byte_writer.hpp"
#include "noxcore/io/file.hpp"
#include "noxcore/video/image_pack.hpp"

#include <zstd.h>

#include <algorithm>
#include <array>
#include <string>

namespace nox::video {

namespace {

constexpr std::array<std::uint8_t, 8> kMagic{'N', 'O', 'X', 'S', 'H', 'D', 'W', 0x1A};
constexpr std::size_t kEntrySize = 20;
/// The most a pack may hold once decompressed (the retail art's is about 20 MB).
constexpr std::uint32_t kMaxRaw = 1u << 30;
constexpr int kMaxSide = 4096; // (an image's: a few bytes of a damaged file can't ask for gigabytes)

std::size_t rowBytes(std::size_t width) { return (width + 7) / 8; }

[[noreturn]] void fail(const std::string& what) { throw FormatError("shadow masks: " + what); }

} // namespace

ShadowPack::ShadowPack(const std::filesystem::path& file) : ShadowPack(std::span<const std::uint8_t>(readFileBytes(file))) {}

ShadowPack::ShadowPack(std::span<const std::uint8_t> file)
{
    ByteReader in(file, "shadow masks");
    if (!std::ranges::equal(in.bytes(kMagic.size()), kMagic)) {
        fail("not a pack of them");
    }
    if (const std::uint32_t version = in.u32(); version != kShadowPackVersion) {
        fail("version " + std::to_string(version) + " isn't known");
    }
    imageCount_ = in.u32();
    sourceIdxCrc_ = in.u32();
    const std::uint32_t masks = in.u32();
    const std::uint32_t rawSize = in.u32();
    const std::uint32_t storedSize = in.u32();
    const std::uint32_t crc = in.u32();
    imagePack_ = in.u32();
    rules_ = in.u32();
    const auto stored = in.bytes(storedSize);
    in.expectEnd();
    // (What the frame says it holds is checked before anything is set aside for it.)
    if (rawSize > kMaxRaw || rawSize / kEntrySize < masks || ZSTD_getFrameContentSize(stored.data(), stored.size()) != rawSize) {
        fail("its sizes don't agree");
    }
    std::vector<std::uint8_t> raw(rawSize);
    if (ZSTD_decompress(raw.data(), raw.size(), stored.data(), stored.size()) != raw.size() || packCrc(raw) != crc) {
        fail("damaged");
    }
    ByteReader data(raw, "shadow masks");
    entries_.reserve(masks);
    std::size_t bits = 0;
    for (std::uint32_t i = 0; i < masks; ++i) {
        Entry e;
        e.image = data.u32();
        e.guard = data.u32();
        e.width = data.u16();
        e.height = data.u16();
        e.x = data.u16();
        e.y = data.u16();
        e.boxWidth = data.u16();
        e.boxHeight = data.u16();
        e.bits = bits;
        const std::size_t its = rowBytes(e.boxWidth) * e.boxHeight;
        if (e.image >= imageCount_ || (!entries_.empty() && e.image <= entries_.back().image) || e.boxWidth == 0 || e.boxHeight == 0 ||
            e.x + e.boxWidth > e.width || e.y + e.boxHeight > e.height || e.width > kMaxSide || e.height > kMaxSide || its > rawSize - bits) {
            fail("entry " + std::to_string(i) + " is wrong");
        }
        bits += its;
        entries_.push_back(e);
    }
    const auto rest = data.bytes(bits);
    data.expectEnd();
    bits_.assign(rest.begin(), rest.end());
}

const ShadowPack::Entry* ShadowPack::find(std::uint32_t image) const
{
    const auto it = std::ranges::lower_bound(entries_, image, {}, &Entry::image);
    return it != entries_.end() && it->image == image ? &*it : nullptr;
}

ShadowMask ShadowPack::mask(const Entry& e) const
{
    ShadowMask out{e.image, e.guard, e.width, e.height, {}};
    out.pixels.assign(std::size_t{e.width} * e.height, 0);
    for (std::size_t y = 0; y < e.boxHeight; ++y) {
        const std::uint8_t* row = &bits_[e.bits + y * rowBytes(e.boxWidth)];
        for (std::size_t x = 0; x < e.boxWidth; ++x) {
            out.pixels[(e.y + y) * e.width + e.x + x] = row[x / 8] >> (x % 8) & 1;
        }
    }
    return out;
}

std::filesystem::path hdShadowPackFile(const std::filesystem::path& pack)
{
    std::filesystem::path file = pack;
    file.replace_extension();
    file += "_shadows.nxs";
    return file;
}

std::vector<std::uint8_t> writeShadowPack(std::vector<ShadowBits> masks, const ShadowPackFor& madeFor, ShadowPress press)
{
    std::ranges::sort(masks, {}, &ShadowBits::image);
    ByteWriter entries;
    std::uint32_t written = 0;
    std::size_t bits = 0;
    for (std::size_t i = 0; i < masks.size(); ++i) {
        const ShadowBits& m = masks[i];
        if (m.image >= madeFor.imageCount || (i > 0 && masks[i - 1].image == m.image) || m.x + m.boxWidth > m.width || m.y + m.boxHeight > m.height ||
            m.width > kMaxSide || m.height > kMaxSide || m.bits.size() != rowBytes(m.boxWidth) * m.boxHeight) {
            fail("image " + std::to_string(m.image) + " can't be written");
        }
        if (m.bits.empty()) {
            continue;
        }
        entries.u32(m.image);
        entries.u32(m.guard);
        for (const std::uint16_t v : {m.width, m.height, m.x, m.y, m.boxWidth, m.boxHeight}) {
            entries.u16(v);
        }
        bits += m.bits.size();
        ++written;
    }
    std::vector<std::uint8_t> raw = std::move(entries).take();
    if (raw.size() + bits > kMaxRaw) {
        fail("too many");
    }
    raw.reserve(raw.size() + bits);
    for (const ShadowBits& m : masks) {
        raw.insert(raw.end(), m.bits.begin(), m.bits.end());
    }
    std::vector<std::uint8_t> stored(ZSTD_compressBound(raw.size()));
    const std::size_t size = ZSTD_compress(stored.data(), stored.size(), raw.data(), raw.size(), static_cast<int>(press));
    if (ZSTD_isError(size)) {
        fail(ZSTD_getErrorName(size));
    }
    ByteWriter out;
    out.bytes(kMagic);
    for (const std::uint32_t v : {kShadowPackVersion, madeFor.imageCount, madeFor.sourceIdxCrc, written, static_cast<std::uint32_t>(raw.size()),
                                  static_cast<std::uint32_t>(size), packCrc(raw), madeFor.imagePack, madeFor.rules}) {
        out.u32(v);
    }
    out.bytes(std::span(stored).first(size));
    return std::move(out).take();
}

} // namespace nox::video

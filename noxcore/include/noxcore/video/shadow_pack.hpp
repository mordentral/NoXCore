// The shadow masks' pack (.nxs): which pixels of a set of pictures are the shadow the art paints on the ground,
// worked out once ahead of time (noxcore/video/shadows/make_masks.hpp) and never guessed while playing. With dynamic
// shadows a picture is drawn without those pixels; the art's own files stay as they are, and without the masks its
// pictures keep the shadows painted into them. Only noxsdl reads it.
//
// There are two, of the same format:
//   video_shadows.nxs      video.bag's own pictures. Comes with the game.
//   video_hd_shadows.nxs   an HD image pack's (video_hd.nxp: hdShadowPackFile), found in the HD pictures
//                          themselves, at their size: their shadows needn't be the originals'. Comes with the pack.
//
// File, little endian:
//   header (44 bytes)
//     char[8] magic "NOXSHDW" 0x1A
//     u32 version (2)
//     u32 imageCount       slots: video.idx's images when it was made, or the HD pack's
//     u32 sourceIdxCrc     CRC-32 of that video.idx
//     u32 maskCount
//     u32 rawSize          of what follows, once decompressed
//     u32 storedSize       as stored
//     u32 crc              CRC-32 of the raw bytes
//     u32 imagePack        the HD image pack whose pictures it's of (image_pack.hpp's imagePackId); 0: video.bag's
//     u32 rules            how they were found (kShadowRules): one made by older rules can be made again
//   one zstd frame, whose raw bytes are
//     maskCount entries of 20 bytes, by image:
//       u32 image          its number in video.idx, or its slot in the HD pack
//       u32 guard          CRC-32 of the image's bytes in video.bag (VideoBag::readImage), or the HD pack's own of
//                          that image (PackEntry::crc)
//       u16 width, height  the image's size (an HD one's in its stored pixels)
//       u16 x, y           the mask's box in it
//       u16 boxWidth, boxHeight   (never 0)
//     then every mask's bits, in the same order: boxHeight rows of (boxWidth + 7) / 8 bytes, a pixel's bit
//     from the lowest of its byte up, 1 the shadow's
//
// A mask is for the one picture it was made for. Another video.idx than the pack's (a mod's or a translation's
// changed images), or an HD pack with some of its pictures changed since, is no reason to refuse the masks: whoever
// draws checks each image's guard then, and leaves a picture that isn't the same one alone.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace nox::video {

inline constexpr std::uint32_t kShadowPackVersion = 2;
/// How the masks are found (make_masks.cpp, shadow_keys.csv, shadow_fixes.txt): one more whenever that finds others,
/// and masks made by an earlier one are made again.
inline constexpr std::uint32_t kShadowRules = 2;

/// A picture's shadow: a byte a pixel, 1 the shadow's.
struct ShadowMask {
    std::uint32_t image = 0;
    std::uint32_t guard = 0;
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> pixels;
};

class ShadowPack {
public:
    /// Throws FormatError if it isn't one, or is damaged.
    explicit ShadowPack(const std::filesystem::path& file);
    explicit ShadowPack(std::span<const std::uint8_t> file);

    std::uint32_t imageCount() const { return imageCount_; }
    std::uint32_t sourceIdxCrc() const { return sourceIdxCrc_; }
    /// The HD image pack whose pictures it's of (imagePackId); 0: video.bag's.
    std::uint32_t imagePack() const { return imagePack_; }
    std::uint32_t rules() const { return rules_; }
    std::size_t size() const { return entries_.size(); }

    struct Entry {
        std::uint32_t image = 0;
        std::uint32_t guard = 0;
        std::uint16_t width = 0, height = 0;
        std::uint16_t x = 0, y = 0;
        std::uint16_t boxWidth = 0, boxHeight = 0;
        std::size_t bits = 0; ///< where its bits start
    };
    /// An image's entry; null: it has no shadow.
    const Entry* find(std::uint32_t image) const;
    /// Its mask, over the whole picture.
    ShadowMask mask(const Entry& entry) const;

private:
    std::uint32_t imageCount_ = 0;
    std::uint32_t sourceIdxCrc_ = 0;
    std::uint32_t imagePack_ = 0;
    std::uint32_t rules_ = 0;
    std::vector<Entry> entries_; ///< by image
    std::vector<std::uint8_t> bits_;
};

/// A mask as the file has it: its box in the picture, and that one's bits.
struct ShadowBits {
    std::uint32_t image = 0;
    std::uint32_t guard = 0;
    std::uint16_t width = 0, height = 0;
    std::uint16_t x = 0, y = 0;
    std::uint16_t boxWidth = 0, boxHeight = 0;
    std::vector<std::uint8_t> bits;
};

/// video.bag's: its name beside noxcore.exe, in the game folder or the settings folder.
inline constexpr const char* kShadowPackFile = "video_shadows.nxs";
/// The current HD image pack's, made since that pack by newer rules (kShadowRules): beside noxcore.exe, used while the
/// pack's own are older. (Not a .nxs: an update leaves every other one of those alone, update.cpp's protectedPath.)
inline constexpr const char* kNewerHdShadowFile = "video_hd_shadows.bin";
/// An HD image pack's: beside the pack, by its name (video_hd.nxp: video_hd_shadows.nxs).
std::filesystem::path hdShadowPackFile(const std::filesystem::path& pack);

/// What a pack is made from and for: its header's (the file comment).
struct ShadowPackFor {
    std::uint32_t imageCount = 0;
    std::uint32_t sourceIdxCrc = 0;
    std::uint32_t imagePack = 0;
    std::uint32_t rules = kShadowRules;
};

/// How hard the pack is pressed, as zstd's level. Small takes seconds, for a pack that's passed on; Quick a
/// hundredth of that, for a fifth more bytes.
enum class ShadowPress { Quick = 1, Small = 19 };

/// The pack's bytes. The masks in any order, an image at most once; an empty one is left out. Throws
/// FormatError on a mask whose box isn't within its picture or that hasn't its box's bits.
std::vector<std::uint8_t> writeShadowPack(std::vector<ShadowBits> masks, const ShadowPackFor& madeFor, ShadowPress press);

} // namespace nox::video

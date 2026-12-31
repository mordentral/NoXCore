// Motion maps: a picture between two of an animation's, made from the two instead of kept. An image pack slot may hold
// one (kCodecMotion, image_pack.hpp): for every 4 x 4 pixels of the picture between, where what's there is in the one
// before and in the one after, and which of them shows it. Baked from the models the pictures were rendered of, so
// they're exact; a move too wild for them (something neither picture shows) keeps a picture of its own in the pack.
//
// Raw bytes, little endian:
//   u32 from, to       the slots of the two pictures (video.idx's images)
//   u16 at             how far between them, in 1/65536ths
//   u8  cell           the side of a cell, in pixels
//   u8  unit           an offset's unit: half a pixel, shifted left by this
//   u8  shadow[3]      the colour of the shadow painted into the pictures; u8 0
//   i16 x, y           the first cell's place, in cells from the pictures' common origin (an image's draw offset 0, 0)
//   u16 w, h           the cells
//   u8  flags[w * h]   1: `from` shows it, 2: `to` does, 4: something is there, 8: it's shadow
//   u8  four planes [w * h]: x and y to `from`, then x and y to `to` plus those to `from` (about 0 when it moves
//                      evenly), each less what the cells to the left and above say (mod 256)
#pragma once

#include "noxcore/video/image_pack.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace nox::video {

struct MotionMap {
    std::uint32_t from = 0;
    std::uint32_t to = 0;
    float at = 0.5f;
    int cell = 4;
    std::array<std::uint8_t, 3> shadow{};
    int x = 0; ///< in cells
    int y = 0;
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> flags;
    std::vector<std::array<float, 4>> offsets; ///< in pixels: to `from` (x, y), to `to` (x, y)
};

/// Throws FormatError on bad data.
MotionMap parseMotionMap(std::span<const std::uint8_t> raw);

/// One of the two pictures made ready for it: what each pixel is, looked up once.
struct MotionKey {
    PackImage image; ///< its `rgba` (level 0) and material plane
    /// A byte a pixel: 0 clear, 1 the painted shadow, else 2 + twice its material, + 1 if it's solid.
    std::vector<std::uint8_t> kind;
};
MotionKey motionKey(PackImage image, const std::array<std::uint8_t, 3>& shadow);

/// The picture between `a` and `b` into `out`, whose box, sizes and planes to fill are set: its `rgba`, and its
/// material plane if either has one.
void composeBetween(const MotionKey& a, const MotionKey& b, const MotionMap& map, PackImage& out);

} // namespace nox::video

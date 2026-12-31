// A quick BC7 encoder for pictures made while the game runs (in-betweens: motion_map.hpp) and for the image pack's
// two-channel ones (kCodecGrey), which go to the GPU as every other pack picture does. Not the best BC7 there is: one
// or two modes a block and no searching, for tens of nanoseconds a block; the pack's own BC7 comes from videotools.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace nox::video {

/// One 4 x 4 block of RGBA (straight alpha, 64 bytes) as 16 bytes of BC7. The colour of clear pixels isn't kept.
void encodeBc7Block(const std::uint8_t* rgba, std::uint8_t* out);

/// A w x h RGBA picture's blocks, padded to whole ones with clear pixels, as an image pack level lies (bc7Levels).
std::vector<std::uint8_t> encodeBc7Quick(std::span<const std::uint8_t> rgba, std::uint32_t w, std::uint32_t h);

/// Half the size (rounded up), each pixel its 2 x 2 block's average weighted by alpha, so clear pixels don't darken the edges: the next
/// mip level.
std::vector<std::uint8_t> halveRgba(std::span<const std::uint8_t> rgba, int w, int h, int& ow, int& oh);

/// A block of a picture of greys and alpha, each kept as a BC4 block of 8 bytes, as BC7.
void greyToBc7Block(const std::uint8_t* grey, const std::uint8_t* alpha, std::uint8_t* out);

} // namespace nox::video

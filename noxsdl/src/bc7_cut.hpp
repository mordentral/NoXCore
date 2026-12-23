// A part of a picture taken out of its BC7 blocks (dynamic shadows: the shadow painted into it), so that what's left
// needs no more of the graphics memory than the picture did: a quarter of what its pixels would.
//
// The blocks nothing is taken from stay as they are, those everything is taken from are clear, and only the few that
// the cut goes through are encoded again. No SDL.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace noxsdl {

/// Sixteen pixels (4 rows of 4, RGBA, straight alpha) as a BC7 block: good for a cut's edge, and quick. (A pack's own
/// encoder tries far more: videotools.)
void encodeBc7Block(std::span<const std::uint8_t, 64> pixels, std::span<std::uint8_t, 16> block);

/// One level's blocks (rows of them over width x height pixels, padded to whole blocks) with what's cut out of it: `cut`,
/// a byte a pixel, not 0 where something is; `rgba` the level's pixels without it.
void cutBc7(std::vector<std::uint8_t>& blocks, int width, int height, std::span<const std::uint8_t> cut, std::span<const std::uint8_t> rgba);

} // namespace noxsdl

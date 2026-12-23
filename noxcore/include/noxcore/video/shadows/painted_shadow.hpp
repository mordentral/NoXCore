// Which of a picture's pixels a shadow mask covers, also where the picture has more of them than the mask: an HD
// one drawn by its original's mask, or one whose own shadow was found at the original's size (make_masks.hpp).
#pragma once

#include "noxcore/video/shadow_pack.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace nox::shadows {

/// The part of the mask's picture a picture shows, in the mask's pixels: an HD image may have a crop of its own
/// (PackImage::original), which can also reach past the original's edges. No width: all of it.
struct PictureCrop {
    int x = 0, y = 0, width = 0, height = 0;
};

/// A byte a pixel of the picture (width x height RGBA, straight alpha), 1 the shadow's. Of the mask's own size: the
/// mask as it is. Larger: the mask enlarged, and of what it covers only what's as dark as a shadow goes.
/// `material`: the picture's material bytes, or empty.
std::vector<std::uint8_t> paintedShadowIn(std::span<const std::uint8_t> rgba, std::span<const std::uint8_t> material, int width, int height,
                                          const video::ShadowMask& shadow, const PictureCrop& crop = {});

} // namespace nox::shadows

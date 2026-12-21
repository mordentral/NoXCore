// What the game's own logic knows of an image drawn: the video.bag image's box. An HD pack image
// with a crop of its own (a 3D bake cropped to its figure) is drawn at its own box, but the line a
// thing sunk into the floor is cut at goes by the original's (image_pack.hpp's source box): the cut
// belongs to the figure's feet, which the art keeps where the original's are, while the HD crop's
// bottom moves with its shadow and soft edges. (The drawable sight test's box stays the drawn one:
// map_view.cpp's noteImage.)
#pragma once

#include "noxcore/video/image_pack.hpp"

#include <optional>

namespace noxsdl {

/// An image's box in original pixels (world units): its draw offset and logical size.
struct SpriteBox {
    float offsetX = 0;
    float offsetY = 0;
    float width = 0;
    float height = 0;
};

/// A pack image's original box as a sprite's (Sprite::original); unset stays unset.
inline std::optional<SpriteBox> spriteBoxOf(const std::optional<nox::video::PackBox>& b)
{
    if (!b) {
        return std::nullopt;
    }
    return SpriteBox{static_cast<float>(b->offsetX), static_cast<float>(b->offsetY), static_cast<float>(b->width),
                     static_cast<float>(b->height)};
}

/// Where a thing sunk into the floor (z < 0) drawn from `y` is cut: the original image's bottom,
/// its depth up. `game`: the original image's box (Sprite::gameBox).
inline float sinkLine(float y, const SpriteBox& game, float z)
{
    return y + game.offsetY + game.height + z;
}

} // namespace noxsdl

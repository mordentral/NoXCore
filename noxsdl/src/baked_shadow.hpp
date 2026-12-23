// The shadow the game's art paints on the ground beside a thing: patches of one flat dark grey in the
// thing's own picture. The 3D view looks for it itself, to throw its shadow with the body alone
// (view3d.cpp); with dynamic shadows the 2D view draws the picture without it, by the finished masks of
// video_shadows.nxs (noxcore/video/shadow_pack.hpp, SpriteCache::withoutShadow).
#pragma once

#include "noxcore/video/shadow_pack.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <span>
#include <vector>

namespace noxsdl {

struct BakedShadow {
    std::vector<std::uint8_t> mask; ///< one byte a pixel of the original: 1 shadow
    int width = 0, height = 0;
    SDL_Rect body{0, 0, 0, 0}; ///< the bounds of its solid pixels but the shadow's
    bool any = false;
};

/// Looks for it in an original's pixels (width x height RGBA, straight alpha).
BakedShadow findBakedShadow(std::span<const std::uint8_t> rgba, int width, int height);

/// The part of the original a picture shows, in the original's pixels: an HD image may have a crop of its own
/// (PackImage::original), which can also reach past the original's edges. No width: all of it.
struct PictureCrop {
    int x = 0, y = 0, width = 0, height = 0;
};
/// Takes a picture's painted shadow out of it: of the original the mask is for, or an upscaled one of that,
/// or of the part of it that `crop` says (`material`: the picture's own material bytes, or empty).
void erasePaintedShadow(std::vector<std::uint8_t>& rgba, std::span<const std::uint8_t> material, int width, int height,
                        const nox::video::ShadowMask& shadow, const PictureCrop& crop = {});

/// A picture without its painted shadow is an image of its own (SpriteCache): its number is the
/// original's with this added, which is more than any other image's.
inline constexpr std::int32_t kWithoutShadow = 0x40000000;
/// The picture an image number stands for, with or without its painted shadow.
constexpr std::int32_t originalImage(std::int32_t index) { return index >= kWithoutShadow ? index - kWithoutShadow : index; }

} // namespace noxsdl

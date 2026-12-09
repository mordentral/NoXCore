// World-to-screen mapping. Everything is laid out in world units (the original game's pixels),
// and the camera scales by `zoom`, so the view works at any window size and HD art only changes
// the textures, never positions.
#pragma once

#include <SDL3/SDL.h>

#include <cmath>

namespace noxsdl {

struct Camera {
    float x = 2944; ///< world point at the centre of the view
    float y = 2944;
    float zoom = 1; ///< screen pixels per world unit
    int viewWidth = 1024;
    int viewHeight = 768;

    float left() const { return x - viewWidth / (2 * zoom); }
    float top() const { return y - viewHeight / (2 * zoom); }
    float right() const { return x + viewWidth / (2 * zoom); }
    float bottom() const { return y + viewHeight / (2 * zoom); }

    /// Sampling for original-resolution art at this zoom: pixel-art scaling (crisp, even pixels at
    /// fractional factors) when magnifying, linear when shrinking so detail averages out instead
    /// of shimmering.
    SDL_ScaleMode artScaleMode() const { return zoom >= 1 ? SDL_SCALEMODE_PIXELART : SDL_SCALEMODE_LINEAR; }

    /// Screen rectangle for a world rectangle, with edges snapped to whole pixels.
    SDL_FRect toScreen(float wx, float wy, float ww, float wh) const
    {
        // In doubles, a hair over: many edges fall exactly on a pixel (a whole world unit at a
        // zoom like 1.25 or 1.5), and a camera on whole screen pixels sits at fractions of a unit
        // a float can't hold, so float rounding put each edge on either side of its pixel as the
        // camera moved: things wobbled a pixel against the floor.
        constexpr double kHair = 1e-3;
        const double z = zoom;
        const double l = static_cast<double>(x) - viewWidth / (2 * z);
        const double t = static_cast<double>(y) - viewHeight / (2 * z);
        const auto x0 = static_cast<float>(std::floor((wx - l) * z + kHair));
        const auto y0 = static_cast<float>(std::floor((wy - t) * z + kHair));
        const auto x1 = static_cast<float>(std::floor((static_cast<double>(wx) + ww - l) * z + kHair));
        const auto y1 = static_cast<float>(std::floor((static_cast<double>(wy) + wh - t) * z + kHair));
        return {x0, y0, x1 - x0, y1 - y0};
    }
};

} // namespace noxsdl

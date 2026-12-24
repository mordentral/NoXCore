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
        const SDL_FPoint a = pixelAt(wx, wy);
        const SDL_FPoint b = pixelAt(static_cast<double>(wx) + ww, static_cast<double>(wy) + wh);
        return {a.x, a.y, b.x - a.x, b.y - a.y};
    }

    /// Screen rectangle for one frame of an animation: `offsetX`, `offsetY` and its size from the
    /// world point (wx, wy) all its frames share, that point alone snapped to a whole pixel. The
    /// frames are cropped to different sizes: with their edges snapped (toScreen) each would be
    /// stretched its own way at a zoom between whole ones, and what stands still in them (a torch's
    /// pole under its flame) would shift up to a pixel as it plays. At a whole zoom, the same as toScreen.
    SDL_FRect frameToScreen(float wx, float wy, float offsetX, float offsetY, float ww, float wh) const
    {
        const SDL_FPoint a = pixelAt(wx, wy);
        return {a.x + offsetX * zoom, a.y + offsetY * zoom, ww * zoom, wh * zoom};
    }

private:
    /// The whole screen pixel a world point is on.
    SDL_FPoint pixelAt(double wx, double wy) const
    {
        // In doubles, a hair over: many edges fall exactly on a pixel (a whole world unit at a
        // zoom like 1.25 or 1.5), and a camera on whole screen pixels sits at fractions of a unit
        // a float can't hold, so float rounding put each edge on either side of its pixel as the
        // camera moved: things wobbled a pixel against the floor.
        constexpr double kHair = 1e-3;
        const double z = zoom;
        const double l = static_cast<double>(x) - viewWidth / (2 * z);
        const double t = static_cast<double>(y) - viewHeight / (2 * z);
        return {static_cast<float>(std::floor((wx - l) * z + kHair)), static_cast<float>(std::floor((wy - t) * z + kHair))};
    }
};

} // namespace noxsdl

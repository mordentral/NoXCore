// The resolutions Options offers (options_window.cpp's Screen Resolution): how much of the world a
// game shows, a unit a pixel, whatever the window's size (App::viewWidth).
//
// The game's four (1024 x 576 only in some installs), 1184 x 666 (16:9 with the area of 1024 x 768),
// the ultra widescreen 1376 x 576 (3440 x 1440 screens' shape, about the same area) and 1366 x 576
// (2560 x 1080 screens', which fills them), and the larger ones up to 3840 x 2160.
#pragma once

#include <algorithm>
#include <array>
#include <utility>

namespace noxsdl {

struct Resolution {
    int width, height;
    const char* name;
};

inline constexpr std::array<Resolution, 15> kResolutions{{{640, 480, "640 X 480"},
                                                          {800, 600, "800 X 600"},
                                                          {1024, 768, "1024 X 768"},
                                                          {1024, 576, "1024 X 576 (16:9)"},
                                                          {1184, 666, "1184 X 666 (16:9)"},
                                                          {1280, 720, "1280 X 720 (16:9)"},
                                                          {1366, 576, "1366 X 576 (21:9)"},
                                                          {1376, 576, "1376 X 576 (21:9)"},
                                                          {1600, 900, "1600 X 900 (16:9)"},
                                                          {1920, 1080, "1920 X 1080 (16:9)"},
                                                          {2144, 1206, "2144 X 1206 (16:9)"},
                                                          {2560, 1080, "2560 X 1080 (21:9)"},
                                                          {2560, 1440, "2560 X 1440 (16:9)"},
                                                          {3200, 1800, "3200 X 1800 (16:9)"},
                                                          {3840, 2160, "3840 X 2160 (16:9)"}}};

/// The view a VideoMode gives: one of the resolutions as it is, any other size held to what the
/// smaller ones show (1024 x 768, or 1376 x 576 when wider than 1024).
constexpr std::pair<int, int> viewSizeOf(int width, int height)
{
    for (const Resolution& r : kResolutions) {
        if (r.width == width && r.height == height) {
            return {width, height};
        }
    }
    const int w = std::clamp(width, 320, 1376);
    return {w, std::clamp(height, 240, w > 1024 ? 576 : 768)};
}

} // namespace noxsdl

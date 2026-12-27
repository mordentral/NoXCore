// The 3D view's sky, as numbers: its colours, clouds, sun, moon and stars, from the light of the place one is in and the
// weather there (view3d_sky_pass.cpp draws it). Not in the game, whose view never looks up.
//
// The ambient light tells the hour: its brightness goes from night to day, its hue tints the sky, and one that's neither
// dark nor bright and has more red than blue is an evening's.
#pragma once

#include <array>
#include <cstdint>

namespace noxsdl::sky {

using Colour = std::array<float, 3>;

/// The way to the sun, or the moon: where the shadows' light comes from (view3d_shadows.cpp).
inline constexpr float kSunX = 0.97f * 1.3f, kSunY = 0.243f * 1.3f, kSunZ = 1;

/// The weather's part in it: how much of each, 0-1, and the wind.
struct Weather {
    float rain = 0, snow = 0, storm = 0, fog = 0;
    float windX = 0, windY = 0;
    bool still = false; ///< no flicker (the weather effects reduced)
    /// How much of the sky it hides.
    float cover() const;
    bool operator==(const Weather&) const = default;
};
/// `from` on its way to `to`, `t` 0-1.
Weather between(const Weather& from, const Weather& to, float t);

struct Look {
    Colour top{}, horizon{}; ///< overhead, and at the horizon: what far things fade to
    float sun = 0;           ///< 1 the sun's up, 0 the moon
    Colour shine{};          ///< its colour,
    float shines = 0;        ///< and how much of it comes through
    float stars = 0;
    Colour lit{}, dark{};    ///< the clouds, where they're lit and underneath
    float clouds = 0;        ///< whether there are any (none under a roof)
    float cover = 0;         ///< and how much of the sky they hide
    Colour dusk{};
    float dusky = 0;
};
/// `ambient`: the light there, 0-255. `outdoors`: 1 under the sky, 0 under rock, between while one steps out.
Look look(const std::array<std::uint8_t, 3>& ambient, const Weather& weather, float outdoors);

/// A storm's lightning at a time (seconds): how bright, 0-1, and which way it is.
struct Flash {
    float bright = 0;
    float x = 1, y = 0;
};
Flash flash(double seconds, const Weather& weather);

} // namespace noxsdl::sky

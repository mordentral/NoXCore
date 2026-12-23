// Dynamic shadows' automatic ambient light (Options' Ambient Light): how much of a map's own light there is, by the place.
// Most maps are lit so evenly that their lamps and fires hardly show, some are nearly dark, and many are both by turns.
//
// A bright place gets darker, the brighter the more, but never darker than a dim one is, and a dark one stays as it is. And it
// gets darker for the sake of the lights there are: where there's hardly one for some way round, it keeps most of its light, as it
// would only be gloomier for it. What's shown follows slowly, like the eye does, from one place to another.
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace noxsdl {

/// How much light from lamps and fires there is round each part of a map, 0-1. Walls aren't in it.
class Lamplight {
public:
    struct Point {
        float x = 0, y = 0;
    };
    struct Lamp {
        float x = 0, y = 0;
        float radius = 0; ///< how far it reaches
        float bright = 0; ///< at its middle, 0-1
    };
    Lamplight() = default;
    /// `floor`: the middles of the map's floor tiles, as only what's lit there counts.
    Lamplight(std::span<const Point> floor, std::span<const Lamp> lamps);

    float at(float x, float y) const;

private:
    static constexpr int kSide = 128;    ///< cells each way
    static constexpr float kCell = 46;   ///< world units, a floor tile's width
    std::vector<float> lit_;             ///< empty: none anywhere
};

class AutoAmbient {
public:
    using Colour = std::array<std::uint8_t, 3>;

    /// How bright a colour is, 0-255.
    static float bright(const Colour& c);

    /// The light to show for a map's own light where there's `lit` (Lamplight) round about.
    static Colour shown(Colour ambient, float lit);

    /// This frame's, with the view's middle at (x, y). `time` in game frames.
    Colour step(Colour ambient, float lit, float x, float y, double time);
    /// How much of the map's light the last step's place has in the end, percent.
    int percent() const { return percent_; }
    /// The next step starts afresh.
    void clear() { going_ = false; }

private:
    std::array<float, 3> now_{};
    float x_ = 0, y_ = 0;
    double time_ = 0;
    int percent_ = 100;
    bool going_ = false;
};

} // namespace noxsdl

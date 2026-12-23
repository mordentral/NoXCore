// Dynamic shadows: how flames' lights stir, and the light of what burns on the ground (class FIRE: flames, campfires,
// burning powder).
#pragma once

#include "lighting.hpp"

#include <cstdint>
#include <functional>
#include <vector>

namespace noxsdl {

/// Gives the frame's flickering lights (torches on poles, candles, fireplaces, flames; not missiles') a Waver. The game
/// gives them another strength at random every game frame, so their reach jumps by up to a quarter: the light's outer
/// ring trembles, and here, where lights carry further, more than in the game. A flame's light keeps about its middle
/// reach instead, gets a little brighter and dimmer, and sways a little, and its shadows with it. `time` in game frames.
void burnEvenly(std::vector<LightSource>& lights, double time);

/// The game's flames hardly light anything: a torch's light is 50 strong, a Burn's flame 15, too little for a shadow. With
/// dynamic shadows a fire lights what's round it. Flames come in crowds (a Firewalk's trail, a burning hall: up to 67
/// within 150 units), whose lights would add up to a glare and fill each other's shadows, so each clump has one light
/// between them, stronger the more there are. It flares up with them, goes where they go, wavers and dies away.
class FireLights {
public:
    /// Whether a wall that stops light is between two places.
    using Walled = std::function<bool(lightshadow::Point, lightshadow::Point)>;
    /// The clumps' lights, added to the frame's `lights`, whose own fires (LightSource::fire) then only light the ground
    /// they stand on. `time` in game frames; `view`: what's on the screen.
    void add(std::vector<LightSource>& lights, double time, const Camera& view, const Walled& walled);
    void clear();

private:
    struct Clump {
        float x = 0, y = 0;
        float size = 0;     ///< the light's intensity
        float strength = 0; ///< 0-1: how far it has flared up or died away
        Rgb color{};
        std::uint32_t seed = 0;
        bool live = true;     ///< some of it was made in play (LightSource::live)
        bool leaving = false; ///< its fires are gone, or another's now
        // This frame's fires of it.
        float sum = 0, most = 0, sumX = 0, sumY = 0;
        float others = 0; ///< how much burns near it as well
    };
    std::vector<Clump> clumps_;
    std::uint32_t made_ = 0;
    double time_ = 0;
    bool started_ = false;
};

} // namespace noxsdl

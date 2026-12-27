#pragma once
// The first-person eye's place between the whole units it's given (no SDL: tested on its own).
//
// A server's places are rounded, so a straight run given by them sways and its speed ticks, which close up is
// seen. The true place is somewhere within the rounding's cell round the given one. SteadyPlace goes on at a
// smoothed speed and is held to that cell: it's never further off than the given place may be itself, so it adds
// no delay, and when the given place stops it rests where it is in the cell instead of going to its middle.

#include <algorithm>
#include <array>
#include <cmath>

namespace noxsdl {

class SteadyPlace {
public:
    using Place = std::array<float, 3>;
    /// The place now for `given`, `dt` seconds after the last. `cell`: the rounding's, each way from it (half a unit
    /// for whole units, 1 for even ones; 0: it's exact, and taken as it is). `glides`: the given place moves every
    /// frame, not in the server's steps (which are kept as they are, less what the cell takes up).
    const Place& step(const Place& given, float cell, bool glides, float dt)
    {
        constexpr float kJump = 25;       // further in a frame: put somewhere else
        constexpr float kSpeedOver = 0.07f; // the speed's smoothing (s)
        constexpr float kMiddleOver = 0.2f; // back to the cell's middle as we go (s): neither ahead nor behind
        constexpr float kWhole = 40;      // (units a second) the pull's whole from here; none at rest
        const float moved = length({given[0] - given_[0], given[1] - given_[1], given[2] - given_[2]});
        if (!known_ || cell <= 0 || dt <= 0 || moved > kJump) {
            if (!known_ || cell <= 0 || moved > kJump) {
                speed_ = {};
                place_ = given;
            }
            known_ = true;
            given_ = given;
            return place_;
        }
        const float share = 1 - std::exp(-dt / kSpeedOver);
        for (std::size_t i = 0; i < 3; ++i) {
            speed_[i] = glides ? speed_[i] + ((given[i] - given_[i]) / dt - speed_[i]) * share : 0.0f;
        }
        const float pull = (1 - std::exp(-dt / kMiddleOver)) * std::min(length(speed_) / kWhole, 1.0f);
        for (std::size_t i = 0; i < 3; ++i) {
            const float on = place_[i] + speed_[i] * dt;
            place_[i] = std::clamp(on + (given[i] - on) * pull, given[i] - cell, given[i] + cell);
        }
        given_ = given;
        return place_;
    }
    void forget() { known_ = false; }

private:
    static float length(const Place& v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
    Place place_{}, given_{}, speed_{};
    bool known_ = false;
};

} // namespace noxsdl

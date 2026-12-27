#pragma once
// The way between the view from above and first person (no SDL: tested on its own).
//
// Both are one kind of view: an eye behind us and as far over us, `back` each way, looking down at us at 45 degrees
// through a lens of the focal length `focal`, upright lines kept upright. From above it's very far off with a lens as
// long, which is the 2D view's flat projection; in first person it's in our own eyes with a wide one. On the way it
// comes in by the distance's logarithm, so it seems to go at an even speed.

#include <algorithm>
#include <cmath>

namespace noxsdl::swoop {

constexpr float kSeconds = 0.8f; // from one to the other

/// Where the view is on the way, 0 (first person) to 1 (from above), `dt` seconds on.
inline float move(float way, bool up, float dt) { return std::clamp(way + (up ? dt : -dt) / kSeconds, 0.0f, 1.0f); }

/// The share of the view from above there: eased at both ends.
inline float eased(float way) { return way * way * (3 - 2 * way); }

/// How far back and up the eye is (`far`: from above).
inline float back(float share, float far)
{
    constexpr float kNearby = 60; // under this it comes in evenly
    if (share >= 1) {
        return far;
    }
    return kNearby * (std::exp(std::log(far / kNearby + 1) * std::pow(share, 1.4f)) - 1);
}

/// The lens: first person's `wide`, and from above `zoom` screen pixels a unit at us.
inline float focal(float share, float back, float wide, float zoom) { return zoom * back + wide * (1 - share) * (1 - share); }

/// The look's slope: down at us, turning into our own `slope` as it gets to our eyes.
inline float look(float back, float slope)
{
    constexpr float kOurs = 200; // from here on
    const float t = std::clamp(back / kOurs, 0.0f, 1.0f);
    return std::lerp(slope, -1.0f, t * t * (3 - 2 * t));
}

} // namespace noxsdl::swoop

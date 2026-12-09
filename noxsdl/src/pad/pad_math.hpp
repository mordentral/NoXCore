// (noxcpp) The game controller's numbers: a stick's dead zones, a trigger read as a button, the
// stick's tilt as the walk's or run's cursor point. Pure functions (no SDL), so the tests check them as they are.
//
// A stick is read as one point, not two axes: inside the inner dead zone it's at rest; past it the
// tilt is scaled again from 0 there to 1 at the outer dead zone (so a small push past the dead zone
// is a small move, not a jump to the zone's edge), and past the outer one it's full. The direction
// is kept as pushed. A trigger counts as pressed at its threshold and as let go a little under it,
// so a finger resting on the threshold doesn't press it over and over.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace noxsdl::pad {

/// A stick's point, -1 to 1 each way: x right, y down (as SDL reads it, and as the screen goes).
struct StickVec {
    float x = 0;
    float y = 0;

    bool operator==(const StickVec&) const = default;
    float length() const { return std::hypot(x, y); }
};

/// The defaults (noxcore_controller.cfg's DeadZone, OuterDeadZone, TriggerThreshold).
inline constexpr float kDefaultDeadZone = 0.18f;
inline constexpr float kDefaultOuterDeadZone = 0.95f;
inline constexpr float kDefaultTriggerThreshold = 0.35f;
/// How far under its threshold a pressed trigger must come back to count as let go.
inline constexpr float kTriggerHysteresis = 0.1f;

/// An SDL axis value (-32768 to 32767) as -1 to 1.
inline float axisUnit(std::int16_t v)
{
    return v >= 0 ? static_cast<float>(v) / 32767.0f : static_cast<float>(v) / 32768.0f;
}

/// A trigger's SDL axis value (0 to 32767; some drivers dip below 0 at rest) as 0 to 1.
inline float triggerUnit(std::int16_t v)
{
    return std::clamp(static_cast<float>(v) / 32767.0f, 0.0f, 1.0f);
}

/// The radial dead zone with rescale: `raw` at rest inside `inner`, full past `outer`, scaled
/// between, its direction kept. (outer is kept above inner.)
inline StickVec radialDeadZone(StickVec raw, float inner, float outer)
{
    inner = std::clamp(inner, 0.0f, 0.95f);
    outer = std::clamp(outer, inner + 0.01f, 1.0f);
    const float m = raw.length();
    if (m <= inner || m <= 0.0f) {
        return {};
    }
    const float scaled = std::clamp((m - inner) / (outer - inner), 0.0f, 1.0f);
    return {raw.x / m * scaled, raw.y / m * scaled};
}

/// A trigger as a button: pressed at `threshold`, let go under it less kTriggerHysteresis.
inline bool triggerHeld(bool wasHeld, float value, float threshold)
{
    threshold = std::clamp(threshold, 0.05f, 1.0f);
    if (wasHeld) {
        return value > std::max(threshold - kTriggerHysteresis, 0.02f);
    }
    return value >= threshold;
}

/// Walking with the stick: the game walks while the cursor point is under 100 units from the
/// player and runs past that (and, once running, till the player stops), so the stick puts the
/// point out from the player by its tilt, as the mouse's distance does: from kNearReach at the
/// dead zone's edge out to the run distance at the run threshold (noxcore_controller.cfg's
/// RunThreshold), then on to kRunReach at full tilt, a straight line each side.
inline constexpr float kNearReach = 24;
inline constexpr float kRunDistance = 100;
inline constexpr float kRunReach = 160;
/// The point at rest, while the pad is in use: a walk's length the way the stick last leaned.
inline constexpr float kWalkReach = 60;
/// RunThreshold's default: running from three quarters of the stick's lean past the dead zone
/// (about three quarters of its travel at the default dead zone).
inline constexpr float kDefaultRunThreshold = 0.75f;
/// Once running, the server keeps the run till the player stops (as the mouse's held button does).
/// The stick leaned back under the threshold by this much asks for a walk: the move let go for the
/// moment the server takes to end the run (padPlaySteer).
inline constexpr float kWalkAgainBelow = 0.1f;

/// The cursor point's distance from the player for a tilt (0 to 1, after the dead zone; 0 at
/// its edge) and the run threshold (kept within 0.3 to 0.95).
inline float stickReach(float tilt, float runThreshold = kDefaultRunThreshold)
{
    const float t = std::clamp(tilt, 0.0f, 1.0f);
    const float th = std::clamp(runThreshold, 0.3f, 0.95f);
    if (t <= th) {
        return kNearReach + (kRunDistance - kNearReach) * (t / th);
    }
    return kRunDistance + (kRunReach - kRunDistance) * ((t - th) / (1.0f - th));
}

/// Whether a lean asks to walk again while running (kWalkAgainBelow under the run threshold).
inline bool walkAgain(float tilt, float runThreshold = kDefaultRunThreshold)
{
    return tilt > 0 && tilt < std::clamp(runThreshold, 0.3f, 0.95f) - kWalkAgainBelow;
}

/// The 3D view's look on the right stick: radians a second at full tilt, across and up and down.
inline constexpr float kLookYawRate = 3.5f;   // about 200 degrees a second
inline constexpr float kLookPitchRate = 2.2f; // about 125
/// Of the tilt (0 to 1, after the dead zone), the share of the full rate: a little linear for
/// the first touch, mostly cubed, so small leans aim finely and a full one turns round fast.
inline float lookCurve(float tilt)
{
    const float t = std::clamp(tilt, 0.0f, 1.0f);
    return 0.25f * t + 0.75f * t * t * t;
}

/// The right stick's turn of the 3D view over `seconds`: {yaw, pitch} in radians, yaw toward the
/// stick's x (right: clockwise, as the mouse moved right), pitch up for the stick pushed up (y
/// negative; InvertY is already in the stick as read). The direction is kept as pushed.
inline StickVec lookTurn(StickVec right, float seconds)
{
    const float m = right.length();
    if (m <= 0.0f || seconds <= 0.0f) {
        return {};
    }
    const float k = lookCurve(m) / m * seconds;
    return {right.x * k * kLookYawRate, -right.y * k * kLookPitchRate};
}

/// The 3D view's walk on the left stick: from the view (`right` across, `forward` ahead: the stick
/// pushed up) and the cursor point's distance for its lean (stickReach: a walk under the run
/// threshold, a run past it). All 0 at rest.
struct ViewWalk {
    float right = 0;
    float forward = 0;
    float reach = 0;
};
inline ViewWalk viewWalk(StickVec left, float runThreshold = kDefaultRunThreshold)
{
    const float tilt = left.length();
    if (tilt <= 0.0f) {
        return {};
    }
    return {left.x, -left.y, stickReach(tilt, runThreshold)};
}

/// The rumble's cue (noxcore_controller.cfg's Rumble): the player's health and level as last seen,
/// a pulse when the health drops (the same player, the same maximum: not a new life or a new
/// level's bigger bar) or the level goes up. The first reading of a player only takes note.
struct RumbleWatch {
    enum class Pulse : std::uint8_t { None, Hurt, LevelUp };
    std::uint16_t self = 0;
    std::uint16_t health = 0;
    std::uint16_t maxHealth = 0;
    std::uint8_t level = 0;

    Pulse step(std::uint16_t who, std::uint16_t nowHealth, std::uint16_t nowMax, std::uint8_t nowLevel)
    {
        Pulse p = Pulse::None;
        if (who == self && who != 0) {
            if (level != 0 && nowLevel > level) {
                p = Pulse::LevelUp;
            } else if (health != 0 && nowMax == maxHealth && nowHealth < health) {
                p = Pulse::Hurt;
            }
        }
        self = who;
        health = nowHealth;
        maxHealth = nowMax;
        level = nowLevel;
        return p;
    }
};

} // namespace noxsdl::pad

#pragma once
// Third person's camera: over our right shoulder and behind, held off the walls (no SDL: tested on its own).
//
// The view stays the 3D view's: the same look (yaw, and a pitch that is a slope), only its eye is put back from our own.
// So the crosshair's line is the camera's, and what it's on is looked for past where we stand.

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace noxsdl::third {

using Point = std::array<float, 3>; // x, y, up

constexpr float kBack = 104;    // behind us
constexpr float kSide = 19;     // to the right
constexpr float kLift = 8;      // over our eyes
constexpr float kOver = 20;     // and as much more with no room behind us: over our head
constexpr float kWall = 60;     // what's this tall isn't looked over, however high it goes
constexpr float kMargin = 5;    // kept from a wall, more than the near plane's corners are off
constexpr float kFloor = 10;    // and from the floor
constexpr float kLowest = -0.85f, kHighest = 0.6f; // the pitch it may have
constexpr float kSeconds = 0.35f;  // from our eyes to there, or back
constexpr float kOutOver = 0.16f;  // going out again past a corner (s)
constexpr float kSeen = 14, kWhole = 24; // we're not drawn with the camera nearer than this; and all of us from here on

/// What it's held off: an upright face from a to b, this thick each way, between two heights.
struct Face {
    float ax = 0, ay = 0, bx = 0, by = 0;
    float half = 0;
    float low = 0, high = 0;
};

/// And a thing that stands about: four corners round its edge, between two heights. Solid: a table from over its top, too.
struct Block {
    std::array<std::array<float, 2>, 4> corners{};
    float low = 0, high = 0;
};

/// Whether a place on the map is within it.
inline bool within(const Block& b, float x, float y)
{
    int left = 0, right = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const auto &p = b.corners[i], &q = b.corners[(i + 1) % 4];
        const float side = (q[0] - p[0]) * (y - p[1]) - (q[1] - p[1]) * (x - p[0]);
        left += side >= 0;
        right += side <= 0;
    }
    return left == 4 || right == 4;
}

/// How much of the way from one point to another is clear of the blocks, 0 to 1 (one it starts in aside).
inline float clear(const Point& from, const Point& to, std::span<const Block> blocks)
{
    float best = 1;
    for (const Block& b : blocks) {
        float first = 0, last = 1;
        const auto cut = [&](float start, float end) { // (in where it's under 0)
            if (start > 0 && end > 0) {
                last = -1;
            } else if (start > 0) {
                first = std::max(first, start / (start - end));
            } else if (end > 0) {
                last = std::min(last, start / (start - end));
            }
        };
        float cx = 0, cy = 0;
        for (const auto& c : b.corners) {
            cx += c[0] / 4;
            cy += c[1] / 4;
        }
        for (std::size_t i = 0; i < 4; ++i) {
            const auto &p = b.corners[i], &q = b.corners[(i + 1) % 4];
            const auto side = [&](float x, float y) { return (q[0] - p[0]) * (y - p[1]) - (q[1] - p[1]) * (x - p[0]); };
            const float out = side(cx, cy) > 0 ? -1.0f : 1.0f;
            cut(side(from[0], from[1]) * out, side(to[0], to[1]) * out);
        }
        cut(from[2] - b.high, to[2] - b.high);
        cut(b.low - from[2], b.low - to[2]);
        if (first > 0 && first <= last) {
            best = std::min(best, first);
        }
    }
    return best;
}

/// How much of the way from one point to another is clear of the faces, 0 to 1.
inline float clear(const Point& from, const Point& to, std::span<const Face> faces)
{
    const float wx = to[0] - from[0], wy = to[1] - from[1];
    const float long_ = std::hypot(wx, wy);
    float best = 1;
    if (long_ < 1e-3f) {
        return best;
    }
    for (const Face& f : faces) {
        const float ex = f.bx - f.ax, ey = f.by - f.ay;
        const float length = std::hypot(ex, ey);
        if (length < 1e-3f) {
            continue;
        }
        const float nx = -ey / length, ny = ex / length;
        float start = (from[0] - f.ax) * nx + (from[1] - f.ay) * ny;
        float end = (to[0] - f.ax) * nx + (to[1] - f.ay) * ny;
        if (start < 0) {
            start = -start;
            end = -end;
        }
        if (end >= f.half || end >= start) {
            continue; // (not as far as it, or going away from it)
        }
        const float t = std::max((start - f.half) / (start - end), 0.0f);
        if (t >= best) {
            continue;
        }
        const float x = from[0] + wx * t, y = from[1] + wy * t, z = from[2] + (to[2] - from[2]) * t;
        const float along = ((x - f.ax) * ex + (y - f.ay) * ey) / length;
        if (along < -f.half || along > length + f.half || z < f.low || (z > f.high && f.high < kWall)) {
            continue;
        }
        best = t;
    }
    return best;
}

/// Where the camera may be: how far to the side and back from our eyes.
struct Reach {
    float side = 0;
    float back = 0;
};

inline Point sideOf(const Point& eye, float yaw, float side) { return {eye[0] - std::sin(yaw) * side, eye[1] + std::cos(yaw) * side, eye[2]}; }

/// The camera's place for a reach: back along the look from over the shoulder, never under `floor`.
inline Point place(const Point& eye, float yaw, float pitch, Reach reach, float floor)
{
    const Point over = sideOf(eye, yaw, reach.side);
    const float level = std::cos(pitch) * reach.back, far = std::min(reach.back / kBack, 1.0f);
    const float lift = (kLift + kOver * (1 - far)) * std::min(reach.back / kWhole, 1.0f);
    return {over[0] - std::cos(yaw) * level, over[1] - std::sin(yaw) * level,
            std::max(over[2] + lift - std::sin(pitch) * reach.back, floor + kFloor)};
}

/// As far as the faces let it, of `share` of the whole way.
inline Reach reach(const Point& eye, float yaw, float pitch, float share, float floor, std::span<const Face> faces,
                   std::span<const Block> blocks = {})
{
    Reach r;
    const float side = kSide * share, back = kBack * share;
    // (A line a little further than it goes, so that it stops short of what's there.)
    const auto free = [&](const Point& from, const Point& to, float whole) { return std::clamp(std::min(clear(from, to, faces), clear(from, to, blocks)) * (whole + kMargin) - kMargin, 0.0f, whole); };
    r.side = free(eye, sideOf(eye, yaw, side + kMargin), side);
    r.back = back;
    // The middle of the view and a little to each side of it, for the near plane's width.
    for (const float beside : {0.0f, -kMargin, kMargin}) {
        const Point from = sideOf(eye, yaw, r.side + (beside > 0 && r.side < side ? 0.0f : beside));
        Point to = place(from, yaw, pitch, {0, back + kMargin}, floor);
        r.back = std::min(r.back, free(from, to, back));
    }
    return r;
}

/// The way there, `dt` seconds on: in at once (nothing's between us and the camera), out by and by.
inline Reach moved(Reach now, const Reach& to, float dt)
{
    const float out = 1 - std::exp(-dt / kOutOver);
    now.back = to.back < now.back ? to.back : now.back + (to.back - now.back) * out;
    now.side = to.side < now.side ? to.side : now.side + (to.side - now.side) * out;
    return now;
}

/// How much of us is drawn with the camera that far off.
inline float seen(float back) { return std::clamp((back - kSeen) / (kWhole - kSeen), 0.0f, 1.0f); }

} // namespace noxsdl::third

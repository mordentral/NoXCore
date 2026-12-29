#include "view3d_skyline.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

namespace {
constexpr float kOpen = -1e9f;
}

float Skyline::way(float dx, float dy)
{
    // (Not the angle itself, but it goes round as that does, and without a sine.)
    const float t = dy / std::max(std::abs(dx) + std::abs(dy), 1e-9f);
    return (dx >= 0 ? 1 + t : 3 - t) * (kWays / 4.0f);
}

std::array<float, 2> Skyline::direction(float way)
{
    const float q = way * 4 / kWays;
    const float t = q <= 2 ? q - 1 : 3 - q;
    const float x = q <= 2 ? 1 - std::abs(t) : std::abs(t) - 1;
    const float length = std::hypot(x, t);
    return {x / length, t / length};
}

const std::array<std::array<float, 2>, Skyline::kWays>& Skyline::ways()
{
    static const auto all = [] {
        std::array<std::array<float, 2>, kWays> out;
        for (int i = 0; i < kWays; ++i) {
            out[static_cast<std::size_t>(i)] = direction(static_cast<float>(i) + 0.5f);
        }
        return out;
    }();
    return all;
}

void Skyline::begin(float x, float y, float z)
{
    x_ = x;
    y_ = y;
    z_ = z;
    seen_.assign(kWays, {kOpen, 0, 0});
}

// Each way something from a to b is in, and how far off it is there.
template <class Fn>
void Skyline::each(float ax, float ay, float bx, float by, Fn&& fn)
{
    ax -= x_;
    ay -= y_;
    bx -= x_;
    by -= y_;
    const float ex = bx - ax, ey = by - ay;
    const float across = ax * ey - ay * ex;
    if (std::abs(across) < 1e-3f) {
        return; // (seen from its end)
    }
    float from = way(ax, ay), to = way(bx, by);
    if (to < from) {
        std::swap(from, to);
    }
    if (to - from > kWays / 2.0f) {
        std::swap(from, to);
        to += kWays;
    }
    const auto& all = ways();
    for (int i = static_cast<int>(std::ceil(from - 0.5f)); static_cast<float>(i) + 0.5f <= to; ++i) {
        const auto& [dx, dy] = all[static_cast<std::size_t>(i % kWays)];
        const float turn = dx * ey - dy * ex;
        const float distance = std::abs(turn) > 1e-6f ? across / turn : -1;
        if (distance <= 0) {
            continue;
        }
        fn(seen_[static_cast<std::size_t>(i % kWays)], distance);
    }
}

void Skyline::wall(float ax, float ay, float bx, float by, float top)
{
    const float up = top - z_;
    each(ax, ay, bx, by, [&](Way& w, float distance) {
        if (const float rise = up / std::max(distance, 1.0f); rise > w.rise) {
            w.rise = rise;
            w.distance = distance;
        }
        if (up > 0 && (w.ground == 0 || distance < w.ground)) {
            w.ground = distance;
        }
    });
}

void Skyline::door(float ax, float ay, float bx, float by)
{
    each(ax, ay, bx, by, [](Way& w, float distance) {
        if (w.ground == 0 || distance < w.ground) {
            w.ground = distance;
        }
    });
}

bool Skyline::hides(float x, float y, float reach, float top) const
{
    const float dx = x - x_, dy = y - y_;
    const float distance = std::hypot(dx, dy);
    const float near = distance - reach;
    if (near <= 1 || seen_.empty()) {
        return false;
    }
    const float up = top - z_;
    const float rise = up > 0 ? up / near : up / (distance + reach);
    const float sx = -dy / distance * reach, sy = dx / distance * reach;
    // (Its middle first: what's in the open is mostly told by that.)
    const auto behind = [&](int i) {
        const Way& w = seen_[static_cast<std::size_t>((i % kWays + kWays) % kWays)];
        return w.rise >= rise && w.distance <= near;
    };
    if (!behind(static_cast<int>(way(dx, dy)))) {
        return false;
    }
    float from = way(dx - sx, dy - sy), to = way(dx + sx, dy + sy);
    if (to < from) {
        to += kWays;
    }
    if (to - from > kWays / 2.0f) {
        return false;
    }
    for (int i = static_cast<int>(from) - 1; i <= static_cast<int>(to) + 1; ++i) {
        if (!behind(i)) {
            return false;
        }
    }
    return true;
}

} // namespace noxsdl

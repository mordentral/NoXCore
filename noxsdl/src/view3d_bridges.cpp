#include "view3d_bridges.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

namespace noxsdl::bridges {

namespace {

constexpr float kEnd = 33;                   // half as long as an end piece's road,
constexpr float kMiddle = 30.5f;             // and as a middle one's
constexpr float kSeam = 4;                   // (no gap where two meet)
constexpr float kNear = -12, kFar = 48;      // across it: from wall to wall, and their thickness

struct Point {
    float along, high;
};
constexpr std::array<Point, 11> kUp{{{-33, 0}, {-27, 4.6f}, {-21, 8.7f}, {-13, 13.6f}, {-5, 17.9f}, {2, 21.2f}, {8, 23.7f}, {14, 25.7f}, {18, 26.9f}, {23, 28.2f}, {33, 30}}};
constexpr std::array<Point, 5> kTop{{{0, 34}, {8.7f, 33.7f}, {17.4f, 32.7f}, {26.1f, 31}, {30.5f, 30}}};

float between(const auto& points, float along)
{
    const auto next = std::ranges::find_if(points, [&](const Point& p) { return p.along >= along; });
    if (next == points.begin()) {
        return points.front().high;
    }
    if (next == points.end()) {
        return points.back().high;
    }
    const Point& a = *std::prev(next);
    return a.high + (next->high - a.high) * (along - a.along) / (next->along - a.along);
}

} // namespace

std::optional<Slope> slopeOf(std::string_view name)
{
    if (!name.starts_with("LavaBridge") || !name.ends_with("Back")) {
        return std::nullopt;
    }
    const auto has = [&](std::string_view part) { return name.find(part) != std::string_view::npos; };
    if (has("Center")) {
        return Slope::Top;
    }
    // (The two ways a bridge can run have their models' X the other way about.)
    const bool other = name.starts_with("LavaBridge2");
    if (has("FarEnd")) {
        return other ? Slope::Down : Slope::Up;
    }
    return has("NearEnd") ? std::optional(other ? Slope::Up : Slope::Down) : std::nullopt;
}

float Deck::under(float px, float py) const
{
    float high = 0, along = 0, across = 0;
    // (Where it's that high is itself further along: half as far off each time.)
    for (int i = 0; i < 8; ++i) {
        const float dx = px - x, dy = py + high - y;
        along = dx * cos + dy * sin;
        across = dy * cos - dx * sin;
        high = slope == Slope::Top ? between(kTop, std::abs(along)) : between(kUp, slope == Slope::Up ? along : -along);
    }
    const float half = slope == Slope::Top ? kMiddle : kEnd;
    return std::abs(along) <= half + kSeam && across >= kNear && across <= kFar ? high : 0;
}

} // namespace noxsdl::bridges

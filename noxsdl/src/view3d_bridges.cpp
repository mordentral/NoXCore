#include "view3d_bridges.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <vector>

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

void join(std::span<Piece> pieces)
{
    constexpr float kWallAt = 42.6f; // from a piece's own middle across the road to that of the wall on its near side
    constexpr float kOver = 0.1f;    // (they go into each other this much)
    constexpr float kOff = 8;        // units: a piece is that one's neighbour if it's no further from its place beside it
    const auto kind = [](const Piece& p) { return p.name.substr(0, std::string_view("LavaBridge1").size()); };
    const auto front = [](const Piece& p) { return p.name.ends_with("Front"); };
    const auto middle = [](const Piece& p) { return p.name.find("Center") != std::string_view::npos; };
    std::vector<std::size_t> now;
    std::vector<bool> stands(pieces.size(), false);
    // From a middle piece on, each by the one it's beside.
    for (std::size_t first = 0; first < pieces.size(); ++first) {
        if (stands[first] || !pieces[first].name.starts_with("LavaBridge") || !middle(pieces[first]) || front(pieces[first])) {
            continue;
        }
        stands[first] = true;
        now.assign(1, first);
        while (!now.empty()) {
            const Piece a = pieces[now.back()];
            now.pop_back();
            for (std::size_t i = 0; i < pieces.size(); ++i) {
                Piece& b = pieces[i];
                if (stands[i] || kind(a) != kind(b)) {
                    continue;
                }
                const float dx = b.x - a.x, dy = b.y - a.y;
                const float along = dx * a.cos + dy * a.sin, across = dy * a.cos - dx * a.sin;
                float toAlong = 0, toAcross = 0;
                if (front(a) != front(b)) {
                    toAcross = front(b) ? kWallAt : -kWallAt; // (the same part's two sides)
                } else {
                    toAlong = std::copysign((middle(a) ? kMiddle : kEnd) + (middle(b) ? kMiddle : kEnd) - kOver, along);
                }
                if (middle(a) == middle(b) || front(a) == front(b)) {
                    if (std::hypot(along - toAlong, across - toAcross) < kOff) {
                        b.x = a.x + a.cos * toAlong - a.sin * toAcross;
                        b.y = a.y + a.sin * toAlong + a.cos * toAcross;
                        stands[i] = true;
                        now.push_back(i);
                    }
                }
            }
        }
    }
}

} // namespace noxsdl::bridges

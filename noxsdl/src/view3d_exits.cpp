// The 3D view's exits (view3d_exits.hpp).
#include "view3d_exits.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace noxsdl::exits {

namespace {

constexpr float kBeside = 75;  // units between things that are one exit's
constexpr float kDark = 130;   // units: a gate's ground is blackened by something this near
constexpr float kAside = 25;   // units off it: darkness that tells a way
constexpr float kApart = 40;   // units: what one comes over lies to one side of it
constexpr float kMouth = 48;   // how far before its thing the mist begins: it's in one's way before one is gone
constexpr float kDeepest = 170, kLeast = 70;
constexpr float kWidest = 150; // across, past its things
constexpr float kPassage = 90; // units: none is narrower
constexpr float kInWall = 16; // how far into the walls beside it it goes (their cells begin that much before their middle)
constexpr float kHigh = 82;    // (a wall is 78; the mist thins out over its upper part)
constexpr int kSteps = 14;     // cells walked from it
constexpr int kNear = 5;       // of them, those that say nothing yet about where one comes from

int cellOf(float at)
{
    return static_cast<int>(std::floor(at / kCell));
}
Ground groundAt(const Grid& grid, int x, int y)
{
    return x < 0 || y < 0 || x >= kCells || y >= kCells ? Ground::None : grid[static_cast<std::size_t>(y) * kCells + static_cast<std::size_t>(x)];
}
Ground groundAt(const Grid& grid, float x, float y)
{
    return groundAt(grid, cellOf(x), cellOf(y));
}

// The middle of the ground one reaches from `at`, some way off; none: shut in.
std::optional<std::array<float, 2>> whence(std::span<const Place> at, const Grid& grid)
{
    std::vector<std::pair<int, int>> now, next;
    std::vector<std::uint8_t> been(grid.size(), 0);
    const auto go = [&](int x, int y, std::vector<std::pair<int, int>>& to) {
        if (groundAt(grid, x, y) == Ground::Floor) {
            auto& b = been[static_cast<std::size_t>(y) * kCells + static_cast<std::size_t>(x)];
            if (!b) {
                b = 1;
                to.emplace_back(x, y);
            }
        }
    };
    for (const Place& p : at) {
        const int x = cellOf(p.x), y = cellOf(p.y);
        for (int j = -1; j <= 1; ++j) {
            for (int i = -1; i <= 1; ++i) {
                go(x + i, y + j, now);
            }
        }
    }
    double sumX = 0, sumY = 0;
    int count = 0;
    for (int step = 0; step <= kSteps && !now.empty(); ++step) {
        next.clear();
        for (const auto& [x, y] : now) {
            if (step >= kNear) {
                sumX += (x + 0.5) * kCell;
                sumY += (y + 0.5) * kCell;
                ++count;
            }
            go(x + 1, y, next);
            go(x - 1, y, next);
            go(x, y + 1, next);
            go(x, y - 1, next);
        }
        std::swap(now, next);
    }
    if (count < 4) {
        return std::nullopt;
    }
    return std::array{static_cast<float>(sumX / count), static_cast<float>(sumY / count)};
}

std::optional<Exit> opening(std::span<const Place> at, std::span<const Dark> darks, const Grid& grid)
{
    float x = 0, y = 0;
    for (const Place& p : at) {
        x += p.x / static_cast<float>(at.size());
        y += p.y / static_cast<float>(at.size());
    }
    // Out is towards the dark, where the map has that; else away from the ground one comes over.
    float awayX = 0, awayY = 0;
    int near = 0;
    for (const Dark& d : darks) {
        if (std::hypot(d.x - x, d.y - y) < kDark) {
            awayX += d.x - x;
            awayY += d.y - y;
            ++near;
        }
    }
    const float off = near > 0 ? std::hypot(awayX, awayY) / static_cast<float>(near) : 0.0f;
    if (off < kAside) {
        const auto from = whence(at, grid);
        if (at.front().within || !from) {
            return std::nullopt;
        }
        awayX = x - (*from)[0];
        awayY = y - (*from)[1];
        if (std::hypot(awayX, awayY) < kApart) {
            return std::nullopt; // (in the midst of open ground: a hole in it, or a script's)
        }
    }
    // The walls run two ways, and so do passages: of the four ways out the one that leads most away from there. Several
    // things in a row lie across it.
    if (at.size() > 1) {
        float rowX = 0, rowY = 0;
        for (const Place& p : at) {
            const float dx = p.x - x, dy = p.y - y;
            const float way = dx * rowX + dy * rowY < 0 ? -1.0f : 1.0f;
            rowX += dx * way;
            rowY += dy * way;
        }
        const float length = std::hypot(rowX, rowY);
        if (length > 1) {
            const float along = (awayX * rowX + awayY * rowY) / length;
            awayX -= along * rowX / length;
            awayY -= along * rowY / length;
        }
    }
    constexpr float kHalf = 0.70710678f;
    Exit e;
    e.outX = awayX < 0 ? -kHalf : kHalf;
    e.outY = awayY < 0 ? -kHalf : kHalf;
    const float acrossX = -e.outY, acrossY = e.outX;
    const auto floorAt = [&](float across, float out) {
        return groundAt(grid, x + acrossX * across + e.outX * out, y + acrossY * across + e.outY * out) == Ground::Floor;
    };
    // How deep: as far as the floor goes on, in its middle or beside that.
    constexpr float kStep = 6;
    float end = 0;
    for (const float side : {-20.0f, 0.0f, 20.0f}) {
        float out = 0;
        while (out < kDeepest - kMouth && floorAt(side, out + kStep)) {
            out += kStep;
        }
        end = std::max(end, out);
    }
    // How wide: out to what stands beside its things, at its widest.
    float least = 0, most = 0;
    for (const Place& p : at) {
        const float across = (p.x - x) * acrossX + (p.y - y) * acrossY;
        least = std::min(least, across);
        most = std::max(most, across);
    }
    // (A wall's cells only touch by their corners where it runs across the grid: looked for a little to either side too, or
    // one would see through it there.)
    const auto wallAt = [&](float across, float out) {
        return std::ranges::any_of(std::array{-8.0f, 0.0f, 8.0f}, [&](float by) {
            return groundAt(grid, x + acrossX * across + e.outX * (out + by), y + acrossY * across + e.outY * (out + by)) == Ground::Wall;
        });
    };
    // (To one side of `first`, `out` past them: how far it's free. `corners`: not through where two only touch.)
    const auto freeTo = [&](float first, float way, float out, bool corners) {
        float w = 0;
        while (w < kWidest && floorAt(first + way * (w + kStep), out) && !(corners && wallAt(first + way * (w + kStep), out))) {
            w += kStep;
        }
        return w;
    };
    const auto side = [&](float first, float way, float from, float& far, bool& open) {
        far = 0;
        open = false;
        for (float out = from; out <= end; out += kStep * 2) {
            const float w = freeTo(first, way, out, true), next = first + way * (w + kStep);
            far = std::max(far, w);
            open = open || w >= kWidest || !wallAt(next, out);
        }
        far += std::abs(first) + kInWall + kStep;
    };
    side(least, -1, 0, e.before, e.openBefore);
    side(most, 1, 0, e.after, e.openAfter);
    if (e.before + e.after < kPassage) {
        side(least, -1, -kMouth, e.before, e.openBefore); // (right at the wall: by the ground just before that)
        side(most, 1, -kMouth, e.after, e.openAfter);
    }
    // Where it begins: in a doorway just before them (nearest them, and much narrower than what's behind it), else a little
    // before them.
    const float whole = e.before + e.after - 2 * (kInWall + kStep);
    float start = 0; // (they may be a little past the ground's end)
    while (start > -kMouth && !floorAt(0, start)) {
        start -= kStep;
    }
    if (!floorAt(0, start)) {
        start = 0;
    }
    float mouth = start - kMouth, narrow = 0.7f * whole;
    for (float out = start; out >= -2 * kMouth; out -= kStep) {
        if (!floorAt(0, out)) {
            continue; // (a post between two doors)
        }
        const float w = freeTo(0, -1, out, false) + freeTo(0, 1, out, false);
        if (w < narrow - 1) {
            narrow = w;
            mouth = out + kStep;
        }
    }
    if (at.front().within && mouth == start - kMouth) {
        return std::nullopt; // (dark ground and no way through: not one)
    }
    e.high = kHigh;
    e.door = !e.openBefore && !e.openAfter;
    e.deep = std::clamp(end - mouth + kInWall, kLeast, kDeepest);
    e.x = x + e.outX * mouth;
    e.y = y + e.outY * mouth;
    return e;
}

} // namespace

Grid emptyGrid()
{
    return Grid(static_cast<std::size_t>(kCells) * kCells, Ground::None);
}

void putFloor(Grid& grid, float x, float y)
{
    // (A tile is a diamond 46 across: the four cells about its middle.)
    for (const float dy : {-0.5f, 0.5f}) {
        for (const float dx : {-0.5f, 0.5f}) {
            const int cx = cellOf(x + dx * kCell), cy = cellOf(y + dy * kCell);
            if (cx >= 0 && cy >= 0 && cx < kCells && cy < kCells) {
                auto& g = grid[static_cast<std::size_t>(cy) * kCells + static_cast<std::size_t>(cx)];
                g = g == Ground::None ? Ground::Floor : g;
            }
        }
    }
}

void putWall(Grid& grid, int x, int y)
{
    if (x >= 0 && y >= 0 && x < kCells && y < kCells) {
        grid[static_cast<std::size_t>(y) * kCells + static_cast<std::size_t>(x)] = Ground::Wall;
    }
}

std::vector<Exit> find(std::span<const Place> places, std::span<const Dark> darks, const Grid& grid)
{
    std::vector<Place> left;
    for (const Place& p : places) {
        if (!p.within || std::ranges::any_of(darks, [&](const Dark& d) { return std::hypot(d.x - p.x, d.y - p.y) < kDark; })) {
            left.push_back(p);
        }
    }
    std::vector<Exit> out;
    while (!left.empty()) {
        std::vector<Place> one{left.back()};
        left.pop_back();
        for (std::size_t i = 0; i < one.size(); ++i) {
            for (std::size_t k = left.size(); k-- > 0;) {
                if (left[k].within == one[i].within && std::hypot(left[k].x - one[i].x, left[k].y - one[i].y) < kBeside) {
                    one.push_back(left[k]);
                    left.erase(left.begin() + static_cast<std::ptrdiff_t>(k));
                }
            }
        }
        if (const auto e = opening(one, darks, grid)) {
            out.push_back(*e);
        }
    }
    return out;
}

float seenThrough(float from, float to, float length, float deep)
{
    // (As thick as it's deep, so its thickness along a way is its middle's.)
    const float a = std::clamp(from, 0.0f, deep), b = std::clamp(to, 0.0f, deep);
    const float within = to != from ? length * std::abs(b - a) / std::abs(to - from) : (from > 0 && from < deep ? length : 0.0f);
    return std::exp(-kThick * (a + b) * within / (deep * deep));
}

std::array<float, 3> mistColour(const std::array<float, 3>& near, const std::array<float, 3>& far)
{
    constexpr std::array<float, 3> kDimmest{0.075f, 0.083f, 0.10f}; // (a dim grey-blue)
    const auto grey = [](const std::array<float, 3>& c) { return 0.3f * c[0] + 0.5f * c[1] + 0.2f * c[2]; };
    std::array<float, 3> out{};
    const float light = grey(near);
    for (std::size_t i = 0; i < 3; ++i) {
        // (A lamp's colour less deep than it is on a wall.)
        const float lit = 0.52f * (0.45f * near[i] + 0.55f * light);
        out[i] = std::clamp(0.7f * lit + 0.3f * far[i], kDimmest[i], 0.86f);
    }
    return out;
}

std::array<float, 3> doorColour(const std::array<float, 3>& near)
{
    constexpr std::array<float, 3> kLit{0.340f, 0.094f, 0.054f}, kUnlit{0.045f, 0.015f, 0.010f};
    const float light = std::min(0.3f * near[0] + 0.5f * near[1] + 0.2f * near[2], 1.0f);
    std::array<float, 3> out{};
    for (std::size_t i = 0; i < 3; ++i) {
        out[i] = kUnlit[i] + (kLit[i] - kUnlit[i]) * light;
    }
    return out;
}

} // namespace noxsdl::exits

// Outlines the painted shadows used to hide (reshape.hpp).
#include "noxcore/video/shadows/reshape.hpp"

#include <algorithm>
#include <cmath>

namespace nox::shadows {

namespace {

/// The line's value at `at`, which is within it: a cubic through its points.
float valueAt(const std::vector<std::pair<float, float>>& line, float at)
{
    std::size_t i = 0;
    while (i + 2 < line.size() && line[i + 1].first <= at) {
        ++i;
    }
    const auto slope = [&](std::size_t n) {
        const auto& a = line[n == 0 ? 0 : n - 1];
        const auto& b = line[std::min(n + 1, line.size() - 1)];
        return (b.second - a.second) / (b.first - a.first);
    };
    const float apart = line[i + 1].first - line[i].first;
    const float u = (at - line[i].first) / apart, u2 = u * u, u3 = u2 * u;
    return (2 * u3 - 3 * u2 + 1) * line[i].second + (u3 - 2 * u2 + u) * apart * slope(i) + (3 * u2 - 2 * u3) * line[i + 1].second +
           (u3 - u2) * apart * slope(i + 1);
}

} // namespace

void trim(Bits& mask, const Trim& how, float scale)
{
    const bool top = how.side == Trim::Side::Top;
    const int along = top ? mask.w : mask.h, across = top ? mask.h : mask.w;
    for (int i = 0; i < along; ++i) {
        const float at = (static_cast<float>(i) + 0.5F) / scale - 0.5F; // (a pixel's middle, in the original's)
        if (at < how.line.front().first || at > how.line.back().first) {
            continue;
        }
        const float stays = valueAt(how.line, at);
        const bool right = how.side == Trim::Side::Right;
        const int from = right ? std::clamp(static_cast<int>(std::lround((stays + 1) * scale)), 0, across) : 0;
        const int to = right ? across : std::clamp(static_cast<int>(std::lround(stays * scale)), 0, across);
        for (int n = from; n < to; ++n) {
            mask.set(top ? i : n, top ? n : i);
        }
    }
}

void thinFoot(Bits& mask, const Picture& p, const Foot& how, float scale)
{
    const auto at = [&](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(p.w) + static_cast<std::size_t>(x); };
    const auto stands = [&](int x, int y) { return mask.inside(x, y) && p.rgba[at(x, y) * 4 + 3] >= 128 && !mask.get(x, y); };
    const float deep = how.depth * scale;
    std::vector<int> bottom(static_cast<std::size_t>(mask.w), -1);
    std::vector<std::pair<int, int>> todo;
    for (int x = 0; x < mask.w; ++x) {
        for (int y = mask.h - 1; y >= 0; --y) {
            if (stands(x, y)) {
                bottom[static_cast<std::size_t>(x)] = y;
                todo.emplace_back(x, y);
                break;
            }
        }
    }
    // In from the lower edge, as far as it's dark enough.
    while (!todo.empty()) {
        const auto [x, y] = todo.back();
        todo.pop_back();
        if (!stands(x, y)) {
            continue;
        }
        const auto up = static_cast<float>(bottom[static_cast<std::size_t>(x)] - y);
        const std::uint8_t* c = &p.rgba[at(x, y) * 4];
        if (up >= deep || static_cast<float>(std::max({c[0], c[1], c[2]})) > static_cast<float>(how.dark) * (1 - up / deep)) {
            continue;
        }
        mask.set(x, y);
        todo.insert(todo.end(), {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}});
    }
    // Bits of blades left hanging in the air go too.
    const auto few = static_cast<std::size_t>(std::lround(6 * scale * scale));
    Bits seen(mask.w, mask.h);
    for (int x0 = 0; x0 < mask.w; ++x0) {
        const int b = bottom[static_cast<std::size_t>(x0)];
        for (int y0 = std::max(b - static_cast<int>(deep), 0); y0 <= b; ++y0) {
            if (seen.get(x0, y0) || !stands(x0, y0)) {
                continue;
            }
            todo.assign(1, {x0, y0});
            seen.set(x0, y0);
            for (std::size_t n = 0; n < todo.size(); ++n) {
                const auto [px, py] = todo[n];
                for (int y = py - 1; y <= py + 1; ++y) {
                    for (int x = px - 1; x <= px + 1; ++x) {
                        if (stands(x, y) && !seen.get(x, y)) {
                            seen.set(x, y);
                            todo.emplace_back(x, y);
                        }
                    }
                }
            }
            if (todo.size() <= few) {
                for (const auto& [x, y] : todo) {
                    mask.set(x, y);
                }
            }
        }
    }
}

} // namespace nox::shadows

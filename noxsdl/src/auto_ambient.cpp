// Dynamic shadows' automatic ambient light (auto_ambient.hpp).
#include "auto_ambient.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace noxsdl {

namespace {

constexpr float kLeft = 42;   // light up to this, 0-255, is left as it is
constexpr float kRoom = 48;   // and what's over it brings no more than this
constexpr float kAnyway = 0.3f; // how much of the darkening there is with no lamp near
constexpr float kEnough = 0.22f; // and how much lamplight round about brings all of it
constexpr int kRound = 5;     // how far round about is, cells: a view's width across, or so
constexpr float kFollows = 16; // how slowly what's shown follows, game frames
constexpr float kJump = 400;  // the view moved this far at once: somewhere else, no fade
constexpr double kPause = 30; // likewise after so many frames without a step

} // namespace

Lamplight::Lamplight(std::span<const Point> floor, std::span<const Lamp> lamps)
{
    const auto cellOf = [](float v) { return std::clamp(static_cast<int>(v / kCell), 0, kSide - 1); };
    const auto index = [](int x, int y) { return static_cast<std::size_t>(y) * kSide + static_cast<std::size_t>(x); };
    std::vector<float> light(static_cast<std::size_t>(kSide) * kSide);
    std::vector<float> ground(light.size());
    for (const Point& p : floor) {
        ground[index(cellOf(p.x), cellOf(p.y))] = 1;
    }
    for (const Lamp& l : lamps) {
        for (int y = cellOf(l.y - l.radius); y <= cellOf(l.y + l.radius); ++y) {
            for (int x = cellOf(l.x - l.radius); x <= cellOf(l.x + l.radius); ++x) {
                const float dx = (static_cast<float>(x) + 0.5f) * kCell - l.x;
                const float dy = (static_cast<float>(y) + 0.5f) * kCell - l.y;
                const float left = std::max(1 - (dx * dx + dy * dy) / std::max(l.radius * l.radius, 1.0f), 0.0f);
                light[index(x, y)] += l.bright * left * left;
            }
        }
    }
    for (std::size_t i = 0; i < light.size(); ++i) {
        light[i] = std::min(light[i], 1.0f) * ground[i];
    }
    // Spread round about: what falls on the floor there, for how much floor there is.
    std::array<float, 3 * kRound + 1> part; // of the light so many cells away
    for (std::size_t k = 0; k < part.size(); ++k) {
        part[k] = std::exp(-0.5f * static_cast<float>(k * k) / (kRound * kRound));
    }
    const auto spread = [&](std::vector<float>& of) {
        for (const bool across : {true, false}) {
            const std::vector<float> was = of;
            for (int y = 0; y < kSide; ++y) {
                for (int x = 0; x < kSide; ++x) {
                    float sum = 0;
                    for (int k = -3 * kRound; k <= 3 * kRound; ++k) {
                        const int at = (across ? x : y) + k;
                        if (at >= 0 && at < kSide) {
                            sum += was[across ? index(at, y) : index(x, at)] * part[static_cast<std::size_t>(std::abs(k))];
                        }
                    }
                    of[index(x, y)] = sum;
                }
            }
        }
    };
    spread(light);
    spread(ground);
    for (std::size_t i = 0; i < light.size(); ++i) {
        light[i] = ground[i] > 1e-3f ? light[i] / ground[i] : 0;
    }
    lit_ = std::move(light);
}

float Lamplight::at(float x, float y) const
{
    if (lit_.empty()) {
        return 0;
    }
    const float u = std::clamp(x / kCell - 0.5f, 0.0f, static_cast<float>(kSide - 1));
    const float v = std::clamp(y / kCell - 0.5f, 0.0f, static_cast<float>(kSide - 1));
    const int x0 = std::min(static_cast<int>(u), kSide - 2);
    const int y0 = std::min(static_cast<int>(v), kSide - 2);
    const auto value = [&](int cx, int cy) { return lit_[static_cast<std::size_t>(cy) * kSide + static_cast<std::size_t>(cx)]; };
    const float a = u - static_cast<float>(x0), b = v - static_cast<float>(y0);
    return std::lerp(std::lerp(value(x0, y0), value(x0 + 1, y0), a), std::lerp(value(x0, y0 + 1), value(x0 + 1, y0 + 1), a), b);
}

float AutoAmbient::bright(const Colour& c) { return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]; }

AutoAmbient::Colour AutoAmbient::shown(Colour ambient, float lit)
{
    const float own = bright(ambient);
    if (own <= kLeft) {
        return ambient;
    }
    const float least = kLeft + kRoom * (1 - std::exp((kLeft - own) / kRoom));
    const float much = std::clamp(lit / kEnough, 0.0f, 1.0f);
    const float to = std::lerp(own, least, std::lerp(kAnyway, 1.0f, much * much * (3 - 2 * much)));
    Colour out{};
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = static_cast<std::uint8_t>(std::lround(static_cast<float>(ambient[i]) * to / own));
    }
    return out;
}

AutoAmbient::Colour AutoAmbient::step(Colour ambient, float lit, float x, float y, double time)
{
    const Colour to = shown(ambient, lit);
    const float own = bright(ambient);
    percent_ = own > 0 ? static_cast<int>(std::lround(100 * bright(to) / own)) : 100;
    const double passed = time - time_;
    const bool follows = going_ && passed >= 0 && passed < kPause && std::hypot(x - x_, y - y_) < kJump;
    const float part = follows ? 1 - std::exp(-static_cast<float>(passed) / kFollows) : 1.0f;
    Colour out{};
    for (std::size_t i = 0; i < out.size(); ++i) {
        now_[i] = std::lerp(now_[i], static_cast<float>(to[i]), part);
        out[i] = static_cast<std::uint8_t>(std::lround(now_[i]));
    }
    x_ = x;
    y_ = y;
    time_ = time;
    going_ = true;
    return out;
}

} // namespace noxsdl

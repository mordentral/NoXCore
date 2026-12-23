#include "fire_lights.hpp"

#include "missile_lights.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace noxsdl {

namespace {

/// How strong a light a fire has whose own is `intensity`: a small flame's (10) 31, a Burn's (15) 40, a big one's (30)
/// 54, and never the most there is.
float fireSize(float intensity) { return LightSource::kMaxIntensity * (1 - std::exp(-intensity / 15)); }

// How far a flame's light sways, world units each way.
constexpr float kSways = 1.5f;
constexpr float kFireSways = 2.5f;

Rgb dimmed(Rgb color, float by)
{
    for (auto& c : color) {
        c = static_cast<std::uint8_t>(static_cast<float>(c) * by);
    }
    return color;
}

} // namespace

void burnEvenly(std::vector<LightSource>& lights, double time)
{
    for (LightSource& l : lights) {
        if (!l.flicker || l.missile) {
            continue;
        }
        const std::uint32_t seed = l.seed * 4;
        const float stirs = 0.65f * sway(time, seed) + 0.35f * sway(time * 0.43, seed + 1);
        l.waver = LightSource::Waver{.flare = 0.5f + 0.12f * stirs,
                                     .bright = 0.95f + 0.05f * stirs,
                                     .x = kSways * sway(time * 0.7, seed + 2),
                                     .y = kSways * sway(time * 0.7, seed + 3)};
    }
}

void FireLights::clear()
{
    clumps_.clear();
    time_ = 0;
    started_ = false;
}

void FireLights::add(std::vector<LightSource>& lights, double time, const Camera& view, const Walled& walled)
{
    constexpr float kJoins = 60;  // a fire this near a clump's middle is one of it
    constexpr float kTooNear = 35; // of two clumps this near, one goes
    constexpr float kFlares = 5;  // (game frames)
    constexpr float kDies = 12;
    constexpr float kGoes = 4;
    constexpr float kGrows = 6;
    constexpr float kShares = 170; // clumps nearer than this are dimmer for each other
    constexpr Rgb kFlame{255, 150, 65}; // (as a fireball's: their own is a dull red on the ground)
    constexpr Rgb kBlue{95, 110, 255};
    if (time < time_) {
        clear();
    }
    const auto passed = static_cast<float>(std::clamp(time - time_, 0.0, 1.5)); // (no jump after a hitch)
    time_ = time;
    const bool first = !std::exchange(started_, true); // what burns already doesn't flare up
    for (Clump& c : clumps_) {
        c.sum = c.most = c.sumX = c.sumY = c.others = 0;
    }
    for (LightSource& l : lights) {
        if (!l.fire || l.anti || l.intensity <= 1) {
            continue;
        }
        Clump* mine = nullptr;
        float nearest = kJoins;
        for (Clump& c : clumps_) {
            // (On the other side of a wall it's another fire: their middle could be in the wall, or beyond it.)
            if (const float d = std::hypot(c.x - l.x, c.y - l.y); !c.leaving && d < nearest && !walled({c.x, c.y}, {l.x, l.y})) {
                nearest = d;
                mine = &c;
            }
        }
        if (!mine) {
            if (l.unseen) {
                continue;
            }
            mine = &clumps_.emplace_back();
            mine->x = l.x;
            mine->y = l.y;
            mine->size = fireSize(l.intensity);
            mine->strength = first ? 1.0f : 0.0f;
            mine->color = l.color[2] > l.color[0] ? kBlue : kFlame;
            mine->seed = made_ += 4;
        }
        mine->live = l.live || (mine->live && mine->sum > 0);
        mine->sum += l.intensity;
        mine->most = std::max(mine->most, l.intensity);
        mine->sumX += l.x * l.intensity;
        mine->sumY += l.y * l.intensity;
        l.color = dimmed(l.color, 0.7f);
        l.shadowless = l.chained = true;
    }
    const auto towards = [&](float& value, float to, float frames) { value = std::lerp(value, to, first ? 1.0f : std::min(passed / frames, 1.0f)); };
    for (std::size_t i = 0; i < clumps_.size(); ++i) {
        Clump& c = clumps_[i];
        if (c.sum > 0) {
            const lightshadow::Point middle{c.sumX / c.sum, c.sumY / c.sum};
            if (!walled({c.x, c.y}, middle)) { // (round a corner it could be)
                towards(c.x, middle.x, kGoes);
                towards(c.y, middle.y, kGoes);
            }
            towards(c.size, fireSize(c.most + (c.sum - c.most) / 4), kGrows);
        }
        c.leaving = c.leaving || c.sum <= 0 || std::any_of(clumps_.begin(), clumps_.begin() + static_cast<std::ptrdiff_t>(i), [&](const Clump& o) {
            return !o.leaving && std::hypot(o.x - c.x, o.y - c.y) < kTooNear && !walled({o.x, o.y}, {c.x, c.y});
        });
        c.strength = std::clamp(c.strength + (c.leaving ? -passed / kDies : passed / kFlares), 0.0f, 1.0f);
    }
    std::erase_if(clumps_, [](const Clump& c) { return c.leaving && c.strength <= 0; });
    // Where fires burn all about, as over a lake of lava, their lights share what one alone gives. (Not with one behind a
    // wall: it would be told of by the light on this side.)
    for (std::size_t i = 0; i < clumps_.size(); ++i) {
        Clump& c = clumps_[i];
        for (std::size_t j = 0; j < i; ++j) {
            Clump& o = clumps_[j];
            if (const float near = 1 - std::hypot(o.x - c.x, o.y - c.y) / kShares; near > 0 && !walled({o.x, o.y}, {c.x, c.y})) {
                c.others += o.strength * near;
                o.others += c.strength * near;
            }
        }
    }
    for (const Clump& c : clumps_) {
        // (One off the screen comes in over a stretch, not at once as the server first tells of it: the map's own before
        // it's on it, what someone set alight only then, or its light would tell of it first.)
        const float in = std::min({c.x - view.left(), view.right() - c.x, c.y - view.top(), view.bottom() - c.y});
        const float seen = std::clamp(c.live ? in / LightSource::kFromEdge : (in + 70) / 90, 0.0f, 1.0f);
        const float wavers = sway(time, c.seed);
        LightSource l;
        l.x = c.x;
        l.y = c.y;
        l.live = c.live;
        l.waver = LightSource::Waver{.x = kFireSways * sway(time, c.seed + 1), .y = kFireSways * sway(time, c.seed + 2)};
        l.intensity = c.size * (0.95f + 0.05f * wavers) * (0.7f + 0.3f * c.strength);
        l.color = dimmed(c.color, seen * c.strength * (0.86f + 0.07f * wavers) / (1 + 0.8f * c.others));
        l.height = 26; // (about a flame's middle: low, for long shadows)
        l.further = 0.6f;
        lights.push_back(l);
    }
}

} // namespace noxsdl

#include "missile_lights.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace noxsdl {

namespace {

/// The colour part of the way from one to another, that bright.
Rgb blend(const Rgb& from, const Rgb& to, float part, float brightness)
{
    Rgb out{};
    for (std::size_t c = 0; c < out.size(); ++c) {
        out[c] = static_cast<std::uint8_t>(std::lerp(static_cast<float>(from[c]), static_cast<float>(to[c]), part) * brightness);
    }
    return out;
}

} // namespace

std::optional<MissileLight> missileLight(std::string_view type)
{
    struct Entry {
        std::string_view type;
        MissileLight light;
    };
    // Far enough to throw shadows from what they pass (the game's own intensities: 10 to 80). An intensity
    // of 34 reaches about 90 units, 48 about 135, 56 about 160, and 63, the most that counts, about 180.
    // (Fire's own colour, 255 100 50, is a dull red on the ground, and a pixie's, 255 200 0, a greenish one.)
    // A pixie's is also dimmed to 40%, as far-reaching as before: a swarm flies together and its light adds up,
    // which burnt a flat patch into the floor.
    constexpr Rgb kFire{255, 150, 65};
    static constexpr std::array<Entry, 10> kLights{{
        {"Pixie", {48, Rgb{102, 76, 28}}},
        {"PitifulFireball", {36, kFire}},
        {"WeakFireball", {44, kFire}},
        {"Fireball", {56, kFire}},
        {"StrongFireball", {63, kFire}},
        {"TitanFireball", {63, kFire}},
        {"SmallEnergyBolt", {44}},
        {"LightningBolt", {48}},
        {"ImpShot", {34}},
        {"YellowStarShot", {34}},
    }};
    const auto it = std::ranges::find(kLights, type, &Entry::type);
    return it != kLights.end() ? std::optional(it->light) : std::nullopt;
}

MissileLight meteorGlow(float height)
{
    constexpr float kFrom = 255; // where the server lets it fall from
    constexpr Rgb kColor{255, 145, 55};
    const float down = 1 - std::clamp(height / kFrom, 0.0f, 1.0f);
    return {std::lerp(24.0f, 34.0f, down), blend(kColor, kColor, 0, 0.15f + 0.75f * down * down), 0.35f};
}

std::optional<BallGlow> ballGlow(double age, double gone)
{
    constexpr double kGrows = 9;
    constexpr double kDies = 14;
    if (gone >= kDies) {
        return std::nullopt;
    }
    const auto smooth = [](double part) {
        const auto p = static_cast<float>(std::clamp(part, 0.0, 1.0));
        return p * p * (3 - 2 * p);
    };
    const float up = smooth((age + 1) / kGrows);
    const float left = smooth(1 - gone / kDies);
    return BallGlow{std::lerp(0.45f, 1.0f, up) * std::lerp(0.7f, 1.0f, left), std::lerp(0.2f, 1.0f, up) * left};
}

float sway(double time, std::uint32_t seed)
{
    constexpr double kEvery = 4;
    const auto place = [&](double step) {
        std::uint32_t h = static_cast<std::uint32_t>(static_cast<std::int64_t>(step)) * 2654435761u ^ (seed * 40503u + 0x9E3779B9u);
        h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
        h ^= h >> 13;
        return static_cast<float>(h & 0xFFFF) / 32767.5f - 1;
    };
    const double step = std::floor(time / kEvery);
    const auto part = static_cast<float>(time / kEvery - step);
    return std::lerp(place(step), place(step + 1), part * part * (3 - 2 * part));
}

MissileLight manaBurst(float gone)
{
    constexpr float kHeld = 0.12f; // (the screen's white for the first of it)
    constexpr Rgb kHot{225, 215, 255};
    constexpr Rgb kCool{120, 95, 255};
    const float left = 1 - std::clamp((gone - kHeld) / (1 - kHeld), 0.0f, 1.0f);
    const float eased = left * left * (3 - 2 * left);
    return {std::lerp(40.0f, 63.0f, eased), blend(kCool, kHot, eased, eased)};
}

std::optional<MissileLight> blastLight(std::string_view type, float gone)
{
    struct Entry {
        std::string_view type;
        float peak;    // its light's intensity at first
        float further; // LightSource::further: enough for its shadows to show
    };
    // A meteor's looks as wide as the game's. A fireball's hit starts about as wide as the light the fireball had
    // (missileLight), or the ground would darken as it hits.
    static constexpr std::array<Entry, 8> kBlasts{{
        {"MeteorExplode", 52, 0.35f},
        {"FireBoom", 58, 1},
        {"MediumFireBoom", 46, 1},
        {"ThinFireBoom", 46, 1},
        {"SmallFireBoom", 20, 1},
        {"Explosion", 58, 1},
        {"BlackPowderBarrelBreaking", 58, 0.6f},
        {"BlackPowderBarrel2Breaking", 58, 0.6f},
    }};
    const auto it = std::ranges::find(kBlasts, type, &Entry::type);
    if (it == kBlasts.end()) {
        return std::nullopt;
    }
    constexpr float kHeld = 0.2f; // full while the flames shoot up, then dying away with them
    constexpr float kLeast = 36.0f / 52; // so much of its peak at the end
    constexpr Rgb kHot{255, 138, 32};
    constexpr Rgb kCool{255, 92, 12};
    const float left = 1 - std::clamp((gone - kHeld) / (1 - kHeld), 0.0f, 1.0f);
    const float eased = left * left * (3 - 2 * left);
    return MissileLight{it->peak * std::lerp(kLeast, 1.0f, eased), blend(kCool, kHot, eased, eased), it->further};
}

} // namespace noxsdl

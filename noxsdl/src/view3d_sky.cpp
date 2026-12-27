// The 3D view's sky, as numbers (view3d_sky.hpp).
#include "view3d_sky.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace noxsdl::sky {

namespace {

float mix(float a, float b, float t)
{
    return a + (b - a) * t;
}
Colour mix(const Colour& a, const Colour& b, float t)
{
    return {mix(a[0], b[0], t), mix(a[1], b[1], t), mix(a[2], b[2], t)};
}
Colour times(const Colour& a, const Colour& b)
{
    return {a[0] * b[0], a[1] * b[1], a[2] * b[2]};
}
Colour times(const Colour& a, float by)
{
    return {a[0] * by, a[1] * by, a[2] * by};
}
float grey(const Colour& c)
{
    return 0.3f * c[0] + 0.5f * c[1] + 0.2f * c[2];
}
float smooth(float from, float to, float at)
{
    const float t = std::clamp((at - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

} // namespace

float Weather::cover() const
{
    return std::clamp(fog + rain + storm + 0.8f * snow, 0.0f, 1.0f);
}

Weather between(const Weather& from, const Weather& to, float t)
{
    if (t >= 1) {
        return to;
    }
    return {mix(from.rain, to.rain, t),   mix(from.snow, to.snow, t),   mix(from.storm, to.storm, t), mix(from.fog, to.fog, t),
            mix(from.windX, to.windX, t), mix(from.windY, to.windY, t), to.still};
}

Look look(const std::array<std::uint8_t, 3>& ambient, const Weather& weather, float outdoors)
{
    const Colour light{static_cast<float>(ambient[0]) / 255, static_cast<float>(ambient[1]) / 255, static_cast<float>(ambient[2]) / 255};
    const float bright = std::max({light[0], light[1], light[2]});
    const float day = std::clamp((bright - 0.1f) / 0.7f, 0.0f, 1.0f);
    // Its hue, and half of that.
    Colour hue{1, 1, 1};
    if (bright > 0.01f) {
        hue = times(light, 1 / bright);
    }
    const auto tinted = [&](const Colour& c, float by) { return times(c, mix(Colour{1, 1, 1}, hue, by)); };

    Look out;
    const float cover = weather.cover(), storm = std::clamp(weather.storm, 0.0f, 1.0f);
    out.sun = smooth(60.0f / 255, 120.0f / 255, bright); // (as the shadows have it)
    Colour top = tinted(mix(Colour{0.018f, 0.028f, 0.075f}, Colour{0.20f, 0.40f, 0.78f}, day), 0.5f);
    Colour horizon = tinted(mix(Colour{0.07f, 0.09f, 0.14f}, Colour{0.64f, 0.73f, 0.85f}, day), 0.5f);
    // Under rain, snow and fog it's one grey, as light as the day is, darker in a storm.
    const float dull = grey(horizon) * mix(0.80f, 0.92f, std::clamp(weather.snow + weather.fog, 0.0f, 1.0f)) * (1 - 0.38f * storm);
    horizon = mix(horizon, tinted({dull * 0.96f, dull, dull * 1.05f}, 0.3f), 0.9f * cover);
    top = mix(top, tinted({dull * 0.66f, dull * 0.70f, dull * 0.76f}, 0.3f), 0.9f * cover);
    // An evening: more red in the light than blue, and it's not full day.
    const float warm = std::clamp((hue[0] - hue[2] - 0.12f) / 0.4f, 0.0f, 1.0f);
    out.dusky = warm * smooth(0.12f, 0.3f, bright) * (1 - smooth(0.7f, 0.95f, bright)) * (1 - cover) * outdoors;
    out.dusk = times(Colour{1.0f, 0.55f, 0.26f}, mix(0.35f, 0.95f, day));
    horizon = mix(horizon, times(out.dusk, 0.8f), 0.5f * out.dusky);

    const Colour rockTop = tinted({0.025f, 0.022f, 0.020f}, 0.2f);
    const Colour rockHorizon = tinted({0.15f, 0.13f, 0.11f}, 0.2f);
    out.top = mix(rockTop, top, outdoors);
    out.horizon = mix(rockHorizon, horizon, outdoors);

    out.shine = out.sun > 0.5f ? tinted(mix(Colour{1.0f, 0.62f, 0.34f}, Colour{1.0f, 0.95f, 0.82f}, 1 - out.dusky), 0.3f)
                               : tinted({0.86f, 0.90f, 0.96f}, 0.3f);
    // (Neither while one takes over from the other. The moon's fainter the lighter it is.)
    const float up = out.sun > 0.5f ? smooth(0.5f, 0.9f, out.sun) * mix(0.6f, 1.0f, day) : 1 - smooth(0.1f, 0.5f, out.sun);
    out.shines = up * std::clamp(1 - 1.15f * cover, 0.0f, 1.0f) * outdoors;
    out.stars = (1 - smooth(0.16f, 0.42f, bright)) * std::clamp(1 - 1.3f * cover, 0.0f, 1.0f) * outdoors;

    out.clouds = outdoors;
    out.cover = mix(0.24f, 1.0f, cover);
    const Colour fairLit = tinted(mix(Colour{0.13f, 0.155f, 0.215f}, Colour{0.98f, 0.98f, 0.97f}, day), 0.5f);
    const Colour fairDark = tinted(mix(Colour{0.045f, 0.055f, 0.095f}, Colour{0.55f, 0.63f, 0.76f}, day), 0.5f);
    out.lit = mix(mix(fairLit, times(Colour{1.0f, 0.68f, 0.45f}, mix(0.3f, 1.0f, day)), 0.7f * out.dusky), tinted({dull * 1.02f, dull * 1.06f, dull * 1.12f}, 0.3f), cover);
    out.dark = mix(fairDark, tinted({dull * 0.50f, dull * 0.54f, dull * 0.60f}, 0.3f), cover);
    return out;
}

Flash flash(double seconds, const Weather& weather)
{
    Flash out;
    const float storm = std::clamp(weather.storm, 0.0f, 1.0f);
    if (storm < 0.05f || seconds < 0) {
        return out;
    }
    // One in each stretch of time, somewhere in its first half; which way and how, by the stretch's number.
    const double stretch = mix(9.0f, 5.0f, storm);
    const auto number = static_cast<std::uint64_t>(seconds / stretch);
    std::uint64_t h = (number + 1) * 0x9E3779B97F4A7C15ull;
    h ^= h >> 29;
    h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 32;
    const auto part = [&](int at) { return static_cast<float>(h >> at & 0x3FF) / 1023; };
    const float a = static_cast<float>(seconds - static_cast<double>(number) * stretch - part(0) * stretch * 0.5);
    if (a < 0) {
        return out;
    }
    const float way = part(10) * 2 * std::numbers::pi_v<float>;
    out.x = std::cos(way);
    out.y = std::sin(way);
    const float power = mix(0.65f, 1.0f, part(20)) * (0.45f + 0.55f * storm);
    if (weather.still) {
        out.bright = 0.45f * power * (a < 0.15f ? a / 0.15f : std::exp(-(a - 0.15f) * 4.5f));
    } else {
        const bool twice = part(30) < 0.6f;
        out.bright = power * (a < 0.06f ? 1.0f : twice && a < 0.13f ? 0.2f : twice && a < 0.2f ? 0.9f : std::exp(-(a - (twice ? 0.2f : 0.06f)) * 5.0f));
    }
    if (out.bright < 0.004f) {
        out.bright = 0;
    }
    return out;
}

} // namespace noxsdl::sky

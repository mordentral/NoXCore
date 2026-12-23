#include "light_mood.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl::mood {

namespace {

constexpr Rgb kLamp{255, 200, 150};         // thing.bin's, for all of them
constexpr Rgb kWarm{255, 176, 98};          // and what it is here
constexpr float kNear = 90;                 // a white light this near a lamp is there for it

std::uint8_t byte(float v)
{
    return static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L));
}

/// 0-1, slow and uneven, each lamp's its own.
float waver(double time, std::uint32_t seed)
{
    const double t = time / 30 + static_cast<double>(seed % 997) * 1.7;
    return static_cast<float>(0.5 + 0.22 * std::sin(t * 5.1) + 0.17 * std::sin(t * 8.3 + 1.3 * std::sin(t * 1.9)) + 0.11 * std::sin(t * 17.7));
}

} // namespace

Rgb cool(Rgb ambient)
{
    const float r = ambient[0], g = ambient[1], b = ambient[2];
    const auto bright = [](float x, float y, float z) { return 0.3f * x + 0.59f * y + 0.11f * z; };
    const float how = std::clamp(1 - (b / std::max({r, g, 1.0f}) - 1) * 2.5f, 0.0f, 1.0f);
    const float cr = r * (1 - 0.10f * how), cg = g * (1 - 0.015f * how), cb = b * (1 + 0.16f * how) + 3 * how;
    const float now = bright(cr, cg, cb);
    const float keep = now > 0 ? bright(r, g, b) / now : 1;
    return {byte(cr * keep), byte(cg * keep), byte(cb * keep)};
}

void warm(std::vector<LightSource>& lights, double time)
{
    std::vector<std::size_t> lamps;
    for (std::size_t i = 0; i < lights.size(); ++i) {
        if (lights[i].color == kLamp && !lights[i].anti) {
            lamps.push_back(i);
        }
    }
    const std::size_t count = lamps.size();
    // The helpers: white, still, and by a lamp.
    std::vector<std::pair<std::size_t, float>> helpers;
    for (std::size_t i = 0; count > 0 && i < lights.size(); ++i) {
        LightSource& l = lights[i];
        const auto [least, most] = std::ranges::minmax(l.color);
        if (l.live || l.anti || l.mana || most - least > 24 || most == 0) {
            continue;
        }
        float near = kNear;
        for (const std::size_t lamp : lamps) {
            near = std::min(near, std::hypot(l.x - lights[lamp].x, l.y - lights[lamp].y));
        }
        if (near < kNear) {
            helpers.emplace_back(i, 0.85f * (1 - near / kNear * 0.5f));
        }
    }
    for (const std::size_t i : lamps) {
        const float w = lights[i].waver ? 1.0f : 0.9f + 0.12f * waver(time, lights[i].seed); // (a flame's stirs by itself: burnEvenly)
        for (std::size_t c = 0; c < 3; ++c) {
            lights[i].color[c] = byte(static_cast<float>(kWarm[c]) * w);
        }
    }
    for (const auto& [i, how] : helpers) {
        for (std::size_t c = 0; c < 3; ++c) {
            const float full = static_cast<float>(lights[i].color[c]);
            lights[i].color[c] = byte(full * (1 - how) + full * static_cast<float>(kWarm[c]) / 255 * how);
        }
    }
}

} // namespace noxsdl::mood

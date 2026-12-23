#include "mana_glow.hpp"

#include "sprite_cache.hpp"
#include "thing_art.hpp"

#include "noxcore/things/object_class.hpp"
#include "noxcore/video/sprite.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace noxsdl {

namespace {

/// An obelisk's light in thing.bin, and what it is here. (Any greener, and it turns grass and earth green. A mod's own
/// colour stays.)
constexpr Rgb kGames{115, 235, 255};
constexpr Rgb kMana{48, 188, 255};
constexpr Rgb kCyanFloor{24, 125, 165};
constexpr Rgb kBlueFloor{30, 80, 165};

Rgb dimmed(Rgb color, float by)
{
    for (auto& c : color) {
        c = static_cast<std::uint8_t>(std::clamp(static_cast<float>(c) * by, 0.0f, 255.0f));
    }
    return color;
}

/// How far a crystal floor's light reaches.
constexpr float kFloorIntensity = 34;

} // namespace

bool givesMana(const TypeArt& art)
{
    namespace oc = nox::things::ObjectClass;
    constexpr std::uint32_t kObelisk = 0x8 | 0x10; // VISIBLE_OBELISK, INVISIBLE_OBELISK
    return (art.classes & oc::Immobile) != 0 && (art.classes & oc::Light) != 0 && (art.subclasses & kObelisk) != 0;
}

bool isCrystal(std::string_view material) { return material == "CrystalCyan" || material == "CrystalBlue"; }

float manaSwell(double time, std::uint32_t seed)
{
    constexpr double kEvery = 110; // game frames, 3.7 s
    const double phase = static_cast<double>((seed * 2654435761u) >> 16) / 65536;
    return static_cast<float>(std::sin((std::fmod(time / kEvery, 1.0) + phase) * 2 * std::numbers::pi));
}

std::vector<std::uint8_t> manaHalo(const nox::video::DecodedImage& picture)
{
    constexpr int kShrunk = ManaHalo::kShrunk;
    const int w = ManaHalo::sizeFor(picture.width);
    const int h = ManaHalo::sizeFor(picture.height);
    if (picture.width <= 0 || picture.height <= 0) {
        return {};
    }
    const auto at = [&](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x); };
    struct Light {
        float r = 0, g = 0, b = 0;
        Light& operator+=(const Light& o) { return r += o.r, g += o.g, b += o.b, *this; }
        Light& operator-=(const Light& o) { return r -= o.r, g -= o.g, b -= o.b, *this; }
        Light operator*(float k) const { return {r * k, g * k, b * k}; }
    };
    const std::size_t size = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    // What shines: the pixels that are bluer and greener than they're red, the brighter the more. (Stone and metal
    // are grey; an empty obelisk's glass is dark.)
    std::vector<Light> lit(size);
    if (picture.rgba.size() >= static_cast<std::size_t>(picture.width) * static_cast<std::size_t>(picture.height) * 4) {
        for (int y = 0; y < picture.height; ++y) {
            for (int x = 0; x < picture.width; ++x) {
                const std::uint8_t* p = &picture.rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(picture.width) + static_cast<std::size_t>(x)) * 4];
                const float blue = std::clamp(static_cast<float>(std::min(p[1], p[2]) - p[0] - 12) / 70, 0.0f, 1.0f);
                const float shines = blue * static_cast<float>(p[3]) / 255 * static_cast<float>(std::max(p[1], p[2])) / 255;
                lit[at((x + ManaHalo::kReach) / kShrunk, (y + ManaHalo::kReach) / kShrunk)] +=
                    Light{static_cast<float>(p[0]) * 0.35f, static_cast<float>(p[1]) * 0.85f, 255} * (shines / (kShrunk * kShrunk));
            }
        }
    }
    // Spread: three box blurs each way are as good as a Gaussian (a running sum: the same time however wide).
    const auto spread = [&](std::vector<Light> from, int reach) {
        std::vector<Light> to(size);
        const float part = 1 / static_cast<float>(2 * reach + 1);
        const auto along = [&](int count, int length, std::size_t next, std::size_t line) {
            for (int n = 0; n < count; ++n) {
                const std::size_t start = static_cast<std::size_t>(n) * line;
                Light sum;
                for (int i = 0; i < std::min(reach, length); ++i) {
                    sum += from[start + static_cast<std::size_t>(i) * next];
                }
                for (int i = 0; i < length; ++i) {
                    if (i + reach < length) {
                        sum += from[start + static_cast<std::size_t>(i + reach) * next];
                    }
                    to[start + static_cast<std::size_t>(i) * next] = sum * part;
                    if (i - reach >= 0) {
                        sum -= from[start + static_cast<std::size_t>(i - reach) * next];
                    }
                }
            }
            std::swap(from, to);
        };
        for (int pass = 0; pass < 3; ++pass) {
            along(h, w, 1, static_cast<std::size_t>(w));
            along(w, h, static_cast<std::size_t>(w), 1);
        }
        return from;
    };
    // Bright right by the crystal, and faint a good way round it.
    const std::vector<Light> near = spread(lit, 2);
    const std::vector<Light> wide = spread(std::move(lit), 6);
    std::vector<std::uint8_t> out(size * 4, 255);
    const auto byte = [](float v) { return static_cast<std::uint8_t>(std::clamp(v, 0.0f, 255.0f)); };
    for (std::size_t i = 0; i < size; ++i) {
        Light l = near[i] * 0.35f;
        l += wide[i] * 1.1f;
        out[i * 4] = byte(l.r);
        out[i * 4 + 1] = byte(l.g);
        out[i * 4 + 2] = byte(l.b);
    }
    return out;
}

std::vector<LightSource> crystalFloorLights(std::span<const CrystalTile> tiles)
{
    constexpr float kJoins = 40; // a tile this near a light's first one is of it
    struct Clump {
        CrystalTile first;
        float sumX = 0, sumY = 0;
        int tiles = 0;
    };
    std::vector<Clump> clumps;
    for (const CrystalTile& t : tiles) {
        auto mine = std::ranges::find_if(clumps, [&](const Clump& c) { return c.first.blue == t.blue && std::hypot(c.first.x - t.x, c.first.y - t.y) < kJoins; });
        if (mine == clumps.end()) {
            mine = clumps.insert(clumps.end(), Clump{t});
        }
        mine->sumX += t.x;
        mine->sumY += t.y;
        ++mine->tiles;
    }
    std::vector<LightSource> lights;
    lights.reserve(clumps.size());
    for (const Clump& c : clumps) {
        LightSource l;
        l.x = c.sumX / static_cast<float>(c.tiles);
        l.y = c.sumY / static_cast<float>(c.tiles);
        l.intensity = kFloorIntensity;
        l.color = c.first.blue ? kBlueFloor : kCyanFloor;
        l.height = 0;
        l.live = false;
        l.seed = static_cast<std::uint32_t>(lights.size());
        l.shadowless = true; // (it's all about one's feet)
        l.chained = true;
        lights.push_back(l);
    }
    // A stream of it glows, but where it's the whole floor it hardly does: every shadow on it would be gone.
    const float reach = lightRadius(kFloorIntensity);
    std::vector<float> others(lights.size(), 0.0f);
    for (std::size_t i = 0; i < lights.size(); ++i) {
        for (std::size_t j = 0; j < lights.size(); ++j) {
            others[i] += i == j ? 0 : std::max(1 - std::hypot(lights[i].x - lights[j].x, lights[i].y - lights[j].y) / reach, 0.0f);
        }
    }
    for (std::size_t i = 0; i < lights.size(); ++i) {
        lights[i].color = dimmed(lights[i].color, 1.35f / (1 + others[i] * others[i] * others[i]));
    }
    // (Each takes time, seen or not.)
    constexpr std::uint8_t kFaint = 12;
    std::erase_if(lights, [](const LightSource& l) { return std::ranges::max(l.color) < kFaint; });
    return lights;
}

void drawManaHalo(SDL_Renderer* renderer, const Camera& camera, const Sprite& halo, float x, float y, float strength, float clipLeft, float clipRight)
{
    SDL_FRect dst = camera.toScreen(x + halo.offsetX, y + halo.offsetY, halo.width, halo.height);
    // (A wall seen in part has its halo there alone.)
    const float left = std::max(dst.x, (clipLeft - camera.left()) * camera.zoom);
    const float right = std::min(dst.x + dst.w, (clipRight - camera.left()) * camera.zoom);
    if (right <= left) {
        return;
    }
    const SDL_FRect src{(left - dst.x) * halo.rect.w / dst.w, 0, (right - left) * halo.rect.w / dst.w, halo.rect.h};
    dst.x = left;
    dst.w = right - left;
    const auto level = static_cast<std::uint8_t>(std::clamp(strength, 0.0f, 1.0f) * 255);
    // (On a page with other pictures, maybe: its texture's blending put back.)
    halo.scale = SDL_SCALEMODE_LINEAR;
    SDL_SetTextureBlendMode(halo.texture, SDL_BLENDMODE_ADD);
    SDL_SetTextureColorMod(halo.texture, level, level, level);
    drawSprite(renderer, halo, &src, dst);
    SDL_SetTextureColorMod(halo.texture, 255, 255, 255);
    SDL_SetTextureBlendMode(halo.texture, SDL_BLENDMODE_BLEND);
}

void ManaLights::clear()
{
    shown_.clear();
    time_ = 0;
}

void ManaLights::update(std::vector<LightSource>& lights, std::span<const LightSource> crystal, double time, const Camera& view)
{
    constexpr float kFollows = 7; // (game frames)
    constexpr float kSwells = 0.07f;
    if (time < time_) {
        clear();
    }
    const auto passed = static_cast<float>(std::clamp(time - time_, 0.0, 2.0)); // (no jump after a hitch)
    for (LightSource& l : lights) {
        if (!l.mana || l.anti) {
            continue;
        }
        l.intensity = std::min(l.intensity, LightSource::kMaxIntensity);
        const auto [it, fresh] = shown_.try_emplace(l.owner, Shown{l.intensity, time});
        Shown& shown = it->second;
        shown.intensity = fresh ? l.intensity : std::lerp(shown.intensity, l.intensity, std::min(passed / kFollows, 1.0f));
        shown.at = time;
        l.intensity = shown.intensity;
        l.color = dimmed(l.color == kGames ? kMana : l.color, 1 - kSwells + kSwells * manaSwell(time, l.seed));
    }
    std::erase_if(shown_, [&](const auto& s) { return s.second.at != time; });
    time_ = time;
    const float reach = lightRadius(kFloorIntensity);
    for (const LightSource& c : crystal) {
        if (c.x > view.left() - reach && c.x < view.right() + reach && c.y > view.top() - reach && c.y < view.bottom() + reach) {
            LightSource& l = lights.emplace_back(c);
            l.color = dimmed(l.color, 1 - kSwells + kSwells * manaSwell(time, l.seed));
        }
    }
}

} // namespace noxsdl

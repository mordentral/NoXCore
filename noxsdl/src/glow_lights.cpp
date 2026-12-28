#include "glow_lights.hpp"

#include "map_view.hpp"
#include "missile_lights.hpp"
#include "thing_art.hpp"

#include "noxcore/things/object_class.hpp"
#include "noxcore/things/thing_db.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <unordered_set>

namespace noxsdl {

namespace {

constexpr Rgb kLava{255, 60, 6}; // (red: they add up, and maps have red lights of their own by lava. With more green it was all yellow)
constexpr float kShore = 52;       // how strong its lights are: along the shore, and further in
constexpr float kInside = 54;
constexpr Rgb kGenerator{58, 212, 76}; // (thing.bin's for its kin is 0 255 0: nothing but green is left in that)
constexpr float kGeneratorIntensity = 42;
constexpr Rgb kCyanWall{70, 200, 225};
constexpr Rgb kBlueWall{95, 135, 245};
constexpr float kWallIntensity = 34;

std::uint64_t cellOf(int x, int y) { return static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 32 | static_cast<std::uint32_t>(y); }

/// The light of a wall of magic, by its material's name; nullopt: it's of something else.
std::optional<Rgb> magicWall(std::string_view material)
{
    if (material == "LOTDMagicOrnate" || material == "MagicWallSystemUseOnly") {
        return kCyanWall;
    }
    return material == "MagicWall" ? std::optional(kBlueWall) : std::nullopt;
}

} // namespace

bool isLava(std::string_view floor) { return floor == "Lava"; }
bool hasEmbers(std::string_view wall) { return wall == "Volcano"; }

std::vector<LightSource> lavaLights(std::span<const SDL_FPoint> tiles)
{
    constexpr float kTile = 23; // from a tile's middle to its neighbours', each way
    std::unordered_set<std::uint64_t> lava;
    const auto cell = [](float v) { return static_cast<int>(std::lround(v / kTile)); };
    for (const SDL_FPoint& t : tiles) {
        lava.insert(cellOf(cell(t.x), cell(t.y)));
    }
    struct Clump {
        SDL_FPoint first;
        float sumX = 0, sumY = 0;
        int tiles = 0;
        bool shore = false;
    };
    std::vector<Clump> clumps;
    // (The shore's first: what's further in only fills the middle.)
    for (const bool shore : {true, false}) {
        const float joins = shore ? 54.0f : 100.0f;
        for (const SDL_FPoint& t : tiles) {
            const int x = cell(t.x), y = cell(t.y);
            bool inside = true;
            for (const auto& [dx, dy] : {std::pair{-1, -1}, {1, -1}, {-1, 1}, {1, 1}}) {
                inside = inside && lava.contains(cellOf(x + dx, y + dy));
            }
            if (inside == shore) {
                continue;
            }
            const auto mine = std::ranges::find_if(clumps, [&](const Clump& c) { return std::hypot(c.first.x - t.x, c.first.y - t.y) < joins; });
            if (mine == clumps.end()) {
                clumps.push_back({t, t.x, t.y, 1, shore});
            } else if (mine->shore == shore) {
                mine->sumX += t.x;
                mine->sumY += t.y;
                ++mine->tiles;
            }
        }
    }
    std::vector<LightSource> lights;
    lights.reserve(clumps.size());
    for (const Clump& c : clumps) {
        LightSource l;
        l.x = c.sumX / static_cast<float>(c.tiles);
        l.y = c.sumY / static_cast<float>(c.tiles);
        l.intensity = c.shore ? kShore : kInside;
        l.color = kLava;
        l.height = 0;
        l.live = false;
        l.seed = static_cast<std::uint32_t>(lights.size()) * 3;
        l.shadowless = l.chained = true;
        lights.push_back(l);
    }
    // They share what a small pool gives, so that a lake is about as bright at its shore.
    std::vector<float> others(lights.size(), 0.0f);
    for (std::size_t i = 0; i < lights.size(); ++i) {
        for (std::size_t j = 0; j < lights.size(); ++j) {
            const float reach = lightRadius(lights[j].intensity);
            others[i] += i == j ? 0 : std::max(1 - std::hypot(lights[i].x - lights[j].x, lights[i].y - lights[j].y) / reach, 0.0f);
        }
    }
    for (std::size_t i = 0; i < lights.size(); ++i) {
        lights[i].color = dimmed(kLava, 1.0f / (1 + 0.7f * others[i]));
    }
    return lights;
}

bool glowsUnlit(const TypeArt& art)
{
    namespace oc = nox::things::ObjectClass;
    return (art.classes & oc::MonsterGenerator) != 0 && (art.classes & oc::Light) == 0;
}

LightSource generatorLight(float x, float y, std::uint32_t seed)
{
    LightSource l;
    l.x = x;
    l.y = y;
    l.intensity = kGeneratorIntensity;
    l.color = kGenerator;
    l.seed = seed;
    l.height = 40;
    return l;
}

void addGlowLights(std::vector<LightSource>& lights, const MapView& map, const nox::things::ThingDb& things, double time, const Camera& view)
{
    const auto near = [&](float x, float y, float reach) {
        return x > view.left() - reach && x < view.right() + reach && y > view.top() - reach && y < view.bottom() + reach;
    };
    for (const LightSource& l : map.lavaGlow()) {
        if (near(l.x, l.y, lightRadius(l.intensity))) {
            LightSource& now = lights.emplace_back(l);
            now.color = dimmed(l.color, 0.9f + 0.1f * sway(time * 0.18, l.seed));
        }
    }
    std::vector<std::uint32_t> walls;
    map.wallGrid().findAround(view.left(), view.top(), view.right(), view.bottom(), lightRadius(kWallIntensity), walls);
    for (const std::uint32_t index : walls) {
        const nox::map::Wall& w = map.walls()[index];
        // (A light for every other piece: they run across the cells corner to corner.)
        if ((w.x & 1) != 0 || w.material >= things.walls.size()) {
            continue;
        }
        if (const auto color = magicWall(things.walls[w.material].name)) {
            LightSource l;
            l.x = static_cast<float>(w.x) * 23 + 11.5f;
            l.y = static_cast<float>(w.y) * 23 + 11.5f;
            l.intensity = kWallIntensity;
            l.seed = 0x5000000u + w.x * 256u + w.y;
            l.color = dimmed(*color, 0.62f + 0.06f * sway(time * 0.12, l.seed));
            l.height = 34;
            l.live = false;
            l.shadowless = l.chained = true;
            lights.push_back(l);
        }
    }
}

} // namespace noxsdl

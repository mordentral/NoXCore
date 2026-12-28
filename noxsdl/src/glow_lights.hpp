// Dynamic shadows' glow: what glows in its picture and has no light in the game gives one. Lava, the
// monster generators maps place, and walls of magic: by thing.bin none of them lights anything, so rock stood black beside a
// river of lava.
#pragma once

#include "camera.hpp"
#include "lighting.hpp"

#include <SDL3/SDL.h>

#include <span>
#include <string_view>
#include <vector>

namespace nox::things {
struct ThingDb;
}

namespace noxsdl {

class MapView;
struct TypeArt;

/// Whether one of thing.bin's floors is lava, by its name.
bool isLava(std::string_view floor);
/// Whether one of its walls has molten rock in its cracks, by its material's name.
bool hasEmbers(std::string_view wall);

/// The lights of a map's lava, from the middles of its tiles: close together along its shore, where there's something to
/// light, and few further in. Low ones, which throw no shadows: the glow comes from all of it.
std::vector<LightSource> lavaLights(std::span<const SDL_FPoint> tiles);

/// A type that has a green glow in its picture and no light: the monster generators as maps place them. (Each generator of
/// one monster has a light in thing.bin.)
bool glowsUnlit(const TypeArt& art);
/// And the light it has here, at (x, y).
LightSource generatorLight(float x, float y, std::uint32_t seed);

/// This frame's near `view` added to `lights`: the lava's, slowly swelling and sinking, and the magic walls' as they stand
/// now. `time` in game frames.
void addGlowLights(std::vector<LightSource>& lights, const MapView& map, const nox::things::ThingDb& things, double time, const Camera& view);

} // namespace noxsdl

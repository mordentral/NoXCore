#pragma once
// The crosshair of first and third person, in the look of the game's own interface: four spear points of old gold,
// lit from the upper left, and a cut stone in the middle that says by its colour what it's on. And the red cross where
// a wall is in our own way. Drawn to the output's size (sharp at any), once for each look.

#include <SDL3/SDL.h>

#include <cstdint>
#include <map>
#include <optional>
#include <utility>

namespace noxsdl::crosshair {

using Colour = std::optional<SDL_Color>; ///< of what it's on; none: nothing, gold

class Cache {
public:
    Cache() = default;
    ~Cache() { forget(); }
    Cache(const Cache&) = delete;
    Cache& operator=(const Cache&) = delete;
    /// At the pixel (x, y); `scale` output pixels a unit (1 at 600 high).
    void draw(SDL_Renderer* renderer, float x, float y, float scale, const Colour& on);
    void drawBlocked(SDL_Renderer* renderer, float x, float y, float scale);
    /// Its textures let go (before the renderer is).
    void forget();

private:
    void put(SDL_Renderer* renderer, float x, float y, float scale, std::uint32_t look, const Colour& on);
    std::map<std::pair<std::uint32_t, int>, SDL_Texture*> made_; ///< by the look and the scale (in hundredths)
};

} // namespace noxsdl::crosshair

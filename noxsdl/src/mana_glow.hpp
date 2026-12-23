// Dynamic shadows: what's full of mana glows. Obelisks and mana crystals, as full as they are, and floors and walls of
// crystal.
//
// The game draws an obelisk brighter the more mana it has and gives it a light as strong, but the light is nearly white:
// the ground beside a full one hardly tells. With dynamic shadows the light is blue, and round the picture's own blue
// parts there's a halo, which so grows and fades with the mana. Crystal floors and walls have no light in the game.
#pragma once

#include "camera.hpp"
#include "lighting.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace nox::video {
struct DecodedImage;
}

namespace noxsdl {

struct Sprite;
struct TypeArt;

/// Whether things of a type give mana: obelisks, crystals in the rock or in a cart, and the unseen ones maps put by
/// their crystal walls (IMMOBILE, SUBCLASS VISIBLE_OBELISK or INVISIBLE_OBELISK), all of CLASS LIGHT.
bool givesMana(const TypeArt& art);
/// Whether one of thing.bin's floors or walls is of crystal, by its name.
bool isCrystal(std::string_view material);

/// How the glow swells and sinks (-1 to 1) at a time in game frames, slowly; each seed's in its own time.
float manaSwell(double time, std::uint32_t seed);

/// The halo round a picture's blue parts, to be added over it: black where there's none.
struct ManaHalo {
    static constexpr int kReach = 40; ///< how far past the picture it goes on each side, pixels of the picture
    static constexpr int kShrunk = 2; ///< it's soft: made this much smaller
    /// Its size for a picture this wide or high.
    static constexpr int sizeFor(int picture) { return (picture + 2 * kReach + kShrunk - 1) / kShrunk; }
};
/// Its pixels (RGBA, solid), ManaHalo::sizeFor the picture's width by its height.
std::vector<std::uint8_t> manaHalo(const nox::video::DecodedImage& picture);
/// Draws one (SpriteCache::manaHalo) over its picture at (x, y), as strong as `strength` (0-1), between the world's
/// `clipLeft` and `clipRight` alone.
void drawManaHalo(SDL_Renderer* renderer, const Camera& camera, const Sprite& halo, float x, float y, float strength, float clipLeft = -1e9f,
                  float clipRight = 1e9f);

/// The lights of a floor's crystal tiles, `blue` or cyan: one for each few tiles, dimmer where there are many.
struct CrystalTile {
    float x = 0, y = 0; ///< its middle
    bool blue = false;
};
std::vector<LightSource> crystalFloorLights(std::span<const CrystalTile> tiles);

/// A frame's lights of all these.
class ManaLights {
public:
    /// Those of what gives mana (LightSource::mana) among `lights` made blue, swelling and sinking, and as strong as the
    /// mana, smoothly: the server tells of it in steps of 8 of 50. `crystal`: the map's floor's (crystalFloorLights),
    /// those near `view` added. `time` in game frames.
    void update(std::vector<LightSource>& lights, std::span<const LightSource> crystal, double time, const Camera& view);
    void clear();

private:
    struct Shown {
        float intensity = 0;
        double at = 0; ///< when it was last lit
    };
    std::unordered_map<std::uint32_t, Shown> shown_; ///< by LightSource::owner
    double time_ = 0;
};

} // namespace noxsdl

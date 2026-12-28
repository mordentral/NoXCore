// Dynamic shadows: a light from the sky, which shines the same way everywhere: a storm's lightning
// (weather.hpp). Not in the game.
//
// The lamps' shadows (light_shadow.hpp) go by a table of 512 directions round each lamp, one shadow a direction,
// fine for a pool of light but not for a whole view lit at once. This light's rays are all parallel, so
// each thing's shadow is its own shape pushed over the floor: a wall's a band beside it, a box's or a
// barrel's a wedge that ends, a tree's or a person's its outline (shadow_outlines.hpp) laid down. They're
// drawn black on white into a texture over the view, and the light is added by it.
//
// The sun is one too (sun.hpp). The map's ambient light comes from all round and throws none: what's in it has soft
// shade in its own shape right under it (gatherFeet).
#pragma once

#include "camera.hpp"
#include "light_shadow.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace noxsdl {

class LightMap;
class ShadowOutlines;

/// What a thing takes of the ambient light and the glows at its foot, 0-1 each (LightMap::footShade).
struct FootShade {
    float round = 1; ///< the soft shade under it: all where no light throws its shadow, none in the sun or right by a lamp
    float sun = 0;   ///< an item's: as much in the shape of its shadow in the sun, which its own glow would fill
    float wayX = 0, wayY = 0; ///< the way the lights throw its shadow, as long as their part of the light there
};

class SkyLight {
public:
    /// The highest a thing counts as, so how far outside the view one's shadow may come from.
    static constexpr float kHighest = 150;

    struct Source {
        std::array<float, 3> color{}; ///< what it adds to the light where it falls, 0-1
        float dirX = 0, dirY = 1;     ///< the way it throws shadows, one long
        float stretch = 1.5f;         ///< how long: units for each unit of height
    };

    ~SkyLight() { release(); }
    void release();

    /// This frame's things in its way (the spans kept till the next call), before ShadowOutlines::draw.
    void gather(const Source& source, std::span<const lightshadow::Segment> walls, std::span<const lightshadow::Caster> casters,
                ShadowOutlines* outlines);
    /// In place of gather, for light from all round: the shade at the things' feet, `dark` (0-1) under them. `view`: the
    /// world's rectangle on the screen (left, top, right, bottom). `light`: whose footShade each has of it.
    void gatherFeet(std::span<const lightshadow::Caster> casters, float dark, const std::array<float, 4>& view, const LightMap& light,
                    ShadowOutlines* outlines);
    /// The shadows over the view: white where it shines. Null: no memory for it. `atlas`: the outlines' masks.
    SDL_Texture* draw(SDL_Renderer* renderer, const Camera& camera, SDL_Texture* atlas, SDL_GPURenderState* blur, float softest = 0);
    /// How much of it gets to something at (x, y), from `low` to `high` over the floor: the walls' shadows alone.
    float share(float x, float y, float low, float high) const;

private:
    void clear();
    void face(std::initializer_list<SDL_FPoint> corners);
    /// The outline of a thing as `source` throws it, so much of it. False: there's none.
    bool outline(const lightshadow::Caster& c, const Source& source, float strength, ShadowOutlines* outlines);
    /// The soft shade under it in its own shape, `part` of it. False: there's no outline of it, or no room for one.
    bool ownShape(const lightshadow::Caster& c, const FootShade& shade, float part, ShadowOutlines* outlines);

    Source source_;
    std::span<const lightshadow::Segment> walls_;
    lightshadow::Cells wallCells_;
    std::vector<std::pair<const lightshadow::Caster*, FootShade>> shaded_; ///< gatherFeet's
    std::vector<SDL_Vertex> solid_, masks_; ///< world units till they're drawn; the masks' texture coordinates the atlas's
    std::vector<int> solidIndices_, maskIndices_;
    std::vector<SDL_Vertex> onScreen_;
    SDL_Texture* shadows_ = nullptr;
    SDL_Texture* spare_ = nullptr; ///< the blur's other
};

} // namespace noxsdl

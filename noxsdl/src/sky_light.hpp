// Dynamic shadows: a light from the sky, which shines the same way everywhere: a storm's lightning
// (weather.hpp). Not in the game.
//
// The lamps' shadows (light_shadow.hpp) go by a table of 512 directions round each lamp, one shadow a direction,
// fine for a pool of light but not for a whole view lit at once. This light's rays are all parallel, so
// each thing's shadow is its own shape pushed over the floor: a wall's a band beside it, a box's or a
// barrel's a wedge that ends, a tree's or a person's its outline (shadow_outlines.hpp) laid down. They're
// drawn black on white into a texture over the view, and the light is added by it.
//
// The sun is one too (sun.hpp), and so is part of the map's ambient light (LightMap::buildShadows): both throw their
// shadows the way those painted into the pictures fall, kPainted.
#pragma once

#include "camera.hpp"
#include "light_shadow.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace noxsdl {

class ShadowOutlines;

class SkyLight {
public:
    /// The highest a thing counts as, so how far outside the view one's shadow may come from.
    static constexpr float kHighest = 150;

    struct Source {
        std::array<float, 3> color{}; ///< what it adds to the light where it falls, 0-1
        float dirX = 0, dirY = 1;     ///< the way it throws shadows, one long
        float stretch = 1.5f;         ///< how long: units for each unit of height
        float tip = 1;                ///< how much of a shadow is left at its far end
        float highest = kHighest;     ///< the highest a wedge's thing counts as
        float feet = 0;               ///< how dark the shade is that an outline's thing has under it, 0-1 (foot())
        float strength = 1;           ///< how much of it a shadow takes, at the default darkness
        int darkness = lightshadow::kDefaultDarkness; ///< Options' (lightshadow::taken)
    };
    /// The painted shadows' way, one long, and how far they go for each unit of height.
    static constexpr float kPaintedX = -0.97f, kPaintedY = -0.243f, kPainted = 1.3f;

    ~SkyLight() { release(); }
    void release();

    /// This frame's things in its way (the spans kept till the next call), before ShadowOutlines::draw.
    void gather(const Source& source, std::span<const lightshadow::Segment> walls, std::span<const lightshadow::Caster> casters,
                ShadowOutlines* outlines);
    /// The shadows over the view: white where it shines. Null: no memory for it. `atlas`: the outlines' masks.
    SDL_Texture* draw(SDL_Renderer* renderer, const Camera& camera, SDL_Texture* atlas, SDL_GPURenderState* blur);
    /// How much of it gets to something at (x, y), from `low` to `high` over the floor: the walls' shadows alone.
    float share(float x, float y, float low, float high) const;

private:
    /// How opaque a shadow of `part` of the whole strength is drawn, under what `darkest_` then leaves of it.
    float drawn(float part) const;
    /// The shade under a thing whose outline is thin at the feet: from under it a little way along its shadow, soft all round.
    void foot(const lightshadow::Caster& c, float top);
    /// `far`: how much of the shadow its last two corners have.
    void face(std::initializer_list<SDL_FPoint> corners, float far = 1);

    Source source_;
    float darkest_ = 1; ///< how much the darkest shadow takes
    std::span<const lightshadow::Segment> walls_;
    lightshadow::Cells wallCells_;
    std::vector<SDL_Vertex> solid_, masks_; ///< world units till they're drawn; the masks' texture coordinates the atlas's
    std::vector<int> solidIndices_, maskIndices_;
    std::vector<SDL_Vertex> onScreen_;
    SDL_Texture* shadows_ = nullptr;
    SDL_Texture* spare_ = nullptr; ///< the blur's other
};

} // namespace noxsdl

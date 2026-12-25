// Dynamic shadows' sun and moon (light_looks.hpp): under the open sky (outdoors.hpp) a part of the map's own light, which
// is the same everywhere, comes from one way instead. Trees, walls and creatures throw long shadows that way
// (sky_light.hpp), what the light falls on is a little brighter and warmer than the map's light alone, the shade a good deal
// darker and cooler, and the shade of clouds drifts over. A bright map has the sun, a dark one a faint blue moon; one that's
// black stays black.
//
// (This is the map's own light being shaded, which nothing else here does.)
//
// It's from the front and the right: the pictures are lit so, and the shadows painted into them fall that way.
#pragma once

#include "camera.hpp"
#include "lighting.hpp"
#include "sky_light.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace noxsdl {

class GpuShaders;

class Sun {
public:
    Sun(SDL_Renderer* renderer, GpuShaders& shaders);
    ~Sun();
    Sun(const Sun&) = delete;
    Sun& operator=(const Sun&) = delete;

    /// A new frame. `map`: the map's own light, `ambient`: that as it's shown (the slider, the weather). `cover`: how much
    /// of the sky the weather hides, 0-1. `open`: the map's cells under the sky (outdoors::find), another `serial` for others.
    /// With none of them in `view` (left, top, right, bottom: what's drawn and lit) there's no sun this frame.
    void begin(Rgb map, Rgb ambient, float cover, double time, const std::vector<std::uint8_t>& open, std::uint64_t serial,
               const std::array<float, 4>& view);
    /// Whether it lights anything in view.
    bool shines() const { return shines_; }

    /// As SkyLight's, for its shadows.
    void gather(std::span<const lightshadow::Segment> walls, std::span<const lightshadow::Caster> casters, ShadowOutlines* outlines);
    /// Its light added to the lights' sum over the view, the render target; to its alpha less than none in the shade.
    void add(SDL_Renderer* renderer, const Camera& camera, SDL_Texture* atlas, SDL_GPURenderState* blur);
    /// The same at a place, 0-255, for something from `low` to `high` over the floor there: the colour, and the alpha's.
    std::array<float, 4> at(float x, float y, float low, float high) const;
    /// For the relief, after add(): how much light it is there (0), and that times its way across (1) or down (2).
    void addWay(SDL_Renderer* renderer, const Camera& camera, int which);

    /// The shadow of something small at (x, y) that glows in it itself: how much of that light, `glow`, and the map's,
    /// `ambient` (0-1), there is to be taken there, for the shadow to be as dark as without the glow.
    float overGlow(float x, float y, float ambient, float glow) const;
    /// The way and how far it throws them.
    static SkyLight::Source way();

    /// How much of the sky is over a place, 0-1.
    float open(float x, float y) const;

    /// How far outside the view a thing's shadow may come from.
    static constexpr float kFrom = SkyLight::kHighest * 1.6f;

private:
    void draw(SDL_Renderer* renderer, const Camera& camera, float which);

    SDL_Renderer* renderer_;
    SDL_GPUShader* shader_ = nullptr;
    SDL_GPUSampler* sampler_ = nullptr;
    SDL_GPURenderState* state_ = nullptr;
    SDL_Texture* open_ = nullptr;  ///< outdoors::kCells each way: under the sky or not
    std::uint64_t serial_ = 0;
    const std::vector<std::uint8_t>* cells_ = nullptr;
    bool shines_ = false;
    bool gathered_ = false;
    SkyLight sky_;
    SDL_Texture* shadows_ = nullptr; ///< sky_'s, this frame's
    std::span<const lightshadow::Caster> casters_;
    lightshadow::Cells casterCells_;
    std::array<float, 3> light_{};   ///< what it puts where it falls, 0-1
    std::array<float, 3> less_{};    ///< and what's taken off the map's light under the sky
    std::array<float, 2> drift_{};
    float clouds_ = 0;
};

} // namespace noxsdl

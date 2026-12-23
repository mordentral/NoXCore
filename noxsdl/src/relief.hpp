// Dynamic shadows' relief (light_looks.hpp): creatures, things, walls and floors lit pixel by pixel, by where each light
// is. Without it a sprite has one light all over, however near the torch on its left.
//
// The scene is drawn as ever, each sprite in its one light. What was drawn is noted, and drawn again, in the same order,
// into a target of its own by shaders/relief.frag.hlsl: not the picture, but how much brighter or darker than that one
// light each of its pixels is. The target then goes over the scene. On the whole a thing stays as bright as it was.
//
// The shape of things comes from their pictures: what's brighter than round it is taken to stand out, and a thing to be
// rounded towards its outline. So there's nothing to make beforehand, and it goes for team colours, the HD pack and a
// mod's pictures too. What stands also has a bright edge towards a light, dark as it may be itself: a second target has
// which thing is where, and shaders/relief_edge.frag.hlsl finds their edges in it. An edge is mostly the thing's own
// colours, brighter: wood stays brown.
//
// Where the light comes from is drawn as the light itself is, small: how much there is of each colour, and that times its
// way across and its way down (shaders/light_way.frag.hlsl).
#pragma once

#include "bounce_light.hpp"
#include "camera.hpp"
#include "lighting.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace noxsdl {

class GpuShaders;
struct Sprite;
struct TypeArt;

class Relief {
public:
    /// What a picture is of, as its light goes. (relief.frag.hlsl's numbers.)
    enum class Kind { Flat, Stands, Lies, Floor, Rising, Falling, Facing };
    /// How a picture stands: the line on the floor it stands on, through (x, y), `slope` down for each unit across.
    /// `Rising` and `Falling` are walls: / and \ on the screen.
    struct Stand {
        Kind kind = Kind::Flat; ///< (Flat: lit by itself, no relief)
        float x = 0, y = 0, slope = 0;
        /// A fixed thing's box: half its sides, along (1, 1) and (-1, 1). 0: it has none, or it moves. Where two meet
        /// they're pieces of one thing (a bar's counter, a row of bookcases), with no edge between them.
        float halfWide = 0, halfHigh = 0;
        bool operator==(const Stand&) const = default;
    };

    /// How a thing at (x, y) stands; `art` null: Kind::Flat.
    static Stand standOf(const TypeArt* art, float x, float y, std::uint8_t doorAngle, bool lying);
    /// How the piece of wall in cell (x, y) drawn as direction `dir` does: its face as we see it, and the other one
    /// right of its middle where two meet.
    static std::pair<Stand, std::optional<Stand>> wallStand(int x, int y, std::size_t dir);

    Relief(SDL_Renderer* renderer, GpuShaders& shaders);
    ~Relief();
    Relief(const Relief&) = delete;
    Relief& operator=(const Relief&) = delete;

    /// A new frame: nothing noted.
    void begin();
    /// The floor as it was drawn, unlit.
    void floor(SDL_Texture* texture, const SDL_FRect& src, const SDL_FRect& dst);
    /// A sprite drawn in `light`, `src` in its own pixels; right of `split` (world x) it stands as `right`.
    void add(const Sprite& sprite, const SDL_FRect& src, const SDL_FRect& dst, Rgb light, std::uint8_t alpha, const Stand& stand);
    void add(const Sprite& sprite, const SDL_FRect& src, const SDL_FRect& dst, Rgb light, std::uint8_t alpha, const Stand& left, const Stand& right,
             float split, const Camera& camera);
    /// Over the scene as it's drawn so far.
    /// (`bounce`: the bounced light, for the things and walls; null: none.)
    void draw(SDL_Renderer* renderer, const Camera& camera, LightMap& light, const BounceLight* bounce);

private:
    struct Drawn {
        const Sprite* sprite = nullptr;
        SDL_FRect src{}, dst{};
        float alpha = 1;
        std::uint8_t light = 0; ///< how bright the light is it was drawn in
        std::uint32_t thing = 0; ///< with Kind::Stands: which of things_ it's of (a thing's pictures have one)
        Stand stand;
    };
    /// One thing that stands, or a piece of one.
    struct Thing {
        Stand stand;
        std::uint32_t partOf = 0; ///< the first piece of the thing it's a piece of, or one nearer that; itself: it's the first
        bool pieces = false;      ///< (of the first) there are more
    };
    std::uint32_t firstPiece(std::uint32_t thing);
    bool targets(SDL_Renderer* renderer, const Camera& camera, const BounceLight* bounce);
    bool ways(SDL_Renderer* renderer, const Camera& camera, LightMap& light);
    void pictures(SDL_Renderer* renderer, const Camera& camera, bool who);
    /// One's corners into vertices_, its page `tw` x `th`.
    void quad(const Camera& camera, float tw, float th, const SDL_FRect& whole, const SDL_FRect& from, const SDL_FRect& dst, const Drawn& drawn, bool who);

    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUShader* shader_ = nullptr;
    SDL_GPUShader* wayShader_ = nullptr;
    SDL_GPUShader* whoShader_ = nullptr;
    SDL_GPUShader* edgeShader_ = nullptr;
    SDL_GPUSampler* sampler_ = nullptr;
    SDL_GPUSampler* tableSampler_ = nullptr;
    SDL_GPURenderState* state_ = nullptr;
    SDL_GPURenderState* wayState_ = nullptr;
    SDL_GPURenderState* whoState_ = nullptr;
    SDL_GPURenderState* edgeState_ = nullptr;
    std::uint64_t wayTable_ = 0;                   ///< which shadow table wayState_ was made with (LightMap::shadowTableMade)
    std::array<SDL_Texture*, 3> ways_{};           ///< the light, and that times its way across and down
    SDL_Texture* target_ = nullptr;
    SDL_Texture* who_ = nullptr; ///< which thing is where
    int width_ = 0, height_ = 0;
    std::uint64_t bounced_ = 0; ///< which bounced light state_ was made with (BounceLight::made; 0: none)
    std::vector<Drawn> drawn_;
    std::vector<SDL_Vertex> vertices_; ///< pictures'
    std::vector<int> indices_;
    std::vector<Thing> things_;
    std::vector<std::uint32_t> boxes_; ///< those of them with a box
    struct {
        SDL_Texture* texture = nullptr;
        SDL_FRect src{}, dst{};
    } floor_;
};

} // namespace noxsdl

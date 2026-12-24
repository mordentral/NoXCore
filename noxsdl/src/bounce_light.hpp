// Dynamic shadows' bounced light (light_looks.hpp): what the lights shine on lights what's round it in turn, in its own
// colour. A torch in a doorway faintly fills the room beyond, a red carpet warms the wall beside it, and shadows are never
// quite black near a lit floor.
//
// It's worked out on a coarse grid over the view, fixed to the world so that it stays still as the view moves. Each of
// its squares has what the lights put on the floor there, in the floor's colours, and whether a wall is in it. From each,
// rays go out and gather that until a wall stops them (shaders/bounce.frag.hlsl), each square's turned a little from the
// next one's, which a second pass evens out. That's added to the lights' sum before it goes over the floor; the things and
// walls get theirs with their relief (relief.hpp), so without that look only the floor does.
#pragma once

#include "camera.hpp"
#include "light_shadow.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace noxsdl {

class GpuShaders;

class BounceLight {
public:
    explicit BounceLight(SDL_Renderer* renderer, GpuShaders& shaders);
    ~BounceLight();
    BounceLight(const BounceLight&) = delete;
    BounceLight& operator=(const BounceLight&) = delete;

    /// A new frame, its walls (kept till the next).
    void begin(std::span<const lightshadow::Segment> walls);
    /// The floor as it was drawn, unlit: `src` of `texture` lies at `world`.
    void floor(SDL_Texture* texture, const SDL_FRect& src, const SDL_FRect& world);
    /// Works it out from the lights' `sum` over the view and adds it to that. `lights`: their shader's state (fx_light_shadow).
    void add(SDL_Renderer* renderer, const Camera& camera, SDL_Texture* sum, SDL_GPURenderState* lights, const std::array<std::uint8_t, 3>& ambient);

    /// For the relief: this frame's, and the world it covers. Null: none.
    SDL_Texture* light() const { return done_ ? light_[1] : nullptr; }
    SDL_FRect world() const;
    /// Another number each time its texture is a new one.
    std::uint64_t made() const { return done_ ? made_ : 0; }

private:
    bool targets(SDL_Renderer* renderer, const Camera& camera);
    void pass(SDL_Renderer* renderer, SDL_Texture* from, SDL_Texture* to, bool even, const Camera& camera);

    SDL_GPURenderState* state_ = nullptr;
    std::array<SDL_Texture*, 2> light_{}; ///< what's on the floor (alpha 0: a wall), then what it gives; the last pass's in [1]
    SDL_Texture* gathered_ = nullptr;
    SDL_FRect world_{}; ///< the squares
    bool done_ = false;
    std::uint64_t made_ = 0;
    std::span<const lightshadow::Segment> walls_;
    struct {
        SDL_Texture* texture = nullptr;
        SDL_FRect src{}, world{};
    } floor_;
    std::vector<SDL_Vertex> vertices_;
    std::vector<int> indices_;
};

} // namespace noxsdl

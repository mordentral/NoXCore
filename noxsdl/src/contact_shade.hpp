// Dynamic shadows' contact shade (light_looks.hpp): soft shade on the floor along the walls and round barrels, crates and
// columns, as little of the light from all round gets into a corner (what throws its outline has its own:
// SkyLight::gatherFeet). It shows in any light, a bright map's too.
//
// What there is to shade comes from the frame's occluders (light_occluders.hpp), the walls and the things the player
// sees. Each is a rounded box drawn by shaders/contact.frag.hlsl into a target of half the screen's size, the darkest
// winning where they overlap, which then darkens the floor under everything that stands on it.
#pragma once

#include "camera.hpp"
#include "light_shadow.hpp"

#include <SDL3/SDL.h>

#include <span>
#include <vector>

namespace noxsdl {

class GpuShaders;
class LightMap;

class ContactShade {
public:
    /// How far out from the walls it goes, world units: walls this near the view matter.
    static constexpr float kWallReach = 24;

    ContactShade(SDL_Renderer* renderer, GpuShaders& shaders, SDL_Texture* white);
    ~ContactShade();
    ContactShade(const ContactShade&) = delete;
    ContactShade& operator=(const ContactShade&) = delete;

    /// Darkens the floor drawn so far. `light`: whose footShade each thing has of its own.
    void draw(SDL_Renderer* renderer, const Camera& camera, std::span<const lightshadow::Segment> walls,
              std::span<const lightshadow::Caster* const> things, const LightMap& light);

private:
    /// A box from (x, y), its half sides `along` (dx, dy) and `across`, its corners rounded by `round`; dark at its
    /// edge and out to `reach` from it.
    void add(const Camera& camera, float x, float y, float dx, float dy, float along, float across, float round, float reach, float dark);

    SDL_GPURenderState* state_ = nullptr;
    SDL_Texture* white_;
    SDL_Texture* target_ = nullptr;
    std::vector<SDL_Vertex> vertices_;
    std::vector<int> indices_;
};

} // namespace noxsdl

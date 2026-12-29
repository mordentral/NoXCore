// What the 3D view's spells, blasts and the like look like (view3d_spells.hpp draws them): a table (no SDL: tested on its own).
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace noxsdl {

namespace looks {

/// How a layer's quads go: out from a middle; the same as streaks or points; out over the ground; round and up; round;
/// off behind it; one that stands; one on the ground; one that swells and bursts, and its drops; one upright, facing a way.
enum Move { Burst, Spikes, Ring, Twist, Cloud, Comet, Ball, Decal, Bubble, Disc };
/// What each is (view3d_spell.frag.hlsl).
enum Drawn { Puff, Point, Streak, Plasma, Circle, Thick, Mirror, Outline, Ripples, Field };

struct Layer { // (the shader's u_what on)
    float move = 0, many = 1, wide = 0, high = 0;
    float young = 1, old = 1, rises = 0, turns = 0;
    float solid = 1, shines = 0, goes = 1, lives = 0;
    float drawn = 0, ragged = 0, over = 0, own = 1;
    std::array<std::array<float, 4>, 4> colours{};
};
struct Look {
    std::string_view name; ///< a thing's
    float size = 1;
    std::uint8_t first = 0, layers = 0; ///< of all()
    /// How its age goes: by its picture's frame, or by the clock alone.
    bool looped = false;
    /// Its middle's height: the picture's (as high as the game draws it), or the ground.
    bool grounded = false;
    bool lit = false; ///< by the light there; else it shines
};

std::span<const Layer> all();
std::span<const Look> known();
/// Null: a picture.
const Look* of(std::string_view thing);

} // namespace looks

} // namespace noxsdl

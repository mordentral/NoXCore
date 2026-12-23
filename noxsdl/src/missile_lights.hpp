#pragma once
// (noxcpp) Dynamic shadows: how the glowing missiles light their way. In the game a pixie, a fireball or an
// energy bolt lights little more than the ground under it, too little to throw a shadow. A small table by
// type (missile_lights.cpp) has them light what they pass, looked at only with dynamic shadows on, and only
// for one that's seen on the screen: the game's own look has none of this. (An arrow, a bolt or a thrown
// blade doesn't glow: it's dark, as in the game.)
#include "lighting.hpp"

#include <optional>
#include <string_view>

namespace noxsdl {

struct MissileLight {
    float intensity = 0;      ///< as the game's light intensity
    std::optional<Rgb> color; ///< nullopt: its type's own
    float further = 1;        ///< LightSource::further
};

/// The light a missile of this type gives with dynamic shadows; nullopt: as the game has it (a death ball,
/// as bright as any light gets, magic and magic missiles, whose DRAW sets it, those that don't glow, a mod's
/// own types).
std::optional<MissileLight> missileLight(std::string_view type);

/// A falling meteor's light with dynamic shadows, `height` units up: a warm glow on the ground that grows as it
/// comes down. (In the game a pale one, there at once.)
MissileLight meteorGlow(float height);
/// How a Force of Nature ball's light comes up over the ball's first frames, `age` game frames old, and dies away in
/// its last place `gone` frames after the ball has. (In the game it's all there at once, and gone at once.) How much of
/// its reach and of its brightness there is; nullopt: it's out.
struct BallGlow {
    float reach = 1;
    float brightness = 1;
};
std::optional<BallGlow> ballGlow(double age, double gone);

/// How far something that jerks about is to one side (-1 to 1) at a time in game frames: a new place every few
/// frames, moving there smoothly. Each seed's is its own.
float sway(double time, std::uint32_t seed);

/// How long a Mana Bomb's burst of light lasts, game frames, and the light at `gone` (0-1) of that: a cold white
/// flash that draws in as it dies. (In the game the screen turns white for a moment and there's no light.)
inline constexpr float kManaBurstFrames = 34;
MissileLight manaBurst(float gone);

/// The light of what blows up in fire (a meteor's blast, a fireball's, a powder barrel's), `gone` of the way through
/// its animation (0-1): a flash that draws in and cools as the fire dies. (In the game as bright to the last frame,
/// then gone.) nullopt: any other type.
std::optional<MissileLight> blastLight(std::string_view type, float gone);

} // namespace noxsdl

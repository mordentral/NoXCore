// What the 3D view's spells look like (view3d_spell_looks.hpp).
#include "view3d_spell_looks.hpp"

#include <algorithm>

namespace noxsdl {

namespace looks {

namespace {

using C = std::array<std::array<float, 4>, 4>;

constexpr C kFire{{{1, 0.95f, 0.50f, 1}, {1, 0.74f, 0.24f, 0.95f}, {0.66f, 0.31f, 0.06f, 0.8f}, {0.10f, 0.07f, 0.05f, 0.5f}}};
constexpr C kFlame{{{1, 0.88f, 0.44f, 1}, {1, 0.68f, 0.20f, 1}, {0.90f, 0.36f, 0.08f, 0.95f}, {0.45f, 0.09f, 0.03f, 0.7f}}};
constexpr C kGrey{{{0.34f, 0.34f, 0.34f, 1}, {0.42f, 0.42f, 0.42f, 1}, {0.50f, 0.50f, 0.50f, 1}, {0.24f, 0.24f, 0.24f, 1}}};
constexpr C kPale{{{0.42f, 0.42f, 0.42f, 1}, {0.47f, 0.47f, 0.47f, 1}, {0.52f, 0.52f, 0.52f, 1}, {0.34f, 0.34f, 0.34f, 1}}};
constexpr C kGreen{{{0.13f, 0.40f, 0.13f, 1}, {0.16f, 0.48f, 0.16f, 1}, {0.20f, 0.58f, 0.20f, 1}, {0.08f, 0.26f, 0.08f, 1}}};
constexpr C kDark{{{0.05f, 0.05f, 0.055f, 1}, {0.06f, 0.06f, 0.065f, 1}, {0.09f, 0.09f, 0.10f, 1}, {0.035f, 0.035f, 0.04f, 1}}};
constexpr C kShade{{{0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1}}};
constexpr C kSpark{{{0.1f, 0.35f, 0.85f, 1}, {0.05f, 0.33f, 0.80f, 1}, {0.4f, 0.65f, 1, 1}, {0, 0.25f, 0.65f, 0.9f}}};
constexpr C kLava{{{0.92f, 0.22f, 0.035f, 1}, {0.92f, 0.22f, 0.035f, 1}, {1, 0.45f, 0.08f, 1}, {0.92f, 0.22f, 0.035f, 1}}};
constexpr C kMud{{{0.23f, 0.105f, 0, 1}, {0.23f, 0.105f, 0, 1}, {0.34f, 0.17f, 0.03f, 1}, {0.23f, 0.105f, 0, 1}}};
constexpr C kTeal{{{1, 1, 1, 1}, {0.60f, 0.95f, 0.97f, 0.9f}, {0.20f, 0.60f, 0.65f, 0.75f}, {0.05f, 0.25f, 0.28f, 0.45f}}};

// (Units, and seconds. The pictures': as many frames, 30 a second.)
constexpr std::array kLayers{
    // 0: a blast of fire
    Layer{Burst, 26, 32, 0, 9, 19, 8, 0, 0.9f, 0.8f, 0.42f, 0, Puff, 0.9f, 0, 0, kFire},
    // 1-2: one of thin flames
    Layer{Spikes, 26, 56, 0, 1.5f, 1.1f, 0, 0, 0.95f, 0.8f, 0.5f, 0, Streak, 0, 0, 0.35f,
          C{{{1, 0.85f, 0.6f, 1}, {0.78f, 0.42f, 0.15f, 1}, {0.4f, 0.2f, 0.06f, 0.9f}, {0.16f, 0.08f, 0.02f, 0.6f}}}},
    Layer{Burst, 8, 8, 0, 6, 8, 0, 0, 0.9f, 0.8f, 0.3f, 0, Puff, 0.8f, 0, 0, kFire},
    // 3: an explosion, going up
    Layer{Burst, 22, 22, 0, 11, 18, 34, 0, 0.95f, 0.8f, 0.6f, 0, Puff, 0.6f, 0, 0,
          C{{{1, 0.97f, 0.85f, 1}, {1, 0.90f, 0.60f, 1}, {0.82f, 0.50f, 0.15f, 1}, {0.40f, 0.12f, 0.03f, 0.9f}}}},
    // 4-6: a spell undone
    Layer{Burst, 14, 14, 0, 8, 14, 0, 0, 0.8f, 0.9f, 0.5f, 0, Puff, 0.7f, 0, 0, kTeal},
    Layer{Ball, 1, 0, 0, 8, 38, 0, 0, 0.8f, 0.9f, 0.5f, 0, Outline, 0, 0, 0, kTeal},
    Layer{Spikes, 18, 46, 0, 0.9f, 0.7f, 0, 0, 0.7f, 0.9f, 0.5f, 0, Streak, 0, 0, 0.5f, kTeal},
    // 7-8: come from elsewhere, or gone there
    Layer{Spikes, 26, 44, 0, 3, 1.5f, 0, 0, 0.9f, 0.9f, 0.12f, 0, Streak, 0, 0, 0, C{{{1, 1, 1, 1}, {1, 1, 1, 0.9f}, {0.6f, 0.6f, 0.95f, 0.5f}, {0.3f, 0.3f, 0.7f, 0}}}},
    Layer{Burst, 18, 24, 0, 10, 19, 6, 0, 0.5f, 0.8f, 0.4f, 0, Puff, 0.7f, 0, 0,
          C{{{1, 1, 1, 1}, {0.88f, 0.88f, 1, 0.9f}, {0.42f, 0.40f, 0.72f, 0.7f}, {0.15f, 0.14f, 0.38f, 0.45f}}}},
    // 9: a blow's splinters
    Layer{Spikes, 26, 34, 0, 1, 0.8f, -14, 0, 1, 0.5f, 0.6f, 0, Point, 1, 0, 1,
          C{{{1, 0.95f, 0.5f, 1}, {0.95f, 0.85f, 0.4f, 1}, {0.85f, 0.70f, 0.28f, 1}, {0.6f, 0.45f, 0.2f, 1}}}},
    // 10-12: a meteor's end: fire, a ring of dust over the ground, sparks
    Layer{Burst, 14, 10, 0, 8, 12, 40, 0, 0.95f, 0.8f, 0.12f, 0, Puff, 0.8f, 8, 0.6f, kFlame},
    Layer{Ring, 44, 43, 7, 6, 6, 0, 0, 0.7f, 0, 0.25f, 0, Puff, 0.9f, 3, 0,
          C{{{0.55f, 0.51f, 0.47f, 1}, {0.45f, 0.42f, 0.40f, 1}, {0.42f, 0.40f, 0.37f, 0.8f}, {0.5f, 0.5f, 0.44f, 0.4f}}}},
    Layer{Spikes, 18, 42, 0, 1.4f, 1, -20, 0, 1, 0.8f, 0.6f, 0, Point, 0.6f, 6, 1, kFlame},
    // 13: a blue spark, spreading
    Layer{Spikes, 10, 12.5f, 0, 1.6f, 1.6f, 0, 0, 1, 0.9f, 0.9f, 0, Point, 0.7f, 0, 1, kSpark},
    // 14: one falling, its fire behind it
    Layer{Comet, 26, 6, 50, 11, 3, 0, 0, 0.95f, 0.8f, 0.7f, 0.42f, Puff, 0.8f, 0, 0, kFlame},
    // 15-16: fireballs
    Layer{Comet, 16, 3, 21, 6.5f, 2, 3, 0, 0.95f, 0.8f, 0.7f, 0.28f, Puff, 0.8f, 0, 0, kFlame},
    Layer{Comet, 20, 4.5f, 33, 10, 3, 4, 0, 0.95f, 0.8f, 0.7f, 0.34f, Puff, 0.8f, 0, 0, kFlame},
    // 17-18: the ball of death
    Layer{Ball, 1, 0, 0, 16, 16, 0, 0, 0.95f, 0.8f, 1, 0, Plasma, 1.1f, 0, 0,
          C{{{0.18f, 0.50f, 0.12f, 1}, {0.18f, 0.50f, 0.12f, 1}, {0.52f, 1, 0.45f, 1}, {0.18f, 0.50f, 0.12f, 1}}}},
    Layer{Ball, 1, 0, 0, 19, 19, 0, 0, 0.45f, 0.5f, 1, 0, Outline, 0, 0, 0, C{{{0.5f, 0.5f, 0.1f, 1}, {0.5f, 0.5f, 0.1f, 1}, {0.5f, 0.5f, 0.1f, 1}, {0.5f, 0.5f, 0.1f, 1}}}},
    // 19: a shield all round, as it's struck
    Layer{Ball, 1, 0, 0, 32, 32, 0, 0, 0.75f, 0.6f, 1, 0, Plasma, 0.15f, 0, 0,
          C{{{0.12f, 0.36f, 0.24f, 1}, {0.12f, 0.40f, 0.26f, 1}, {0.52f, 0.86f, 0.74f, 1}, {0.12f, 0.24f, 0.24f, 1}}}},
    // 20: one that throws back
    Layer{Disc, 1, 0, 18, 27, 27, 0, 0, 0.95f, 0.7f, 1, 0, Mirror, 0, 0, 0,
          C{{{0.02f, 0.26f, 0.42f, 1}, {0.02f, 0.26f, 0.42f, 1}, {0.35f, 0.90f, 1, 1}, {0.02f, 0.26f, 0.42f, 1}}}},
    // 21: a ball of magic
    Layer{Ball, 1, 0, 0, 22, 22, 0, 0, 0.6f, 0.7f, 1, 0, Plasma, 0, 0, 0,
          C{{{0.40f, 0.78f, 0.80f, 1}, {0.40f, 0.78f, 0.80f, 1}, {0.80f, 1, 1, 1}, {0.40f, 0.78f, 0.80f, 1}}}},
    // 22-23: a twister, and its foot
    Layer{Twist, 54, 34, 90, 9, 18, 0, 1.2f, 0.95f, 0, 0.72f, 1.6f, Puff, 0.8f, 0, 0.3f, kGrey},
    Layer{Cloud, 12, 22, 2, 11, 17, 0, 0.6f, 0.45f, 0, 1, 0, Puff, 0.7f, 3, 0, kShade},
    // 24-25: a storm cloud, and its shade
    Layer{Cloud, 44, 30, 26, 9, 15, 0, 0.35f, 0.92f, 0, 1, 0, Puff, 0.8f, 34, 0, kDark},
    Layer{Cloud, 12, 26, 1, 12, 16, 0, 0.2f, 0.28f, 0, 1, 0, Puff, 0.7f, 2, 0, kShade},
    // 26-27: the circle that calls, and its lights
    Layer{Decal, 1, 0, 0, 40, 40, 0, 0, 1, 0.9f, 1, 1.07f, Circle, 0, 0.8f, 0,
          C{{{0.012f, 0.02f, 0.16f, 1}, {0.012f, 0.02f, 0.16f, 1}, {0.12f, 0.18f, 1, 1}, {0.012f, 0.02f, 0.16f, 1}}}},
    Layer{Cloud, 11, 38, 5, 3.6f, 4.6f, 0, 0.25f, 1, 1, 1, 0, Point, 0.9f, 4, 0,
          C{{{0.10f, 0.42f, 0.95f, 1}, {0.10f, 0.42f, 0.95f, 1}, {0.25f, 0.60f, 1, 1}, {0.10f, 0.35f, 0.9f, 1}}}},
    // 28-30: bubbles of mud, and of lava, small ones and those that throw drops
    Layer{Bubble, 1, 0, 0, 2, 8.5f, 0, 0, 1, 0, 0.92f, 1.07f, Thick, 0, 0, 0, kMud},
    Layer{Bubble, 1, 0, 0, 4, 14, 0, 0, 1, 0.8f, 0.92f, 1.07f, Thick, 0, 0, 0, kLava},
    Layer{Bubble, 11, 26, 22, 5, 19, 0, 0, 1, 0.8f, 0.55f, 1.4f, Thick, 0, 0, 0, kLava},
    // 31: rings on water
    Layer{Decal, 1, 0, 0, 18, 18, 0, 0, 0.55f, 0, 1, 1.6f, Ripples, 0, 0.6f, 0,
          C{{{0.42f, 0.55f, 0.58f, 1}, {0.42f, 0.55f, 0.58f, 1}, {0.5f, 0.62f, 0.66f, 1}, {0.42f, 0.55f, 0.58f, 1}}}},
    // 32: a trap's smoke
    Layer{Burst, 11, 15, 0, 7, 16, 5, 0, 0.7f, 0, 0.35f, 0, Puff, 0.8f, 0, 0,
          C{{{0.42f, 0.34f, 0.23f, 0.8f}, {0.27f, 0.22f, 0.14f, 0.7f}, {0.20f, 0.17f, 0.12f, 0.5f}, {0.15f, 0.13f, 0.10f, 0.3f}}}},
    // 33-35: clouds of smoke
    Layer{Cloud, 12, 13, 18, 9, 13, 0, 0.12f, 0.75f, 0, 1, 0, Puff, 0.8f, 9, 0, kGrey},
    Layer{Cloud, 12, 13, 18, 9, 13, 0, 0.12f, 0.75f, 0, 1, 0, Puff, 0.8f, 9, 0, kGreen},
    Layer{Cloud, 12, 13, 18, 9, 13, 0, 0.12f, 0.75f, 0, 1, 0, Puff, 0.8f, 9, 0, kPale},
    // 36-37: a wisp: its heart, and its rays
    Layer{Ball, 1, 0, 0, 24, 24, 0, 0, 1, 1, 1, 0, Point, 1, 0, 0, C{{{0.40f, 0.52f, 1, 1}, {0.40f, 0.52f, 1, 1}, {1, 1, 1, 1}, {0.40f, 0.52f, 1, 1}}}},
    Layer{Spikes, 16, 21, 0, 2.6f, 1.2f, 0, 0, 0.8f, 1, 0.3f, 0.5f, Streak, 0, 0, 0, C{{{1, 1, 1, 1}, {0.85f, 0.90f, 1, 1}, {0.45f, 0.55f, 1, 0.7f}, {0.2f, 0.3f, 0.9f, 0.3f}}}},
    // 38: fire out of a grate
    Layer{Burst, 18, 15, 0, 6, 15, 26, 0, 0.9f, 0.8f, 0.6f, 0, Puff, 0.8f, 0, 0,
          C{{{0.55f, 0.25f, 0.06f, 0.7f}, {0.85f, 0.5f, 0.15f, 1}, {1, 0.78f, 0.38f, 1}, {0.7f, 0.35f, 0.1f, 0.8f}}}},
    // 39: a sprite of fire, that's a column of it
    Layer{Comet, 34, 5.5f, 50, 9.5f, 5.5f, 0, 0, 0.95f, 0.9f, 0.75f, 0.55f, Puff, 1, -12, 0,
          C{{{1, 0.80f, 0.28f, 1}, {1, 0.90f, 0.42f, 1}, {1, 0.66f, 0.16f, 1}, {0.92f, 0.34f, 0.06f, 0.9f}}}},
    // 40-41: what fills the arches one leaves by
    Layer{Disc, 1, 0, 0, 37.5f, 37.5f, 0, 0, 1, 0.8f, 1, 0, Field, 0, 0, 0,
          C{{{0.92f, 0.42f, 0.01f, 1}, {1, 0.66f, 0.03f, 1}, {1, 0.86f, 0.20f, 1}, {0.92f, 0.42f, 0.01f, 1}}}},
    Layer{Disc, 1, 0, 0, 37.5f, 37.5f, 0, 0, 1, 0.8f, 1, 0, Field, 0, 0, 0,
          C{{{0.10f, 0.22f, 0.80f, 1}, {0.16f, 0.46f, 0.98f, 1}, {0.55f, 0.82f, 1, 1}, {0.10f, 0.22f, 0.80f, 1}}}},
};

constexpr std::array kLooks{
    Look{"FireBoom", 1, 0, 1},
    Look{"MediumFireBoom", 0.7f, 0, 1},
    Look{"SmallFireBoom", 0.38f, 0, 1},
    Look{"ThinFireBoom", 1, 1, 2},
    Look{"Explosion", 1, 3, 1},
    Look{"CounterspellBoom", 1, 4, 3},
    Look{"TeleportPoof", 1, 7, 2},
    Look{"DamagePoof", 1, 9, 1},
    Look{"MeteorExplode", 1, 10, 3},
    Look{"MagicSpark", 1, 13, 1},
    Look{"SummonEffect", 1, 13, 1},
    Look{"Meteor", 1, 14, 1, true},
    Look{"Fireball", 1, 15, 1, true},
    Look{"StrongFireball", 1, 15, 1, true},
    Look{"TitanFireball", 1, 16, 1, true},
    Look{"DeathBall", 1, 17, 2, true},
    Look{"DeathBallFragment", 0.63f, 17, 2, true},
    Look{"SphericalShield", 1, 19, 1},
    Look{"ReflectiveShield", 1, 20, 1},
    Look{"MagicEnergy", 1, 21, 1, true},
    Look{"WhirlWind", 1, 22, 2, true, true, true},
    Look{"StormCloud", 1, 24, 2, true, true, true},
    Look{"BlueSummons", 1, 26, 2, true, true},
    Look{"MudBubble1", 1, 28, 1, true, true, true},
    Look{"MudBubble2", 0.7f, 28, 1, true, true, true},
    Look{"MudBubble3", 0.45f, 28, 1, true, true, true},
    Look{"LavaBubble1", 1, 29, 1, true, true},
    Look{"LavaBubble2", 0.68f, 29, 1, true, true},
    Look{"LavaBubble3", 0.5f, 29, 1, true, true},
    Look{"LavaBubble4", 1, 30, 1, true, true},
    Look{"LavaBubble5", 0.67f, 30, 1, true, true},
    Look{"LavaBubble6", 0.42f, 30, 1, true, true},
    Look{"LavaBubble7", 0.82f, 30, 1, true, true},
    Look{"LavaBubble8", 0.63f, 30, 1, true, true},
    Look{"LavaBubble9", 0.4f, 30, 1, true, true},
    Look{"WaterBubbles", 1, 31, 1, true, true, true},
    Look{"ArrowTrap1Smoke", 1, 32, 1, false, false, true},
    Look{"ArrowTrap2Smoke", 1, 32, 1, false, false, true},
    Look{"Smoke", 1, 33, 1, false, false, true},
    Look{"OldSmoke", 1, 33, 1, false, false, true},
    Look{"Puff", 0.7f, 35, 1, false, false, true},
    Look{"OldPuff", 0.7f, 35, 1, false, false, true},
    Look{"BigSmoke", 1.95f, 35, 1, false, false, true},
    Look{"OldBigSmoke", 1.95f, 35, 1, false, false, true},
    Look{"GreenSmoke", 1, 34, 1, false, false, true},
    Look{"GreenPuff", 0.7f, 34, 1, false, false, true},
    Look{"WillOWisp", 1, 36, 2, true},
    Look{"FireGrateFlame", 1, 38, 1},
    Look{"FireSprite", 1, 39, 1, true},
    Look{"GauntletExit", 1, 40, 1, true},
    Look{"GauntletWarpExit", 1, 41, 1, true},
};

} // namespace

std::span<const Layer> all() { return kLayers; }
std::span<const Look> known() { return kLooks; }

const Look* of(std::string_view thing)
{
    // (The shields' eight ways are eight things.)
    for (const std::string_view many : {std::string_view("SphericalShield"), std::string_view("ReflectiveShield")}) {
        if (thing.starts_with(many)) {
            thing = many;
        }
    }
    const auto it = std::ranges::find(kLooks, thing, &Look::name);
    return it != kLooks.end() ? &*it : nullptr;
}

} // namespace looks

} // namespace noxsdl

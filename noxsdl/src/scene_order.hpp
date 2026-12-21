// The scene's order for the things lying on the floor (no SDL: the tests take it). The game's
// scene builder puts each drawable in view on one of four lists: the floor's decals (a BELOW
// thing drawn by StaticDraw or StaticRandomDraw, not PICKUP or VISIBLE_ENABLE, ALLOW_OVERLAP,
// NO_COLLIDE or IMMOBILE, not OWNER_VISIBLE), drawn with the floor tiles; the other BELOW things,
// drawn next, before the walls; the wall hangings; and the rest, sorted by y plus height (a door
// by doorSortKey). So a decal is under every other BELOW thing wherever the two stand: a cave
// lift's stone ring (CaveElevatorBase) under its pit (CaveElevatorPit), whichever comes first in
// the map and whatever their y (a saved game writes the ring after the pit, half a unit lower:
// the drawables' places as saved).
//
// The decals are drawn into the floor's tile buffer, as its tiles are, before the floor is lit:
// the copy of that buffer to the screen lights each pixel from the light map, so a decal takes the
// floor's light pixel by pixel (a light's pool falls off across it as across the tiles round it).
// Everything else is lit by one sample of the light map at its position. Here the decals go into
// the floor's target before its light (MapView::sortScene, then drawFloor).
#pragma once

#include "noxcore/things/object_class.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>

namespace noxsdl::scene {

/// Subtracted from a BELOW thing's sort key, so it's drawn under everything standing on the
/// floor, in its own y order.
inline constexpr float kBelow = 100000.0f;
/// Subtracted from a floor decal's sort key: under every other BELOW thing, in its own y order.
inline constexpr float kFloorDecal = 2 * kBelow;

/// Whether a type is one of the floor's decals (the scene's second list), from its thing.bin
/// facts: FLAGS (BELOW, EDIT_VISIBLE, ALLOW_OVERLAP, NO_COLLIDE, OWNER_VISIBLE), its DRAW's name
/// and its classes (with PICKUP for a type with a WEIGHT, as the client's reader gives it).
constexpr bool floorDecal(bool below, bool editorOnly, std::string_view drawName, std::uint32_t classes, bool allowOverlap, bool noCollide,
                          bool ownerVisible)
{
    namespace oc = nox::things::ObjectClass;
    return below && !editorOnly && (drawName == "StaticDraw" || drawName == "StaticRandomDraw") && !(classes & (oc::Pickup | oc::VisibleEnable)) &&
           (allowOverlap || noCollide || (classes & oc::Immobile)) && !ownerVisible;
}

/// What a drawable sorts by in the scene (a stable sort, so equal keys keep their order): a wall
/// hanging first of all, then the floor's decals, then the other BELOW things (and pressure
/// plates, `plate`), each by y, then the rest by y. (Drawn in groups: scene::groups.)
constexpr float sortKey(bool hanging, bool decal, bool below, bool plate, float y)
{
    if (hanging) {
        return std::numeric_limits<float>::lowest();
    }
    if (decal) {
        return y - kFloorDecal;
    }
    return below || plate ? y - kBelow : y;
}

/// (noxcpp) The scene's sorted list (by sortKey) cut into the groups drawn apart: the wall
/// hangings are [0, hangingsEnd), the floor's decals [hangingsEnd, decalsEnd), the other BELOW
/// things [decalsEnd, floorEnd), the rest [floorEnd, end). The decals go with the floor (into its
/// target before its light, or first of the floor's group without it), the other BELOW things
/// before the back walls, then the back walls, the hangings, the rest and the front walls.
struct Groups {
    std::size_t hangingsEnd = 0;
    std::size_t decalsEnd = 0;
    std::size_t floorEnd = 0;
};

/// Whether a sort key is one of the floor's group's (a decal's or another BELOW thing's: kBelow
/// or more below its y, which never comes near it).
constexpr bool onFloor(float key) { return key != std::numeric_limits<float>::lowest() && key < -kBelow / 2; }
/// Whether a sort key is a floor decal's (kFloorDecal below its y; another BELOW thing's is only
/// kBelow below).
constexpr bool floorDecalKey(float key) { return key != std::numeric_limits<float>::lowest() && key < -(kBelow + kFloorDecal) / 2; }

/// The groups of a list sorted by sortKey, `key(item)` each item's key (binary searches: the list
/// isn't walked).
template <class T, class Key>
constexpr Groups groups(std::span<const T> sorted, Key key)
{
    const auto hangings = std::ranges::partition_point(sorted, [&](const T& t) { return key(t) == std::numeric_limits<float>::lowest(); });
    const auto decals = std::ranges::partition_point(hangings, sorted.end(), [&](const T& t) { return floorDecalKey(key(t)); });
    const auto floor = std::ranges::partition_point(decals, sorted.end(), [&](const T& t) { return onFloor(key(t)); });
    return {static_cast<std::size_t>(hangings - sorted.begin()), static_cast<std::size_t>(decals - sorted.begin()),
            static_cast<std::size_t>(floor - sorted.begin())};
}

/// A door's place in the scene's sort (the rest's list): with our player in the world, the y of
/// its hinge or of its leaf's end (the hinge plus `leafY`), the lower of the two on screen when we
/// stand on the leaf line's one side and the higher on the other (the leaf drawn as late or as
/// early as it can be, by our side of it); with no player of ours, halfway down the leaf.
constexpr float doorSortKey(float x, float y, int leafX, int leafY, bool self, float selfX, float selfY)
{
    if (!self) {
        return y + static_cast<float>(leafY / 2);
    }
    float side = static_cast<float>(leafX) * (selfY - y) - static_cast<float>(leafY) * (selfX - x);
    if (leafX < 0) {
        side = -side;
    }
    const float end = y + static_cast<float>(leafY);
    if (side < 0) {
        return y < end ? end : y;
    }
    return end <= y ? end : y;
}

} // namespace noxsdl::scene

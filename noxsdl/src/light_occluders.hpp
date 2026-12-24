// Dynamic shadows: what stands in the way of a frame's lights (light_shadow.hpp works the shadows out).
//
// Walls, as the line of sight takes them (SightMap::build): those whose material blocks sight, but
// windows and the cells that hold a door's leaf. Doors, but gates (bars): their leaf at the angle it's
// at, stopping light as a wall does. And the solid things by their extent and height, map objects and
// live drawables alike; not those that lie on the floor or hang on a wall, that nothing bumps into
// (TypeArt::solid), or that are thrown or on fire. A creature casts one only where the player sees it,
// and never while it's invisible: a shadow must not give anyone away.
//
// What casts one is drawn without the shadow painted into its picture (SpriteCache::withoutShadow), and
// has a faint dark patch on the floor under it, the size of its extent, or it would seem to float where
// only the map's ambient light falls. A few things' painted shadows are objects of their own, which
// aren't drawn then (shadowOfCaster), or only what else is in their picture. A creature, a tree or a pole throws its outline (shadow_outlines.hpp).
#pragma once

#include "light_shadow.hpp"
#include "map_view.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <set>
#include <span>
#include <unordered_map>
#include <vector>

namespace noxsdl {

struct App;
struct Camera;
struct TypeArt;
class SightMap;
class SpriteCache;
class ThingArt;

/// Whether things of this type cast a shadow in the lights (the doors aside, whose leaf is a wall).
bool castsShadow(const TypeArt& art, SpriteCache& sprites);
/// Whether this type is the shadow of one that casts its own (StreetLamp1Shadow, which maps lay
/// beside a StreetLamp1): with dynamic shadows its picture goes without the shadow painted into it too.
bool shadowOfCaster(const TypeArt& art, ThingArt& types, SpriteCache& sprites);
/// One whose picture is nothing else, so that it isn't drawn at all. (A standing stone's has the grass
/// round the stone's foot as well: DruidRockShadow1.)
bool onlyCastersShadow(const TypeArt& art, ThingArt& types, SpriteCache& sprites);

class LightOccluders {
public:
    /// What's in the way within the world rectangle `area` (left, top, right, bottom), in place of
    /// the last frame's. `sight` null: no line of sight, every creature drawn casts.
    void gather(App& app, const std::set<std::uint32_t>& liveCodes, const SightMap* sight, const std::array<float, 4>& area);
    std::span<const lightshadow::Segment> walls() const { return walls_; }
    /// Those and the walls with a window, which stop a light from high up: the sun's (sun.hpp).
    std::span<const lightshadow::Segment> highWalls();
    std::span<const lightshadow::Caster> casters() const { return casters_; }
    /// The casters in sight that stand on the floor.
    std::vector<const lightshadow::Caster*> standing() const;
    /// The dark patches on the floor under the casters in sight.
    void drawContacts(SDL_Renderer* renderer, const Camera& camera);

private:
    /// How a type casts: worked out once for each.
    struct Shape {
        enum class Kind : std::uint8_t { None, Round, Box, Door } kind = Kind::None;
        float radius = 0; ///< Caster::radius
        float top = 0;    ///< Caster::top, standing on the floor
        bool endless = false;
        std::array<float, 8> corners{};
    };
    const Shape& shapeOf(SpriteCache& sprites, const TypeArt& art);
    /// `shape` at (x, y), `z` over the floor, a door's leaf at `angle`; `key` the object's.
    /// False if it isn't one of the casters (a door, out of the area).
    bool add(const Shape& shape, float x, float y, float z, std::uint8_t angle, std::uint32_t key, const std::array<float, 4>& area);

    std::unordered_map<const TypeArt*, Shape> shapes_;
    std::vector<lightshadow::Segment> walls_;
    std::vector<lightshadow::Segment> windows_; ///< the walls with one, when the sun shines
    std::vector<lightshadow::Segment> high_;    ///< highWalls'
    std::vector<lightshadow::Caster> casters_;
    /// Those of casters_ in view and seen, and how high over the floor each is.
    struct Contact {
        std::size_t caster = 0;
        float lift = 0;
    };
    std::vector<Contact> contacts_;
    std::vector<std::uint32_t> found_;
    std::vector<SDL_Vertex> vertices_; ///< drawContacts'
    std::vector<int> indices_;
};

} // namespace noxsdl

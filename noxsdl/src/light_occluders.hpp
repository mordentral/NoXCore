// Dynamic shadows: what stands in the way of a frame's lights (light_shadow.hpp works the shadows out).
//
// Walls, as the line of sight takes them (SightMap::build): those whose material blocks sight, but
// windows and the cells that hold a door's leaf. Doors, but gates (bars): their leaf at the angle it's
// at, stopping light as a wall does. And the things by their extent and height, map objects and live
// drawables alike; not what hangs on a wall, is thrown or on fire. A creature casts one only where the
// player sees it, and never while it's invisible: a shadow must not give anyone away.
//
// What's picked up, walked through or lower than that (castsSlightly) throws its outline on the floor and shades nothing
// else: an item, a crop, a bush, a crate as it breaks, a bed, an open chest, a rat. But for the items that's whatever has
// a shadow painted into its picture; the rest is flat: rugs, bridges, plates, scorch marks.
//
// What casts one is drawn without the shadow painted into its picture (SpriteCache::withoutShadow); it keeps some
// of the map's ambient light off the floor right round its foot instead (LightMap's ambient shade), or it would seem to
// float where no lamp shines. A few things' painted shadows are objects of their own, which
// aren't drawn then (shadowOfCaster), or only what else is in their picture. A creature, a tree or a pole throws its outline (shadow_outlines.hpp).
#pragma once

#include "light_shadow.hpp"
#include "map_view.hpp"

#include <array>
#include <cstdint>
#include <set>
#include <span>
#include <unordered_map>
#include <vector>

namespace noxsdl {

struct App;
struct TypeArt;
class SightMap;
class SpriteCache;
class ThingArt;

/// Whether things of this type cast a shadow in the lights (the doors aside, whose leaf is a wall).
bool castsShadow(const TypeArt& art, SpriteCache& sprites);
/// Whether it's one of those that throw their outline on the floor alone: picked up, walked through or low.
bool castsSlightly(const TypeArt& art, SpriteCache& sprites);
/// Whether this type is the shadow of one that casts its own (StreetLamp1Shadow, which maps lay
/// beside a StreetLamp1): with dynamic shadows its picture goes without the shadow painted into it too.
bool shadowOfCaster(const TypeArt& art, ThingArt& types, SpriteCache& sprites);
/// One whose picture is nothing else, so that it isn't drawn at all. (A standing stone's has the grass
/// round the stone's foot as well: DruidRockShadow1.)
bool onlyCastersShadow(const TypeArt& art, ThingArt& types, SpriteCache& sprites);
/// Whether, with dynamic shadows, its pictures go without the shadow painted into them: it casts its own, is one's that does,
/// or is a lamp on a wall, which throws none in its own light.
bool losesPaintedShadow(const TypeArt& art, ThingArt& types, SpriteCache& sprites);

class LightOccluders {
public:
    /// What's in the way within the world rectangle `area` (left, top, right, bottom), in place of
    /// the last frame's. `sight` null: no line of sight, every creature drawn casts.
    void gather(App& app, const std::set<std::uint32_t>& liveCodes, const SightMap* sight, const std::array<float, 4>& area);
    std::span<const lightshadow::Segment> walls() const { return walls_; }
    /// Those and the walls with a window, which stop a light from high up: the sun's (sun.hpp).
    std::span<const lightshadow::Segment> highWalls();
    std::span<const lightshadow::Caster> casters() const { return casters_; }
    /// The solid casters in sight that stand on the floor.
    std::vector<const lightshadow::Caster*> standing() const;

private:
    /// How a type casts: worked out once for each.
    struct Shape {
        enum class Kind : std::uint8_t { None, Round, Box, Door } kind = Kind::None;
        float radius = 0; ///< Caster::radius
        float top = 0;    ///< Caster::top, standing on the floor
        bool endless = false;
        bool slight = false; ///< Caster::slight, and Caster::lies
        float lies = 0;
        bool based = false; ///< Caster::based
        float footX = 0, footY = 0, foot = 0; ///< Caster's
        std::array<float, 8> corners{};
    };
    /// `fallen`: a dead creature's (lies()).
    const Shape& shapeOf(SpriteCache& sprites, const TypeArt& art, bool fallen = false);
    /// `shape` at (x, y), `z` over the floor, a door's leaf at `angle`; `key` the object's.
    /// False if it isn't one of the casters (a door, out of the area).
    bool add(const Shape& shape, float x, float y, float z, std::uint8_t angle, std::uint32_t key, const std::array<float, 4>& area);

    std::unordered_map<const TypeArt*, Shape> shapes_, fallen_;
    std::uint32_t shapesFor_ = 0; ///< SpriteCache::masksSerial
    std::vector<lightshadow::Segment> walls_;
    std::vector<lightshadow::Segment> windows_; ///< the walls with one, when the sun shines
    std::vector<lightshadow::Segment> high_;    ///< highWalls'
    std::vector<lightshadow::Caster> casters_;
    std::vector<std::size_t> contacts_; ///< those of casters_ in view and seen
    std::vector<std::uint32_t> found_;
};

} // namespace noxsdl

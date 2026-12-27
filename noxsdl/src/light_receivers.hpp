// Dynamic shadows: where each thing of the scene is looked at for the shadows on it. A sprite or a
// piece of wall has one light all over (LightMap::sample), so what matters is where that's taken.
//
//   things on the floor   the walls at their middle; the objects just short of their own edge on the
//                         light's side, or each would stand in its own shadow; over their height
//   walls, and what's on  a little out from the wall on the side of it we see, ours: a torch in the
//   them                  next room doesn't light it. Of a front wall, below us, we see the other side,
//                         the outside: our torches don't light that
//   doors                 likewise, beside the middle of the leaf, on its lower side on the screen: the
//                         one we see, wherever we are; bars there, in the middle
//   anything else         where it is, as the floor there (LightMap::sample(x, y)): what lies on it,
//                         a dead creature, puffs
//
// How bright a light is there stays as it was without shadows: only what's in its way counts.
#pragma once

#include "light_shadow.hpp"

#include "noxcore/map/sections.hpp"

#include <cstdint>

namespace nox::things {
struct ThingDb;
}

namespace noxsdl {

class MapView;
class SpriteCache;
struct TypeArt;

/// How high a thing standing on the floor reaches: many round ones' ZSIZE is the default 30 whatever
/// they look like, so as tall as their picture, less the circle it stands on seen from above.
float standingHeight(const TypeArt& art, SpriteCache* sprites);

/// Whether a fixed thing's picture meets the floor in far less than the circle it's bumped into by: a sign or a banner
/// on its post. Where it does is then in art.foot, and in any case how wide the picture is.
bool standsNarrow(const TypeArt& art, SpriteCache& sprites);
/// Whether it lies on the floor, and is lit as that: a dead creature, a destroyed monster generator.
bool lies(const TypeArt& art, std::uint8_t animState, std::uint32_t xStatus);
/// Whether a wall stops light: its material blocks sight, and it's neither a window nor in a door's cell.
bool stopsLight(const MapView& view, const nox::things::ThingDb& things, const nox::map::Wall& wall, bool windowsToo = false);
/// Whether such a wall is anywhere between two places near each other (each wall cell round them is looked at).
bool wallBetween(const MapView& view, const nox::things::ThingDb& things, lightshadow::Point a, lightshadow::Point b);

/// One draw of the scene's, seen from (eyeX, eyeY).
class LightReceivers {
public:
    LightReceivers(const MapView& view, const nox::things::ThingDb& things, SpriteCache& sprites, float eyeX, float eyeY)
        : view_(view), things_(things), sprites_(sprites), eyeX_(eyeX), eyeY_(eyeY)
    {
    }
    /// (`front`: drawn as a front wall, from its other side.)
    lightshadow::Receiver wall(const nox::map::Wall& w, bool front) const;
    /// A thing at (x, y), its middle or a door's hinge, `z` over the floor, a door's leaf at `doorAngle`.
    lightshadow::Receiver thing(const TypeArt& art, float x, float y, float z, std::uint8_t doorAngle) const;

private:
    /// The wall nearest (x, y) within `near` of it (null: none there), and where what's on it is
    /// looked at.
    struct OnWall {
        const nox::map::Wall* wall = nullptr;
        lightshadow::Point beside;
    };
    OnWall wallBy(float x, float y, float near) const;

    const MapView& view_;
    const nox::things::ThingDb& things_;
    SpriteCache& sprites_;
    float eyeX_, eyeY_;
};

} // namespace noxsdl

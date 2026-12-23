// Finding the shadow painted on the ground in one of the game's pictures, for the shadow masks' pack
// (noxcore/video/shadow_pack.hpp). A port of the reference script (shadow_mask.py, numpy and scipy) by NoX Core's
// author, who worked the method out on all of the 16-bit art; the names and the numbers are the script's.
//
// The shadow is a solid patch of one exact colour with a hard edge, usually (8, 8, 8), and never of a
// recolourable pixel. All fall the same way, so what is a shadow has some body up and to its right. The dark
// parts of the thing itself that have the colour too (outlines, undersides, openings) are given back after.
#pragma once

#include "noxcore/video/shadows/pixel_bits.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace nox::shadows {

using Colour = std::array<std::uint8_t, 3>;

/// A picture as decoded from video.bag: RGBA, and its material bytes (empty: none).
struct Picture {
    int w = 0, h = 0;
    std::span<const std::uint8_t> rgba;
    std::span<const std::uint8_t> material;
};

/// The pixels that aren't clear.
Bits seenPixels(const Picture& p);
/// Those that take a player's colours.
Bits recolourable(const Picture& p);

/// The painted shadow's pixels.
///  - `key`: the shadow's colour.
///  - `body`: for a player's armour or weapon alone, the bare body's own pixels, moved to this picture's
///    place: a layer is cut away where the body hides it, so by itself it may not show what throws its shadow.
///  - `solid`: scenery, items and doors, whose dark gaps, undersides and openings are kept. Not for a creature
///    or a player: there the same gaps are mostly real shadow between the legs.
Bits shadowMask(const Picture& p, const Colour& key, const Bits* body, bool solid);

/// Gives back small thin slivers that hug the body and aren't joined to the main shadow: the figure's outline.
Bits keepOutline(const Bits& seen, const Bits& mask);
/// Creatures: gives back the dark side of long thin parts (staves, blades, a spider's legs) where only a line of
/// the part one pixel wide was left.
Bits keepThin(const Bits& seen, const Bits& mask);

// Three steps of our own after the script's.

/// What's left beside the shadow but hangs on nothing any more, all of it about as dark, goes with it.
Bits dropCrumbs(const Picture& p, const Colour& key, const Bits& mask);
/// For furniture and the like, open below, with the shadow's colour nowhere else in it: every patch of it goes,
/// also behind the legs and past them, where it isn't to the left of the thing.
Bits takeWhole(const Picture& p, const Colour& key, const Bits& mask);
/// For a cloth or a skin with the shadow's colour all through it: gives back what isn't part of a solid patch
/// nor by the outside.
Bits keepSpeckles(const Bits& seen, const Bits& mask);

} // namespace nox::shadows

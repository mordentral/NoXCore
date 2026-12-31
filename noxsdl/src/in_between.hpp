// Animations smoother than the game's 30 Hz, from an HD pack's in-betweens (image_pack.hpp): the
// frames of the game's own animation stay the key frames, each first shown exactly when the game shows
// it, and what the pack has between two of them fills the time from one to the next. Nothing but the
// picture drawn goes by them: which frame the animation is at, hits, sounds and the wire are as
// they were, and an animation without in-betweens plays as the game plays it.
//
// They're found by the two images the animation shows one after the other (thing_art.hpp's
// FrameBlend), so whatever draws an animation can ask: a creature, a torch, a layer of a player.
// Played backwards (a shield lowered) the same ones are shown the other way round.
//
// A player or NPC is a stack of layers (body, armour, weapons), so it's all of them or none
// (inBetweenLayers): a layer without one while the body has one would trail behind it.
//
// An in-between not decoded yet is asked of the workers and the key frame drawn meanwhile: they
// never hold up a frame, or a map's loading. Each is asked for as the one before it comes up, so
// it's mostly in by its moment the first time too.
#pragma once

#include "noxcore/video/image_pack.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <vector>

namespace noxsdl {

/// What a pack shows between two images at some moment.
struct InBetween {
    bool any = false; ///< the pack has in-betweens for the two
    /// How far into the gap the one shown began, of PackInBetween::kWhole; 0: none has yet, the
    /// first image itself.
    std::uint32_t at = 0;
    std::uint32_t slot = nox::video::kNoImage; ///< (with `at`) its image, or kNoImage: nothing drawn
    std::uint32_t coming = nox::video::kNoImage; ///< the one after it in the gap (to decode ahead), if any
};

/// The in-between shown when the animation is `phase` (0 to 1) of the way from image `from` to
/// `to`: the latest that has begun by then, of the pack's for the pair, or else of those for the
/// pair the other way round, played backwards. `rate`: how many pictures a second are wanted (60 all
/// the pack has, 30 those on the game's own steps, 0 none).
inline InBetween inBetweenAt(const nox::video::ImagePackReader& pack, std::uint32_t from, std::uint32_t to, float phase, int rate = 60)
{
    using nox::video::PackInBetween;
    InBetween out;
    if (rate <= 0) {
        return out;
    }
    const bool all = rate >= 60 || !pack.rates();
    const auto now = static_cast<std::uint32_t>(std::clamp(phase, 0.0f, 1.0f) * static_cast<float>(PackInBetween::kWhole));
    // (A handful a pair at most.)
    const auto look = [&](std::span<const PackInBetween> pair, bool backwards) {
        const std::size_t n = pair.size();
        for (std::size_t i = 0; i < n; ++i) {
            const PackInBetween& b = pair[backwards ? n - 1 - i : i];
            if (!all && (b.at & 1) != 0) {
                continue;
            }
            out.any = true;
            const std::uint32_t at = backwards ? PackInBetween::kWhole - b.at : b.at;
            if (at > now) {
                out.coming = b.slot;
                return;
            }
            out.at = at;
            out.slot = b.slot;
        }
    };
    if (const auto forward = pack.inBetweens(from, to); !forward.empty()) {
        look(forward, false);
    } else {
        look(pack.inBetweens(to, from), true);
    }
    return out;
}

struct PlayerLayer;
struct Sprite;
class SpriteCache;

/// A player's or NPC's layers (playerLayers) as they're drawn in between two key frames: a sprite
/// a layer (null: nothing drawn of it), or nullopt: the key frames, the moment being one's, or a
/// layer that's drawn having no in-between of its own just then, or one not decoded yet.
/// `materials`: layerMaterials'. `withoutShadow`: as SpriteCache::between's.
std::optional<std::vector<const Sprite*>> inBetweenLayers(SpriteCache& sprites, std::span<const PlayerLayer> layers,
                                                          std::span<const std::array<std::array<std::uint8_t, 3>, 7>> materials,
                                                          bool withoutShadow = false);

} // namespace noxsdl

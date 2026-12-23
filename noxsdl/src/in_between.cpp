// A player's or NPC's layers between two key frames (in_between.hpp).
#include "in_between.hpp"

#include "player_art.hpp"
#include "sprite_cache.hpp"

namespace noxsdl {

std::optional<std::vector<const Sprite*>> inBetweenLayers(SpriteCache& sprites, std::span<const PlayerLayer> layers,
                                                          std::span<const SpriteCache::Materials> materials,
                                                          bool withoutShadow)
{
    if (!sprites.hasInBetweens() || layers.empty()) {
        return std::nullopt;
    }
    // First what the pack has for each layer now: all of those that change must be at the same moment.
    std::uint32_t at = 0;
    bool together = true;
    std::vector<InBetween> shown(layers.size());
    std::vector<std::size_t> without; // layers whose two images the pack has nothing between
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const PlayerLayer& layer = layers[i];
        if (!layer.next || layer.phase <= 0) {
            return std::nullopt; // (a frame held: every layer has the body's timing)
        }
        const std::int32_t from = sprites.indexOf(layer.image);
        const std::int32_t to = sprites.indexOf(*layer.next);
        if (from == to) {
            without.push_back(i);
            continue;
        }
        shown[i] = sprites.inBetween(from, to, layer.phase);
        if (withoutShadow && !(sprites.canGoBetween(shown[i].slot, from, to) && sprites.canGoBetween(shown[i].coming, from, to))) {
            return std::nullopt;
        }
        sprites.askInBetween(shown[i].coming, &materials[i], withoutShadow);
        if (!shown[i].any) {
            without.push_back(i);
        } else if (shown[i].at == 0 || (at != 0 && shown[i].at != at)) {
            together = false;
        } else {
            at = shown[i].at;
        }
    }
    if (at == 0 || !together) {
        return std::nullopt; // (none of them has any just now, or not all at once)
    }
    std::vector<const Sprite*> out(layers.size(), nullptr);
    // A layer without: fine when it's the same image all along (that one stays), or draws nothing at
    // either end; else it would stand still while the rest move.
    for (const std::size_t i : without) {
        const std::int32_t image = sprites.indexOf(layers[i].image);
        const Sprite* key = sprites.tinted(withoutShadow ? sprites.withoutShadow(image, true) : image, materials[i]);
        if (sprites.indexOf(layers[i].image) == sprites.indexOf(*layers[i].next)) {
            out[i] = key;
        } else if (key || sprites.tinted(*layers[i].next, materials[i])) {
            return std::nullopt;
        }
    }
    // Every image in, or the key frames (all of them asked for, so they come together).
    bool in = true;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        if (shown[i].any && shown[i].slot != nox::video::kNoImage) {
            out[i] = sprites.inBetweenSprite(shown[i].slot, &materials[i], withoutShadow);
            in = in && out[i];
        }
    }
    if (!in) {
        return std::nullopt;
    }
    return out;
}

} // namespace noxsdl

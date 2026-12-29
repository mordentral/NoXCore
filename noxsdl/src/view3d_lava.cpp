// The 3D view's lava, with the model pack: the lava floor's picture in the pack is drawn flowing over the floor
// (view3d_lava.frag.hlsl), as far as a mask goes that's made of the map's own tiles and edges, so its border with the
// ground is where the floor has it. And what shines by itself in the picture (lava, flames, an obelisk's panes) gets
// the 2D view's halo (bloom.hpp), as far as the setting has one.
//
//   planLava     once a map: the tiles with lava, and each kind's share of it
//   placeLava    each frame, with the floor's picture: those near drawn into the mask
//   coverLava    ... and what lies on the floor there cut out of it again (finishLava)
//   addLava      the floor's triangles once more, as lava
//   addHalo      after the picture is drawn
#include "view3d.hpp"

#include "bloom.hpp"
#include "map_view.hpp"
#include "render_target.hpp"
#include "sprite_cache.hpp"
#include "view3d_gpu.hpp"
#include "view3d_store.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace noxsdl {

namespace {

constexpr float kDrawDistance = far3d::kNearby;
constexpr int kTile = 46; // (a floor tile's side: its picture's pixels, a unit each)

/// Only the alpha changes: what's drawn added to it.
SDL_BlendMode addedAlpha()
{
    static const SDL_BlendMode mode = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
                                                                 SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
    return mode;
}

/// ... less what's drawn over it.
SDL_BlendMode cutAlpha()
{
    static const SDL_BlendMode mode = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ZERO,
                                                                 SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
    return mode;
}

} // namespace

void View3D::releaseLava()
{
    for (SDL_Texture** t : {&lavaShares_, &lavaMask_}) {
        if (*t) {
            SDL_DestroyTexture(*t);
            *t = nullptr;
        }
    }
    lavaTiles_.clear();
    lavaCovers_.clear();
    lavaUp_ = false;
}

void View3D::planLava(const Frame& f)
{
    const auto& lava = assets_->lava();
    const auto& floors = f.view.things_.floors;
    std::vector<bool> molten(floors.size());
    bool any = false;
    for (std::size_t i = 0; lava.texture != AssetPack::kNone && i < floors.size(); ++i) {
        molten[i] = std::ranges::find(lava.floors, floors[i].name) != lava.floors.end();
        any = any || molten[i];
    }
    if (!any) {
        molten.clear();
    }
    planShares(f, molten, lavaTiles_, lavaShares_);
}

// The tiles with one of these kinds of floor in them (`molten`, by floor; empty: none), and each one's share of it.
void View3D::planShares(const Frame& f, const std::vector<bool>& molten, std::vector<LavaTile>& tiles, SDL_Texture*& shares)
{
    tiles.clear();
    if (std::ranges::find(molten, true) == molten.end()) {
        return;
    }
    const auto isLava = [&](std::uint8_t floor) { return floor < molten.size() && molten[floor]; };
    std::vector<std::uint8_t> pixels; // the shares' picture
    constexpr int side = kLavaCells * kLavaCell;
    std::map<std::string, std::uint32_t> cellOfKey; // (a tile's own name for what it's put together from)
    std::map<std::vector<std::uint8_t>, std::uint32_t> cellOf;
    std::vector<float> share(static_cast<std::size_t>(kTile) * kTile);
    std::vector<std::uint8_t> inside(share.size()), bytes(share.size());
    for (const auto& t : f.view.tiles_) {
        const bool own = isLava(t.floor);
        if (!own && std::ranges::none_of(t.edges, [&](const auto& e) { return isLava(e.floor); })) {
            continue;
        }
        const std::string key = t.edges.empty() ? std::string() : t.key;
        auto known = cellOfKey.find(key);
        if (known == cellOfKey.end()) {
            f.view.resolveTile(t, f.sprites);
            const auto* base = t.baseIndex >= 0 ? f.sprites.decoded(t.baseIndex) : nullptr;
            const bool whole = base && base->width == kTile && base->height == kTile;
            for (std::size_t i = 0; i < share.size(); ++i) {
                inside[i] = whole && base->rgba[i * 4 + 3] != 0 ? 1 : 0;
                share[i] = own ? 1.0f : 0.0f;
            }
            // As the tile's colours are put together (MapView::hdTile): each edge takes its own part, and its floor's.
            for (std::size_t e = 0; e < t.edges.size() && e < t.edgeIndexes.size(); ++e) {
                const auto* mask = t.edgeIndexes[e][1] >= 0 ? f.sprites.decoded(t.edgeIndexes[e][1]) : nullptr;
                if (!mask || mask->edgeMask.size() != share.size()) {
                    continue;
                }
                const auto weights = f.view.edgeWeights_->get(mask->edgeMask, kTile, 1, inside);
                const bool blends = isLava(t.edges[e].floor);
                for (std::size_t i = 0; i < share.size(); ++i) {
                    share[i] = share[i] * std::max(0.0f, 1 - weights->own[i] - weights->floor[i]) + (blends ? weights->floor[i] : 0.0f);
                }
            }
            for (std::size_t i = 0; i < share.size(); ++i) {
                bytes[i] = inside[i] ? static_cast<std::uint8_t>(std::lround(std::clamp(share[i], 0.0f, 1.0f) * 255)) : std::uint8_t{0};
            }
            std::uint32_t cell = AssetPack::kNone;
            if (std::ranges::any_of(bytes, [](std::uint8_t b) { return b != 0; })) {
                const auto [it, fresh] = cellOf.emplace(bytes, static_cast<std::uint32_t>(cellOf.size()));
                cell = it->second;
                if (cell >= static_cast<std::uint32_t>(kLavaCells * kLavaCells)) {
                    cell = AssetPack::kNone; // (more kinds of border than any map has: that one stays the floor's still picture)
                } else if (fresh) {
                    pixels.resize(static_cast<std::size_t>(side) * side * 4, 0);
                    const std::size_t left = (cell % kLavaCells) * kLavaCell + 1, top = (cell / kLavaCells) * kLavaCell + 1;
                    for (std::size_t y = 0; y < kTile; ++y) {
                        for (std::size_t x = 0; x < kTile; ++x) {
                            std::fill_n(&pixels[((top + y) * side + left + x) * 4], 4, bytes[y * kTile + x]);
                        }
                    }
                }
            }
            known = cellOfKey.emplace(key, cell).first;
        }
        if (known->second != AssetPack::kNone) {
            tiles.push_back({t.x, t.y, known->second});
        }
    }
    if (tiles.empty()) {
        return;
    }
    std::ranges::sort(tiles, {}, &LavaTile::y);
    if (!shares) {
        shares = SDL_CreateTexture(f.renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, side, side);
    }
    if (!shares || !SDL_UpdateTexture(shares, nullptr, pixels.data(), side * 4)) {
        SDL_Log("view3d: no lava, no water: %s", SDL_GetError());
        tiles.clear();
        return;
    }
    SDL_SetTextureScaleMode(shares, SDL_SCALEMODE_NEAREST);
}

void View3D::placeLava(const Frame& f)
{
    lavaUp_ = false;
    lavaCovers_.clear();
    if (!modelsUp() || lavaTiles_.empty()) {
        return;
    }
    constexpr float kSide = 2 * kFloorRadius;
    lavaVerts_.clear();
    const float x0 = floorLeft_, y0 = floorTop_;
    const SDL_FColor white{1, 1, 1, 1};
    constexpr float kAtlas = static_cast<float>(kLavaCells * kLavaCell);
    for (auto t = std::ranges::lower_bound(lavaTiles_, y0 - kTile, {}, &LavaTile::y); t != lavaTiles_.end() && t->y < y0 + kSide; ++t) {
        if (t->x < x0 - kTile || t->x >= x0 + kSide) {
            continue;
        }
        const float left = t->x - x0, top = t->y - y0;
        const float u = static_cast<float>(t->cell % kLavaCells * kLavaCell + 1) / kAtlas, v = static_cast<float>(t->cell / kLavaCells * kLavaCell + 1) / kAtlas;
        const SDL_Vertex corner[4] = {{{left, top}, white, {u, v}},
                                      {{left + kTile, top}, white, {u + kTile / kAtlas, v}},
                                      {{left + kTile, top + kTile}, white, {u + kTile / kAtlas, v + kTile / kAtlas}},
                                      {{left, top + kTile}, white, {u, v + kTile / kAtlas}}};
        for (const int i : {0, 1, 2, 0, 2, 3}) {
            lavaVerts_.push_back(corner[i]);
        }
        const float mx = t->x + kTile / 2.0f, my = t->y + kTile / 2.0f;
        if (std::hypot(mx - eyeX_, my - eyeY_) < kDrawDistance + kTile && toCam(mx, my, 0).depth > -kTile) {
            store_->wantLight(mx, my, kTile / 2.0f);
        }
    }
    if (lavaVerts_.empty()) {
        return;
    }
    if (!lavaMask_) {
        lavaMask_ = SDL_CreateTexture(f.renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, static_cast<int>(kSide), static_cast<int>(kSide));
        if (!lavaMask_) {
            SDL_Log("view3d: no lava: %s", SDL_GetError());
            lavaTiles_.clear();
            return;
        }
    }
    lavaUp_ = true;
}

void View3D::shareLava(const Frame& f, float x, float y, float side, float texels)
{
    if (lavaTiles_.empty()) {
        return;
    }
    lavaVerts_.clear();
    layShares(lavaTiles_, x, y, side, side, texels);
    if (!lavaVerts_.empty()) {
        cutShares(f, lavaShares_);
    }
}

void View3D::cutShares(const Frame& f, SDL_Texture* shares)
{
    SDL_SetTextureBlendMode(shares, cutAlpha());
    SDL_RenderGeometry(f.renderer, shares, lavaVerts_.data(), static_cast<int>(lavaVerts_.size()), nullptr, 0);
}

// Those tiles in a part of the map, as triangles (lavaVerts_).
void View3D::layShares(const std::vector<LavaTile>& tiles, float x, float y, float wideOf, float highOf, float texels)
{
    constexpr float kAtlas = static_cast<float>(kLavaCells * kLavaCell);
    const SDL_FColor white{1, 1, 1, 1};
    for (auto t = std::ranges::lower_bound(tiles, y - kTile, {}, &LavaTile::y); t != tiles.end() && t->y < y + highOf; ++t) {
        if (t->x < x - kTile || t->x >= x + wideOf) {
            continue;
        }
        const float left = (t->x - x) * texels, top = (t->y - y) * texels, wide = kTile * texels;
        const float u = static_cast<float>(t->cell % kLavaCells * kLavaCell + 1) / kAtlas, v = static_cast<float>(t->cell / kLavaCells * kLavaCell + 1) / kAtlas;
        const SDL_Vertex corner[4] = {{{left, top}, white, {u, v}},
                                      {{left + wide, top}, white, {u + kTile / kAtlas, v}},
                                      {{left + wide, top + wide}, white, {u + kTile / kAtlas, v + kTile / kAtlas}},
                                      {{left, top + wide}, white, {u, v + kTile / kAtlas}}};
        for (const int i : {0, 1, 2, 0, 2, 3}) {
            lavaVerts_.push_back(corner[i]);
        }
    }
}

void View3D::coverLava(const Sprite& s, const SDL_FRect& on, std::uint8_t alpha)
{
    if (lavaUp_) {
        lavaCovers_.push_back({&s, on, alpha});
    }
}

void View3D::finishLava(const Frame& f)
{
    if (!lavaUp_) {
        return;
    }
    SDL_SetRenderTarget(f.renderer, lavaMask_);
    SDL_SetRenderDrawColor(f.renderer, 0, 0, 0, 0);
    SDL_RenderClear(f.renderer);
    SDL_SetTextureBlendMode(lavaShares_, addedAlpha());
    SDL_RenderGeometry(f.renderer, lavaShares_, lavaVerts_.data(), static_cast<int>(lavaVerts_.size()), nullptr, 0);
    for (const LavaCover& c : lavaCovers_) {
        const Sprite& s = *c.sprite;
        if (!s.texture || !s.ready()) {
            continue;
        }
        const SDL_FRect src{0, 0, s.imageWidth(), s.rect.h}; // (in its own pixels: drawSprite)
        const SDL_FRect dst{c.on.x + s.offsetX - floorLeft_, c.on.y + s.offsetY - floorTop_, c.on.w, c.on.h};
        const BlendAs cut(s.texture, cutAlpha());
        SDL_SetTextureAlphaMod(s.texture, c.alpha);
        drawSprite(f.renderer, s, &src, dst);
        SDL_SetTextureAlphaMod(s.texture, 255);
    }
    lavaCovers_.clear();
}

void View3D::addLava(const Batch& floor)
{
    if (!lavaUp_ || !depth_) {
        return;
    }
    DepthPass::Lava lava;
    // (The floor's picture is finer the closer the view, and then holds less of the map than the mask.)
    const float side = static_cast<float>(floorTextureSize_) / floorTexelsPerUnit_;
    if (!store_->lava(lava, floorLeft_, floorTop_, side, 2 * kFloorRadius)) {
        return; // (its picture isn't in yet: the floor's still one)
    }
    depth_->setLava(lava);
    Batch batch = floor;
    batch.texture = lavaMask_;
    batch.kind = DepthPass::Kind::Lava;
    items_.push_back({0, false, static_cast<int>(batches_.size())});
    batches_.push_back(batch);
}

void View3D::addHalo(const Frame& f)
{
    SDL_Texture* glow = modelsUp() && f.bloom && !sideEye_ ? depth_->glow() : nullptr;
    if (!glow || !f.bloom->begin(f.renderer, viewW_, viewH_)) {
        return;
    }
    // Four times, a pixel to each side: every pixel of the picture counts in one of a quarter its size.
    const BlendAs light(glow, added());
    SDL_SetTextureScaleMode(glow, SDL_SCALEMODE_LINEAR);
    SDL_SetTextureColorMod(glow, 64, 64, 64);
    for (const auto& [dx, dy] : {std::pair{-1.0f, -1.0f}, std::pair{1.0f, -1.0f}, std::pair{-1.0f, 1.0f}, std::pair{1.0f, 1.0f}}) {
        const SDL_FRect on{dx, dy, static_cast<float>(viewW_), static_cast<float>(viewH_)};
        SDL_RenderTexture(f.renderer, glow, nullptr, &on);
    }
    SDL_SetTextureColorMod(glow, 255, 255, 255);
    if (flat() && f.over) {
        f.over(true);
    }
    f.bloom->end(f.renderer);
}

} // namespace noxsdl

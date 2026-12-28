// The outlines creatures and tall things throw (shadow_outlines.hpp): what's in each mask, and where.
#include "shadow_outlines.hpp"

#include "light_occluders.hpp"
#include "light_receivers.hpp"
#include "seen_facing.hpp"
#include "sprite_cache.hpp"

#include "noxcore/things/object_class.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

namespace {

namespace oc = nox::things::ObjectClass;

/// Empty pixels round each mask: further than the shader looks past its edge (fx_light_shadow's blur).
constexpr int kMargin = 6;
/// The least a thing's picture is as tall as its circle is wide to throw its outline: between the trees,
/// poles and stalagmites and the barrels, rocks and tables, whose wedge is as good.
constexpr float kTall = 2.9f;
/// The biggest a mask gets, for a script mode's giants.
constexpr float kFurthest = 300;

} // namespace

bool throwsOutline(const TypeArt& art, SpriteCache& sprites)
{
    if (castsSlightly(art, sprites)) {
        return true;
    }
    if (art.outlined) {
        return *art.outlined;
    }
    if (!castsShadow(art, sprites)) {
        art.outlined = false;
    } else if (art.classes & (oc::Monster | oc::Player)) {
        art.outlined = true;
    } else {
        art.outlined = false;
        if (!art.shadow && standsNarrow(art, sprites)) {
            art.outlined = true;
        } else if (!art.extentBox && !art.shadow && art.still) {
            sprites.lookAt(sprites.indexOf(*art.still), [&](const nox::video::DecodedImage& picture) {
                art.outlined = static_cast<float>(picture.height) >= kTall * 2 * art.extentRadius;
            });
        }
    }
    return *art.outlined;
}

void ShadowOutlines::begin(SpriteCache& sprites)
{
    sprites_ = &sprites;
    subjects_.clear();
    placed_.clear();
    pieces_.clear();
    masks_.clear();
    shelfX_ = shelfY_ = shelfHeight_ = 0;
}

std::int32_t ShadowOutlines::live(std::uint16_t netCode, float lift, float strength, bool lies)
{
    const auto it = looks_.find(netCode);
    if (it == looks_.end()) {
        return -1;
    }
    subjects_.push_back({&it->second, -1, it->second.art, lift, strength, lies});
    return static_cast<std::int32_t>(subjects_.size()) - 1;
}

float ShadowOutlines::scale(std::int32_t outline) const
{
    const Look* look = outline >= 0 ? subjects_[static_cast<std::size_t>(outline)].look : nullptr;
    return look ? look->scale : 1;
}

std::int32_t ShadowOutlines::placed(const TypeArt& art, std::int32_t image, float strength)
{
    if (image < 0) {
        return -1;
    }
    const auto [it, fresh] = placed_.try_emplace({&art, image}, static_cast<std::int32_t>(subjects_.size()));
    if (fresh) {
        subjects_.push_back({nullptr, image, &art, 0, strength});
    }
    return it->second;
}

void ShadowOutlines::addPiece(const Subject& subject, std::int32_t image, bool tinted)
{
    const Sprite* s = sprites_->original(image, tinted);
    if (!s || !(s->width > 0 && s->height > 0)) {
        return;
    }
    // Where it's drawn from the ground point under it (liveSprites, MapView::drawScene).
    const float scale = subject.look ? subject.look->scale : 1;
    const float x = s->offsetX - subject.art->halfWidth;
    const float y = s->offsetY - subject.art->halfHeight - subject.art->z;
    pieces_.push_back({s, {x * scale, y * scale - subject.lift, s->width * scale, s->height * scale}, sprites_->lowest(image) / s->height, image});
}

std::optional<SDL_Point> ShadowOutlines::room(int w, int h)
{
    if (w > kWidth) {
        return std::nullopt;
    }
    if (shelfX_ + w > kWidth) {
        shelfY_ += shelfHeight_;
        shelfX_ = shelfHeight_ = 0;
    }
    if (shelfY_ + h > kHeight) {
        return std::nullopt;
    }
    const SDL_Point at{shelfX_, shelfY_};
    shelfX_ += w;
    shelfHeight_ = std::max(shelfHeight_, h);
    return at;
}

bool ShadowOutlines::place(Mask& m, float left, float right, float below, float top)
{
    m.place.w = static_cast<int>(left + right) + 2 * kMargin;
    m.place.h = static_cast<int>(top + below) + 2 * kMargin;
    const auto at = room(m.place.w, m.place.h);
    if (!at) {
        return false;
    }
    m.place.x = at->x;
    m.place.y = at->y;
    m.feet = {static_cast<float>(at->x + kMargin) + left, static_cast<float>(at->y + kMargin) + top};
    return true;
}

std::int32_t ShadowOutlines::roomierMaskOf(Subject& subject, std::uint8_t direction, float left, float right, float below, float top)
{
    std::int32_t& mask = subject.masks[direction];
    Mask m = masks_[static_cast<std::size_t>(mask)];
    const float hasLeft = m.feet.x - static_cast<float>(m.place.x + kMargin);
    const float hasTop = m.feet.y - static_cast<float>(m.place.y + kMargin);
    const float hasRight = static_cast<float>(m.place.w - 2 * kMargin) - hasLeft;
    const float hasBelow = static_cast<float>(m.place.h - 2 * kMargin) - hasTop;
    if (left <= hasLeft && right <= hasRight && below <= hasBelow && top <= hasTop) {
        return mask;
    }
    // (Drawn a second time: a light has the first one's place already.)
    if (!place(m, std::max(left, hasLeft), std::max(right, hasRight), std::max(below, hasBelow), std::max(top, hasTop))) {
        return kNone;
    }
    masks_.push_back(m);
    return mask = static_cast<std::int32_t>(masks_.size()) - 1;
}

std::int32_t ShadowOutlines::maskOf(Subject& subject, std::uint8_t direction)
{
    std::int32_t& mask = subject.masks[direction < subject.masks.size() ? direction : 7];
    if (mask != kNone) {
        return mask;
    }
    mask = kEmpty;
    Mask m;
    m.first = pieces_.size();
    if (!subject.look) {
        addPiece(subject, subject.image, false);
    } else {
        Pose pose = subject.look->pose;
        pose.direction = direction;
        if (subject.look->body) {
            for (const PlayerLayer& layer : playerLayers(*subject.look->body, pose, subject.look->worn)) {
                addPiece(subject, sprites_->indexOf(layer.image), true);
            }
        } else if (const auto* image = pickImage(*subject.art, pose)) {
            addPiece(subject, sprites_->indexOf(*image), subject.art->drawFn == DrawFn::Maiden);
        }
    }
    m.count = pieces_.size() - m.first;
    if (m.count == 0) {
        return mask;
    }
    float left = kFurthest, top = kFurthest, right = -kFurthest, bottom = -kFurthest;
    m.low = -kFurthest;
    for (std::size_t i = m.first; i < pieces_.size(); ++i) {
        const SDL_FRect& at = pieces_[i].at;
        left = std::min(left, at.x);
        top = std::min(top, at.y);
        right = std::max(right, at.x + at.w);
        bottom = std::max(bottom, at.y + at.h);
        m.low = std::max(m.low, at.y + pieces_[i].low * at.h);
    }
    left = std::floor(std::max(left, -kFurthest));
    top = std::floor(std::max(top, -kFurthest));
    right = std::ceil(std::min(right, kFurthest));
    // (What's below the feet is nearer the eye, not under the floor, unless it's sunk into it.)
    bottom = std::ceil(std::min(bottom, subject.lift < 0 ? 0.0f : kFurthest));
    if (!(right > left && bottom > top)) {
        return mask;
    }
    m.left = -left;
    m.right = right;
    m.below = bottom;
    m.top = -top;
    if (!place(m, m.left, m.right, m.below, m.top)) {
        return mask;
    }
    masks_.push_back(m);
    return mask = static_cast<std::int32_t>(masks_.size()) - 1;
}

bool ShadowOutlines::creature(std::int32_t outline) const
{
    const Subject& s = subjects_[static_cast<std::size_t>(outline)];
    return (s.art->classes & (oc::Monster | oc::Player)) != 0;
}

std::optional<ShadowOutlines::Seen> ShadowOutlines::seenAlong(std::int32_t outline, float dx, float dy)
{
    if (outline < 0 || static_cast<std::size_t>(outline) >= subjects_.size()) {
        return std::nullopt;
    }
    Subject& subject = subjects_[static_cast<std::size_t>(outline)];
    // (Only creatures are drawn from 8 sides.)
    const bool turns = subject.look && (subject.art->classes & (oc::Monster | oc::Player));
    // (One that lies there is seen from above, the way it's drawn.)
    const SeenFacing facing = turns && !subject.lies ? seenFacing(subject.look->pose.direction, dx, dy)
                              : turns                ? SeenFacing{subject.look->pose.direction}
                                                     : SeenFacing{};
    const std::int32_t first = maskOf(subject, facing.direction);
    if (first < 0) {
        return std::nullopt;
    }
    const Mask a = masks_[static_cast<std::size_t>(first)];
    Seen seen{{a.feet, a.feet}, 0, subject.strength, a.left, a.right, a.below, a.top, a.low};
    // The next facing over the last part of the way to it, half of each where they meet.
    constexpr float kMixed = 0.2f;
    const float in = (facing.towards - (0.5f - kMixed)) / kMixed;
    const std::int32_t second = in > 0 ? maskOf(subject, facing.next) : kNone;
    if (second < 0) {
        return seen;
    }
    const Mask b = masks_[static_cast<std::size_t>(second)];
    const float left = std::max(a.left, b.left), right = std::max(a.right, b.right);
    const float below = std::max(a.below, b.below), top = std::max(a.top, b.top);
    const std::int32_t one = roomierMaskOf(subject, facing.direction, left, right, below, top);
    const std::int32_t other = roomierMaskOf(subject, facing.next, left, right, below, top);
    if (one >= 0 && other >= 0) {
        seen = {{masks_[static_cast<std::size_t>(one)].feet, masks_[static_cast<std::size_t>(other)].feet}, 0.5f * std::min(in, 1.0f), subject.strength,
                left, right, below, top, std::max(a.low, b.low)};
    }
    return seen;
}

float ShadowOutlines::Seen::toBase()
{
    constexpr float kUnder = 2; // (the edge of its foot nearer the eye)
    const float down = std::max(below - kUnder, 0.0f);
    for (SDL_FPoint& at : feet) {
        at.y += down;
    }
    below -= down;
    low -= down;
    top += down;
    return down;
}

bool ShadowOutlines::Put::operator==(const Put& o) const
{
    return image == o.image && sprite == o.sprite && texture == o.texture && SDL_RectsEqualFloat(&from, &o.from) && SDL_RectsEqualFloat(&at, &o.at) &&
           scale == o.scale && SDL_RectsEqual(&inside, &o.inside);
}

void ShadowOutlines::draw(SDL_Renderer* renderer, SDL_Texture* atlas, std::uint64_t made)
{
    if (masks_.empty() || !atlas) {
        return;
    }
    puts_.clear();
    bool ready = true;
    for (const Mask& m : masks_) {
        // (Cut off at its own edges, however much room it has.)
        const SDL_Rect inside{static_cast<int>(m.feet.x - m.left), static_cast<int>(m.feet.y - m.top), static_cast<int>(m.left + m.right),
                              static_cast<int>(m.top + m.below)};
        for (std::size_t i = m.first; i < m.first + m.count; ++i) {
            const Piece& p = pieces_[i];
            // (To the pixel, as a picture's own pixels are.)
            const SDL_FRect at{std::round(m.feet.x + p.at.x), std::round(m.feet.y + p.at.y), p.at.w, p.at.h};
            const SDL_FRect whole{0, 0, p.sprite->imageWidth(), p.sprite->rect.h};
            puts_.push_back({p.image, p.sprite, p.sprite->texture, p.sprite->source(&whole), at, p.sprite->scale, inside});
            ready = p.sprite->ready() && ready;
        }
    }
    // (Most frames show everyone as the last one did: the pictures step far slower than the screen.)
    if (drawnIn_ == made && puts_ == drawn_) {
        return;
    }
    drawnIn_ = ready ? made : 0; // (what isn't up yet is drawn once it is)
    drawn_.swap(puts_);
    SDL_Texture* previous = SDL_GetRenderTarget(renderer);
    SDL_SetRenderTarget(renderer, atlas);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
    SDL_RenderClear(renderer);
    for (const Put& p : drawn_) {
        SDL_SetRenderClipRect(renderer, &p.inside);
        const SDL_FRect whole{0, 0, p.sprite->imageWidth(), p.sprite->rect.h};
        SDL_SetTextureAlphaMod(p.texture, 255);
        drawSprite(renderer, *p.sprite, &whole, p.at);
    }
    SDL_SetRenderClipRect(renderer, nullptr);
    SDL_SetRenderTarget(renderer, previous);
}

} // namespace noxsdl

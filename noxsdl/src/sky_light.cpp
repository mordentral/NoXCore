// A light from the sky and its shadows (sky_light.hpp).
#include "sky_light.hpp"

#include "lighting.hpp"
#include "render_target.hpp"
#include "shadow_outlines.hpp"
#include "sun.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

namespace {

constexpr int kRound = 12; // a circle's corners
/// The shadows' texture is half the view's size; its edges are softened over about this many of its pixels.
constexpr int kDivisor = 2;
constexpr float kSoft = 0.6f;

/// The corners of a circle 1 across its middle to each side.
const std::array<SDL_FPoint, kRound>& unitCircle()
{
    static const std::array<SDL_FPoint, kRound> corners = [] {
        std::array<SDL_FPoint, kRound> out{};
        for (std::size_t i = 0; i < out.size(); ++i) {
            const float turn = static_cast<float>(i) * 2 * SDL_PI_F / kRound;
            out[i] = {std::cos(turn), std::sin(turn)};
        }
        return out;
    }();
    return corners;
}

} // namespace

void SkyLight::release()
{
    for (SDL_Texture** t : {&shadows_, &spare_}) {
        if (*t) {
            SDL_DestroyTexture(*t);
            *t = nullptr;
        }
    }
}

void SkyLight::clear()
{
    solid_.clear();
    solidIndices_.clear();
    masks_.clear();
    maskIndices_.clear();
}

// A convex face of a shadow.
void SkyLight::face(std::initializer_list<SDL_FPoint> corners)
{
    const int first = static_cast<int>(solid_.size());
    for (const SDL_FPoint& p : corners) {
        solid_.push_back({p, {0, 0, 0, 1}, {0, 0}});
    }
    for (int i = 2; i < static_cast<int>(corners.size()); ++i) {
        solidIndices_.insert(solidIndices_.end(), {first, first + i - 1, first + i});
    }
}

bool SkyLight::outline(const lightshadow::Caster& c, const Source& source, float strength, ShadowOutlines* outlines)
{
    auto seen = outlines && c.outline >= 0 ? outlines->seenAlong(c.outline, source.dirX, source.dirY) : std::nullopt;
    if (!seen) {
        return false;
    }
    // Its picture laid down from its feet: across it as it is, up it along the light's way. (Or as it lies.)
    const float dx = source.dirX * source.stretch;
    const float dy = source.dirY * source.stretch;
    const float footY = c.y + (c.based ? seen->toBase() : 0.0f);
    for (std::size_t i = 0; i < 2; ++i) {
        const float part = strength * seen->strength * (i == 0 ? 1 - seen->blend : seen->blend);
        if (!(part > 0.01f)) {
            continue;
        }
        const int first = static_cast<int>(masks_.size());
        const auto at = [&](float u, float h) {
            return c.lies > 0 ? SDL_FPoint{c.x + u + source.dirX * c.lies, c.y - h + source.dirY * c.lies}
                          : SDL_FPoint{c.x - source.dirY * u + dx * h, footY + source.dirX * u + dy * h};
        };
        for (const auto& [u, h] : {std::pair{-seen->left, seen->top}, {seen->right, seen->top}, {seen->right, -seen->below}, {-seen->left, -seen->below}}) {
            masks_.push_back({at(u, h),
                              {0, 0, 0, part},
                              {(seen->feet[i].x + u) / ShadowOutlines::kWidth, (seen->feet[i].y - h) / ShadowOutlines::kHeight}});
        }
        maskIndices_.insert(maskIndices_.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
    }
    return true;
}

void SkyLight::gatherFeet(std::span<const lightshadow::Caster> casters, float dark, const std::array<float, 4>& view, const LightMap& light,
                          ShadowOutlines* outlines)
{
    // Rings round each thing's foot, less and less dark: how far out from its edge, and how much of `dark`.
    struct Ring {
        float out, part;
    };
    static constexpr std::array<Ring, 4> kRings{{{-6, 1}, {-1, 0.75f}, {3, 0.25f}, {8, 0}}};
    constexpr float kHigh = 48; // as far off the floor, none
    constexpr float kWide = 10; // a post's foot this wide has the rings as they are
    constexpr float kLeast = 0.4f; // of the way from a thing's middle to its edge: no ring is further in
    clear();
    for (const lightshadow::Caster& c : casters) {
        if (c.foot < 0) {
            continue;
        }
        const float reach = c.radius + kRings.back().out * 1.5f; // (a box's corner is further out than its sides)
        if (!(c.radius > 0) || c.x + reach < view[0] || c.y + reach < view[1] || c.x - reach > view[2] || c.y - reach > view[3]) {
            continue;
        }
        const LightMap::FootShade shade = light.footShade(c);
        if (shade.sun > 0) {
            outline(c, Sun::way(), shade.sun, outlines);
        }
        const float under = dark * (1 - std::abs(c.lift) / kHigh) * shade.round;
        if (!(under > 0)) {
            continue;
        }
        // (A sign's round its post alone, and no further out from it than it's wide.)
        const bool box = c.box && !(c.foot > 0);
        const float radius = c.foot > 0 ? c.foot : c.radius;
        const float spread = c.foot > 0 ? std::min(c.foot / kWide, 1.0f) : 1.0f;
        const float footX = c.x + c.footX;
        float footY = c.y + c.footY;
        if (c.based && outlines) {
            if (auto seen = outlines->seenAlong(c.outline, 0, 1)) {
                footY += seen->toBase();
            }
        }
        const int first = static_cast<int>(solid_.size());
        const auto put = [&](float x, float y, float part) { solid_.push_back({{footX + x, footY + y}, {0, 0, 0, under * part}, {0, 0}}); };
        put(0, 0, 1);
        const int around = box ? 4 : kRound;
        for (const Ring& ring : kRings) {
            for (int i = 0; i < around; ++i) {
                if (!box) {
                    const SDL_FPoint& way = unitCircle()[static_cast<std::size_t>(i)];
                    const float r = std::max(radius + ring.out * spread, radius * kLeast);
                    put(way.x * r, way.y * r, ring.part);
                    continue;
                }
                // Its corner, moved out along both the sides that meet there.
                const auto corner = [&](int k) { return SDL_FPoint{c.corners[static_cast<std::size_t>(k % 4 * 2)], c.corners[static_cast<std::size_t>(k % 4 * 2 + 1)]}; };
                const SDL_FPoint at = corner(i);
                SDL_FPoint moved = at;
                for (const SDL_FPoint& from : {corner(i + 1), corner(i + 3)}) {
                    const float side = std::max(std::hypot(at.x - from.x, at.y - from.y), 1.0f);
                    const float by = std::max(ring.out, (kLeast - 1) * side / 2) / side;
                    moved.x += (at.x - from.x) * by;
                    moved.y += (at.y - from.y) * by;
                }
                put(moved.x, moved.y, ring.part);
            }
        }
        for (int r = 0; r < static_cast<int>(kRings.size()); ++r) {
            for (int i = 0; i < around; ++i) {
                const int out = first + 1 + r * around + i;
                const int next = first + 1 + r * around + (i + 1) % around;
                if (r == 0) {
                    solidIndices_.insert(solidIndices_.end(), {first, out, next});
                } else {
                    solidIndices_.insert(solidIndices_.end(), {out - around, out, next, out - around, next, next - around});
                }
            }
        }
    }
}

void SkyLight::gather(const Source& source, std::span<const lightshadow::Segment> walls, std::span<const lightshadow::Caster> casters,
                      ShadowOutlines* outlines)
{
    source_ = source;
    walls_ = walls;
    lightshadow::index(wallCells_, walls);
    clear();
    const float dx = source.dirX * source.stretch;
    const float dy = source.dirY * source.stretch;
    for (const lightshadow::Segment& s : walls) {
        const float x = dx * lightshadow::kWallHeight;
        const float y = dy * lightshadow::kWallHeight;
        face({{s.x0, s.y0}, {s.x1, s.y1}, {s.x1 + x, s.y1 + y}, {s.x0 + x, s.y0 + y}});
    }
    for (const lightshadow::Caster& c : casters) {
        const float top = c.endless ? kHighest : std::min(c.top, kHighest);
        if (!(top > 0) || !(c.radius > 0)) {
            continue;
        }
        if (outline(c, source, 1, outlines)) {
            continue;
        }
        if (c.slight) {
            continue;
        }
        // Its foot pushed along: each side's band, then the foot itself and its top's place.
        std::array<SDL_FPoint, kRound> foot{};
        const std::size_t corners = c.box ? 4 : kRound;
        for (std::size_t i = 0; i < corners; ++i) {
            foot[i] = c.box ? SDL_FPoint{c.x + c.corners[i * 2], c.y + c.corners[i * 2 + 1]}
                            : SDL_FPoint{c.x + unitCircle()[i].x * c.radius, c.y + unitCircle()[i].y * c.radius};
        }
        const float x = dx * top;
        const float y = dy * top;
        for (std::size_t i = 0; i < corners; ++i) {
            const SDL_FPoint a = foot[i];
            const SDL_FPoint b = foot[(i + 1) % corners];
            face({a, b, {b.x + x, b.y + y}, {a.x + x, a.y + y}});
            face({{c.x, c.y}, a, b});
            face({{c.x + x, c.y + y}, {a.x + x, a.y + y}, {b.x + x, b.y + y}});
        }
    }
}

SDL_Texture* SkyLight::draw(SDL_Renderer* renderer, const Camera& camera, SDL_Texture* atlas, SDL_GPURenderState* blur)
{
    const int w = camera.viewWidth / kDivisor;
    const int h = camera.viewHeight / kDivisor;
    if (!renderTarget(renderer, shadows_, w, h, false) || !renderTarget(renderer, spare_, w, h, false)) {
        return nullptr;
    }
    const float scaleX = static_cast<float>(w) / static_cast<float>(camera.viewWidth) * camera.zoom;
    const float scaleY = static_cast<float>(h) / static_cast<float>(camera.viewHeight) * camera.zoom;
    const auto place = [&](const std::vector<SDL_Vertex>& from) {
        onScreen_ = from;
        for (SDL_Vertex& v : onScreen_) {
            v.position = {(v.position.x - camera.left()) * scaleX, (v.position.y - camera.top()) * scaleY};
        }
    };
    SDL_Texture* previous = SDL_GetRenderTarget(renderer);
    SDL_SetRenderTarget(renderer, shadows_);
    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
    SDL_RenderClear(renderer);
    SDL_BlendMode was = SDL_BLENDMODE_BLEND;
    SDL_GetRenderDrawBlendMode(renderer, &was);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    if (!solidIndices_.empty()) {
        place(solid_);
        SDL_RenderGeometry(renderer, nullptr, onScreen_.data(), static_cast<int>(onScreen_.size()), solidIndices_.data(), static_cast<int>(solidIndices_.size()));
    }
    if (atlas && !maskIndices_.empty()) {
        place(masks_);
        SDL_BlendMode atlasWas = SDL_BLENDMODE_BLEND;
        SDL_GetTextureBlendMode(atlas, &atlasWas);
        SDL_SetTextureBlendMode(atlas, SDL_BLENDMODE_BLEND);
        SDL_RenderGeometry(renderer, atlas, onScreen_.data(), static_cast<int>(onScreen_.size()), maskIndices_.data(), static_cast<int>(maskIndices_.size()));
        SDL_SetTextureBlendMode(atlas, atlasWas);
    }
    SDL_SetRenderDrawBlendMode(renderer, was);
    if (blur) {
        blurPass(renderer, blur, shadows_, spare_, kSoft / static_cast<float>(w), 0);
        blurPass(renderer, blur, spare_, shadows_, 0, kSoft / static_cast<float>(h));
    }
    SDL_SetRenderTarget(renderer, previous);
    return shadows_;
}

float SkyLight::share(float x, float y, float low, float high) const
{
    // Back along the light's way: a wall `t` units off hides what's below its top less t / stretch.
    const float furthest = std::max(lightshadow::kWallHeight - low, 0.0f) * source_.stretch;
    float hidden = -1; // up to this high
    wallCells_.around(x, y, furthest, [&](std::uint32_t i) {
        const lightshadow::Segment& s = walls_[i];
        const float ax = s.x0 - x;
        const float ay = s.y0 - y;
        const float ex = s.x1 - s.x0;
        const float ey = s.y1 - s.y0;
        const float cross = source_.dirY * ex - source_.dirX * ey;
        if (std::abs(cross) < 1e-4f) {
            return;
        }
        // (x, y) - dir t = the arm's start + e k
        const float t = (ax * ey - ay * ex) / cross;
        const float k = (ax * source_.dirY - ay * source_.dirX) / -cross;
        if (t > 0 && k >= 0 && k <= 1) {
            hidden = std::max(hidden, lightshadow::kWallHeight - t / source_.stretch);
        }
    });
    if (high > low) {
        return 1 - std::clamp((hidden - low) / (high - low), 0.0f, 1.0f);
    }
    return hidden > low ? 0.0f : 1.0f;
}

} // namespace noxsdl

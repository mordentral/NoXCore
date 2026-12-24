// A light from the sky and its shadows (sky_light.hpp).
#include "sky_light.hpp"

#include "render_target.hpp"
#include "shadow_outlines.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

namespace {

constexpr int kRound = 12; // a circle's corners
/// The shadows' texture is half the view's size; its edges are softened over about this many of its pixels.
constexpr int kDivisor = 2;
constexpr float kSoft = 0.6f;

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

float SkyLight::drawn(float part) const
{
    return darkest_ > 0 ? lightshadow::taken(part * source_.strength, source_.darkness) / darkest_ : 0.0f;
}

// A convex face of a shadow.
void SkyLight::face(std::initializer_list<SDL_FPoint> corners, float far)
{
    const int first = static_cast<int>(solid_.size());
    for (const SDL_FPoint& p : corners) {
        const bool last = static_cast<int>(solid_.size()) - first + 2 >= static_cast<int>(corners.size());
        solid_.push_back({p, {0, 0, 0, last ? drawn(far) : 1.0f}, {0, 0}});
    }
    for (int i = 2; i < static_cast<int>(corners.size()); ++i) {
        solidIndices_.insert(solidIndices_.end(), {first, first + i - 1, first + i});
    }
}

void SkyLight::foot(const lightshadow::Caster& c, float top)
{
    struct Part {
        float at, dark;
    };
    const float way = 0.55f * top * source_.stretch; // (about to the hips' place in it)
    const std::array<Part, 6> along{{{-c.radius * 1.1f, 0}, {-c.radius * 0.5f, 0.9f}, {0, 1}, {way * 0.4f, 0.8f}, {way * 0.7f, 0.45f}, {way, 0}}};
    static constexpr std::array<Part, 5> kAcross{{{-1.1f, 0}, {-0.6f, 0.85f}, {0, 1}, {0.6f, 0.85f}, {1.1f, 0}}};
    const int first = static_cast<int>(solid_.size());
    for (const Part& a : along) {
        for (const Part& b : kAcross) {
            const float side = b.at * c.radius;
            solid_.push_back({{c.x + source_.dirX * a.at - source_.dirY * side, c.y + source_.dirY * a.at + source_.dirX * side},
                              {0, 0, 0, drawn(source_.feet * a.dark * b.dark)},
                              {0, 0}});
        }
    }
    constexpr int kRow = static_cast<int>(kAcross.size());
    for (int i = 0; i + 1 < static_cast<int>(along.size()); ++i) {
        for (int k = 0; k + 1 < kRow; ++k) {
            const int at = first + i * kRow + k;
            solidIndices_.insert(solidIndices_.end(), {at, at + 1, at + kRow, at + 1, at + kRow + 1, at + kRow});
        }
    }
}

void SkyLight::gather(const Source& source, std::span<const lightshadow::Segment> walls, std::span<const lightshadow::Caster> casters,
                      ShadowOutlines* outlines)
{
    source_ = source;
    darkest_ = lightshadow::taken(source.strength, source.darkness);
    walls_ = walls;
    lightshadow::index(wallCells_, walls);
    solid_.clear();
    solidIndices_.clear();
    masks_.clear();
    maskIndices_.clear();
    const float dx = source.dirX * source.stretch;
    const float dy = source.dirY * source.stretch;
    for (const lightshadow::Segment& s : walls) {
        const float x = dx * lightshadow::kWallHeight;
        const float y = dy * lightshadow::kWallHeight;
        face({{s.x0, s.y0}, {s.x1, s.y1}, {s.x1 + x, s.y1 + y}, {s.x0 + x, s.y0 + y}});
    }
    for (const lightshadow::Caster& c : casters) {
        const float top = c.endless ? source.highest : std::min(c.top, source.highest);
        if (!(top > 0) || !(c.radius > 0)) {
            continue;
        }
        if (const auto seen = outlines && c.outline >= 0 ? outlines->seenAlong(c.outline, source.dirX, source.dirY) : std::nullopt) {
            // Its picture laid down from its feet: across it as it is, up it along the light's way. (Or as it lies.)
            for (std::size_t i = 0; i < 2; ++i) {
                const float part = seen->strength * (i == 0 ? 1 - seen->blend : seen->blend);
                if (!(part > 0.01f)) {
                    continue;
                }
                const int first = static_cast<int>(masks_.size());
                const auto dark = [&](float h) { return part * drawn(std::lerp(1.0f, source.tip, c.lies ? 0.0f : std::clamp(h / std::max(seen->top, 1.0f), 0.0f, 1.0f))); };
                const auto at = [&](float u, float h) {
                    return c.lies ? SDL_FPoint{c.x + u + source.dirX * lightshadow::kLies, c.y - h + source.dirY * lightshadow::kLies}
                                  : SDL_FPoint{c.x - source.dirY * u + dx * h, c.y + source.dirX * u + dy * h};
                };
                for (const auto& [u, h] : {std::pair{-seen->left, seen->top}, {seen->right, seen->top}, {seen->right, -seen->below}, {-seen->left, -seen->below}}) {
                    masks_.push_back({at(u, h),
                                      {0, 0, 0, dark(h)},
                                      {(seen->feet[i].x + u) / ShadowOutlines::kWidth, (seen->feet[i].y - h) / ShadowOutlines::kHeight}});
                }
                maskIndices_.insert(maskIndices_.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
            }
            if (source.feet > 0 && !c.lies && !c.slight) {
                foot(c, std::min(seen->top, source.highest));
            }
            continue;
        }
        if (c.slight) {
            continue;
        }
        // Its foot pushed along: each side's band, then the foot itself and its top's place.
        std::array<SDL_FPoint, kRound> foot{};
        const std::size_t corners = c.box ? 4 : kRound;
        for (std::size_t i = 0; i < corners; ++i) {
            const float turn = static_cast<float>(i) * 2 * SDL_PI_F / kRound;
            foot[i] = c.box ? SDL_FPoint{c.x + c.corners[i * 2], c.y + c.corners[i * 2 + 1]}
                            : SDL_FPoint{c.x + std::cos(turn) * c.radius, c.y + std::sin(turn) * c.radius};
        }
        const float x = dx * top;
        const float y = dy * top;
        for (std::size_t i = 0; i < corners; ++i) {
            const SDL_FPoint a = foot[i];
            const SDL_FPoint b = foot[(i + 1) % corners];
            face({a, b, {b.x + x, b.y + y}, {a.x + x, a.y + y}}, source.tip);
            face({{c.x, c.y}, a, b});
            if (!(source.tip < 1)) {
                face({{c.x + x, c.y + y}, {a.x + x, a.y + y}, {b.x + x, b.y + y}});
            }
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
    if (darkest_ < 1) {
        SDL_SetRenderDrawColorFloat(renderer, 1, 1, 1, 1 - darkest_);
        SDL_RenderFillRect(renderer, nullptr);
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

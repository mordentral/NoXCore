// The crosshair (crosshair.hpp): its shapes laid out in units, several samples a pixel, kept as textures.
#include "crosshair.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace noxsdl::crosshair {

namespace {

constexpr int kSamples = 5;                  // a pixel's, each way
constexpr std::uint32_t kPlain = 0xFFFFFFFF; // looks that aren't a colour's
constexpr std::uint32_t kBlocked = 0xFFFFFFFE;

using Rgb = std::array<float, 3>;
using Points = std::array<SDL_FPoint, 4>; // (a triangle: its last corner twice)

constexpr Rgb kLight{255, 226, 140}, kGold{214, 160, 58}, kDark{122, 78, 26}, kEdge{14, 9, 6};

struct Shape {
    Points at;
    Rgb colour;
    float alpha = 1;
};

bool within(const Points& p, float x, float y)
{
    int left = 0, right = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const SDL_FPoint &a = p[i], &b = p[(i + 1) % 4];
        const float side = (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
        left += side >= 0;
        right += side <= 0;
    }
    return left == 4 || right == 4;
}

/// A dark line's width wider all round.
Points grown(Points p, float by)
{
    const float cx = (p[0].x + p[1].x + p[2].x + p[3].x) / 4, cy = (p[0].y + p[1].y + p[2].y + p[3].y) / 4;
    for (SDL_FPoint& c : p) {
        const float more = 1 + by / std::max(std::hypot(c.x - cx, c.y - cy), 0.1f);
        c = {cx + (c.x - cx) * more, cy + (c.y - cy) * more};
    }
    return p;
}

/// A spear's point along `angle` from the middle: its inner tip, its widest and its outer tip, in two facets.
void spear(std::vector<Shape>& edges, std::vector<Shape>& facets, float angle, float inner, float widest, float outer, float half, const std::array<Rgb, 3>& metal)
{
    const float c = std::cos(angle), s = std::sin(angle);
    const auto at = [&](float along, float aside) { return SDL_FPoint{along * c - aside * s, along * s + aside * c}; };
    edges.push_back({grown({at(inner, 0), at(widest, half), at(outer, 0), at(widest, -half)}, 1.1f), kEdge, 0.92f});
    for (const float side : {1.0f, -1.0f}) {
        // (The light comes from the upper left.)
        const float lit = (side * s - 1.2f * side * c);
        facets.push_back({{at(inner, 0), at(widest, side * half), at(outer, 0), at(outer, 0)}, metal[lit > 0.3f ? 0 : lit < -0.3f ? 2 : 1]});
    }
}

void stone(std::vector<Shape>& out, float r, const Rgb& colour)
{
    const auto shade = [&](float by, float more) {
        Rgb c = colour;
        for (float& v : c) {
            v = std::min(v * by + more, 255.0f);
        }
        return c;
    };
    const Points whole{SDL_FPoint{r, 0}, {0, r}, {-r, 0}, {0, -r}};
    out.push_back({grown(whole, 1), kEdge, 0.92f});
    out.push_back({whole, shade(0.75f, 0)});
    out.push_back({{SDL_FPoint{0, 0}, {-r, 0}, {0, -r}, {0, -r}}, shade(1.15f, 40)});
    out.push_back({{SDL_FPoint{0, 0}, {r, 0}, {0, r}, {0, r}}, shade(0.45f, 0)});
}

std::vector<Shape> shapesOf(std::uint32_t look, const Colour& on)
{
    constexpr float kQuarter = 1.5707963f;
    std::vector<Shape> edges, out;
    std::array<Rgb, 3> metal{kLight, kGold, kDark};
    const Colour colour = look == kBlocked ? Colour(SDL_Color{235, 40, 26, 255}) : on;
    if (colour) {
        // (The gold takes the colour on, its light and dark kept.)
        for (Rgb& m : metal) {
            const float bright = std::sqrt((m[0] + m[1] + m[2]) / (kGold[0] + kGold[1] + kGold[2]));
            const Rgb of{static_cast<float>(colour->r), static_cast<float>(colour->g), static_cast<float>(colour->b)};
            for (std::size_t i = 0; i < 3; ++i) {
                m[i] = std::min(m[i] * 0.35f + of[i] * 0.65f * bright, 255.0f);
            }
        }
    }
    if (look == kBlocked) {
        for (int i = 0; i < 4; ++i) {
            spear(edges, out, kQuarter * (static_cast<float>(i) + 0.5f), 0.4f, 3.2f, 8, 1.7f, metal);
        }
    } else {
        for (int i = 0; i < 4; ++i) {
            spear(edges, out, kQuarter * static_cast<float>(i), 4.5f, 8.2f, 15, 2.3f, metal);
        }
        if (on) {
            stone(out, 1.9f, {static_cast<float>(on->r), static_cast<float>(on->g), static_cast<float>(on->b)});
        } else {
            stone(out, 1, {236, 200, 110});
        }
    }
    edges.insert(edges.end(), out.begin(), out.end());
    return edges;
}

SDL_Texture* make(SDL_Renderer* renderer, const std::vector<Shape>& shapes, int reach, float scale)
{
    const int side = 2 * reach + 1;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(side) * side * 4);
    for (int py = 0; py < side; ++py) {
        for (int px = 0; px < side; ++px) {
            std::array<float, 4> sum{};
            for (int i = 0; i < kSamples * kSamples; ++i) {
                const auto at = [&](int pixel, int n) { return (static_cast<float>(pixel - reach) - 0.5f + (static_cast<float>(n) + 0.5f) / kSamples) / scale; };
                const float x = at(px, i % kSamples), y = at(py, i / kSamples);
                // (The topmost there.)
                for (auto s = shapes.rbegin(); s != shapes.rend(); ++s) {
                    if (within(s->at, x, y)) {
                        for (std::size_t c = 0; c < 3; ++c) {
                            sum[c] += s->colour[c] * s->alpha;
                        }
                        sum[3] += s->alpha;
                        break;
                    }
                }
            }
            auto* const out = &pixels[(static_cast<std::size_t>(py) * side + px) * 4];
            for (std::size_t c = 0; c < 3; ++c) {
                out[c] = static_cast<std::uint8_t>(std::lround(sum[3] > 0 ? sum[c] / sum[3] : 0));
            }
            out[3] = static_cast<std::uint8_t>(std::lround(sum[3] * 255 / (kSamples * kSamples)));
        }
    }
    SDL_Texture* const texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, side, side);
    if (texture) {
        SDL_UpdateTexture(texture, nullptr, pixels.data(), side * 4);
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
    }
    return texture;
}

} // namespace

void Cache::put(SDL_Renderer* renderer, float x, float y, float scale, std::uint32_t look, const Colour& on)
{
    const int reach = static_cast<int>(std::ceil(17 * scale));
    const auto [it, fresh] = made_.try_emplace({look, static_cast<int>(std::lround(scale * 100))}, nullptr);
    if (fresh) {
        it->second = make(renderer, shapesOf(look, on), reach, scale);
    }
    if (it->second) {
        const auto side = static_cast<float>(2 * reach + 1);
        const SDL_FRect at{std::floor(x) - static_cast<float>(reach), std::floor(y) - static_cast<float>(reach), side, side};
        SDL_RenderTexture(renderer, it->second, nullptr, &at);
    }
}

void Cache::draw(SDL_Renderer* renderer, float x, float y, float scale, const Colour& on)
{
    put(renderer, x, y, scale, on ? std::uint32_t{on->r} << 16 | std::uint32_t{on->g} << 8 | on->b : kPlain, on);
}

void Cache::drawBlocked(SDL_Renderer* renderer, float x, float y, float scale)
{
    put(renderer, x, y, scale, kBlocked, {});
}

void Cache::forget()
{
    for (const auto& [look, texture] : made_) {
        if (texture) {
            SDL_DestroyTexture(texture);
        }
    }
    made_.clear();
}

} // namespace noxsdl::crosshair

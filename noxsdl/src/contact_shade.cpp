#include "contact_shade.hpp"

#include "gpu_shaders.hpp"
#include "lighting.hpp"
#include "render_target.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

namespace {

constexpr float kWallDark = 0.55f;
constexpr float kThingDark = 0.38f;

} // namespace

ContactShade::ContactShade(SDL_Renderer* renderer, GpuShaders& shaders, SDL_Texture* white) : white_(white)
{
    SDL_GPURenderStateCreateInfo create{};
    create.fragment_shader = shaders.make("contact", ShaderId::contact, 1, 0);
    state_ = create.fragment_shader ? SDL_CreateGPURenderState(renderer, &create) : nullptr;
}

ContactShade::~ContactShade()
{
    SDL_DestroyGPURenderState(state_);
    if (target_) {
        SDL_DestroyTexture(target_);
    }
}

void ContactShade::add(const Camera& camera, float x, float y, float dx, float dy, float along, float across, float round, float reach, float dark)
{
    // (The shader measures in `reach`es.)
    const float u = along + round + reach;
    const float v = across + round + reach;
    const SDL_FColor shape{along / reach, across / reach, round / reach, dark};
    const int first = static_cast<int>(vertices_.size());
    const float scale = 0.5f * camera.zoom; // (half the screen's size)
    for (const auto& [a, b] : {SDL_FPoint{-u, -v}, SDL_FPoint{u, -v}, SDL_FPoint{u, v}, SDL_FPoint{-u, v}}) {
        vertices_.push_back({{(x + dx * a - dy * b - camera.left()) * scale, (y + dy * a + dx * b - camera.top()) * scale}, shape, {a / reach, b / reach}});
    }
    for (const int i : {0, 1, 2, 0, 2, 3}) {
        indices_.push_back(first + i);
    }
}

void ContactShade::draw(SDL_Renderer* renderer, const Camera& camera, std::span<const lightshadow::Segment> walls,
                        std::span<const lightshadow::Caster* const> things, const LightMap& light)
{
    vertices_.clear();
    indices_.clear();
    for (const lightshadow::Segment& s : walls) {
        const float length = std::hypot(s.x1 - s.x0, s.y1 - s.y0);
        if (length > 0) {
            add(camera, (s.x0 + s.x1) / 2, (s.y0 + s.y1) / 2, (s.x1 - s.x0) / length, (s.y1 - s.y0) / length, length / 2, 0, 0, kWallReach, kWallDark);
        }
    }
    for (const lightshadow::Caster* c : things) {
        const float dark = c->foot < 0 ? 0 : kThingDark * light.footShade(*c).round;
        // (What throws its outline has its shade from that: SkyLight::gatherFeet.)
        if (!(dark > 0) || c->outline >= 0) {
            continue;
        }
        // The bigger a thing is, the further it goes.
        const float radius = c->foot > 0 ? c->foot : c->radius;
        const float reach = std::clamp(radius * 0.7f, 5.0f, 14.0f);
        if (c->box && !(c->foot > 0)) {
            const auto& k = c->corners;
            const float ux = (k[2] - k[0]) / 2, uy = (k[3] - k[1]) / 2, vx = (k[4] - k[2]) / 2, vy = (k[5] - k[3]) / 2;
            const float u = std::hypot(ux, uy), v = std::hypot(vx, vy);
            if (u > 0) {
                add(camera, c->x, c->y, ux / u, uy / u, u, v, 0, reach, dark);
            }
        } else {
            add(camera, c->x + c->footX, c->y + c->footY, 1, 0, 0, 0, radius, reach, dark);
        }
    }
    if (indices_.empty() || !state_) {
        return;
    }
    const int w = (camera.viewWidth + 1) / 2;
    const int h = (camera.viewHeight + 1) / 2;
    if (!renderTarget(renderer, target_, w, h, false)) {
        return;
    }
    static const SDL_BlendMode darkest = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_MAXIMUM,
                                                                    SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_MAXIMUM);
    static const SDL_BlendMode take = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE_MINUS_SRC_COLOR, SDL_BLENDOPERATION_ADD,
                                                                 SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
    SDL_Texture* previous = SDL_GetRenderTarget(renderer);
    SDL_SetRenderTarget(renderer, target_);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
    SDL_RenderClear(renderer);
    {
        const BlendAs blend(white_, darkest);
        SDL_SetGPURenderState(renderer, state_);
        SDL_RenderGeometry(renderer, white_, vertices_.data(), static_cast<int>(vertices_.size()), indices_.data(), static_cast<int>(indices_.size()));
        SDL_SetGPURenderState(renderer, nullptr);
    }
    SDL_SetRenderTarget(renderer, previous);
    SDL_SetTextureBlendMode(target_, take);
    const SDL_FRect whole{0, 0, static_cast<float>(w) * 2, static_cast<float>(h) * 2};
    SDL_RenderTexture(renderer, target_, nullptr, &whole);
}

} // namespace noxsdl

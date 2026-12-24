#include "bounce_light.hpp"

#include "gpu_shaders.hpp"
#include "render_target.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

namespace {

constexpr float kSquare = 5;      // the grid's squares, world units
constexpr float kWall = 0.8f;     // half as thick as a wall counts, squares: no ray's step passes it
constexpr float kStrength = 1.6f; // how much of what falls on the floor it gives on, where it's dark

} // namespace

BounceLight::BounceLight(SDL_Renderer* renderer, GpuShaders& shaders)
{
    SDL_GPURenderStateCreateInfo create{};
    create.fragment_shader = shaders.make("bounce", ShaderId::bounce, 1, 1);
    state_ = create.fragment_shader ? SDL_CreateGPURenderState(renderer, &create) : nullptr;
}

BounceLight::~BounceLight()
{
    SDL_DestroyGPURenderState(state_);
    for (SDL_Texture* t : {light_[0], light_[1], gathered_}) {
        if (t) {
            SDL_DestroyTexture(t);
        }
    }
}

void BounceLight::begin(std::span<const lightshadow::Segment> walls)
{
    walls_ = walls;
    floor_ = {};
    done_ = false;
}

void BounceLight::floor(SDL_Texture* texture, const SDL_FRect& src, const SDL_FRect& world)
{
    floor_ = {texture, src, world};
}

// (The second pass's mean is of the squares round a square's corner, not its middle.)
SDL_FRect BounceLight::world() const { return {world_.x - kSquare / 2, world_.y - kSquare / 2, world_.w, world_.h}; }

bool BounceLight::targets(SDL_Renderer* renderer, const Camera& camera)
{
    const float left = std::floor(camera.left() / kSquare) - 1;
    const float top = std::floor(camera.top() / kSquare) - 1;
    // (In steps of 16, so that a zoom doesn't make new ones every frame.)
    const auto squares = [&](int pixels) { return (static_cast<int>(std::ceil(static_cast<float>(pixels) / camera.zoom / kSquare)) + 3 + 15) / 16 * 16; };
    const int w = squares(camera.viewWidth);
    const int h = squares(camera.viewHeight);
    world_ = {left * kSquare, top * kSquare, static_cast<float>(w) * kSquare, static_cast<float>(h) * kSquare};
    if (!light_[1] || light_[1]->w != w || light_[1]->h != h) {
        static std::uint64_t made = 0; // (for all there have been: a new BounceLight may be where the last one was)
        made_ = ++made;
    }
    return renderTarget(renderer, light_[0], w, h, true) && renderTarget(renderer, light_[1], w, h, true) && renderTarget(renderer, gathered_, w, h, true);
}

void BounceLight::pass(SDL_Renderer* renderer, SDL_Texture* from, SDL_Texture* to, bool even, const Camera& camera)
{
    // (What's outside the view isn't lit here: as at its edge.)
    const float x0 = (camera.left() - world_.x) / kSquare;
    const float y0 = (camera.top() - world_.y) / kSquare;
    const float firstX = std::ceil(x0);
    const float firstY = std::ceil(y0);
    // (The last never before the first, as in a window hardly wider than a square.)
    const float uniforms[12] = {
        firstX, firstY, std::max(std::floor(x0 + static_cast<float>(camera.viewWidth) / camera.zoom / kSquare) - 1, firstX),
        std::max(std::floor(y0 + static_cast<float>(camera.viewHeight) / camera.zoom / kSquare) - 1, firstY),
        // (Which way each square's rays are turned goes by its place in the world.)
        static_cast<float>(((static_cast<int>(std::lround(world_.x / kSquare)) % 4) + 4) % 4), static_cast<float>(((static_cast<int>(std::lround(world_.y / kSquare)) % 4) + 4) % 4),
        even ? 1.0f : 0.0f, kStrength, kSquare, 0, 0, 0};
    SDL_SetRenderTarget(renderer, to);
    SDL_SetGPURenderStateFragmentUniforms(state_, 0, uniforms, sizeof(uniforms));
    SDL_SetTextureBlendMode(from, SDL_BLENDMODE_NONE);
    SDL_SetGPURenderState(renderer, state_);
    SDL_RenderTexture(renderer, from, nullptr, nullptr);
    SDL_SetGPURenderState(renderer, nullptr);
}

void BounceLight::add(SDL_Renderer* renderer, const Camera& camera, SDL_Texture* sum, SDL_GPURenderState* lights, const std::array<std::uint8_t, 3>& ambient)
{
    if (!state_ || !floor_.texture || !targets(renderer, camera)) {
        return;
    }
    const auto place = [&](const SDL_FRect& r) {
        return SDL_FRect{(r.x - world_.x) / kSquare, (r.y - world_.y) / kSquare, r.w / kSquare, r.h / kSquare};
    };
    const SDL_FRect view{camera.left(), camera.top(), static_cast<float>(camera.viewWidth) / camera.zoom, static_cast<float>(camera.viewHeight) / camera.zoom};
    // What the lights put on the floor: their sum, less the map's own light, by the floor's colours.
    SDL_Texture* previous = SDL_GetRenderTarget(renderer);
    SDL_BlendMode sumWas = SDL_BLENDMODE_NONE;
    SDL_BlendMode floorWas = SDL_BLENDMODE_NONE;
    SDL_BlendMode drawWas = SDL_BLENDMODE_NONE;
    SDL_ScaleMode floorScale = SDL_SCALEMODE_LINEAR;
    SDL_GetTextureBlendMode(sum, &sumWas);
    SDL_GetTextureBlendMode(floor_.texture, &floorWas);
    SDL_GetTextureScaleMode(floor_.texture, &floorScale);
    SDL_GetRenderDrawBlendMode(renderer, &drawWas);
    SDL_SetRenderTarget(renderer, light_[0]);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    const SDL_FRect seen = place(view);
    SDL_SetTextureBlendMode(sum, added()); // (not its alpha: here that tells the walls)
    // (By fx_light_shadow, which tells what it's for by the alpha.)
    const auto over = [&](SDL_Texture* texture, const SDL_FRect& at, float what) {
        const SDL_FColor c{1, 1, 1, what};
        const float right = at.x + at.w, bottom = at.y + at.h;
        const SDL_Vertex corners[4] = {{{at.x, at.y}, c, {0, 0}}, {{right, at.y}, c, {1, 0}}, {{right, bottom}, c, {1, 1}}, {{at.x, bottom}, c, {0, 1}}};
        constexpr int kQuad[6] = {0, 1, 2, 0, 2, 3};
        SDL_SetGPURenderState(renderer, lights);
        SDL_RenderGeometry(renderer, texture, corners, 4, kQuad, 6);
        SDL_SetGPURenderState(renderer, nullptr);
    };
    over(sum, seen, -3);
    SDL_SetRenderDrawBlendMode(renderer, takenAway());
    SDL_SetRenderDrawColor(renderer, ambient[0], ambient[1], ambient[2], 255);
    SDL_RenderFillRect(renderer, nullptr);
    SDL_SetTextureBlendMode(floor_.texture, SDL_BLENDMODE_MUL);
    SDL_SetTextureScaleMode(floor_.texture, SDL_SCALEMODE_LINEAR);
    const SDL_FRect under = place(floor_.world);
    SDL_RenderTexture(renderer, floor_.texture, &floor_.src, &under);
    SDL_SetTextureBlendMode(floor_.texture, floorWas);
    SDL_SetTextureScaleMode(floor_.texture, floorScale);
    // The walls: nothing on them, and alpha 0.
    vertices_.clear();
    indices_.clear();
    for (const lightshadow::Segment& s : walls_) {
        const float length = std::hypot(s.x1 - s.x0, s.y1 - s.y0);
        if (!(length > 0)) {
            continue;
        }
        const float ux = (s.x1 - s.x0) / length * kWall;
        const float uy = (s.y1 - s.y0) / length * kWall;
        const float ax = (s.x0 - world_.x) / kSquare, ay = (s.y0 - world_.y) / kSquare;
        const float bx = (s.x1 - world_.x) / kSquare, by = (s.y1 - world_.y) / kSquare;
        const int first = static_cast<int>(vertices_.size());
        for (const SDL_FPoint& p : {SDL_FPoint{ax - ux - uy, ay - uy + ux}, SDL_FPoint{bx + ux - uy, by + uy + ux}, SDL_FPoint{bx + ux + uy, by + uy - ux}, SDL_FPoint{ax - ux + uy, ay - uy - ux}}) {
            vertices_.push_back({p, {0, 0, 0, 0}, {0, 0}});
        }
        for (const int i : {0, 1, 2, 0, 2, 3}) {
            indices_.push_back(first + i);
        }
    }
    if (!indices_.empty()) {
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
        SDL_RenderGeometry(renderer, nullptr, vertices_.data(), static_cast<int>(vertices_.size()), indices_.data(), static_cast<int>(indices_.size()));
    }
    SDL_SetRenderDrawBlendMode(renderer, drawWas);
    pass(renderer, light_[0], gathered_, false, camera);
    pass(renderer, gathered_, light_[1], true, camera);
    SDL_SetRenderTarget(renderer, sum);
    SDL_SetTextureBlendMode(light_[1], addedWhole());
    const SDL_FRect at = world();
    const SDL_FRect whole{(at.x - camera.left()) * camera.zoom, (at.y - camera.top()) * camera.zoom, at.w * camera.zoom, at.h * camera.zoom};
    over(light_[1], whole, -4);
    SDL_SetTextureBlendMode(sum, sumWas);
    SDL_SetRenderTarget(renderer, previous);
    done_ = true;
}

} // namespace noxsdl

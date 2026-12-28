// A graphics driver compiles a shader when something's first drawn with it, 5 to 90 ms, and the
// frame that needs it waits: a spell's first glow stopped the fight. (It remembers it for the next
// time, but by the program's folder: a new version in a new folder starts anew.)
#pragma once

#include "render_target.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstddef>
#include <vector>

namespace noxsdl {

/// Draws with `state` once, nothing to be seen, so that its shader's compiled now: as the effects are
/// drawn, on the window or a texture (their formats), over what's there or added to it.
inline void drawOnce(SDL_Renderer* renderer, SDL_GPURenderState* state)
{
    SDL_Texture* const image = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 1, 1);
    SDL_Texture* const before = SDL_GetRenderTarget(renderer);
    for (const SDL_PixelFormat format : {SDL_PIXELFORMAT_BGRA32, SDL_PIXELFORMAT_RGBA32}) {
        SDL_Texture* const target = SDL_CreateTexture(renderer, format, SDL_TEXTUREACCESS_TARGET, 1, 1);
        if (image && target) {
            SDL_SetRenderTarget(renderer, target);
            SDL_SetGPURenderState(renderer, state);
            for (const SDL_BlendMode blend : {SDL_BLENDMODE_BLEND, SDL_BLENDMODE_ADD}) {
                SDL_SetTextureBlendMode(image, blend);
                constexpr std::array<SDL_Vertex, 3> kNowhere{}; // (no area, so no pixel: the shader never runs)
                SDL_RenderGeometry(renderer, image, kNowhere.data(), static_cast<int>(kNowhere.size()), nullptr, 0);
            }
            SDL_SetGPURenderState(renderer, nullptr);
            SDL_SetRenderTarget(renderer, before);
        }
        SDL_DestroyTexture(target);
    }
    SDL_DestroyTexture(image);
}

/// As above, for a shader whose render state can't be made yet as what it reads isn't there: `textures` of them
/// besides the image that's drawn.
inline void drawOnce(SDL_Renderer* renderer, SDL_GPUShader* shader, SDL_GPUSampler* sampler, std::size_t textures)
{
    SDL_Texture* const any = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 1, 1);
    if (any && shader && sampler) {
        const std::vector<SDL_GPUTextureSamplerBinding> bindings(textures, {gpuTexture(any), sampler});
        SDL_GPURenderStateCreateInfo create{};
        create.fragment_shader = shader;
        create.num_sampler_bindings = static_cast<Sint32>(bindings.size());
        create.sampler_bindings = bindings.data();
        if (SDL_GPURenderState* const state = SDL_CreateGPURenderState(renderer, &create)) {
            drawOnce(renderer, state);
            SDL_DestroyGPURenderState(state); // (SDL sends off what's drawn with it first)
        }
    }
    SDL_DestroyTexture(any);
}

} // namespace noxsdl

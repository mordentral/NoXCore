// Textures to draw into, for what the lighting and its looks work out by themselves before it goes over the scene.
#pragma once

#include <SDL3/SDL.h>

namespace noxsdl {

/// Sees to it that `texture` is a target of w x h, made again if it's another size; false: there's none (no memory for it,
/// or a view without a size). `precise`: in floats, for sums past full light and the dim slopes a blur makes. Its colours
/// are taken as they are (SDL has a float texture's be linear light). It's scaled smoothly and, till told otherwise,
/// replaces what it's drawn over.
bool renderTarget(SDL_Renderer* renderer, SDL_Texture*& texture, int w, int h, bool precise);

/// Whether what's drawn into a texture stays there from frame to frame: on SDL's GPU renderer. (Others may lose it,
/// SDL_EVENT_RENDER_TARGETS_RESET.)
bool keepsTargets(SDL_Renderer* renderer);

/// A texture's blend mode for as long as this lives; then it has its own again.
class BlendAs {
public:
    BlendAs(SDL_Texture* texture, SDL_BlendMode mode) : texture_(texture)
    {
        SDL_GetTextureBlendMode(texture_, &was_);
        SDL_SetTextureBlendMode(texture_, mode);
    }
    ~BlendAs() { SDL_SetTextureBlendMode(texture_, was_); }
    BlendAs(const BlendAs&) = delete;
    BlendAs& operator=(const BlendAs&) = delete;

private:
    SDL_Texture* texture_;
    SDL_BlendMode was_ = SDL_BLENDMODE_NONE;
};

/// The whole of `texture` over the whole of the target.
void drawOver(SDL_Renderer* renderer, SDL_Texture* texture, SDL_BlendMode mode);

/// 1 - (1 - what's there)(1 - what's drawn), as the bloom goes over the scene: what's dark takes all of it, what's bright little.
SDL_BlendMode screened();
/// What's drawn added to the colour there; the alpha there kept.
SDL_BlendMode added();
/// The same, its alpha added too.
SDL_BlendMode addedWhole();
/// What's drawn taken from the colour there; the alpha there kept.
SDL_BlendMode takenAway();
/// The same, its alpha taken too.
SDL_BlendMode takenAwayWhole();
/// The alpha there times what's drawn's; the colour there kept.
SDL_BlendMode alphaMultiplied();
/// Twice what's there times what's drawn: a half leaves it as it is.
SDL_BlendMode twiceMultiplied();

/// The GPU's texture behind one of the GPU renderer's (null: none), for a render state's bindings.
SDL_GPUTexture* gpuTexture(SDL_Texture* texture);

/// One pass of a blur (GpuShaders::blur) over the whole of `from` into the whole of `to`, its taps (dx, dy) apart, in 0-1
/// texture coordinates. The render target is `to` afterwards.
void blurPass(SDL_Renderer* renderer, SDL_GPURenderState* blur, SDL_Texture* from, SDL_Texture* to, float dx, float dy);

} // namespace noxsdl

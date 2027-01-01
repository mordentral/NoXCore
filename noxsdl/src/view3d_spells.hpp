// The 3D view's spells, blasts and the like: in place of their pictures, which are of something seen from above, a few
// dozen quads in the room, in those pictures' colours and sizes and as old as they are. Each is one to three layers (a
// Layer: how its quads go, and how one's drawn); where every quad is, is worked out in the vertex shader from its
// number and the thing's age, or the clock (shaders/view3d_spell.vert.hlsl), so nothing's kept from frame to frame.
//
// Drawn after the world, with its depth to read. What's no effect of its own here (looks::of) stays a picture.
#pragma once

#include "view3d_spell_looks.hpp"
#include "view3d_store.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace noxsdl {

class DepthPass;

class SpellPass {
public:
    static constexpr float kRound = 64; ///< the clock goes round so often, seconds (the shader's)

    /// Null when the GPU can't.
    static std::unique_ptr<SpellPass> create(DepthPass& pass);
    ~SpellPass();
    SpellPass(const SpellPass&) = delete;
    SpellPass& operator=(const SpellPass&) = delete;

    /// One of them (the shader's instance).
    struct One {
        float x = 0, y = 0, z = 0, size = 1;
        float age = 0, own = 0, much = 1, layer = 0; ///< `layer`: the shader doesn't read it
        std::array<float, 4> light{1, 1, 1, 0};
        std::array<float, 4> way{0, 0, 0, 0}; ///< w: how far off it is, for the order
    };
    void begin(const ModelStore::View& view, double seconds, float fogged);
    /// Its layers.
    void add(const looks::Look& look, One one);
    bool any() const { return !ones_.empty(); }
    std::size_t count() const { return ones_.size(); }
    /// Before the passes: the list to the GPU.
    void upload(SDL_GPUCommandBuffer* cmd);
    /// `range`: where the things' depths lie in the depth texture (DepthPass::depthRange).
    void draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTexture* depth, const std::array<float, 2>& range) const;

private:
    SpellPass() = default;
    bool ensureBuffer(std::uint32_t bytes);

    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUGraphicsPipeline* pipeline_ = nullptr;
    SDL_GPUSampler* nearest_ = nullptr;
    SDL_GPUBuffer* buffer_ = nullptr;
    SDL_GPUTransferBuffer* transfer_ = nullptr;
    std::uint32_t bytes_ = 0;
    ModelStore::View view_;
    float clock_ = 0, fogged_ = 0;
    std::vector<One> ones_;
};

} // namespace noxsdl

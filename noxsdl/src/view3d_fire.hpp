// The 3D view's flames, with the model pack: every fire (a torch's, a hearth's, a candle's, a flame on the ground)
// a few dozen particles in place of its picture. Which things burn, where on their models and in what colours is the
// pack's (view3d_pack.hpp); the particles themselves are worked out in the vertex shader from the clock
// (shaders/view3d_fire.vert.hlsl). Here is only a short list, a flame an entry, in one buffer that's kept.
//
// Drawn in a pass of their own after the world (DepthPass::render), with its depth to read: hidden by what's before
// them, and soft where they meet something.
#pragma once

#include "view3d_store.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace noxsdl {

class DepthPass;

class FirePass {
public:
    static constexpr float kRound = 64; ///< the clock goes round so often, seconds (the shader's)

    /// Null when the GPU can't.
    static std::unique_ptr<FirePass> create(DepthPass& pass);
    ~FirePass();
    FirePass(const FirePass&) = delete;
    FirePass& operator=(const FirePass&) = delete;

    /// A flame as the shader has it.
    struct Flame {
        float x = 0, y = 0, z = 0, width = 0;                      ///< its foot
        float height = 0, own = 0, stir = 1, particles = 0;        ///< `own`: 0-1, its own; `stir`: how high it burns just now
        std::array<float, 4> core{}, body{}, tip{};                ///< colours, then: smokes; sparks; how thin it is, 0-1
        float depth = 0;                                           ///< for the order (the shader doesn't read it)
    };
    /// A frame begun: none yet.
    /// `fogged`: how much of what's far each unit of the way hides (fog::hides).
    void begin(const ModelStore::View& view, double seconds, float fogged);
    /// `particles` by how large it is in the view.
    void add(Flame flame, float distance, float focal);
    bool any() const { return !flames_.empty(); }
    std::uint32_t count() const { return static_cast<std::uint32_t>(flames_.size()); }
    std::uint32_t particles() const { return particles_; }

    /// Before the passes: the list to the GPU, if it isn't what's there.
    void upload(SDL_GPUCommandBuffer* cmd);
    /// `range`: the part of the depth buffer the frame's things have (DepthPass::depthRange).
    void draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTexture* depth, const std::array<float, 2>& range);

private:
    FirePass() = default;
    bool ensureBuffer(std::uint32_t bytes);

    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUGraphicsPipeline* pipeline_ = nullptr;
    SDL_GPUSampler* nearest_ = nullptr;
    SDL_GPUBuffer* buffer_ = nullptr;
    SDL_GPUTransferBuffer* transfer_ = nullptr;
    std::uint32_t bytes_ = 0;
    ModelStore::View view_;
    float clock_ = 0;
    float fogged_ = 0;
    std::vector<Flame> flames_; ///< the frame's,
    std::vector<Flame> there_;  ///< and what's in the buffer
    std::uint32_t far_ = 0;     ///< the first so many have few particles
    std::uint32_t particles_ = 0;
};

} // namespace noxsdl

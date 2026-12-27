// The mist in a map's exits (view3d_exits.hpp says where they are), drawn after the world with its depth to read: each
// exit is a box of it, worked through along every way one looks (shaders/view3d_mist.frag.hlsl). Nothing's drawn while
// no exit is in view.
#pragma once

#include "view3d_exits.hpp"
#include "view3d_store.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <memory>
#include <vector>

namespace noxsdl {

class DepthPass;

class MistPass {
public:
    /// Null when the GPU can't.
    static std::unique_ptr<MistPass> create(DepthPass& pass);
    ~MistPass();
    MistPass(const MistPass&) = delete;
    MistPass& operator=(const MistPass&) = delete;

    /// A frame begun: none yet. `fog`: what far things fade to; `share`: how much of the mist there is, 0-1.
    void begin(const ModelStore::View& view, SDL_FColor fog, double seconds, float share);
    void add(const exits::Exit& exit, const std::array<float, 3>& colour);
    bool any() const { return !mists_.empty(); }
    /// `depth`: the world's.
    void draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTexture* depth) const;

private:
    MistPass() = default;

    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUGraphicsPipeline* pipeline_ = nullptr;
    SDL_GPUSampler* nearest_ = nullptr;
    ModelStore::View view_;
    SDL_FColor fog_{};
    float seconds_ = 0, share_ = 1;
    struct Mist {
        exits::Exit exit;
        std::array<float, 3> colour{};
    };
    std::vector<Mist> mists_;
};

} // namespace noxsdl

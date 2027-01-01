// The 3D view's characters on the GPU (the asset pack's Figure: view3d_pack.hpp): each drawn of the layers it wears,
// their vertices moved by its joints. Whose joints are where, and what's worn: view3d_people.cpp.
//
// Their meshes and pictures come in with the models' (ModelStore), which has them drawn in its place in the depth pass;
// the shadow maps draw them too (drawCast). A frame: begin(), addJoints() and add() for each, then the store's upload.
#pragma once

#include "view3d_store.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace noxsdl {

class FigurePass {
public:
    static std::unique_ptr<FigurePass> create(ModelStore& store);
    ~FigurePass();
    FigurePass(const FigurePass&) = delete;
    FigurePass& operator=(const FigurePass&) = delete;

    /// A layer worn: which of its mesh's parts, and in what colours (by the zone picture's byte).
    struct Piece {
        std::uint32_t mesh = 0;
        std::uint64_t parts = ~std::uint64_t{0}; ///< a bit each of its submeshes
        std::span<const WornCuts::Run> runs; ///< in their place where what's under others is left out: those under none of `cut`
        std::uint32_t cut = 0;
        float pull = 0, highlight = 0, power = 1;
        std::array<float, 3> tint{1, 1, 1}; ///< the highlight's own colour
        bool gear = true; ///< a thing worn or lying about (its metal shines less than a creature's)
        float polish = 0;  ///< how much its metal mirrors what's round it: a weapon's, seen from the ground
        std::array<std::array<std::uint8_t, 3>, 8> dyes{};
        bool seen = true;  ///< in the view (else only in the shadow)
        std::uint64_t castParts = ~std::uint64_t{0};
    };
    struct Person {
        ModelStore::Matrix at;
        std::uint32_t joints = 0, castJoints = 0; ///< addJoints' (the shadow's may be others)
        float alpha = 1;
        std::optional<std::array<std::uint8_t, 3>> light; ///< instead of the map's
        std::optional<std::array<std::uint8_t, 3>> mono;  ///< all of it in this
        bool own = false;                                 ///< our own body, about the eye
        bool ours = false;                                ///< our own, seen from outside or not
        float limbs = 0;                                  ///< how much nearer its arms and what they hold count (another's)
        float raised = 0;                                 ///< our own arms brought up in the view (0-1): the body they leave isn't drawn
        bool drawn = true;                                ///< (else only its shadow)
        bool sunk = false;                                ///< what of it is under the floor isn't drawn
        std::optional<float> flat;                        ///< its shadow laid on the floor this high (without dynamic shadows)
        std::array<float, 2> fall{};                      ///< and which way it falls, by a unit's height
        std::uint32_t firstPiece = 0, pieces = 0;
    };
    void begin();
    /// The joints' matrices (rest to now) and how much of an arm each is; their place, for a Person.
    std::uint32_t addJoints(std::span<const ModelStore::Matrix> joints, std::span<const float> arms);
    std::uint32_t add(Person person, std::span<const Piece> pieces);
    std::span<const Person> people() const { return people_; }
    /// The matrices on their way to the GPU, once a frame (whichever pass comes first).
    void upload(SDL_GPUCommandBuffer* cmd);
    /// How fine the pictures of what's drawn of them have to be, to the store.
    void noteNeeds() const;
    void draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, bool blended);
    /// Their flat shadows, once the floor is all drawn; setFlat: how dark.
    void drawFlat(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass);
    void setFlat(float dark) { flat_ = dark; }
    /// How far the view is from above (View3D::above): there they're shaded as the 2D view's pictures of them.
    void setAbove(float share) { above_ = share; }
    /// These people into a shadow map of the format `depth`, whose light is in the vertex uniforms already.
    void drawCast(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, std::span<const std::uint32_t> people, SDL_GPUTextureFormat depth);

private:
    explicit FigurePass(ModelStore& store) : store_(store) {}
    SDL_GPUShader* shader(int id, bool vertex, Uint32 samplers, Uint32 uniforms, Uint32 buffers) const;
    /// All its shadow is made of.
    void drawParts(SDL_GPURenderPass* pass, const Person& p) const;
    bool makePipelines(SDL_GPUShader* fragment, SDL_GPUGraphicsPipeline* (&out)[2]) const;
    SDL_GPUGraphicsPipeline* pipeline(SDL_GPUGraphicsPipelineCreateInfo info, SDL_GPUCompareOp nearer = SDL_GPU_COMPAREOP_LESS_OR_EQUAL) const;
    /// A piece's parts, those side by side in one draw.
    template <typename Fn>
    void eachRun(const Piece& piece, std::uint64_t parts, Fn&& fn) const;
    void bindMesh(SDL_GPURenderPass* pass, std::uint32_t mesh) const;

    ModelStore& store_;
    SDL_GPUShader* vertex_ = nullptr;
    SDL_GPUGraphicsPipeline* pipelines_[2]{}; ///< [blended]
    SDL_GPUGraphicsPipeline* shadowed_[2]{};
    bool shadowedTried_ = false;
    SDL_GPUGraphicsPipeline* cast_ = nullptr;
    bool castTried_ = false;
    SDL_GPUGraphicsPipeline* flatPipeline_ = nullptr;
    bool flatTried_ = false;
    float flat_ = 0;
    float above_ = 0;
    std::vector<std::array<float, 4>> rows_;
    std::vector<Person> people_;
    std::vector<Piece> pieces_;
    SDL_GPUBuffer* buffer_ = nullptr;
    SDL_GPUTransferBuffer* staging_ = nullptr;
    std::uint32_t room_ = 0;
    bool sent_ = false;
};

} // namespace noxsdl

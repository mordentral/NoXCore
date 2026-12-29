// The 3D view beyond the near world: what stands still on the map (its walls, things and buildings, as their far models),
// and the ground under it, seen from afar in first person.
//
// The near world (kNearby round the eye) is drawn as ever, by the frame's own lights. Past it everything's of the map
// alone: nothing the server sends is there, only what the map has and how it's known to have changed. Its light is the
// map's ambient light and its own lamps (view3d_farlight.hpp), the ground one picture of the whole map's (FarFloor). What the
// walls hide (view3d_skyline.hpp) isn't drawn.
#pragma once

#include "view3d_farlight.hpp"
#include "view3d_gpu.hpp"
#include "view3d_skyline.hpp"
#include "view3d_store.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace noxsdl {

namespace far3d {
inline constexpr float kNearby = 760;    ///< the near world's end (the server sends about a screen's worth)
inline constexpr float kSeen = 3000;     ///< nothing further is drawn
inline constexpr float kFadeFrom = 1800; ///< from here to kSeen the world fades into the sky (shaders: view3d_model, view3d_far)
/// Without models only the near world is there, and fades from here on.
inline constexpr float kFadeNearby = 340;
inline constexpr float kLooks = 49;      ///< what the walls hide goes by an eye no higher than this: who climbs sees no more of the map behind them
inline constexpr float kOver = 140; ///< the near ground goes over into the far one, and its light, over this much before kNearby
} // namespace far3d

/// The ground of the whole map, seen from above, unlit: painted once, a few pieces a frame, nearest first.
class FarFloor {
public:
    /// Null: its pipelines couldn't be made.
    static std::unique_ptr<FarFloor> create(DepthPass& pass);
    ~FarFloor();
    FarFloor(const FarFloor&) = delete;
    FarFloor& operator=(const FarFloor&) = delete;

    static constexpr int kPieceSide = 512;       ///< pixels
    static constexpr float kPieceUnits = 256;    ///< units: twice as fine as the picture at the most, whose texels are blended of four
    static constexpr int kPieces = 2;            ///< each way on the canvas: so many a frame at the most

    /// Another map, whose floor is this part of it (left, top, right, bottom): nothing's painted.
    void begin(const std::array<float, 4>& area);
    bool begun() const { return texture_ != nullptr; }
    /// The nearest piece to (x, y) that isn't painted: its corner on the map (kPieceUnits a side), and where it goes on the
    /// canvas. False: all are, or no more this frame.
    bool next(float x, float y, SDL_FPoint& corner, SDL_Rect& on);
    /// What they're painted on (RGB: the floor; alpha: 0 where it shines by itself, lava).
    SDL_Texture* canvas(SDL_Renderer* renderer);

    void upload(SDL_GPUCommandBuffer* cmd);
    struct Look {
        ModelStore::View view;
        SDL_FColor fog{};
        SDL_GPUTexture* light = nullptr;
        SDL_GPUSampler* lightSampler = nullptr;
        const ShadowMaps* shadows = nullptr;
    };
    /// Past the near ground; `over`: the way there, blended over that.
    void draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, const Look& look, bool over);
    std::uint64_t bytes() const { return bytes_; }

private:
    FarFloor() = default;
    bool makePipelines(SDL_GPUShader* fragment, SDL_GPUGraphicsPipeline* (&out)[2]) const;
    void letPictureGo();

    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUTextureFormat colour_ = SDL_GPU_TEXTUREFORMAT_INVALID, depth_ = SDL_GPU_TEXTUREFORMAT_INVALID;
    SDL_GPUShader* vertex_ = nullptr;
    SDL_GPUGraphicsPipeline* pipelines_[2]{};
    SDL_GPUGraphicsPipeline* shadowed_[2]{};
    bool shadowedTried_ = false;
    SDL_GPUSampler* sampler_ = nullptr;
    SDL_GPUTexture* texture_ = nullptr;
    std::uint32_t width_ = 0, height_ = 0;
    std::uint64_t bytes_ = 0;
    float texels_ = 1; ///< of the picture, a unit
    float left_ = 0, top_ = 0;
    SDL_Texture* canvas_ = nullptr;
    struct Piece {
        float x = 0, y = 0;
        bool painted = false;
    };
    std::vector<Piece> pieces_;
    std::size_t unpainted_ = 0;
    std::array<const Piece*, std::size_t{kPieces} * kPieces> painting_{}; ///< on the canvas, to go up
    std::size_t waiting_ = 0;
    int fresh_ = 0; ///< pieces put up since its smaller sizes were made
    bool cleared_ = false, shown_ = false;
};

/// What of the map View3D has there (view3d_beyond.cpp).
struct Beyond {
    static constexpr int kBlockCells = 16, kBlocks = 256 / kBlockCells;
    struct Thing {
        std::uint32_t mesh = AssetPack::kNone, farMesh = AssetPack::kNone;
        ModelStore::Matrix at;
        float x = 0, y = 0;        ///< its middle
        float reach = 0, top = 0;  ///< how far it gets from there on the map, and how high
        bool wall = false, mirrored = false, selfLit = false;
        float shine = 1;
        float ownX = 0, ownY = 0;  ///< where the map has it
    };
    struct Block {
        std::vector<Thing> things;
        struct Burning {
            const AssetPack::Flame* look = nullptr;
            float x = 0, y = 0, z = 0, width = 0, height = 0;
            float ownX = 0, ownY = 0;
            std::uint32_t seed = 0;
        };
        std::vector<Burning> flames;
        struct Closed {
            float ax, ay, bx, by, top;
        };
        std::vector<Closed> closed; ///< the walls that hide what's behind them
        std::vector<std::uint8_t> behind; ///< by thing, then by flame: hidden from the eye, as of `looked`
        float top = 0;
        std::uint32_t looked = 0;
        bool stale = true, hidden = false;
    };
    std::array<Block, std::size_t{kBlocks} * kBlocks> blocks;
    std::array<std::uint32_t, std::size_t{kBlocks} * kBlocks> wallsAre{}; ///< a sum of each block's walls
    std::uint64_t map = 0;            ///< MapView::serial
    const void* of = nullptr;         ///< the models' store
    std::uint32_t wallsBuilt = 0;
    FarLight light;
    std::uint64_t litMs = 0;
    bool lampsStale = true, lampsStopped = false;
    Skyline skyline;
    std::array<float, 4> eye{};       ///< what it's seen from
    std::uint32_t looks = 0;
    std::unique_ptr<FarFloor> floor;
    bool floorTried = false;
    std::uint64_t sinceMs = 0;        ///< when the map came up: the floor's painted once its buildings' models are there, or a while on
    bool empty = true;                ///< its blocks were never filled
    bool on = false;                  ///< this frame
    int drawn = 0;
    std::vector<std::uint32_t> found; ///< reused
};

} // namespace noxsdl

// The 3D view's shadows, with Dynamic Shadows on: ordinary shadow maps. The view's models, plain walls and
// pictures drawn from the light as depth alone; the world's shaders then look up what's in the light's way
// (shaders/view3d_shadows.hlsli). Apart from the 2D view's, which work on the flat map.
//
//   the sun or moon  one map of all round the eye, moved on a step at a time by whole texels so nothing crawls
//   the lamps        the nearest twelve, six ways each. One going out of the twelve, or far off, has its
//                    shadows fade first, so none come or go at once
//
// Each has two layers: what stands still, drawn again only when something of it changed (or the eye went a
// step), and what moves, drawn when it did. A flame's flicker is its lamp's brightness, and how it sways moves the shadows
// as they're looked up (view3d_shadows.hlsli's swayedShare): its maps stay.
//
// How bright it is before them is the 2D view's own sum of the lights, walls in their way, laid on the map
// (LightMap::summed; view3d_light.cpp).
//
// Made when they're first wanted and let go when they're turned off: off, there's nothing of this.
#pragma once

#include "gpu_shader_code.hpp"
#include "view3d_gpu.hpp"
#include "view3d_store.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace noxsdl {

/// One of ours for a pipeline (view3d_gpu's, view3d_store's and the shadows'); null and logged if it can't be made.
SDL_GPUShader* shadowShader(SDL_GPUDevice* device, ShaderId id, SDL_GPUShaderStage stage, Uint32 samplers, Uint32 uniforms);

class ShadowMaps {
public:
    static constexpr Uint32 kSlots = 12; ///< a shadowed fragment shader's samplers: its own (up to 4), then ours
    static constexpr int kLamps = 12;       ///< (view3d_shadows.hlsli's SHADOW_LAMPS)
    static constexpr float kSunReach = 820; ///< the sun's map: so far round its middle
    static constexpr float kStep = 64;      ///< which goes on by so much
    static constexpr float kTall = 400;     ///< nothing's higher
    static constexpr float kFar = 440;      ///< a lamp this far off throws no shadows (in first person)

    /// Null when the GPU can't.
    static std::unique_ptr<ShadowMaps> create(DepthPass& pass);
    ~ShadowMaps();
    ShadowMaps(const ShadowMaps&) = delete;
    ShadowMaps& operator=(const ShadowMaps&) = delete;

    /// A point of a card or a box.
    struct Point {
        float x, y, z, u, v;
    };
    /// What's in one layer of a map.
    struct Scene {
        ModelStore::Cast models;
        std::vector<std::uint32_t> people; ///< FigurePass's
        std::vector<std::uint8_t> peopleFaces; ///< which of a lamp's faces each is in, a bit a face
        std::uint8_t others = 0, faces = 0;    ///< and all the rest; all together
        std::optional<std::array<float, 3>> from; ///< the lamp it's round, if it is one
        std::array<float, 4> on{};             ///< what's in it stands on this much of the map: left, top, right, bottom
        std::vector<Point> points; ///< the plain walls' (`solid` of them), then the cards'
        std::uint32_t solid = 0;
        struct Card {
            SDL_Texture* texture = nullptr;
            std::uint32_t first = 0;
            std::array<float, 4> mask{}, place{0, 0, 1, 1};
            bool linear = false;
        };
        std::vector<Card> cards; ///< six points each
        std::uint64_t key = 0;   ///< what it was made of
        bool made = false;       ///< it's of now
        bool dirty = false;      ///< to be drawn
        float clock = -1;        ///< cloth in it waves by this; under 0: it's still
        bool empty() const { return models.empty() && points.empty() && people.empty(); }
        SDL_GPUBuffer* buffer = nullptr;
        SDL_GPUTransferBuffer* staging = nullptr;
        std::uint32_t room = 0;

        void clear();
        /// Something `r` round a point of the map, from `low` to `high`, is put in it: the faces it's in.
        std::uint8_t puts(float x, float y, float r, float low, float high);
        /// An upright box of a line's: `half` to each side of it, up to `height`.
        void box(float ax, float ay, float bx, float by, float half, float height);
    };
    struct Lamp {
        float x = 0, y = 0, z = 0;
        float strength = 0, falloff = 0, reach = 0; ///< its light at squared distance d2: strength / (1 + falloff d2) - 4, 32nds
        std::array<float, 3> colour{};              ///< 0-1
        std::uint32_t owner = 0;
        float distance = 0; ///< from the eye, more for one whose light is nearly out of the view
        float homeX = 0, homeY = 0; ///< where it is on the map; x and y: where its map is drawn from (out of a wall)
        float swayX = 0, swayY = 0; ///< how far its flame has swayed from there just now
        float lift = 0, size = 1;   ///< the sum's: how much brighter where it's weak, and floor(I)
        std::uint16_t row = 0;      ///< its row of the walls' table
    };
    struct Slot {
        Lamp lamp;
        bool on = false;
        float weight = 0;    ///< how much its shadows count
        std::uint64_t place = 0; ///< (what its place comes to)
        float reach = 0;     ///< the furthest it has reached: a flicker makes no other map
        Scene still, moving;
    };
    /// The frame's lamps: the nearest of them get the slots (one that has one keeps it), none `far` off. `lamps` is sorted.
    void pick(std::vector<Lamp>& lamps, float far);
    std::span<Slot, kLamps> slots() { return slots_; }

    /// The sun's (or moon's) light.
    struct Sun {
        bool shines = false;
        std::array<float, 3> way{}; ///< to it, of length 1
        std::array<float, 3> lit{}, less{};
    };
    void setSun(const Sun& sun) { sun_ = sun; }
    const Sun& sun() const { return sun_; }
    Scene& sunStill() { return sunStill_; }
    Scene& sunMoving() { return sunMoving_; }
    /// The sun's map laid round a point.
    void placeSun(float x, float y);
    /// The map's cells under the open sky (256 each way), another `serial` for others.
    void setOpen(const std::vector<std::uint8_t>& open, std::uint64_t serial);

    /// The rest of what the shaders go by.
    struct View {
        float eyeX = 0, eyeY = 0, eyeZ = 0, cos = 1, sin = 0;
        float across = 1, yDepth = 0, yUp = 1; ///< (ModelStore::View's)
        float deep = 1;
        std::array<float, 3> ambient{};
        SDL_Texture* sum = nullptr;  ///< the lights' sum on the floor,
        float floorX = 0, floorY = 0, floorWide = 1, floorHigh = 1; ///< where it lies,
        SDL_Texture* rows = nullptr; ///< and the table of the walls in their way
        SDL_Texture* ways = nullptr; ///< where the lights come from (null: `relief` is 0)
        float relief = 0, hot = 0;
        float above = 0; ///< View3D::above
    };
    void setView(const View& view) { view_ = view; }

    /// The maps that aren't as they should be, drawn: before the view's own pass.
    void draw(SDL_GPUCommandBuffer* cmd, ModelStore* store, SDL_GPUTexture* masks);
    /// For the shadowed shaders in this pass: slots 2 on, and the second fragment uniforms.
    void bind(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass) const;
    /// The store let go of (its buffers in the scenes with it).
    void forget(ModelStore* store);

    /// For the debug log: maps drawn since it was asked last.
    struct Stats {
        int sunStill = 0, sunMoving = 0, lampStill = 0, lampMoving = 0;
    };
    Stats stats;

private:
    ShadowMaps() = default;
    void sendUp(Scene& scene, SDL_GPUCopyPass* copy, ModelStore* store);
    void drawScene(const Scene& scene, SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, ModelStore* store, SDL_GPUTexture* masks, int face);
    std::vector<std::uint32_t> peopleIn_; ///< (drawScene's)
    void drawSun(SDL_GPUCommandBuffer* cmd, Scene& scene, Uint8 layer, ModelStore* store, SDL_GPUTexture* masks);
    void drawLamp(SDL_GPUCommandBuffer* cmd, const Lamp& lamp, Scene& scene, Uint8 layer, ModelStore* store, SDL_GPUTexture* masks);

    static constexpr int kSunSide = 2048, kFace = 384; ///< (view3d_shadows.hlsli's kSunSide, kLampSides)
    static constexpr float kSunDeep = 3000; ///< (near what's high towards the light, far the ground the other way)
    static constexpr float kNear = 5; ///< (view3d_shadows.hlsli's kLampNear)

    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUTexture* sunMap_ = nullptr;   ///< [still, moving]
    SDL_GPUTexture* lampMaps_ = nullptr; ///< [each lamp's still, each one's moving], six ways on each
    SDL_GPUTexture* open_ = nullptr;
    SDL_GPUTexture* white_ = nullptr;
    SDL_GPUSampler* compare_ = nullptr;
    SDL_GPUSampler* linear_ = nullptr;
    SDL_GPUSampler* nearest_ = nullptr;
    SDL_GPUTextureFormat depthFormat_ = SDL_GPU_TEXTUREFORMAT_INVALID;
    SDL_GPUGraphicsPipeline *solidModel_ = nullptr, *cutModel_ = nullptr, *solidFlat_ = nullptr, *cutFlat_ = nullptr;
    std::uint64_t openSerial_ = 0;
    std::vector<std::uint8_t> openCells_; ///< to go up
    bool whiteUp_ = false;

    std::array<Slot, kLamps> slots_;
    Scene sunStill_, sunMoving_;
    Sun sun_;
    std::array<std::array<float, 4>, 3> sunRows_{}; ///< the world to its clip space
    View view_;
};

} // namespace noxsdl

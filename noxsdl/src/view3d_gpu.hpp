// The 3D view's world (view3d.hpp) drawn with a depth buffer, on SDL_Renderer's own GPU device.
//
// SDL_Renderer has no depth buffer, so View3D's triangles go straight to the renderer's
// SDL_GPUDevice instead: into a texture the size of the view, which the renderer then draws
// like any other (the HUD over it). Sprites are the renderer's own textures (their
// SDL_GPUTexture), sampled as they are; material sprites (weapons, armour) through an SDL_GPU
// version of noxsdl's material shader.
//
// Order: the renderer records its work (the floor texture, sprite uploads) into a command buffer
// it submits only when it presents, and ours must run after that work. So before our pass the
// renderer's buffer is submitted (a 1x1 read-back, which submits and waits); then ours.
//
// Drawing: opaque draws first, any order, writing depth, each pixel under the alpha cut-off
// dropped (a sprite's transparent parts don't hide what's behind); then the translucent ones
// (alpha < 255: ghosts, smoke) far to near, blended, testing depth without writing it.
//
// Beside the scene goes a second picture of the same size, what in it shines by itself (flames, sparks, an
// obelisk's panes), black elsewhere, and hidden by what stands before it as in the scene: glow(), for the
// bloom's halo (View3D::addHalo).
#pragma once

#include "sprite_cache.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

namespace noxsdl {

class ShadowMaps;
class ModelStore;
class FirePass;
class WeatherPass;
class SkyPass;
class MistPass;
class FogPass;
class SpellPass;
class WaterPass;

class DepthPass {
public:
    /// Null without the GPU renderer, DXIL shaders or a depth format.
    static std::unique_ptr<DepthPass> create(SDL_Renderer* renderer);
    ~DepthPass();
    DepthPass(const DepthPass&) = delete;
    DepthPass& operator=(const DepthPass&) = delete;

    struct Vertex {
        float x = 0, y = 0, z = 0, w = 1; ///< clip space
        float u = 0, v = 0;               ///< in the texture (0-1)
        float fog = 0;                    ///< how much of the fog colour is added (0-1)
        float r = 1, g = 1, b = 1, a = 1;
    };
    /// What a draw is: the world's textured triangles, or particles (view3d_particle: no
    /// texture, after everything else, testing depth without writing it), or lava
    /// (over the floor's own triangles, `texture` its mask: setLava), or in an ordered frame the dark (laid
    /// over the finished floor and what shines in it: how much of it, by `texture`, stays black). Water: its bed and
    /// its surface, the floor's own triangles again.
    enum class Kind : std::uint8_t { Scene, ParticlesAdded, ParticlesBlended, Lava, Dark, Water };
    /// Seen from above the world is drawn in the 2D view's order: the floor, the walls behind, what hangs on them, then all that stands,
    /// by its depth among its own kind, and last the walls in front, into a picture of their own (front()). In
    /// first person everything is a Thing, and the depth alone says.
    enum class Place : std::uint8_t { Things, Floor, BackWalls, Hangings, FrontWalls };
    static constexpr std::size_t kPlaces = 5;
    /// The part of the depth buffer a place has (near, far): each wholly nearer than the one before it.
    static constexpr std::array<float, 2> depthRange(Place place)
    {
        switch (place) {
        case Place::Floor:
            return {0.75f, 1.0f};
        case Place::BackWalls:
            return {0.6f, 0.75f};
        case Place::Hangings:
            return {0.5f, 0.6f};
        default:
            return {0.0f, 0.5f};
        }
    }
    void setOrdered(bool on) { ordered_ = on; }
    /// The walls in front, of the last ordered render(); null: there were none.
    SDL_Texture* front() const { return frontDrawn_ ? front_ : nullptr; }
    /// A mask's place on the mask atlas (mask()); w 0: none.
    struct MaskRect {
        int x = 0, y = 0, w = 0, h = 0;
    };
    struct Draw {
        SDL_Texture* texture = nullptr;
        const Sprite* sprite = nullptr; ///< for a material sprite's colours and place
        int first = 0;                  ///< triangles: `count` vertices from `first`
        int count = 0;
        bool blend = false;             ///< translucent: after the opaque, far to near
        bool linear = false;            ///< filtered (HD art, the floor); else nearest
        float depth = 0;                ///< for the translucent's order
        Kind kind = Kind::Scene;
        MaskRect mask{};                ///< the sprite's pixels not drawn (its art's baked shadow)
        bool glows = false;             ///< a light's own picture (a flame): its bright parts are in glow()
        /// With shadows: how they fall on it (view3d_shadows.hlsli's `kind`; w 0: not at all), and a picture's place.
        std::array<float, 4> foot{};
        Place place = Place::Things;
    };
    /// This frame's lava (view3d_lava.frag.hlsl): its picture, the map's light, and the shader's numbers.
    struct Lava {
        SDL_GPUTexture* picture = nullptr;
        SDL_GPUTexture* light = nullptr;
        SDL_GPUSampler* repeated = nullptr;
        SDL_GPUSampler* smooth = nullptr;
        float params[20]{};
    };
    void setLava(const Lava& lava) { lava_ = lava; }

    /// This frame's water (view3d_water.hpp), over the floor's own triangles, `texture` the floor's (Kind::Water); null: none.
    void setWater(const WaterPass* water) { water_ = water; }

    /// Something else in the pass, with buffers and pipelines of its own (the models:
    /// view3d_store.hpp), on the same colour and depth.
    class Layer {
    public:
        virtual ~Layer() = default;
        /// Its uploads, before the pass begins.
        virtual void upload(SDL_GPUCommandBuffer* cmd) = 0;
        /// Its draws: the opaque, before the triangles' own, then the `blended`, after them.
        virtual void draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, bool blended) = 0;
        /// And what lies on the floor, over the see-through floors too (water): before the particles.
        virtual void drawOnFloor(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass) = 0;
        /// In an ordered frame, those of one place; and whether it has any there.
        virtual void drawPlace(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, Place place, bool blended) = 0;
        virtual bool has(Place place) const = 0;
    };

    /// Draws the triangles (and `layer`) into a texture `width` x `height` (black where nothing is)
    /// and returns it, for the caller to draw; nullptr if it couldn't.
    SDL_Texture* render(SDL_Renderer* renderer, int width, int height, std::span<const Vertex> vertices,
                        std::vector<Draw>& draws, Layer* layer = nullptr);
    /// What shines by itself in the last render()'s picture, or null (its alpha: what's before it).
    SDL_Texture* glow() const { return glow_; }
    SDL_GPUDevice* device() const { return device_; }
    /// The shadows this frame's drawn with (their maps drawn before it, of `store`'s models); null: none.
    void setShadows(ShadowMaps* shadows, ModelStore* store)
    {
        shadows_ = shadows;
        shadowStore_ = store;
    }
    /// The flames drawn over this frame's world (null: none).
    void setFires(FirePass* fires) { fires_ = fires; }
    /// The sky, where nothing stands before it (null: the fog's colour).
    void setSky(const SkyPass* sky) { sky_ = sky; }
    /// The mist in the exits, over the world and under the flames (null: none).
    void setMist(const MistPass* mist) { mist_ = mist; }
    /// The weather's haze, over the world and that mist (null: none).
    void setFog(const FogPass* fog) { haze_ = fog; }
    /// The spells and blasts, after the flames (null: none).
    void setSpells(SpellPass* spells) { spells_ = spells; }
    /// The rain and the snow, over all of it (null: none).
    void setFalls(const WeatherPass* falls) { falls_ = falls; }
    /// Whether a pass after the world's can read its depth.
    bool depthReadable() const { return depthReadable_; }
    SDL_GPUTextureFormat colourFormat() const;
    SDL_GPUTextureFormat depthFormat() const { return depthFormat_; }
    /// The colour the distance fades to (each vertex's `fog` of it added), and where nothing is.
    void setFogColour(SDL_FColor colour) { fog_ = colour; }
    /// What hides us from third person's camera (view3d_through.hlsli: body, room).
    void setThrough(const std::array<float, 8>& through) { through_ = through; }
    /// Where image `key`'s mask (w x h, nonzero: not drawn; at the sprite's own size, laid over
    /// its whole picture whatever its texture's size) is on the mask atlas, put there (uploaded
    /// at the next render) the first time; none when it's full (then emptied for the next ones).
    MaskRect mask(std::int32_t key, int w, int h, std::span<const std::uint8_t> bits);
    /// The masks forgotten (their images' numbers mean others now).
    void forgetMasks();

private:
    DepthPass() = default;
    bool ensureTargets(SDL_Renderer* renderer, int width, int height);
    bool ensureBuffers(std::uint32_t bytes);
    /// What the renderer has drawn so far, put to the GPU ahead of what we submit next.
    bool submitRenderer(SDL_Renderer* renderer);

    SDL_GPUDevice* device_ = nullptr;
    ShadowMaps* shadows_ = nullptr;
    ModelStore* shadowStore_ = nullptr;
    FirePass* fires_ = nullptr;
    const SkyPass* sky_ = nullptr;
    const MistPass* mist_ = nullptr;
    const FogPass* haze_ = nullptr;
    SpellPass* spells_ = nullptr;
    const WaterPass* water_ = nullptr;
    const WeatherPass* falls_ = nullptr;
    bool depthReadable_ = false;
    /// A pipeline of the scene's: `added` light, else blended.
    SDL_GPUGraphicsPipeline* pipeline(SDL_GPUShader* vertex, SDL_GPUShader* fragment, bool writeDepth, bool added = false,
                                      const SDL_GPUColorTargetDescription* blending = nullptr) const;
    void makeShadowed();
    /// The scene's with shadows (made the first time there are any): [material][blended].
    SDL_GPUGraphicsPipeline* shadowed_[2][2]{};
    bool shadowedTried_ = false;

    SDL_GPUShader* vertex_ = nullptr;
    SDL_GPUShader* plain_ = nullptr;
    SDL_GPUShader* material_ = nullptr;
    SDL_GPUGraphicsPipeline* opaquePlain_ = nullptr;
    SDL_GPUGraphicsPipeline* opaqueMaterial_ = nullptr;
    SDL_GPUGraphicsPipeline* blendPlain_ = nullptr;
    SDL_GPUGraphicsPipeline* blendMaterial_ = nullptr;
    SDL_GPUShader* particle_ = nullptr;
    SDL_GPUShader* lavaShader_ = nullptr;
    SDL_GPUGraphicsPipeline* lavaPipeline_ = nullptr;
    Lava lava_;
    SDL_GPUGraphicsPipeline* particlesAdded_ = nullptr;
    SDL_GPUGraphicsPipeline* particlesBlended_ = nullptr;
    SDL_GPUSampler* nearest_ = nullptr;
    SDL_GPUSampler* linear_ = nullptr;
    SDL_GPUTextureFormat depthFormat_ = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;

    bool ordered_ = false;
    SDL_Texture* front_ = nullptr; ///< made the first time there's a wall in front
    bool frontDrawn_ = false;
    SDL_GPUShader* darkShader_ = nullptr;
    SDL_GPUGraphicsPipeline* darkPipeline_ = nullptr;

    SDL_Texture* scene_ = nullptr; ///< the renderer's texture we draw into
    SDL_Texture* glow_ = nullptr;
    SDL_GPUTexture* depth_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    SDL_Texture* sync_ = nullptr; ///< 1x1: read back to submit the renderer's work, where there's no other way
    SDL_GPUBuffer* vertexBuffer_ = nullptr;
    SDL_GPUTransferBuffer* transfer_ = nullptr;
    std::uint32_t bufferBytes_ = 0;
    SDL_FColor fog_{0, 0, 0, 1};
    std::array<float, 8> through_{};
    // The mask atlas (kMaskSide square, one byte a texel): shelves filled left to right, top to
    // bottom; the masks put since the last render waiting for its copy pass.
    static constexpr int kMaskSide = 2048;
    SDL_GPUTexture* masks_ = nullptr;
    std::unordered_map<std::int32_t, MaskRect> maskPlaces_;
    int shelfX_ = 0, shelfY_ = 0, shelfHeight_ = 0;
    struct PendingMask {
        MaskRect place;
        std::vector<std::uint8_t> bytes;
    };
    std::vector<PendingMask> pendingMasks_;
    SDL_GPUTransferBuffer* maskTransfer_ = nullptr;
    std::uint32_t maskTransferBytes_ = 0;
    bool masksFull_ = false; ///< emptied after this render (its draws' places kept till then)
};

} // namespace noxsdl

// The 3D view's asset pack (view3d_pack.hpp) on the GPU: its meshes and textures in buffers of
// their own, brought in off the frame as a map wants them, and drawn instanced inside the depth
// pass (view3d_gpu.hpp's Layer).
//
// Coming in: a thread reads and unpacks what's wanted, nearest first; the frame copies it up, a
// few megabytes at a time. Until a mesh is all there ready() says no and the view draws the thing
// as it does without a pack, so nothing ever waits for the disk.
//
// Memory: a texture comes without its top levels first (a sixteenth of it, so all of a map is there
// soon), and with them once something it's on is near enough to show them: how fine, by the texels
// a unit of the mesh has and the pixels a unit covers. What nobody has looked at for a while gives
// its top levels back when the room is wanted, and what no map uses goes, longest unused first.
//
// A frame: begin(), add() for each model in view, then the depth pass calls
// upload() and draw().
// Each part of a mesh is one draw however many stand about: an instance is its matrix. The map's
// light is one small texture round the eye, worked out only where a model stands.
#pragma once

#include "view3d_gpu.hpp"
#include "view3d_pack.hpp"
#include "view3d_worn.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <vector>

namespace noxsdl {

class ShadowMaps;
class FigurePass;
class FarFloor;
class FarLight;

class ModelStore final : public DepthPass::Layer {
    friend class FigurePass; // (what it draws is here)

public:
    /// Null when its pipelines or buffers couldn't be made.
    static std::unique_ptr<ModelStore> create(const DepthPass& pass, AssetPack& pack);
    ~ModelStore() override;
    ModelStore(const ModelStore&) = delete;
    ModelStore& operator=(const ModelStore&) = delete;

    /// What a map uses, each mesh once, nearest first: brought in in that order. What it doesn't use stops
    /// coming in, and may go. `lava`: its floor has some.
    void wantForMap(std::span<const std::uint32_t> meshes, bool lava);
    /// The mesh is all there. If not, and it isn't on its way, it's sent for (a thing the map's
    /// own objects didn't have: one the server made).
    bool ready(std::uint32_t mesh);
    /// Everything sent for is there.
    bool settled() const { return waiting_ == 0; }

    /// A model's place: its space (Y up) to the world's (x, y on the map, height), a row each.
    struct Matrix {
        std::array<float, 12> m{1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0};
        /// Turned `yaw` degrees clockwise on the map at (x, y), `up` off the floor, `size` times as large
        /// (`tall`: that again upward), turned over left to right first with `mirror`.
        static Matrix stood(float x, float y, float up, float yaw, float size = 1, float tall = 1, bool mirror = false);
        /// `inner` first, then this.
        Matrix after(const Matrix& inner) const;
        /// A pose's: about `origin`.
        static Matrix posed(const AssetPack::Pose& pose, const float (&origin)[3]);
    };

    /// The view's numbers, as View3D::drawDepth has them.
    struct View {
        float eyeX = 0, eyeY = 0, eyeZ = 0;
        float aboutX = 0, aboutY = 0; ///< what it looks at from above, else the eye (View3D::top_)
        float cos = 1, sin = 0;
        float across = 1;                         ///< across to clip x
        float ownLens = 1;                        ///< our own body's lens to the world's (View3D::ownFocal)
        float yDepth = 0, yUp = 1;                ///< depth and up to clip y
        float zDepth = 1, zNear = 0;              ///< depth to clip z: times, plus
        float high = 1;                           ///< in pixels
        float fogEnd = 3000, fogLength = 1200;    ///< the distance all is fog at, and the fade's length
        float clock = 0;                          ///< seconds, round again every FirePass::kRound: cloth waves by it
        std::array<float, 2> close{};    ///< and what the camera's all but in (close)
    std::array<float, 8> through{}; ///< what hides us from the camera (view3d_through.hlsli: body, room)
    };
    void begin(const View& view);
    /// What far things fade to: the sky's colours at the horizon and at the top.
    void setFog(SDL_FColor horizon, SDL_FColor top)
    {
        fog_ = horizon;
        sky_ = top;
    }
    /// A mesh in the view this frame (it must be ready): `poses` by node, those not in it at rest.
    /// `reach`: how far on the map it gets from (x, y), for the light. `light`: instead of the map's.
    void add(std::uint32_t mesh, const Matrix& at, std::span<const AssetPack::Pose> poses, bool mirrored, float x, float y,
             float reach, float alpha = 1, const std::optional<std::array<std::uint8_t, 3>>& light = std::nullopt, float shine = 1,
             const std::array<std::array<std::uint8_t, 3>, 2>& dyes = {{{255, 255, 255}, {255, 255, 255}}});
    /// One past the near world: the light on it is the map's own there (setFarLight).
    void addFar(std::uint32_t mesh, const Matrix& at, bool mirrored, bool selfLit, float shine,
                const std::array<std::array<std::uint8_t, 3>, 2>& dyes);
    /// `shine` above: how strongly what glows of it does; `dyes`: the colours of what waves of it and of the rest.
    /// Where what's added from now on belongs in an ordered frame (DepthPass::Place), between which places on the map
    /// from west to east it's drawn at all, and whether one with an alpha under 1 is seen through (else only its
    /// see-through parts are). Set back by begin().
    struct Where {
        DepthPass::Place place = DepthPass::Place::Things;
        float left = -1e9f, right = 1e9f;
        bool fades = false;
    };
    void setWhere(const Where& where) { where_ = where; }
    /// This frame's drawn in the places' order (DepthPass::setOrdered).
    void setOrdered(bool on) { ordered_ = on; }
    /// The map's light wanted within `reach` of a point (add() asks for its own): the lava floor's.
    void wantLight(float x, float y, float reach);
    /// The map's own light, and its ambient light now: what's lit further than kLit from what the view's about is lit by it.
    void setFarLight(const FarLight* light, const std::array<std::uint8_t, 3>& ambient)
    {
        farLight_ = light;
        farAmbient_ = ambient;
    }
    /// The ground past the near one (null: none).
    void setFarFloor(FarFloor* floor) { farFloor_ = floor; }
    /// How far the lava has flowed (each frame, before upload): the game's time in seconds.
    void flow(double seconds);
    /// What the depth pass draws the lava floor with: the floor's picture and the lava's mask both start at (x, y) on the
    /// map, `side` and `maskSide` units large. False while the lava's picture isn't there.
    bool lava(DepthPass::Lava& out, float x, float y, float side, float maskSide);
    /// The map's light at a point (0-255 each), asked for by upload() where models stand; null: full light.
    void setLight(std::function<std::array<std::uint8_t, 3>(float x, float y)> light) { light_ = std::move(light); }

private:
    struct Instance {
        std::array<float, 12> m;
        float look[4];
        float shine;
        std::uint8_t dyes[2][4];
        float columns[2]; ///< the places on the map, west to east, it's drawn between
    };
    struct DrawCall {
        std::uint32_t submesh = 0;
        std::uint32_t first = 0, count = 0;
        bool mirrored = false;
        std::uint8_t place = 0; ///< DepthPass::Place, or kFading
    };
    /// Things seen through as a whole for the moment, drawn with the see-through parts of the others.
    static constexpr std::uint8_t kFading = DepthPass::kPlaces;

public:
    /// A wall's or a building's: there whole however near the camera is (View::close).
    void keepWhole(std::uint32_t mesh)
    {
        whole_.resize(std::max<std::size_t>(whole_.size(), mesh + std::size_t{1}));
        whole_[mesh] = 1;
    }
    /// What's drawn into a shadow map (view3d_shadows.hpp): models put in it, kept till it's emptied.
    class Cast {
    public:
        void clear()
        {
            keys_.clear();
            list_.clear();
        }
        bool empty() const { return keys_.empty(); }

    private:
        friend class ModelStore;
        std::vector<std::uint32_t> keys_;
        std::vector<Instance> list_;
        std::vector<DrawCall> calls_;
        SDL_GPUBuffer* instances_ = nullptr;
        SDL_GPUTransferBuffer* staging_ = nullptr;
        std::uint32_t room_ = 0;
    };
    /// A mesh put in it (it must be ready), as add() takes it.
    void cast(Cast& to, std::uint32_t mesh, const Matrix& at, std::span<const AssetPack::Pose> poses);
    /// Its instances on their way to the GPU, and drawn with these: something solid, and something with holes (its
    /// texture in the first of two samplers, its cut-off in the fragment uniforms' first number).
    void sendUp(Cast& cast, SDL_GPUCopyPass* copy);
    void drawCast(const Cast& cast, SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUGraphicsPipeline* solid,
                  SDL_GPUGraphicsPipeline* cut);
    void release(Cast& cast);
    /// The vertices' and the instances' layouts and the stride of each, for a pipeline that draws a Cast: place, texture
    /// coordinates, the matrix's rows.
    static SDL_GPUVertexInputState castLayout();
    /// The shadows the models are drawn with; null: none.
    void setShadows(const ShadowMaps* shadows) { shadows_ = shadows; }
    /// Whether the shadows' shaders light what's drawn, by the lights' sum: the diamonds aren't looked at for it.
    void setFine(bool fine) { fine_ = fine; }
    /// The characters drawn with the models (null: none).
    void setFigures(FigurePass* figures) { figures_ = figures; }
    FigurePass* figures() const { return figures_; }
    /// What of a player's clothes lies under others, known for each once it's ready(); null: no player in the pack.
    const WornCuts* cuts() const { return cuts_.get(); }

    void upload(SDL_GPUCommandBuffer* cmd) override;
    void draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, bool blended) override;
    void drawOnFloor(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass) override;
    void drawPlace(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, DepthPass::Place place, bool blended) override;
    bool has(DepthPass::Place place) const override;

    /// For the debug log.
    struct Stats {
        std::uint32_t instances = 0, draws = 0, triangles = 0, lightSamples = 0;
        std::uint64_t bytes = 0, limit = 0, sentFor = 0;
        double addMs = 0, uploadMs = 0, longestMs = 0; ///< (the longest of the uploads)
    };
    const Stats& stats() const { return stats_; }
    void countAfresh() { stats_ = {.bytes = stats_.bytes, .limit = stats_.limit, .sentFor = stats_.sentFor}; }

private:
    ModelStore(SDL_GPUDevice* device, AssetPack& pack);
    enum class State : std::uint8_t { None, Queued, Coming, Resident, Failed };
    /// A geometry or a texture, on its way or there.
    struct Asset {
        State state = State::None;
        bool wanted = false;          ///< the map uses it
        bool changing = false;        ///< another version of the texture is on its way, this one drawn till then
        std::uint8_t dropped = 0;     ///< a texture's mip groups left out (the largest)
        std::uint8_t need = 0;        ///< at most this many may be, by what was drawn at `needAt`
        std::uint64_t needAt = 0;
        std::uint32_t bytes = 0;      ///< held (0: not there)
        std::uint32_t coming = 0;     ///< and the other version's
        std::uint64_t used = 0;       ///< the frame it was last asked for
        SDL_GPUTexture* texture = nullptr;
        SDL_GPUBuffer* vertices = nullptr;
        SDL_GPUBuffer* indices = nullptr;
    };
    struct Job {
        bool texture = false;
        std::uint32_t id = 0;
        std::uint8_t drop = 0;
        bool change = false;      ///< the texture is there, this is another version of it
    };
    /// What the thread has read, going up in the frames.
    struct Load {
        Job job;
        bool ok = false;
        std::vector<std::vector<std::uint8_t>> parts; ///< a texture's groups, or the vertices and the indices
        SDL_GPUTexture* surface = nullptr; ///< what it goes into, the asset's from its first frame on
        SDL_GPUBuffer* vertices = nullptr;
        SDL_GPUBuffer* indices = nullptr;
        std::size_t part = 0;     ///< where the copying is
        std::uint32_t level = 0;  ///< within the part's levels
        std::size_t at = 0;       ///< bytes into the part (a level's start, a buffer's place)
        std::uint32_t row = 0;    ///< block rows of the level done
        std::uint32_t mip = 0;    ///< the texture's level
        bool packed = false;      ///< a zone picture, made BC4 (packZones)
    };
    /// A piece of a load on its way from the staging buffer.
    struct Copy {
        Uint32 offset = 0;
        Uint32 texels = 0; ///< a row's
        SDL_GPUTextureRegion texture{};
        SDL_GPUBufferRegion buffer{};
    };

    /// The parts of a mesh where they stand, to `keys` and `list`.
    void place(std::vector<std::uint32_t>& keys, std::vector<Instance>& list, std::uint32_t mesh, const Matrix& at,
               std::span<const AssetPack::Pose> poses, bool mirrored, const float (&look)[4], float shine = 0,
               const std::array<std::array<std::uint8_t, 3>, 2>& dyes = {{{255, 255, 255}, {255, 255, 255}}});
    /// The instances by what they're of, into a staging buffer (made larger when it's too small), and the draws they
    /// make; how many bytes.
    std::uint32_t sortInstances(const std::vector<std::uint32_t>& keys, const std::vector<Instance>& list, std::vector<DrawCall>& calls,
                                SDL_GPUBuffer*& instances, SDL_GPUTransferBuffer*& staging, std::uint32_t& room, bool ordered = false);
    /// The draws of the places the bits of `places` say.
    void drawCalls(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, std::uint32_t places, bool blended);
    bool makePipelines(SDL_GPUShader* fragment, SDL_GPUGraphicsPipeline* (&out)[2][3]) const;

    /// A part's textures: its own, what shines of it, the lava's, a figure's two (kNone where it has none).
    std::array<std::uint32_t, 7> texturesOf(const AssetPack::Submesh& s) const;
    bool ready(const AssetPack::Mesh* mesh); ///< (null: the lava's picture)
    Asset& asset(bool texture, std::uint32_t id) { return (texture ? textures_ : geometries_)[id]; }
    void send(bool texture, std::uint32_t id, std::uint8_t drop, bool first);
    /// The texture without all the levels it can do without.
    std::uint8_t least(std::uint32_t id) const { return static_cast<std::uint8_t>(pack_.textures()[id].groups.size() - 1); }
    /// A mesh drawn there this frame: how fine its textures have to be. `reach`: how far on the map it gets from its place.
    void noteNeed(std::uint32_t mesh, const Matrix& at, float reach, float lens = 1);
    void need(std::uint32_t texture, std::uint8_t drop);
    /// The textures drawn this frame that are too coarse sent for, those that are finer than they need be given up for them.
    void refine();
    void change(std::uint32_t id, std::uint8_t drop);
    /// A geometry's submeshes' texels (the thread's, as it's read).
    void measure(std::uint32_t geometry, const Load& load);
    /// Room for `bytes` more: what's longest unused let go, never what the map uses.
    bool makeRoom(std::uint64_t bytes);
    void release(Asset& a);
    std::uint32_t textureBytes(std::uint32_t id, std::uint8_t drop) const;
    void run(std::stop_token stop);
    /// The GPU object a load goes into (the thread's).
    void create(Load& load);
    /// A load's next bytes into the staging buffer (from `used`).
    /// False when the budget is used up before it's done.
    bool stage(Load& load, std::uint8_t* staging, std::uint32_t& used);
    void placeLight(SDL_GPUCopyPass* copy);

    static constexpr std::uint32_t kStaging = 16u << 20; ///< copied up a frame, at most (budget_: this frame's)
    static constexpr int kLightSide = 128;              ///< diamonds of 23 units, round what the view's about
    static constexpr int kMapSide = 512, kMapLeft = -256; ///< and of the whole map's texture (FarLight's)
    static constexpr float kLit = 760, kLitOver = 180;  ///< the frame's light goes over into the map's over this much before

    SDL_GPUDevice* device_ = nullptr;
    AssetPack& pack_;
    SDL_GPUShader* vertexShader_ = nullptr;
    SDL_GPUShader* fragmentShader_ = nullptr;
    /// By [blended][sides: 0 its front, 1 its front when mirrored, 2 both].
    SDL_GPUGraphicsPipeline* pipelines_[2][3]{};
    SDL_GPUGraphicsPipeline* shadowed_[2][3]{}; ///< the same with shadows: made the first time there are any
    bool shadowedTried_ = false;
    bool fine_ = false;
    const ShadowMaps* shadows_ = nullptr;
    FigurePass* figures_ = nullptr;
    std::unique_ptr<WornCuts> cuts_;
    SDL_GPUTextureFormat colourFormat_ = SDL_GPU_TEXTUREFORMAT_INVALID, depthFormat_ = SDL_GPU_TEXTUREFORMAT_INVALID;
    SDL_GPUSampler* smooth_ = nullptr;
    SDL_GPUSampler* nearest_ = nullptr;
    SDL_GPUSampler* lightSampler_ = nullptr;
    SDL_GPUSampler* repeated_ = nullptr;
    SDL_GPUTexture* white_ = nullptr;
    SDL_GPUTexture* black_ = nullptr;
    SDL_GPUTexture* lightTexture_ = nullptr;
    SDL_GPUTransferBuffer* staging_ = nullptr;
    SDL_GPUTransferBuffer* lightStaging_ = nullptr;
    SDL_GPUBuffer* instances_ = nullptr;
    SDL_GPUTransferBuffer* instanceStaging_ = nullptr;
    std::uint32_t instanceRoom_ = 0;
    bool whiteUp_ = false;

    std::vector<Asset> geometries_, textures_;
    std::vector<std::pair<const AssetPack::Mesh*, const AssetPack::Submesh*>> submeshes_; ///< by their number
    std::vector<std::uint8_t> whole_; ///< by mesh: keepWhole's
    std::uint64_t bytes_ = 0;     ///< on the GPU, or on its way there
    std::uint64_t limit_ = 0;
    std::uint64_t frame_ = 0;
    std::uint32_t waiting_ = 0;   ///< sent for and not there
    std::vector<Load> arriving_;  ///< the frame's: read, being copied up
    std::vector<float> fineness_; ///< a submesh's: how much of its picture's side a unit of it takes (0: nothing)
    std::vector<std::vector<std::uint32_t>> partsOf_; ///< a geometry's submeshes
    std::vector<std::uint32_t> noted_;  ///< this frame's textures with a need
    std::uint32_t budget_ = 4u << 20;
    std::uint64_t uploadedNs_ = 0;      ///< the last upload()
    std::uint64_t changing_ = 0;        ///< bytes of other versions on their way
    std::uint64_t shortAt_ = 0;         ///< the frame there was no room at

    // This frame's.
    View view_;
    SDL_FColor fog_{0, 0, 0, 1};
    SDL_FColor sky_{0, 0, 0, 1};
    std::vector<std::uint32_t> keys_; ///< an instance's submesh, twice, plus 1 mirrored (and as many again for each place)
    Where where_;
    bool ordered_ = false;
    bool fading_ = false; ///< something of it fades as a whole
    std::vector<Instance> list_;
    std::vector<std::uint32_t> starts_;
    std::vector<DrawCall> calls_;
    std::vector<Matrix> nodeAt_;
    std::vector<std::array<float, 3>> origins_;
    std::vector<Copy> copies_;
    std::function<std::array<std::uint8_t, 3>(float, float)> light_;
    std::vector<std::uint8_t> lightWanted_;
    std::array<float, 4> drift_{}; ///< the lava's layers: how far each has gone, in pictures
    std::array<float, 4> more_{};  ///< its pictures a unit, how strongly it shines, the third layer
    int lightU_ = 0, lightV_ = 0; ///< the corner of the light round it, in diamonds
    const FarLight* farLight_ = nullptr;
    std::array<std::uint8_t, 3> farAmbient_{255, 255, 255};
    std::uint32_t farVersion_ = 0;       ///< what the texture has (0: nothing)
    std::array<std::uint8_t, 3> farHad_{};
    int hadU_ = 0, hadV_ = 0;            ///< where the frame's light was put last
    SDL_GPUTransferBuffer* farStaging_ = nullptr;
    FarFloor* farFloor_ = nullptr;
    Stats stats_;

    // The thread's.
    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::deque<Job> jobs_;
    std::vector<Load> done_;
    std::uint64_t readAhead_ = 0; ///< bytes read and not yet copied up
    std::jthread thread_;
};

} // namespace noxsdl

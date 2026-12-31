// The 3D view's asset pack (models3d.nxm, an optional download beside the game): the meshes and
// textures of things, doors, walls and buildings, what each stands for, and how it stands. This
// reads its index and hands out its data; view3d_store.hpp has it on the GPU.
//
// Version 2 (little-endian):
//   "NXMODELS", u32 version, u64 index offset, u32 index bytes stored, u32 unpacked
//   the data: each blob by itself (zstd), so a model is read when it's wanted, never the file whole
//   the index (zstd): chunks {char tag[4], u32 bytes, payload}; an unknown tag is passed over, so
//   a later pack (skins, clips, zone images) is still read by this build, without them
//     INFO  str built
//     BLOB  u32 n, {u64 offset, u32 stored, u32 raw, u8 codec (0 as it is, 1 zstd)}
//     TEXS  u32 n, {u32 width, height, u8 format (0 BC7, 2 a byte a texel, 3 BC4, 4 BC5), u8 role (0 colour; 3 one
//           kept in two, the second the next one, whose role is 4: Texture::Role), u8 mip levels,
//                   u8 groups, {u32 blob, u8 levels}}: the largest levels first, a group's
//           together, so the top ones can be left out where memory is short
//     GEOM  u32 n, {u32 vertices, u32 indices, u8 bytes an index (2 or 4), u32 vertex blob, u32
//                   index blob, u32 skin blob (none: 0xFFFFFFFF)}
//     MESH  u32 n, {str name, u32 geometry, f32 lo[3], hi[3],
//                   u16 nodes {str name, i16 parent, f32 origin[3]},
//                   u16 submeshes {u16 node, u32 texture (none: 0xFFFFFFFF), u8 flags, f32 cut-off,
//                                  f32 colour[3], u32 first index, u32 indices, u32 first vertex},
//                   u16 hole points {f32 x y} (the floor open there, map units from the origin)}
//     THNG  u32 n, {str name, u8 flags, u16 variants {u8 picture kind, u8 group, i16 frame, u32 mesh,
//                   u32 far mesh (none: 0xFFFFFFFF), f32 yaw, size, u8 mirror, f32 dx, dy, up,
//                   u16 poses {u16 node, f32 quaternion[4], f32 move[3]},
//                   u16 fires {f32 x y z width height u32 own} (flames on it, in the model's space)}}
//     WALL  u32 n, {str wall set, f32 half its thickness}
//     PLAC  u32 n, {u32 mesh, u32 far mesh, f32 x, y, yaw, u8 flags (1: in place of the floor's
//                   painted facades; 2: with a floor of its own), u16 pieces {str name, f32 x, y}, u16 tiles {str floor, f32 x, y},
//                   u16 hidden outlines {u16 points {f32 x, y}}}
//     GLOW  u32 n, {u32 mesh, u16 submesh, u32 texture} (what of the submesh shines by itself, in its colour at
//           full strength, black elsewhere: Submesh::glow)
//     SHIN  u32 n, {u32 thing, u16 variant, f32 strength} (Variant::shine; 1 where it isn't said)
//     LAVA  u32 texture, f32 units it repeats after, u16 n {str floor} (the floors it's the lava of: Lava)
//     SPOT  u32 n, {u32 of the PLAC before it, f32 x, y, f32 over east, south, up} (Placement::Spot)
//     FIRE  u32 n, {str thing, u8 flags (Flame::Flags), u8 core[3], body[3], tip[3], f32 width, height} (how a thing's
//           fires burn; the size is a free flame's, which stands by itself: Flame)
//     FIGR  u32 n, {u32 moves' blob, str name, f32 height, u16 joints {str name, i16 parent, f32[12] the inverse of its rest}, u16 body
//           parts {str name} (the bare body's submeshes), u16 clips {str name, u16 keys, u8 goes round, u8 samples a key, i16 layer drawn alone (-1),
//           u16 samples, u32 track}, u16 layers {str name, u32 mesh, u32 normals' texture, u32 zones' texture, f32 pull, f32 highlight, f32 its
//           power, u64 body parts hidden, u8 marks (1 only in some clips, 2 f32[3] the highlight's colour follows, 4 then u64 which clips, a bit each), u16 covers {u16 layer}, u16 moves {u16 clip, u8 joints {u8 joint}, u16 samples, u32 track},
//           u8 held {u8 joint}}} (characters: Figure; the player's body is "Player", a creature's its thing's name). A track is where in the moves its samples begin; a sample is f32[7] for each joint, a turn
//           (x y z w) and a place, from its parent's
//     VIEW  u32 n, {str one of FIGR's before it, f32 how far off its pictures were taken from, in its size in them, f32 that size, f32 how far its foot is under their middle} (Figure::from; where it isn't said 120, 1, 20)
//     CUTS  u32 n, {str one of FIGR's before it, u16 its layer, u16 the one over it, u32 blob} (Figure::Layer::Cut)
//     LIFT  u32 n, {u32 of the PLAC before it, f32 x, y, cell, u16 across, down, i16[3] a place} (the
//           building's stairs: Placement::Stairs)
//   vertex: f32 x y z, s8 normal[4], f32 u v (24 bytes); str: u16 bytes, UTF-8
//   a figure's (GEOM's skin blob is its vertex blob): then u8 joints[4], u8 weights[4] (32 bytes), and normal[3] is which way the
//           normal picture's up goes; its TEXS: the normals' third number is the soft shade, the zones' format is 2, a byte a texel
//   normal[3]: cloth that waves: how far from where it hangs, 0-31, and 32 times which way it does, in eighths of a
//           turn from X to Z; 0: it's still
//
// A model is in its own space: Y up, its front along +Z, its origin on the ground, about a world
// unit a unit. Turned `yaw` degrees clockwise on the map and stood `up` at (ox, oy): world
// (ox + X cos a - Z sin a, oy + X sin a + Z cos a, up + Y).
//
// Version 1 (view3d_models.hpp) is taken as well, as the same thing.
#pragma once

#include "view3d_models.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace noxsdl {

class AssetPack {
public:
    static constexpr std::uint32_t kNone = 0xFFFFFFFFu;

    struct Vertex {
        float x = 0, y = 0, z = 0;
        std::int8_t normal[4]{};
        float u = 0, v = 0;
    };
    static_assert(sizeof(Vertex) == 24);

    enum class Format : std::uint8_t { Bc7 = 0, Rgba8 = 1, R8 = 2, Bc4 = 3, Bc5 = 4 };
    /// A 4 x 4 block's bytes, 0 for a format that has none.
    static constexpr std::uint32_t blockBytes(Format f) { return f == Format::Bc4 ? 8 : f == Format::Bc7 || f == Format::Bc5 ? 16 : 0; }
    struct MipGroup {
        std::uint32_t blob = 0;
        std::uint8_t levels = 0;
        std::uint32_t bytes = 0; ///< unpacked
    };
    struct Texture {
        std::uint32_t width = 0, height = 0;
        Format format = Format::Bc7;
        /// (Role) A picture kept in two packs far smaller than as one of BC7 and takes less of the GPU's memory: a solid
        /// colour picture as how bright it is, (red + twice green + blue) / 4, and half as large its colour, red - blue
        /// and green - (red + blue) / 2, each halved about 128; a normal picture as its two channels and half as large
        /// its soft shade. The shaders put them together (view3d_in_two.hlsli).
        static constexpr std::uint8_t kInTwo = 3, kSecond = 4;
        std::uint8_t role = 0;
        std::uint8_t levels = 0;
        bool nearest = false; ///< (a version 1 pack's broad surfaces)
        std::vector<MipGroup> groups;
    };
    /// A kept-in-two picture's second, the next one (kNone: it's whole).
    std::uint32_t secondOf(std::uint32_t texture) const
    {
        return texture != kNone && textures_[texture].role == Texture::kInTwo ? texture + 1 : kNone;
    }
    struct Geometry {
        std::uint32_t vertices = 0, indices = 0;
        std::uint8_t indexBytes = 2;
        std::uint32_t vertexBlob = 0, indexBlob = 0, skinBlob = kNone;
        std::uint32_t bytes = 0; ///< vertices and indices, unpacked
        std::uint32_t stride() const { return skinBlob == kNone ? sizeof(Vertex) : sizeof(Vertex) + 8; } ///< (with its joints and weights)
    };
    /// A part that can move by itself (a lid, a wheel, a door's leaf).
    struct Node {
        std::string name;
        int parent = -1;
        float origin[3]{}; ///< from its parent's, in the model's space
    };
    enum SubmeshFlags : std::uint8_t { CutOut = 1, TwoSided = 2, Blended = 4, Unlit = 8, Molten = 16, Sheet = 32 }; ///< (Molten: lava; Sheet: a natural stone wall's, its picture going on from wall to wall: kSheetUnits)
    static constexpr float kSheetUnits = 160; ///< a Sheet's picture is this wide and high in the world, and goes round
    struct Submesh {
        std::uint16_t node = 0;
        std::uint32_t texture = kNone;
        std::uint8_t flags = 0;
        float cutoff = 0.5f;
        float colour[3]{1, 1, 1};
        std::uint32_t first = 0, count = 0, vertex = 0;
        std::uint32_t glow = kNone; ///< a texture: what of it shines by itself
        std::uint32_t normals = kNone, zones = kNone; ///< a figure's
    };
    /// A flame: its foot in the model's space, and how large its picture shows it.
    struct Fire {
        float x = 0, y = 0, z = 0, width = 0, height = 0;
        std::uint32_t own = 0; ///< 1: cut out of the thing's own picture (a torch's); 0: one of the game's flames
    };
    struct Mesh {
        std::string name;
        std::uint32_t geometry = 0;
        float lo[3]{}, hi[3]{};
        std::vector<Node> nodes;
        std::vector<Submesh> submeshes;
        std::vector<SDL_FPoint> hole;
        std::uint32_t firstSubmesh = 0; ///< its submeshes' numbers in the whole pack
    };
    struct Pose {
        std::uint16_t node = 0;
        float q[4]{0, 0, 0, 1}; ///< x y z w, about its origin
        float move[3]{};
    };
    /// Which picture of a thing a variant stands for: any, `images[frame]`,
    /// `animations[group].frames[frame]`, or the state animation's of slot `group`.
    enum class Picture : std::uint8_t { Any = 0, Image = 1, Animation = 2, State = 3 };
    struct Variant {
        Picture picture = Picture::Any;
        std::uint8_t group = 0;
        std::int16_t frame = -1; ///< -1: any of the group's
        std::uint32_t mesh = kNone, farMesh = kNone;
        float yaw = 0; ///< degrees clockwise on the map
        float size = 1;
        bool mirror = false; ///< turned over left to right (its own, before it's turned)
        float dx = 0, dy = 0, up = 0;
        std::vector<Pose> poses;
        std::vector<Fire> fires; ///< the flames painted in the picture
        float shine = 1; ///< how strongly what glows of it does in this picture (an obelisk's charge)
    };
    enum ThingFlags : std::uint8_t { Door = 1, Hung = 2, SelfLit = 4, FiresIfLit = 8 }; ///< (the last: its flames only while it's lit, whatever the picture)
    struct Thing {
        std::string name;
        std::uint8_t flags = 0;
        bool wallLight = false; ///< a torch or sconce on a wall
        bool barrel = false;    ///< a barrel standing upright
        std::vector<Variant> variants;
        /// The variant for a picture (`Any` for the still), or null: its own, its group's any, the thing's any.
        const Variant* find(Picture picture, std::uint8_t group, std::int16_t frame) const;
    };
    /// A model standing in a map in place of its pieces, where the map has all of them there.
    struct Placement {
        std::uint32_t mesh = kNone, farMesh = kNone;
        float x = 0, y = 0, yaw = 0;
        bool facade = false;  ///< in place of the floor's painted facades
        bool floored = false; ///< its floor is its own: the map's is open there (else filled with ground)
        struct Piece {
            std::string name;
            float x = 0, y = 0;
        };
        std::vector<Piece> pieces; ///< things
        std::vector<Piece> tiles;  ///< floor tiles, by their type's name
        std::vector<std::vector<SDL_FPoint>> hidden; ///< the floor not drawn in these
        /// Its stairs, which the map has flat: a grid on the map (`cell` units apart, from x, y), and at each
        /// place how far over east, south and up who's there stands on them (32 a unit). Empty: none.
        struct Stairs {
            float x = 0, y = 0, cell = 0;
            std::size_t across = 0, down = 0;
            std::vector<std::array<std::int16_t, 3>> over;
        } stairs;
        /// A place on the map where a thing (a flame in a bowl of the front's) is drawn as far over as its picture shows it.
        struct Spot {
            float x = 0, y = 0;
            float east = 0, south = 0, up = 0;
        };
        std::vector<Spot> spots;
    };

    /// The lava floor's picture: it repeats every `units` each way (no texture: none).
    struct Lava {
        std::uint32_t texture = kNone;
        float units = 1;
        std::vector<std::string> floors;
    };

    /// How a thing's fires burn (THNG has where they are on its model).
    struct Flame {
        enum Flags : std::uint8_t { Free = 1, Smokes = 2, Sparks = 4, Faint = 8 }; ///< (the first: a flame by itself, a thing without a model)
        std::uint8_t flags = 0;
        std::array<std::uint8_t, 3> core{0xfb, 0xe7, 0x9c}, body{0xf6, 0xa0, 0x16}, tip{0xc9, 0x3b, 0x1b};
        float width = 0, height = 0;
    };

    /// A character: the joints, what it's drawn of, and its moves (view3d_figures.hpp).
    struct Figure {
        struct Joint {
            std::string name;
            int parent = -1;
            std::array<float, 12> inverse{}; ///< the model's space to the joint's, at rest: a row each
        };
        struct Clip {
            std::string name;
            std::uint16_t keys = 0;
            bool loop = false;
            float seconds = 0; ///< a loop at its own pace, not its pictures': so long (its last sample is its first); 0: the pictures'
            std::uint8_t perKey = 1;
            int layer = -1; ///< drawn alone in it
            std::uint16_t samples = 0;
            std::uint32_t track = 0;
        };
        /// How a held thing's own joints go in a clip, in place of the clip's.
        struct Move {
            std::uint16_t clip = 0;
            std::vector<std::uint8_t> joints;
            std::uint16_t samples = 0;
            std::uint32_t track = 0;
        };
        struct Layer {
            std::string name;
            std::uint32_t mesh = kNone;
            float pull = 0;                 ///< how much nearer its depth counts
            float highlight = 0, power = 1;
            std::array<float, 3> tint{1, 1, 1}; ///< the highlight's own colour
            std::uint64_t hides = 0;        ///< parts of the body, a bit each
            std::uint64_t clips = ~std::uint64_t{0}; ///< it's drawn in these alone, a bit each (those past the 64th: always)
            std::vector<std::uint16_t> covers;
            std::vector<Move> moves;
            std::vector<std::uint8_t> held; ///< the joints it hangs on
            /// What of it isn't drawn under another layer: a bit for each of its mesh's triangles, in their order.
            struct Cut {
                std::uint16_t under = 0;
                std::uint32_t blob = kNone;
            };
            std::vector<Cut> cuts;
        };
        std::string name;
        float height = 0;
        float from = 120, size = 1; ///< its pictures (the 2D view's): how large it is in them (at its foot, 1: a unit a pixel), and taken from how far off in that size
        float under = 20;           ///< and how far under where the lens looked its foot was: what's high is less pushed up than if that had been its foot
        std::vector<Joint> joints;
        std::vector<std::string> parts;
        std::vector<Clip> clips;
        std::vector<Layer> layers;
        std::vector<std::array<float, 7>> samples;
        /// The clip of this name, by number; -1: none.
        int clip(std::string_view named) const;
    };

    /// The pack's index read (null, logged, if it isn't one).
    static std::unique_ptr<AssetPack> open(const std::filesystem::path& path);
    AssetPack(const AssetPack&) = delete;
    AssetPack& operator=(const AssetPack&) = delete;

    /// A blob unpacked into `out`. Any thread (one at a time).
    bool read(std::uint32_t blob, std::vector<std::uint8_t>& out);

    const Thing* find(std::string_view name) const;
    std::span<const Thing> things() const { return things_; }
    std::span<const Mesh> meshes() const { return meshes_; }
    std::span<const Geometry> geometries() const { return geometries_; }
    std::span<const Texture> textures() const { return textures_; }
    std::span<const Placement> placements() const { return placements_; }
    std::span<const Figure> figures() const { return figures_; }
    /// The figure of a thing's name, by number ("Player": everyone who has the player's body); -1: none.
    int figure(std::string_view thing) const;
    std::uint32_t submeshes() const { return submeshes_; }
    const Lava& lava() const { return lava_; }
    /// Null: nothing said of it.
    const Flame* flame(std::string_view thing) const;
    /// Half a wall set's thickness, or 0 if it isn't known.
    float wallHalf(std::string_view set) const;
    const std::string& built() const { return built_; }
    /// The version 1 pack it was read from (its held items are drawn from it), else null.
    ModelPack* first() const { return first_.get(); }

private:
    AssetPack() = default;
    struct Blob {
        std::uint64_t offset = 0;
        std::uint32_t stored = 0, raw = 0;
        enum class Codec : std::uint8_t { Raw = 0, Zstd = 1, Memory = 2, Png = 3 } codec = Codec::Raw;
    };
    bool parse(std::span<const std::uint8_t> index);
    /// Everything's numbers point into the pack, so nothing after has to ask.
    bool check() const;
    bool fromFirst(std::unique_ptr<ModelPack> pack);

    std::string built_;
    std::mutex reading_;
    std::ifstream file_;
    std::uint64_t fileBytes_ = 0;
    std::vector<std::uint8_t> packed_; ///< read's, reused
    std::vector<Blob> blobs_;
    std::vector<std::vector<std::uint8_t>> memory_; ///< Codec::Memory's
    std::vector<Texture> textures_;
    std::vector<Geometry> geometries_;
    std::vector<Mesh> meshes_;
    std::vector<Thing> things_;
    std::unordered_map<std::string_view, std::uint32_t> byName_;
    std::unordered_map<std::string, float> walls_;
    std::vector<Placement> placements_;
    std::vector<Figure> figures_;
    Lava lava_;
    std::unordered_map<std::string, Flame> flames_;
    std::uint32_t submeshes_ = 0;
    std::unique_ptr<ModelPack> first_;
};

} // namespace noxsdl

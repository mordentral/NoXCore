// The 3D view's model pack (models3d.nxm, an optional download): 3D models of placeables (tables,
// bookcases, fireplaces, racks...) drawn in the 3D view in place of their pictures, by thing name.
// Without the pack the 3D view draws as it does without models; the 2D view never uses it.
//
// This is the first version of the file, still read; view3d_pack.hpp has the second, and takes
// this one's contents as its own.
//
// The file (little-endian), version 1:
//   "NXMODELS", u32 version, str built, u32 textures, u32 meshes, u32 entries, u32 placements
//   texture:   u32 bytes, a PNG
//   mesh:      f32 bounds[6] (min xyz, max xyz), u32 parts, part*, u32 fires, fire*
//   part:      u32 texture, u8 flags (1: linear), u32 vertices, f32[8] each (x y z nx ny nz u v),
//              u32 indices, u32 each (three a triangle)
//   fire:      f32 x y z (the flames' base centre), f32 width, f32 height
//   entry:     str thing name, u32 mesh, f32 yaw, f32 mountZ
//   placement: u32 mesh, f32 x y yaw, u32 pieces, piece* (str name, f32 x y)
//   str:       u16 bytes, UTF-8
//
// A model is in its own space: Y up, its front along +Z, its origin the centre of its footprint on
// the ground, about a world unit a unit. Turned `yaw` degrees clockwise on the map and stood
// `mountZ` up at (ox, oy): world (ox + X cos a - Z sin a, oy + X sin a + Z cos a, mountZ + Y).
#pragma once

#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace noxsdl {

class ModelPack {
public:
    struct Vertex {
        float x = 0, y = 0, z = 0;
        float nx = 0, ny = 0, nz = 0;
        float u = 0, v = 0;
    };
    /// Triangles on one texture (`indices` three a triangle into `vertices`).
    struct Part {
        std::uint32_t texture = 0;
        bool linear = false; ///< filtered (fine detail), else nearest (broad surfaces)
        std::vector<Vertex> vertices;
        std::vector<std::uint32_t> indices;
    };
    /// Where a lit fire's flames stand (the model's own still flames taken out): the base's
    /// centre, how wide and how tall, in the model's space.
    struct Fire {
        float x = 0, y = 0, z = 0;
        float width = 0, height = 0;
    };
    struct Mesh {
        float lo[3]{}, hi[3]{}; ///< its bounds
        std::vector<Part> parts;
        std::vector<Fire> fires;
    };
    /// A thing's model and how it stands.
    struct Entry {
        const Mesh* mesh = nullptr;
        float yaw = 0;    ///< degrees clockwise on the map
        float mountZ = 0; ///< up off the floor (a hanging)
    };
    /// A model standing in place of a map's pieces (the War01A bridge for its six): where all
    /// of them are, it stands at (x, y).
    struct Placement {
        const Mesh* mesh = nullptr;
        float x = 0, y = 0, yaw = 0;
        struct Piece {
            std::string name;
            float x = 0, y = 0;
        };
        std::vector<Piece> pieces;
    };

    /// The pack read whole (null, logged, if it isn't one).
    static std::unique_ptr<ModelPack> open(const std::filesystem::path& path);
    ~ModelPack();
    ModelPack(const ModelPack&) = delete;
    ModelPack& operator=(const ModelPack&) = delete;

    /// The model for a thing named so, if the pack has one.
    const Entry* find(const std::string& name) const;
    std::span<const Placement> placements() const { return placements_; }
    /// Texture `index` on the renderer, made the first time it's asked for (null if it can't be).
    SDL_Texture* texture(SDL_Renderer* renderer, std::uint32_t index);
    /// The textures let go (the renderer going).
    void releaseTextures();
    const std::string& built() const { return built_; }
    // Its contents, for view3d_pack.hpp (which draws them all but the held items).
    std::span<const Mesh> meshes() const { return meshes_; }
    const std::unordered_map<std::string, Entry>& entries() const { return entries_; }
    std::uint32_t textures() const { return static_cast<std::uint32_t>(pngs_.size()); }
    std::span<const std::uint8_t> png(std::uint32_t index) const { return pngs_[index]; }
    /// Whether texture `index` is a filtered one (every part's on it).
    bool linear(std::uint32_t index) const;

private:
    ModelPack() = default;
    std::string built_;
    std::vector<std::vector<std::uint8_t>> pngs_; ///< kept: the textures made again after a renderer change
    std::vector<SDL_Texture*> textures_;
    std::vector<bool> failed_;
    std::vector<Mesh> meshes_;
    std::unordered_map<std::string, Entry> entries_;
    std::vector<Placement> placements_;
};

} // namespace noxsdl

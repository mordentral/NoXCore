// What a character wears, one layer over another (the 3D view's players: view3d_people.cpp). The layers are models of their
// own, each made to fit the body, not each other: where one lies over another, the inner one comes through in places.
//
// dress() has the rules of what isn't drawn at all under something else, and how much nearer a layer's depth counts than
// where it is, so that what's worn over something is seen over it, as in the pictures of the 2D view.
//
// WornCuts has what of a layer lies under another one that can be worn over it. The pack says it, the body's too (looked at in
// all its moves when it was made: Figure::Layer::Cut); for one that doesn't it's worked out once from the pack's own models,
// by the thread that reads them in: by the joints, away from the bone each place hangs on, in several poses of the figure's
// own moves. The layer's triangles are sorted by it: what's covered is then left out by drawing fewer runs of them, with
// nothing to look for in a frame.
#pragma once

#include "view3d_pack.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace noxsdl {

namespace worn {

enum class Kind : std::uint8_t { Other, Body, Trousers, Leggings, LongLeggings, PlateLeggings, Boots, StreetShirt, Shirt, Armbands, PlateArms, Tunic, Breastplate, Robe, Helm, Cloak, Quiver };
/// By its layer's name (the sprite layers').
Kind kindOf(std::string_view layer);

/// A layer worn: `pull` the pack's when it goes in, how much nearer its depth counts when it's out.
struct Item {
    Kind kind = Kind::Other;
    float pull = 0;
    bool drawn = true;
    float back = 0; ///< the cloak's: how much of its pull is only for straight from the front (cloakPull)
};
/// How much nearer the head counts than the rest of the body (its item's pull): as near as the clothes, whose collar else
/// covers a face it doesn't reach.
float dress(std::span<Item> items);

/// The cloak from behind counts this much nearer than it is, over all that's on the back.
constexpr float kCloakPull = 4.5f;
/// How much of that from here, 0 to 1: `back` the way the wearer's back faces, `eye` from the wearer to the eye (any
/// length). From the front the cloak is behind everything.
float cloakShare(const std::array<float, 3>& back, const std::array<float, 3>& eye);
/// What a cloak's pull gets at that share: `back` its item's.
float cloakPull(float share, float back);

/// The arms count that much nearer too, so that the cloak goes over none of what's before it: a joint's share. The upper
/// arms hardly under a breastplate, whose shoulder plates hang on the chest: they stay over the arms.
float limbShare(std::string_view joint, bool breastplate);

/// How a layer of one kind is cut where another covers it: none (below 0), or by how much sooner before the outer one's
/// edge for each unit it stands off there (one looks in under it).
float cutUnder(Kind inner, Kind outer);
/// Trousers and leggings: under a robe's skirt only from the knees down, and behind it, in the moves in which it bares them.
bool onLegs(Kind kind);
bool baresShins(std::string_view clip);

/// A layer's mesh as it's worked with.
struct Skin {
    std::vector<std::array<float, 3>> at, facing;
    std::vector<std::array<std::uint8_t, 4>> joints;
    std::vector<std::array<float, 4>> weights;
    std::vector<std::uint32_t> triangles; ///< three each
};
using Matrix = std::array<float, 12>; ///< a row each

/// A shirt under the breastplate, whose shoulder plates stand off the arms and whose edges one looks in under: nothing of
/// its sleeves is left out, what's round the neck only further in, and all of its lower edge.
struct Plated {
    std::span<const std::uint8_t> arms; ///< a byte a joint: 1 one of the arms'
};

/// Which of its triangles lie above `height` at rest.
std::vector<std::uint8_t> above(const Skin& inner, float height);
/// The triangles of `inner` (a byte each, 1: covered) that lie under `outer` in most of the poses: each pose the joints'
/// matrices from rest. `rest`: where the joints are at rest, `parents` what each hangs on; `slope` cutUnder's.
std::vector<std::uint8_t> covered(const Skin& inner, const Skin& outer, std::span<const std::vector<Matrix>> poses,
                                  std::span<const std::array<float, 3>> rest, std::span<const int> parents, float slope, const Plated* plated = nullptr);

} // namespace worn

class WornCuts {
public:
    /// For the pack's player; null when it has none.
    static std::unique_ptr<WornCuts> create(AssetPack& pack);

    /// Triangles side by side, all under the same others: a bit each of bitOf.
    struct Run {
        std::uint32_t first = 0, count = 0; ///< indices
        std::uint32_t under = 0;
        std::uint8_t part = 0; ///< its submesh (the body's: a part of it)
    };
    /// A layer's index data just read, sorted (any other mesh's: left alone). The reading thread's.
    void sort(std::uint32_t geometry, std::span<const std::uint8_t> vertices, std::vector<std::uint8_t>& indices);
    /// The bit of an outer layer in the runs of an inner one (layers' numbers); 0: it doesn't cut it.
    std::uint32_t bitOf(std::size_t inner, std::size_t outer) const;
    /// A geometry's runs, once it's been read in; empty: it's never cut.
    std::span<const Run> runs(std::uint32_t geometry) const;

private:
    explicit WornCuts(AssetPack& pack) : pack_(pack) {}
    struct Layer {
        std::uint32_t geometry = 0;
        std::vector<std::uint16_t> outer; ///< the layers it's cut under, by their bit
        std::vector<float> slopes;
        std::vector<std::uint32_t> blobs; ///< the pack's own cuts, by their bit (none: worked out)
        std::vector<std::uint32_t> order; ///< its triangles, sorted (kept: it may be read in again)
        std::vector<Run> runs;
    };
    worn::Skin skinOf(std::uint32_t geometry, std::span<const std::uint8_t> vertices, std::span<const std::uint8_t> indices) const;
    const Layer* layerOf(std::uint32_t geometry) const;

    AssetPack& pack_;
    const AssetPack::Figure* figure_ = nullptr;
    std::vector<Layer> layers_; ///< by the figure's (without `outer`: not cut)
    std::vector<std::vector<worn::Matrix>> poses_;
    std::vector<std::array<float, 3>> rest_;
    std::vector<int> parents_;
    std::vector<std::uint8_t> arms_; ///< which joints are the arms'
    float shins_ = 0; ///< how high the shins are bare under a robe
};

} // namespace noxsdl

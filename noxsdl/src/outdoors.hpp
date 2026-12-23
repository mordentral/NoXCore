// Dynamic shadows' sun and moon: where on a map the sky is open, worked out from the map, which doesn't say. Not in the game.
//
// What grows tells: grass, weeds and swamp underfoot, trees, and the hedges and woods maps have for walls. From there it's
// outdoors as far as one can walk over ground that could be either (dirt, water, cobbles, snow, ruins), but not past a
// wall or a door, nor onto what only houses and caves have (boards, rugs, marble, cave rock), nor very far from anything
// green, fading out: a cave's mouth in a wood isn't a wood.
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace noxsdl::outdoors {

/// The map in cells of 23 units, the walls', this many each way.
inline constexpr int kCells = 256;
inline constexpr float kCell = 23;

enum class Ground : std::uint8_t {
    None,    ///< no floor there
    Green,   ///< something grows on it
    Either,
    Wide,    ///< as that, water or the front of a castle: where there's much of it, it's all under the sky if its edge is
    Indoors,
};
/// Of a floor or wall of thing.bin's, by its name.
Ground groundOf(std::string_view floor);
bool growing(std::string_view wall);
/// Whether it's open to the sky on both sides or on neither: a fence, a low wall, one that isn't seen.
bool seenOver(std::string_view wall);
/// Whether a thing of this type is a tree or a bush.
bool tree(std::string_view thing);

struct Tile {
    float x = 0, y = 0; ///< its middle
    Ground ground = Ground::None;
};
struct Wall {
    int x = 0, y = 0; ///< its cell
    bool growing = false, seenOver = false;
};
struct Tree {
    float x = 0, y = 0;
};

/// For each cell, row by row: 255 under the open sky, 0 not, less and less into a cave's mouth. `doors`: the cells of doors, by (x | y << 8).
std::vector<std::uint8_t> find(std::span<const Tile> tiles, std::span<const Wall> walls, std::span<const std::uint16_t> doors, std::span<const Tree> trees);
/// Whether any of such cells that touches the world rectangle (left, top, right, bottom) is under it, the least part.
bool anyOpen(std::span<const std::uint8_t> cells, const std::array<float, 4>& area);

} // namespace noxsdl::outdoors

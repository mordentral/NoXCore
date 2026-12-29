// The map's light where the 3D view sees further than the frame's lights are worked out: the map's own lamps, once for
// the whole map, under its ambient light. A texel to each diamond between the lines walls stand on (turned 45 degrees to
// the map).
#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <span>
#include <vector>

namespace noxsdl {

class FarLight {
public:
    static constexpr int kSide = 512;   ///< diamonds of 23 units, over the whole map
    static constexpr int kLeft = -256;  ///< the first one's place across: (x - y) / 23; down, (x + y) / 23, it's 0

    struct Lamp {
        float x = 0, y = 0;
        float intensity = 0;
        std::array<std::uint8_t, 3> colour{255, 255, 255};
        bool anti = false; ///< it darkens
    };

    /// The walls that stop the light: none.
    void clearWalls();
    /// One in the cell (x, y), its arms from the cell's middle to its corners: 1 NE, 2 NW, 4 SE, 8 SW.
    void wall(int x, int y, std::uint8_t arms);
    /// `stopped`: by the walls.
    void build(std::span<const Lamp> lamps, bool stopped);
    /// Another each time it's built.
    std::uint32_t version() const { return version_; }

    /// The light in a diamond (row * kSide + column).
    std::array<std::uint8_t, 3> at(std::size_t diamond, const std::array<std::uint8_t, 3>& ambient) const;
    /// All of it, 4 bytes each.
    void fill(const std::array<std::uint8_t, 3>& ambient, std::uint8_t* rgba) const;

private:
    bool open(float u, float v, int a, int b) const;

    std::vector<std::array<std::int16_t, 3>> sum_; ///< what the lamps add, by diamond
    std::vector<std::uint32_t> lit_;               ///< those they do
    std::bitset<std::size_t{kSide} * kSide> across_, down_; ///< a wall between a diamond and the one before it in its row, its column
    std::uint32_t version_ = 0;
};

} // namespace noxsdl

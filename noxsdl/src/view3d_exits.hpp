// The 3D view's exits: where a map's ways out open, and how the mist in them thickens (view3d_mist.cpp draws it).
// Worked out from the map once. Not in the game, which only blackens the ground there.
//
// An exit is a thing one walks into, unseen itself. The passage it's in is found by walking from it over the floor: most
// of the ground near by lies the way one comes from, so it leads out the other way, along one of the walls' two ways;
// how wide and deep it is, the walls and the floor's end say. A gate that takes one to another part of the same map is
// one too, where the map has blackened the ground round it as it does for an exit.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace noxsdl::exits {

/// The map in cells of 23 units, the walls', this many each way.
inline constexpr int kCells = 256;
inline constexpr float kCell = 23;

enum class Ground : std::uint8_t { None, Floor, Wall };
using Grid = std::vector<Ground>; ///< kCells x kCells, row by row
/// A grid of nothing, then its floor tiles (their middles) and walls put in.
Grid emptyGrid();
void putFloor(Grid& grid, float x, float y);
void putWall(Grid& grid, int x, int y);

/// A thing one leaves by.
struct Place {
    float x = 0, y = 0;
    bool within = false; ///< it leads to elsewhere on the same map: an exit only where it's blackened
};
/// Where the map takes light away.
struct Dark {
    float x = 0, y = 0;
};

/// An opening: a box on the map from its mouth outwards, full of mist.
struct Exit {
    float x = 0, y = 0;       ///< the middle of its mouth, where the mist begins
    float outX = 0, outY = 1; ///< the way out (its length 1); across it is (-outY, outX)
    float before = 0, after = 0;         ///< how far it goes across, each way from the middle
    bool openBefore = false, openAfter = false; ///< whether nothing stands there: the mist thins out to that side
    float deep = 0;  ///< how far in all is mist
    float high = 0;  ///< and how high it stands
    bool door = false; ///< between walls: one sees into it a little way, then it's dark in there
    bool roofed = false; ///< a building's gate: as dark right up to `high`
    bool operator==(const Exit&) const = default;
};
/// The exits of a map: those beside each other as one.
std::vector<Exit> find(std::span<const Place> places, std::span<const Dark> darks, const Grid& grid);

/// How much of what's behind it the mist leaves seen, 0-1: looking level from `from` to `to` deep in an exit `deep`
/// deep, over `length` units (view3d_mist.frag.hlsl works the same out along each ray, with its sides and drift).
float seenThrough(float from, float to, float length, float deep);
/// How thick the mist is at its end: e^-3.6 of what's there shows.
inline constexpr float kThick = 3.6f;

/// Its colour, by the light before it (0-1) and what far things fade to there: a pale grey of the two, never quite black
/// and never brighter than the place.
std::array<float, 3> mistColour(const std::array<float, 3>& near, const std::array<float, 3>& far);
/// A doorway's: a dark red-brown by the light before it, as of stone far from any lamp.
std::array<float, 3> doorColour(const std::array<float, 3>& near);

} // namespace noxsdl::exits

// Dynamic shadows' tables: for one light, how far its light gets in each of 512 directions. No SDL:
// plain maths, so it can be tested alone.
//
// A light's row holds a ray for each direction k, at the angle (k + 0.5) * 2 pi / 512 (atan2(dy, dx) in
// world units, y down). Each ray keeps three distances, over the light's `whole` (the unit the light
// formula and the fx_light shaders already work in, LightMap's Resolved::whole):
//
//   wall   where a wall or a shut door stops the light for good
//   start  where an object's shadow starts: the object's own near side
//   end    where that shadow ends on the floor
//
// A light `hl` above the floor and an object `ho` tall whose far side is at `far` shade the floor up to
// far * hl / (hl - ho); a point z above the floor is in that shadow while start < d < end * (1 - z / hl).
// An object as tall as the light (or one that blocks sight: taken as endless) has a shadow with no end,
// kNoEnd, and the z factor is then left out: nothing behind a column is lit however high it is.
//
// Walls are worked out first, then the objects. Where a ray meets two objects, their shadows are one
// when they touch, else the ray keeps the one that darkens more of what the light would reach (up to
// its radius and the ray's wall). An object that starts behind the ray's wall is left out.
//
// The distances are kept at a half float's precision, what the shader's texture holds, so the CPU's
// answer for a sprite (wallShare, objectShare) and the fx_light_shadow shader's for the floor under it
// come from the same numbers.
//
// A creature or a tree throws its outline on the floor instead (shadow_outlines.hpp): the shader's rays
// leave it out, and it gets the outline by itself (OutlineTexels). What stands behind it is lit as if it
// were a circle still, by rays with it in, as far as its outline's shadow goes.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace noxsdl::lightshadow {

inline constexpr int kRays = 512;
/// A wall's height: about as high as its picture shows.
inline constexpr float kWallHeight = 72;
/// A distance no light reaches (the lights end under 6): no wall, no shadow, or one with no end.
/// Not infinity nor a huge number: a half float stops at 65504.
inline constexpr float kNoEnd = 100;
/// The furthest end of a shadow that has one: past any light too, and never taken for kNoEnd.
inline constexpr float kFarEnd = 64;
/// A light this near a wall, world units, hangs on it, or stands right by it: it's taken to be this far out from it, on
/// its own side (Builder::offWalls).
inline constexpr float kHangs = 4;
/// And the furthest that takes it: from two walls at once, each this much on the wrong side of it.
inline constexpr float kHangsMost = 8;
/// A wall that's nearer than this all the same is left out (a light in a corner too tight for it).
inline constexpr float kOnWall = 3;
/// And one with nothing within this has room to sway (Builder::room).
inline constexpr float kRoomy = 25;

struct Ray {
    float wall = kNoEnd;
    float start = kNoEnd; ///< (kNoEnd with end 0: no object on this ray)
    float end = 0;
    float side = 1; ///< the light's share this way
    float until = kNoEnd; ///< (the CPU's alone) where it's over: `end`, or before it for an outline's shadow
};
using Row = std::span<Ray, kRays>;
using ConstRow = std::span<const Ray, kRays>;

struct Point {
    float x = 0, y = 0;
};

/// Something that stops light for good: a wall's arm, or a door's leaf.
struct Segment {
    float x0 = 0, y0 = 0;
    float x1 = 0, y1 = 0;
};

/// An object that casts a shadow: a circle, or a box turned 45 degrees by its corners.
struct Caster {
    float x = 0, y = 0;
    float radius = 0; ///< a circle's; a box's furthest corner
    bool box = false;
    std::array<float, 8> corners{}; ///< a box's, from (x, y), in order round its edge
    float top = 0;                  ///< how high it reaches over the floor
    bool endless = false;           ///< blocks sight: its shadow has no end, whatever the light's height
    std::uint32_t key = 0;          ///< the object's (Light::owner)
    std::int32_t outline = -1;      ///< its outline's number (ShadowOutlines), if it throws one
    bool slight = false; ///< a crop, an item: its outline is on the floor alone, and it throws nothing without one
    float lies = 0;      ///< it lies on the floor: its outline is its own shape there, so far to the side away from the light
    float lift = 0;      ///< how far off the floor it is (less than 0: down a lift's shaft)
    bool based = false;  ///< an item that stands: its picture is round its place, and its shadow starts at the picture's foot
    float footX = 0, footY = 0; ///< the middle of what stands on the floor of it, from (x, y)
    float foot = 0;             ///< and its radius, less than `radius` for a sign on its post (0: `radius`; less: there's none, but thin stems)
};

struct Light {
    float x = 0, y = 0;
    float height = 0;
    float radius = 0;
    float whole = 1;         ///< what the row's distances are over
    std::uint32_t owner = 0; ///< the object the light belongs to, which doesn't shade it (0: none)
};

/// How a light throws the outline of a thing standing at (x, y): a flat picture at its feet, turned to face the
/// light, in perspective: narrow at the feet, wider further out. A light about as high as a head would throw
/// it without end, so the light is taken to be high enough that the shadow is at most kWidest times as
/// wide at the thing's top as at its feet, and near enough that it's at most kLongest times as long as the thing
/// is tall. A point `h` high and `u` across the picture is thrown to
///     (x, y) + (dirX, dirY) * distance * (s - 1) + (-dirY, dirX) * u * s,  s = height / (height - h)
struct Thrown {
    float x = 0, y = 0;       ///< where the light is taken to be, from where it is
    float dirX = 1, dirY = 0; ///< from there to the feet, one long
    float distance = 0;       ///< and how far
    float height = 0;         ///< how high the light is taken to be
    float length = 0;         ///< how far past the feet the thing's top is thrown
};
inline constexpr float kWidest = 2.2f;
inline constexpr float kLongest = 2.5f;
/// Caster::lies of what lies on the floor, world units: a weapon, whose shadow would come loose from it further out, and the
/// rest. Such an outline goes to the shader with that, below 0, for its height.
inline constexpr float kThinLies = 2;
inline constexpr float kLies = 4;
Thrown throwOutline(const Light& light, float x, float y, float top);

/// What a light's row of the table has after its rays, for fx_light_shadow: RowTexels; a texel for each outline of
/// others' it leaves out, so many at most (CutTexels); then the outlines, four texels each: those it throws, and
/// those it leaves out. (A whole number of 256 bytes a row: Direct3D 12 copies any other twice.)
inline constexpr int kLightTexels = 2;
inline constexpr int kCuts = 6;
inline constexpr int kOutlines = 22;
inline constexpr int kOutlineTexels = 4;
inline constexpr int kFirstOutline = kRays + kLightTexels + kCuts;
inline constexpr int kRowTexels = kFirstOutline + kOutlines * kOutlineTexels;
static_assert(kRowTexels % 32 == 0);
struct RowTexels {
    float lift = 0;      ///< how much brighter the light is where it's weakest (LightMap::amountAt)
    float outlines = 0;  ///< how many it throws
    float cuts = 0;      ///< and how many of others' it leaves out
    float numerator = 0; ///< its formula's
    float brightest = 0; ///< the most of its colour's three, 0 to 1
    float height = 0;    ///< how high the light is, over its `whole` (light_way's)
    float unused[2] = {};
};
static_assert(sizeof(RowTexels) == kLightTexels * 4 * sizeof(float));
/// The light that throws an outline this one leaves out. It's left out as far as that one gets to the floor, and as
/// much of it as that one gives there: not through a wall, nor past its reach.
struct CutTexels {
    float x = 0, y = 0; ///< where it is from this one, over this one's `whole`
    float scale = 1;    ///< this one's `whole` over its
    float row = 0;      ///< its row
};
/// One of them. The mask atlas has a pixel for each world unit.
struct OutlineTexels {
    float x = 0, y = 0;                               ///< Thrown's place, over the light's `whole`
    float dirX = 0, dirY = 0;                         ///< Thrown's way, over its distance and `whole`
    float distance = 0, height = 0;                   ///< Thrown's (or -Caster::lies)
    float below = 0, top = 0, left = 0, right = 0;    ///< how far the masks go from the feet
    float strength = 0;                               ///< how much of its shadow there is
    float blend = 0;                                  ///< how much of the second mask is mixed into the first
    float feetX = 0, feetY = 0, nextX = 0, nextY = 0; ///< where the feet are in the atlas, in each mask
};
static_assert(sizeof(OutlineTexels) == kOutlineTexels * 4 * sizeof(float));

/// A list by where its members' middles stand, in square cells over their own bounds.
class Cells {
public:
    /// `count` members, member i's middle at `at(i)` (a pair), none reaching further than `reach` from it.
    template <class At>
    void build(std::size_t count, float reach, At&& at);
    /// Every member that may be within `radius` of (x, y), each to fn(i).
    template <class Fn>
    void around(float x, float y, float radius, Fn&& fn) const;

private:
    static constexpr float kCell = 64; ///< world units
    static constexpr int kMost = 128;
    /// The cell in a row of so many that a place `v` from their start is in, the nearest for one outside
    /// (a place that isn't a number: the first).
    static int cellAt(float v, int cells)
    {
        const float c = v / kCell;
        return c > 0 ? static_cast<int>(std::min(c, static_cast<float>(cells - 1))) : 0;
    }

    float left_ = 0, top_ = 0, reach_ = 0;
    int width_ = 0, height_ = 0;
    std::vector<std::uint32_t> first_, entries_, fill_;
};

/// `cells` made over these, in place of what it was over.
void index(Cells& cells, std::span<const Segment> segments);
void index(Cells& cells, std::span<const Caster> casters);

/// Builds rows; it holds the pieces of one frame, found again by where they are.
class Builder {
public:
    /// The frame's pieces, in place of the last frame's. (Kept by reference till the next call.)
    void setPieces(std::span<const Segment> segments, std::span<const Caster> casters);
    /// Where a light that hangs on a wall (kHangs) is taken to be, so that it lights the room it's in and not the one
    /// behind the wall. It's on the side it's on; right on the wall, on the one we see, below it on the screen, which is
    /// where the maps' torches hang. A light that shines one way (`shines`, its length no matter) is on the side it shines to.
    Point offWalls(const Light& light, const Point* shines = nullptr) const;
    /// How much room a light has to sway, 0-1: all of it with nothing within kRoomy, none on a wall or in a thing. (So
    /// near, the least step would sweep a shadow over half the room; and it never sways over what it stands beside.)
    float room(const Light& light) const;
    /// `light`'s row, over what `row` held.
    void build(const Light& light, Row row) const
    {
        walls(light, row);
        objects(light, row, {});
    }
    /// The same in steps: the walls, over what `row` held...
    void walls(const Light& light, Row row) const;
    /// ...then of the casters with an outline, by number, those the light gets to, the nearest first...
    void outlined(const Light& light, ConstRow row, std::vector<std::uint32_t>& out) const;
    /// ...the casters but these...
    void objects(const Light& light, Row row, std::span<const std::uint32_t> without) const;
    /// ...and these too.
    void add(const Light& light, Row row, std::span<const std::uint32_t> casters) const;

    /// What `light`'s row is made of, but for which casters have an outline there's room for: the same number while the light
    /// and all that's near it stay as they are, wherever they are in the lists. And casters', whatever their order.
    std::uint64_t keyOf(const Light& light) const;
    std::uint64_t keyOf(std::span<const std::uint32_t> casters) const;

private:
    void addSegment(const Light& light, const Segment& s, Row row) const;
    void addCaster(const Light& light, const Caster& c, Row row) const;

    std::span<const Segment> segments_;
    std::span<const Caster> casters_;
    Cells segmentCells_, casterCells_;
    std::vector<std::uint64_t> segmentKeys_, casterKeys_; ///< each one's own
};

/// The row of a light that shines one way alone, `half` a turn's angle (radians) to each side of `towards`:
/// its share of each ray, whole in the middle and fading to nothing at its sides. Never more light than
/// without: what lies outside is left at nothing, and the light's own shape is drawn as ever.
void fadeSides(Row row, float towards, float half);

/// A row's distances put to a half float's precision, and the halves themselves (4 a ray) into `out`.
void pack(Row row, std::span<std::uint16_t, kRays * 4> out);
/// Any number a half float can hold (what's next to nothing is 0), and an outline's.
std::uint16_t toHalf(float v);
void pack(const OutlineTexels& outline, std::span<std::uint16_t, kOutlineTexels * 4> out);
void pack(const RowTexels& texels, std::span<std::uint16_t, kLightTexels * 4> out);
void pack(const CutTexels& cut, std::span<std::uint16_t, 4> out);

/// Options' Shadows slider: how dark they are, percent. The strengths in the code are what they have at the default; at 40
/// they're twice as strong, at 100 five times: what one leaves of its light is taken to that power.
inline constexpr int kDefaultDarkness = 20;
/// That power (Look::deep).
constexpr float deep(int darkness) { return static_cast<float>(darkness) / kDefaultDarkness; }

/// The shader's settings (fx_light_shadow's Look).
struct Look {
    float softness = 0;       ///< how much wider an edge gets, rays for each `whole` behind the object
    float objectStrength = 1; ///< how much of a light an object takes
    float tip = 0; ///< how much of a shadow's length its far end fades over, on the floor (one with no end: none)
    float haze = 0; ///< how much the air scatters the light, 0-1 (fog, snow): shadows fill in and their edges soften
    float deep = 1; ///< what the things' shadows leave of all the light at a place, to this power: 0, no shadows
};
/// How much of an object's shadow the light a full haze scatters fills in (a wall's stays: none gets through it),
/// and how fast a light fades on its way in it, for each `whole`. (fx_light_shadow's.)
inline constexpr float kHazeFill = 0.5f;
inline constexpr float kHazeFade = 0.35f;
/// The share of the light, 0 to 1, that the walls (and the light's own side) let through to the offset
/// (x, y) from it, over its `whole`; and the share the objects do, on average from `low` to `high`
/// there (both over the light's height; 0 and 0: the floor). The floor's light is both together.
/// What fx_light_shadow.frag.hlsl works out for a pixel: change both. (`from`: how far from the light what
/// is lit is, when it's looked at from beside it: a wall at a cone's light is lit whole.)
float wallShare(ConstRow row, float x, float y, float from = kNoEnd);
float objectShare(ConstRow row, float x, float y, const Look& look, float low = 0, float high = 0);

/// Something lit all over by one light value: where the shadows on it are looked for (LightMap::sample).
/// Its light is as strong as at (x, y), whatever shades it.
struct Receiver {
    float x = 0, y = 0;
    float wallX = 0, wallY = 0; ///< where the walls between it and the light are looked for
    /// ...and the objects: the way to this place, but no further than kOffEdge short of the thing's own
    /// edge where that's nearest the light, a circle's (`radius`) or a box's (half sides `a` and `b`),
    /// so that it doesn't shade itself. No reach: just here.
    float objectX = 0, objectY = 0;
    bool reaches = false;
    float radius = 0;
    std::array<float, 2> a{}, b{};
    float low = 0, high = 0; ///< the heights it takes up over the floor (what's under it isn't seen)
};
inline constexpr float kOffEdge = 2;

/// Whether two lines have a place in common, their ends too. (Of two along one line, those that overlap.)
bool meet(const Segment& a, const Segment& b);
/// How far out from a wall or a door's leaf what's on it is looked at: further than the three rays the
/// walls' share is taken from are apart where the widest light ends (225 * 1.5 rays: 4.1), or a light
/// seen along a wall loses some.
inline constexpr float kOffWall = 5.5f;
/// That place by a wall's cell with its middle at (x, y), on the side `from` is on: along the middle of
/// what lies between the two arms (client::wallArms' bits) round it, as far from both.
Point besideWall(std::uint8_t arms, float x, float y, Point from);
/// And by a door hinged at (x, y), its leaf reaching to `leaf` from there: beside the leaf's middle.
Point besideLeaf(float x, float y, Point leaf, Point from);
/// What the walls let through of a light, and of that what the objects do.
struct Shares {
    float walls = 0;
    float objects = 1;
    float both() const { return walls * objects; }
};
/// The share of `light` that gets to `to`, by the light's row.
Shares shares(ConstRow row, const Light& light, const Receiver& to, const Look& look);

template <class At>
void Cells::build(std::size_t count, float reach, At&& at)
{
    reach_ = reach;
    width_ = height_ = 0;
    entries_.clear();
    if (count == 0) {
        return;
    }
    float right = 0;
    float bottom = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto [x, y] = at(i);
        left_ = i == 0 ? x : std::min(left_, x);
        right = i == 0 ? x : std::max(right, x);
        top_ = i == 0 ? y : std::min(top_, y);
        bottom = i == 0 ? y : std::max(bottom, y);
    }
    width_ = cellAt(right - left_, kMost) + 1;
    height_ = cellAt(bottom - top_, kMost) + 1;
    const auto cellOf = [&](std::size_t i) {
        const auto [x, y] = at(i);
        const int cx = cellAt(x - left_, width_);
        const int cy = cellAt(y - top_, height_);
        return static_cast<std::size_t>(cy) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(cx);
    };
    first_.assign(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_) + 1, 0);
    for (std::size_t i = 0; i < count; ++i) {
        ++first_[cellOf(i) + 1];
    }
    for (std::size_t c = 1; c < first_.size(); ++c) {
        first_[c] += first_[c - 1];
    }
    fill_.assign(first_.begin(), first_.end() - 1);
    entries_.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        entries_[fill_[cellOf(i)]++] = static_cast<std::uint32_t>(i);
    }
}

template <class Fn>
void Cells::around(float x, float y, float radius, Fn&& fn) const
{
    if (width_ == 0) {
        return;
    }
    const float r = radius + reach_;
    const int x0 = cellAt(x - r - left_, width_);
    const int x1 = cellAt(x + r - left_, width_);
    const int y0 = cellAt(y - r - top_, height_);
    const int y1 = cellAt(y + r - top_, height_);
    for (int cy = y0; cy <= y1; ++cy) {
        const std::size_t row = static_cast<std::size_t>(cy) * static_cast<std::size_t>(width_);
        for (std::uint32_t e = first_[row + static_cast<std::size_t>(x0)]; e < first_[row + static_cast<std::size_t>(x1) + 1]; ++e) {
            fn(entries_[e]);
        }
    }
}

} // namespace noxsdl::lightshadow

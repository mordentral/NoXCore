// Nox's light map: ambient plus point lights on a grid, sampled by everything drawn.
//
// The game (client, rebuilt every frame):
//   grid       points 23 units apart at world (23i - 11, 23j - 11), covering the view; RGB in
//              16.16 fixed point, 0-255, filled with the map's ambient colour (AmbientData,
//              setAmbientColor)
//   lights     every drawable near the view with a light (cliLight16): LIGHT
//              class and enabled, or a monster's built-in glow. An omni light of
//              intensity I (clamped to 63; FLICKER adds up to I/4 at random) lights the points
//              within radius(I) (lightRadiusFromIntensity) by
//                  v = (min(I, 31) + 4) / (1 + 0.96789 * d^2 / floor(I)^2)
//              adding colour * (v - 4) / 32 where v > 4, or subtracting it for an
//              anti-light, clamped to 0-255
//   sampling   bilinear between the four points around a position; sprites and walls
//              are shaded by the sample at their base, the floor per pixel
//
//   cones      a directional light (LightOmni not 0xFFFF) lights only the grid points inside its
//              kite, by the same formula without the radius test, and never darkens
//              (light_cone.hpp has the shape, the game's scanline filler, and the animation)
//
// Here the grid covers the camera view at any size, and the floor is shaded by drawing the grid
// as a texture, one texel per point with linear filtering, multiplied over it; that is the same
// bilinear interpolation, and stays smooth at any resolution.
//
// Per-pixel lighting (the GPU renderer's default; --grid-light keeps the grid): the same lights,
// colours, intensities and flicker, but the formula is worked out for every screen pixel of the
// floor (the fx_light shader, into a target starting at the ambient colour, multiplied over
// the floor) and exactly at each sprite's base, instead of at the grid points 23 units apart and
// blended between them: a light is round and as bright as the formula says at its centre, not a
// blurred diamond, and small lights (sparks, particles) light what's round them.
//
// Dynamic shadows (noxcpp's own; off by default, per-pixel lighting only): walls, shut doors and
// solid objects stop a light. buildShadows makes each light a row of distances, one for each of 512
// directions (light_shadow.hpp), which the fx_light_shadow shader reads. The ambient is never
// shadowed.
#pragma once

#include "camera.hpp"
#include "light_cone.hpp"
#include "light_shadow.hpp"
#include "sky_light.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace noxsdl {

class ShadowOutlines;

using Rgb = std::array<std::uint8_t, 3>;

/// So much of a light's colour, or more of it.
inline Rgb dimmed(Rgb color, float by)
{
    for (auto& c : color) {
        c = static_cast<std::uint8_t>(std::clamp(static_cast<float>(c) * by, 0.0f, 255.0f));
    }
    return color;
}

struct LightSource {
    static constexpr float kMaxIntensity = 63; ///< Draw_LightSetIntensity's clamp: a stronger one counts as this
    float x = 0;
    float y = 0;
    float intensity = 0; ///< as the game's light intensity (positive; `anti` for negative)
    Rgb color{255, 255, 255};
    bool anti = false;
    bool flicker = false;
    std::uint32_t seed = 0; ///< varies the flicker between lights
    /// A directional light's cone (its direction and half width, 16-bit angles); nullopt: all round.
    std::optional<lightcone::Cone> cone;
    /// (noxcpp) How far a round light reaches, world units (a script mode's light, nox.light): its
    /// falloff stretched so the formula ends there, as bright at its centre; 0: as its intensity
    /// takes it (lightRadius), as every light of the game's.
    float reach = 0;

    // Dynamic shadows' (nothing else looks at them):
    /// How high it is over the floor, world units: the lower, the longer the shadows it throws.
    float height = kDefaultHeight;
    /// The object it belongs to (liveOwner or mapOwner), which casts no shadow in it; 0: none.
    std::uint32_t owner = 0;
    /// Not one of the map's own: it moves or comes and goes, so it's the last to go without shadows.
    bool live = true;
    /// A creature has it about it: an enchantment's light, or its glow. It would fill the shadow the creature throws in
    /// another light, so with dynamic shadows it leaves that out; and it carries no further than the game's.
    bool carried = false;
    /// (and `carried`) What the game gives players, monsters and what can be picked up to show them in the dark: no lamp,
    /// so it leaves out the other outlines that lights throw near it too.
    bool glow = false;
    /// (and `glow`) What can be picked up has it to be found by: it fills no shadow of the thing's own, and shows up none of others'.
    bool item = false;
    /// Things throw no shadows in it (a monster's or an item's glow, a missile's trail).
    bool shadowless = false;
    /// One of many in a row (a beam's, a trail's): with dynamic shadows it carries no further than the game's.
    bool chained = false;
    /// A beam's, which the game's light doesn't reach so far from: it comes in over the first units from the screen's
    /// edge, or it would tell of one that's off it (frameLights).
    bool fromEdge = false;
    static constexpr float kFromEdge = 48; ///< (how many)
    /// Something burning on the ground (class FIRE), which lights more than the game has it (FireLights).
    bool fire = false;
    /// (and `fire`) One made in play that isn't seen: it lights no more than in the game, or it would tell of itself round
    /// what hides it. Once it has been seen it does (FireLights).
    bool unseen = false;
    /// Something full of mana (givesMana), which is bluer and swells and sinks (ManaLights).
    bool mana = false;
    /// A missile's, whose flicker stays the game's (burnEvenly).
    bool missile = false;
    /// How a flame's light stirs just now (burnEvenly, FireLights), in place of the game's flicker: how much of what that
    /// adds at the most it has (0-1), how bright it is (0-1), and how far to one side of its place it sways (given room:
    /// lightshadow::Builder's; and not a cone's).
    struct Waver {
        float flare = 0;
        float bright = 1;
        float x = 0, y = 0;
    };
    std::optional<Waver> waver;
    /// How much of the further reach that dynamic shadows give a light (LightMap's kLift) this one has, 0-1: less for a
    /// flash, whose whole circle would show at once.
    float further = 1;

    /// A light nothing gives a height: a map's ColorLight, a spell's, a creature's glow.
    static constexpr float kDefaultHeight = 48;
    static std::uint32_t liveOwner(std::uint16_t netCode) { return 0x10000u | netCode; }
    static std::uint32_t mapOwner(std::uint32_t extent) { return 0x80000000u | extent; }
};

/// Light radius for an intensity (lightRadiusFromIntensity), unrounded. (The game's round light
/// tests against its drawable's whole LightRadius; the falloff's threshold ends the light inside
/// that at every intensity, so both light the same points; a test pins this.)
float lightRadius(float intensity);

class BounceLight;
class Sun;

class LightMap {
public:
    ~LightMap();

    /// How far outside the view a light still counts (build): further, only one whose own reach
    /// (LightSource::reach) takes it into the view.
    static constexpr float kViewMargin = 100;

    /// Rebuilds the grid over the camera view. `frame` drives flicker.
    void build(const Camera& camera, Rgb ambient, std::span<const LightSource> lights, std::uint32_t frame);
    /// Light at a world position (bilinear); full ambient outside the grid. Per-pixel: the
    /// formula worked out exactly there.
    Rgb sample(float x, float y) const;
    /// The ambient build was given (the map's, or its polygon's, round the camera).
    Rgb ambient() const { return ambient_; }
    /// Multiplies the grid over what's already drawn, in `camera`'s space.
    void drawOverlay(SDL_Renderer* renderer, const Camera& camera);

    /// Per-pixel lighting through the fx_light render state, drawn on `white` (a white pixel);
    /// nullptr for the game's grid.
    void setPerPixel(SDL_GPURenderState* state, SDL_Texture* white)
    {
        perPixel_ = state;
        white_ = white;
    }
    bool perPixel() const { return perPixel_ && white_; }

    /// Dynamic shadows on, through the fx_light_shadow shader (GpuShaders::lightShadow), or off with
    /// a null one. They need per-pixel lighting too.
    void setShadows(SDL_Renderer* renderer, SDL_GPUShader* shader);
    bool shadows() const { return shadowState_ != nullptr; }
    /// With dynamic shadows, before build(): how much the air scatters the lights, 0-1 (fog, snow: their shadows
    /// fill in and soften, and they carry less far), and a light from the sky (lightning), if there's one.
    void setAir(float haze, std::optional<SkyLight::Source> sky);
    bool sky() const { return skySource_.has_value(); }
    /// What softens the sky light's shadows (GpuShaders::blur).
    void setSkyBlur(SDL_GPURenderState* blur) { skyBlur_ = blur; }
    /// With dynamic shadows, before build(): how far past the art's own brightness the lights may take it (0: not at all).
    void setHot(float hot);
    /// With dynamic shadows, before build(): how dark the things' shadows are, percent (lightshadow::taken).
    void setDarkness(int darkness);
    /// With dynamic shadows, before drawPerPixel: what adds the light bounced off the floor; null: none.
    void setBounce(BounceLight* bounce) { bounce_ = bounce; }
    /// And before buildShadows: the frame's sun or moon (sun.hpp); null: none.
    void setSun(Sun* sun) { sun_ = sun; }
    bool sun() const { return sun_ != nullptr; }
    /// Its ways for the relief, over the view (Sun::addWay).
    void drawSunWay(SDL_Renderer* renderer, const Camera& camera, int which) const;
    /// Which of the last build()'s lights get shadows this frame, and the world rectangle they reach
    /// (left, top, right, bottom): what could be in their way is in it. Nullopt: none, or shadows off.
    std::optional<std::array<float, 4>> pickShadowed();
    /// Those lights' rows, with these in their way: once a frame, before anything's drawn with them
    /// (the table is one texture, and SDL runs an upload ahead of the draws it still holds back).
    /// Without this call after a build() (the 3D view, the map editor), nothing is shadowed.
    /// `outlines` gives those of the casters that have one (null: they're all circles and boxes), and then
    /// has the masks to draw into outlineAtlas(). `sunWalls`: what's in the sun's way instead of `walls`.
    /// The ambient light comes from all round: each thing keeps some of it off the floor right round its foot, but where
    /// there's a sun, whose shadows start there. The white lights the game gives what can be picked up take the colour of the
    /// light they're in, and fade where there's enough of it. In the dark or the shade they're nearly as they were: they're
    /// there to be found by.
    /// `feetOnly`: the walls alone stop the lights, the casters have but that shade (the 3D view, which throws their
    /// shadows itself).
    void buildShadows(std::span<const lightshadow::Segment> walls, std::span<const lightshadow::Caster> casters,
                      ShadowOutlines* outlines = nullptr, std::span<const lightshadow::Segment> sunWalls = {}, bool feetOnly = false);
    /// The lights' whole sum as drawPerPixel last drew it (a float target: its colour without the things' shadows, its alpha
    /// how bright it is with them); null: there's none.
    SDL_Texture* summed() const { return drawnSummed_ ? sum_ : nullptr; }
    /// The light as drawPerPixel last drew it, summed or not; null: there's none.
    SDL_Texture* drawn() const { return !perPixel() ? nullptr : drawnSummed_ ? sum_ : target_; }
    /// What drawAsIs shows from then on: this part of it, 0-1 (the 3D view's is of the floor, not of the screen).
    void setShownPart(const SDL_FRect& part) { shown_ = part; }
    float hot() const { return hot_; }
    /// What of `view` the lights reach that are neither white nor warm (coloured light: shine.frag.hlsl), world units, after
    /// buildShadows. Nothing (w 0): there are none.
    SDL_FRect colouredIn(const Camera& view) const;
    /// What a thing takes of the ambient light and the glows at its foot, 0-1 each, after buildShadows.
    FootShade footShade(const lightshadow::Caster& c) const;
    /// The outlines' mask atlas (ShadowOutlines::kWidth x kHeight), a render target; null with shadows off.
    SDL_Texture* outlineAtlas() const { return outlineAtlas_; }
    /// Whether this frame's lights are shadowed: sample then looks at what's in their way.
    bool shadowed() const { return shadowsBuilt_; }
    /// The shadow table, a row for each light (light_shadow.hpp), and the lights' quads drawn with `state`'s shader instead
    /// of fx_light_shadow, added up in the render target: relief's (relief.hpp).
    SDL_Texture* shadowTable() const { return shadowTable_; }
    /// Which one it is, counting each made: turned off and on, the light has a new table, which may be at the old one's address.
    std::uint64_t shadowTableMade() const { return shadowTableMade_; }
    /// (`glows`: the creatures' own (LightSource::glow) alone; else all the others.)
    void drawWays(SDL_Renderer* renderer, const Camera& camera, SDL_GPURenderState* state, bool glows) const;
    /// The light on a thing (light_receivers.hpp). sample(x, y)'s with no shadows.
    Rgb sample(const lightshadow::Receiver& to) const;
    /// The shadows' GPU objects let go (before the renderer goes).
    void releaseGpu() { setShadows(nullptr, nullptr); }
    /// Per-pixel's light at a point worked out over every light of the last build() (sample looks
    /// only at the lights near the point, which gives the same): the tests' reference.
    Rgb sampleEveryLight(float x, float y) const;
    /// Per-pixel: multiplies the light over the whole screen (called with the floor drawn and
    /// nothing else); `camera` is the screen's.
    void drawPerPixel(SDL_Renderer* renderer, const Camera& camera);
    /// The light drawPerPixel last drew, by itself, over the whole of the render target, w x h (one of floats). False:
    /// there's none. `seen` (SightMap::mask; null: everything): where it's black there's only the ambient light, so
    /// that what's blurred or gathered from this tells nothing of a lamp or a fire in a room that's out of sight.
    bool drawAsIs(SDL_Renderer* renderer, int w, int h, SDL_Texture* seen);

    /// A light as the last build() worked it out (flicker in), for shader effects lit by it.
    struct PointLight {
        float x = 0;
        float y = 0;
        float radius = 0;
        Rgb color{};
    };
    /// The last build()'s round lights (anti-lights and cones left out) reaching the world
    /// rectangle, the widest first, up to out.size() of them; how many it wrote. (HD water's
    /// sheen: hd_water.hpp.)
    std::size_t pointLights(float left, float top, float right, float bottom, std::span<PointLight> out) const;
    /// Each of the last build()'s lights as it was worked out (the 3D view's shadows: view3d_shadows.cpp).
    template <class Fn>
    void eachLight(Fn&& fn) const
    {
        for (const auto& l : resolved_) {
            fn(l);
        }
    }

private:
    struct Accum {
        float r = 0;
        float g = 0;
        float b = 0;
    };
    /// A light as build() worked it out this frame (flicker applied).
    struct Resolved {
        float x = 0, y = 0;
        float radius = 0;    ///< lightRadius(intensity)
        float whole = 0;     ///< floor(intensity); one with a Waver's, all of it
        float numerator = 0; ///< min(intensity, 31) + 4
        Rgb color{};
        bool anti = false;
        std::uint16_t row = 0; ///< its row of the shadow table; 0: unshadowed (pickShadowed)
        bool coned = false; ///< a cone's: `soft` says where it lights; else all round
        // (Dynamic shadows' from here on. What's above is looked at for every sprite and wall: a cache line of it.)
        lightcone::SoftKite soft;   ///< (a cone's)
        lightcone::Cone cone;
        float swayX = 0, swayY = 0; ///< its Waver's, which buildShadows moves it by, as far as there's room
        float stillX = 0, stillY = 0; ///< and where it would be without (after buildShadows, one with a row)
        float height = 0; ///< LightSource's, likewise its owner and whether it's live
        std::uint32_t owner = 0;
        bool live = false;
        bool carried = false, glow = false, item = false, shadowless = false, chained = false;
        float further = 1;     ///< LightSource's
        float lift = 0;        ///< how much brighter it is where it's weakest, with a row
        float fade = 0;        ///< and how fast it fades on its way in haze, for each unit
        std::uint8_t outlines = 0; ///< how many outlines it throws (buildShadows)
        bool flame = false;    ///< it sways: another light each frame
        bool sameRow = false;  ///< its row has the last frame's in it, which is as this one's would be (giveRows)
        std::uint64_t key = 0; ///< what its row is made of (lightshadow::Builder::keyOf)
    };
    const Accum* at(int i, int j) const;
    Rgb sampleExact(float x, float y) const;
    /// What there is at a place: the lights' sum without the things' shadows, and how much of it is left with them.
    struct There {
        Accum light;
        float share = 1;
    };
    /// (`glows`: with what creatures and items give off themselves.)
    template <class Shares, class Sky, class FromSun>
    There lightsAt(float x, float y, bool everyLight, bool glows, Shares&& shares, Sky&& sky, FromSun&& sun) const;
    /// sampleExact's sum at (x, y), each light by `shares(light)` of it.
    /// (`sky`: how much of the sky's light gets there.)
    template <class Shares, class Sky, class FromSun>
    Rgb sumAt(float x, float y, bool everyLight, Shares&& shares, Sky&& sky, FromSun&& sun) const;
    lightshadow::ConstRow rowOf(const Resolved& l) const;
    /// How much of a light gets to the floor at (x, y).
    lightshadow::Shares floorShares(const Resolved& l, float x, float y) const;
    static lightshadow::Light shadowLight(const Resolved& l);
    /// The quad over a light's circle on `camera`, or a cone's kite, put with those to be drawn; and those drawn.
    void addQuad(const Resolved& l, const Camera& camera, float row) const;
    void drawQuads(SDL_Renderer* renderer, SDL_BlendMode blend) const;
    mutable std::vector<SDL_Vertex> vertices_;
    mutable std::vector<int> indices_;
    /// The lights that may reach world point (x, y) (resolved_ indexes, in resolved_'s order);
    /// `inside` false outside the buckets (every light counts there).
    std::span<const std::uint32_t> bucketAt(float x, float y, bool& inside) const;
    /// The buckets made again over resolved_ (build's end; per-pixel only: none for the grid).
    void bucketLights(const Camera& camera);
    /// How much of its colour one light gives at a point d2 (squared world units) away, were nothing in its way.
    static float amountAt(const Resolved& l, float d2, bool summed = false);
    /// So much of one light, added into p and clamped.
    /// (`summed`: with dynamic shadows, not clamped above: eased() at the end does.)
    static void add(Accum& p, const Resolved& l, float amount, bool summed = false);
    /// Such a sum, of one colour, as it's shown; `clear`: what it would be without the things' shadows; `hot`: setHot's,
    /// for that colour; `deep`: Look's.
    static float eased(float sum, float ambient, float hot);

    int originI_ = 0; ///< lattice index of grid column 0 (world x = 23 * i - 11)
    int originJ_ = 0;
    int width_ = 0;
    int height_ = 0;
    Rgb ambient_{255, 255, 255};
    std::vector<Accum> grid_;
    SDL_Texture* texture_ = nullptr;
    int textureWidth_ = 0;
    int textureHeight_ = 0;
    bool gridUp_ = false; ///< texture_ has build()'s grid_ (a floor in pieces is lit with it piece by piece)
    std::vector<Resolved> resolved_;
    /// resolved_ by where they can light (sampleExact): a grid of square cells over the view and a
    /// margin, each cell's lights (their indexes, in resolved_'s order) those whose circle (or
    /// cone's kite) may reach into it. Made again with resolved_ by build(), its only writer.
    float bucketLeft_ = 0;
    float bucketTop_ = 0;
    float bucketCell_ = 1;
    int bucketsW_ = 0;
    int bucketsH_ = 0;
    std::vector<std::uint32_t> bucketStart_; ///< cell c's lights: bucketLights_[bucketStart_[c], bucketStart_[c + 1])
    std::vector<std::uint32_t> bucketLights_;
    std::vector<std::array<int, 4>> bucketSpan_; ///< each light's cells (x0, y0, x1, y1), reused
    std::vector<std::uint32_t> bucketFill_;      ///< the fill's place in each cell, reused
    std::vector<std::pair<int, int>> conePoints_; ///< a cone's grid points (rasterize), reused
    SDL_GPURenderState* perPixel_ = nullptr;
    SDL_Texture* white_ = nullptr;
    // Per-pixel light, screen-sized: only the one that's drawn into is there.
    SDL_Texture* target_ = nullptr;
    SDL_Texture* sum_ = nullptr; ///< with dynamic shadows: the lights' whole sum, eased as it's drawn

    // Dynamic shadows: the table's texture (a row a light: its rays, then its outlines), the outlines' masks,
    // the render state that reads them, and this frame's rows (row 0 kept empty: no light has it).
    static constexpr int kShadowRows = 1024;
    SDL_GPUDevice* shadowDevice_ = nullptr;
    SDL_GPUShader* shadowShader_ = nullptr; ///< setShadows' (not ours)
    SDL_Texture* shadowTable_ = nullptr;
    std::uint64_t shadowTableMade_ = 0; ///< how many of it have been made
    SDL_Texture* outlineAtlas_ = nullptr;
    SDL_GPUSampler* shadowSampler_ = nullptr;
    SDL_GPUSampler* outlineSampler_ = nullptr;
    SDL_GPURenderState* shadowState_ = nullptr;
    lightshadow::Builder shadowBuilder_;
    std::size_t shadowRows_ = 0; ///< the rows pickShadowed gave out, row 0 with them; 0: it hasn't
    bool shadowsBuilt_ = false;  ///< buildShadows has made them for the last build()'s lights
    /// Each light its row: the one it had, if nothing about it or near it has changed.
    void giveRows();
    /// The rows that aren't as they were, into the texture.
    bool uploadRows();
    /// So many of halves_'s rows from `first` on, into the texture by a buffer that's kept (SDL_UpdateTexture makes one each
    /// time, which takes longer than all the rest). False: it can't be done so.
    bool copyRows(std::size_t first, std::size_t rows);
    SDL_Renderer* shadowRenderer_ = nullptr;
    SDL_GPUTransferBuffer* rowBuffer_ = nullptr;
    std::size_t rowBufferRows_ = 0; ///< how many it has room for
    // The rows, kept from frame to frame: most lights stand still among things that do.
    std::vector<lightshadow::Ray> rays_;
    std::vector<std::uint16_t> halves_; ///< the rows as the texture has them
    std::vector<std::uint16_t> tails_;  ///< this frame's, what comes after their rays (some of it changes with the picture shown)
    struct KeptRow {
        std::uint64_t outlined = 0; ///< which casters it has as outlines
        bool taken = false;         ///< a light has it this frame
        bool changed = false;       ///< and it isn't in the texture yet
    };
    std::vector<KeptRow> kept_;
    std::unordered_map<std::uint64_t, std::uint16_t> keptRows_; ///< the row of each light that stands still, by its key
    std::vector<std::uint32_t> outlined_; ///< buildShadows': a light's casters with an outline, reused
    /// buildShadows': an outline thrown in one light, which those carried about there leave out.
    struct Cut {
        std::uint32_t owner = 0; ///< whose outline
        const Resolved* light = nullptr;
        lightshadow::Thrown thrown; ///< (its place in the world)
        lightshadow::OutlineTexels outline;
        float strength = 0; ///< how much darker it makes the floor at the feet
    };
    std::vector<Cut> cuts_;
    std::vector<std::uint32_t> glowing_; ///< buildShadows': the owners of the items' glows, in order
    void setLook();
    /// The items' white lights coloured (buildShadows), with the lights' rows built.
    void colourGlows();
    float hot_ = 0;
    BounceLight* bounce_ = nullptr;
    Sun* sun_ = nullptr;
    lightshadow::Look look_; ///< the shader's settings, with the air's haze
    int darkness_ = lightshadow::kDefaultDarkness; ///< setDarkness's
    std::optional<SkyLight::Source> skySource_;
    SkyLight sky_;
    SkyLight ambientShade_; ///< the shade in the ambient light at the things' feet
    bool ambientShaded_ = false; ///< there are some this frame
    std::array<float, 4> view_{}; ///< build()'s camera's: left, top, right, bottom
    SDL_GPURenderState* skyBlur_ = nullptr;
    SDL_FRect shown_{0, 0, 1, 1}; ///< setShownPart's
    bool drawnSummed_ = false; ///< drawPerPixel last drew into sum_, not target_
};

} // namespace noxsdl

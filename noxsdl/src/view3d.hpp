// The world in first person, Doom style (the console's view3d, not listed by help), over the
// unchanged game logic.
//
// Only the drawing and the mouse change. The game still runs as noxsdl runs it: the client sends
// the same facing, moves and cursor point it would from the 2D view, worked out from the 3D one.
//
// Drawing (draw):
//   floor     drawn by MapView::drawFloor (tiles, edges, the light map) into a texture of the
//             area round the eye, seen from above, with the things that lie on it (BELOW:
//             plates, blood, scorch marks); then that texture laid on the ground plane
//   walls     boxes along each wall cell's arms (the sight code's half-diagonals), their faces
//             textured by the wall's own sprite. Nox's projection is oblique: world (x, y, z) is
//             drawn at screen (x, y - z), so every point of a face has its pixel in the sprite
//             exactly where the 2D view draws it
//   things    billboards facing the eye: the map's objects and the live drawables (noxsdl's
//             scene sprites), each pixel row of the sprite at the height it stands for in the 2D
//             view (row y is height base - y); doors are panels along their leaf
//   order     back to front (painter's), no depth buffer: SDL_Renderer has none
//   lava      with the model pack: the lava floor flows and shines (view3d_lava.cpp), over the floor
//             where a mask made of the floor's own tiles and edges has it
//   halo      with the model pack: what shines by itself goes through the 2D view's bloom (addHalo)
//   look      up and down by shearing (Build engine style), so upright things stay upright and a
//             billboard is a plain screen rectangle drawn through SpriteCache::render (tints,
//             mips, the HD pack all as in 2D)
//
// The mouse (mouse look: no window open, Left Alt not held):
//   facing    the camera's forward, flat (XY only), for every facing the client sends
//   cursor    the crosshair's ray traced into the scene: on a thing's billboard, the thing's foot
//             (as if its foot circle were clicked in 2D); else the ground straight ahead along
//             the flat forward (the floor's hit, a wall's base). Never a height: the game's
//             missiles fly flat. noxsdl gets it as mousePos(), in the 2D view's pixels, so its
//             hover, pickup, use, talk and aiming all work on it unchanged; what it's on gets the
//             2D view's ring at its feet (setRing). An item is hit on a padded box round it
//   speed     its own (Options' Mouse slider while the 3D view is on; noxcore.cfg MouseSpeed3D)
//   clicks    kept off the HUD's windows (they'd be under the 2D cursor point)
//   windows   with any window open (inventory, book, menus, shops, chat) the cursor is back and
//             the windows work as in 2D
//
// Keys: W A S D or the arrows walk (forward, back, sideways); 1-5 the spell slots, E / R the spell
// sets; Left Alt held frees the cursor. Command line (tests): --3d starts in it, --3d-look YAW PITCH
// (degrees) aims it.
//
// The game controller (pad/pad_play.cpp's padPlaySteer3D): the left stick walks as W A S D do, by
// its lean (a light one walks, a full one runs: the cursor point's distance, as in 2D); the right
// stick turns the view as the mouse does; the crosshair is the pad's aim (no target of its own).
// Its own made-up clicks on windows (the D-pad's cursor) aren't moved off them.
#pragma once

#include "baked_shadow.hpp"
#include "camera.hpp"
#include "lighting.hpp"
#include "map_view.hpp"
#include "scene_order.hpp"
#include "sight.hpp"
#include "sprite_cache.hpp"
#include "thing_art.hpp"
#include "view3d_bridges.hpp"
#include "view3d_fire.hpp"
#include "view3d_gpu.hpp"
#include "view3d_keys.hpp"
#include "view3d_far.hpp"
#include "view3d_fog.hpp"
#include "view3d_mist.hpp"
#include "view3d_spells.hpp"
#include "view3d_water.hpp"
#include "view3d_weather.hpp"
#include "view3d_points.hpp"
#include "view3d_shadows.hpp"
#include "crosshair.hpp"
#include "view3d_eye.hpp"
#include "view3d_third.hpp"
#include "view3d_sky_pass.hpp"
#include "view3d_store.hpp"
#include "view3d_figures.hpp"

#include "noxcore/client/headless_client.hpp"
#include "noxcore/things/modifier.hpp"

#include <utility>
#include <array>
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace noxsdl {

class Bloom;
class Effects;
struct PlayerLayer;
enum class LayerSource;

class View3D {
public:
    View3D() = default;
    ~View3D();
    /// Its GPU objects and textures let go (the depth pass, the floor and held-item targets): before
    /// the renderer, whose GPU device they're on, is destroyed (App's view3d outlives it).
    void releaseGpu();
    View3D(const View3D&) = delete;
    View3D& operator=(const View3D&) = delete;

    void setEnabled(bool on)
    {
        letGo_ = letGo_ || (enabled_ && !on);
        enabled_ = on;
    }
    bool enabled() const { return enabled_; }
    /// While it's on: seen from over our shoulder (view3d_third.hpp), not from our own eyes. All else is first person's:
    /// the keys, the mouse, the crosshair.
    void setThirdPerson(bool on) { third_ = on; }
    bool thirdPerson() const { return third_; }
    /// The world drawn with the models from above, as the 2D view sees it, wherever first person isn't on
    /// (Options' 3D Everything). The mouse, the keys and all that's drawn over the world stay the 2D view's.
    void setFromAbove(bool on)
    {
        letGo_ = letGo_ || (fromAbove_ && !on);
        fromAbove_ = on;
    }
    bool fromAbove() const { return fromAbove_; }
    /// How wide it sees, degrees across (Options' 3D View; noxcore.cfg FieldOfView).
    void setFieldOfView(int degrees) { fieldOfView_ = degrees; }
    int fieldOfView() const { return fieldOfView_; }
    /// Which of the two this frame is seen as: 1 from above, 0 in first person.
    float above() const { return above_; }
    /// What's over the world on the screen goes where the 2D view has it (not on the way to first person or back).
    bool flat() const { return !drawsWorld() || above_ >= 1; }
    /// In first person: where on the screen a place on the map is, `up` units over who stands there. None when it's
    /// behind us or further off than anything is drawn.
    std::optional<SDL_FPoint> onScreen(float x, float y, float up) const;
    /// Screen pixels a unit there.
    float pixelsAUnit(float x, float y) const { return focal_ / std::max(toCam(x, y, 0).depth, 8.0f); }
    /// How far upright pictures lean back (degrees, 0-60): the art is drawn from above, so a
    /// sprite's rows go back by their height above its bottom times tan(tilt), its tops (a
    /// barrel's lid, a sign's edge, a head) receding as seen from above. The console's view3d tilt.
    void setTilt(float degrees) { tiltTan_ = std::tan(std::clamp(degrees, 0.0f, 60.0f) * 0.017453292f); }
    float tilt() const { return std::atan(tiltTan_) * 57.29578f; }
    /// How much taller walls (and doors) stand than pictured, their pictures stretched up evenly
    /// (0-1). The console's view3d walls (percent).
    void setWallRaise(float fraction) { wallRaise_ = std::clamp(fraction, 0.0f, 1.0f); }
    float wallRaise() const { return wallRaise_; }
    /// Degrees: yaw 0 east, 90 south (Nox's facing); pitch up positive.
    void setLook(float yawDegrees, float pitchDegrees);

    /// The 3D model pack (view3d_pack.hpp), an optional download: this file (--model-pack),
    /// else the first of findModelPack's `candidates` there (beside noxcore.exe, the game folder;
    /// looked for once). Read the first time the view draws with the depth pass: models are drawn
    /// only with it (the fallback's back-to-front order can't sort a model's own faces).
    void setModelPack(std::filesystem::path path) { modelPath_ = std::move(path); }
    void findModelPack(std::span<const std::filesystem::path> candidates);
    const std::filesystem::path& modelPack() const { return modelPath_; } ///< (empty: none)
    /// Things the pack has a model for drawn as their models (the console's view3d models; on).
    void setModels(bool on) { modelsOn_ = on; }
    bool models() const { return modelsOn_; }
    /// How much of the sky the weather hides, 0-1.
    float skyCover() const { return weather_.cover(); }
    /// The pack is read and in use.
    bool hasModelPack() const { return assets_ != nullptr; }
    /// There's a file to read it from.
    bool hasModelFile() const { return !modelPath_.empty(); }

    /// Each frame before anything else: whether the world is up (a game, or the map viewer), and
    /// whether a window or menu wants the mouse (the cursor is back while one is), and one that has the
    /// keyboard too (no walking).
    void beginFrame(bool inWorld, bool windowWantsMouse, bool windowWantsKeys)
    {
        people_.clear();
        inWorld_ = inWorld;
        windowWantsMouse_ = windowWantsMouse;
        windowWantsKeys_ = windowWantsKeys;
        if (std::exchange(letGo_, false) && !enabled_ && !fromAbove_) {
            releaseGpu(); // (switched off: near 100 MB of targets, made again if it comes back)
        }
    }
    /// The wall and floor tables are others now (a game with a mod's own): what was measured of them forgotten.
    void tablesChanged()
    {
        wallHeights_.clear();
        wallAssets_.clear();
        facadesOf_ = {};
    }
    /// First person: the keys and the mouse are its own.
    bool active() const { return enabled_ && inWorld_; }
    /// The 3D view draws the world, in first person or from above (not with nothing to draw the models by: the 2D
    /// view's then).
    bool drawsWorld() const
    {
        return inWorld_ && (enabled_ || (fromAbove_ && !(depthTried_ && !depth_) && !(assetsTried_ && !assets_)));
    }
    /// The mouse turns the view and the crosshair aims.
    bool looking() const { return active() && !windowWantsMouse_ && !altHeld_; }

    /// Left Alt, W A S D and the arrows, the mouse look; true when the event is used up.
    /// 1-5, E and R are used up too, setting `control` to the game control to run (the spell
    /// slots, previous / next spell set). In mouse look, button and wheel events are moved off
    /// every window (the crosshair is on the world).
    bool handleEvent(SDL_Event& event, std::string& control);
    /// The same keys while a window is up (the inventory, the book) or Left Alt is held: a press nothing else
    /// took, before the game's bindings have it. True when it's one of ours: `control` as above, a walk held.
    bool keyPastWindows(std::uint32_t code, std::string& control);

    /// First person's own keys (view3d_keys.hpp), which handleEvent goes by.
    const view3dkeys::Keys& keys() const { return keys_; }
    void setKeys(const view3dkeys::Keys& keys);
    /// What the spell bar prints on its slots in first person, by the keyboard's layout.
    const std::array<std::string, view3dkeys::kSlots>& slotLabels() const { return slotLabels_; }
    /// The keyboard's layout changed: the labels again.
    void keyLabelsChanged();

    /// In mouse look: the crosshair's point in the world as the 2D view's pixel showing it.
    /// `running`: the ground ahead (not a thing) at least a run's distance out along the same
    /// line, so the game runs us there rather than walks (it walks to a cursor within 100).
    std::optional<SDL_FPoint> cursorMouse(const Camera& camera, bool running = false) const;
    /// The same point whatever has the mouse (the crosshair's place stays the view's middle): where we aim, and
    /// how far off it is says whether we run.
    std::optional<SDL_FPoint> aimMouse(const Camera& camera, bool running) const;
    /// In mouse look with the crosshair on a thing (cursorMouse is its foot), not the ground.
    bool onThing() const { return looking() && target_ && targetThing_; }
    /// Tests (NOXSDL_VIEW3D_NAMES): the type of what's nearest on the crosshair, whether it can be used or not.
    const std::string& named() const { return named_; }
    /// While the 3D view is up: the camera's flat forward as a Nox facing (0 east, 64 south).
    std::optional<std::uint8_t> facing() const;
    /// A movement key held (with no window having the keys; the inventory and the like leave them). The game moves a player only the
    /// way it faces, so while we aim (`attacking`: Action held, or just after a cast from 1-5)
    /// only forward counts: we face the crosshair's way, as the 2D view faces the cursor.
    bool walking(bool attacking) const;
    /// The facing to run at: the keys' direction from the view's (the view's own while aiming),
    /// or `fallback`.
    std::uint8_t walkFacing(std::uint8_t fallback, bool attacking) const;

    // The game controller (padPlaySteer3D), each frame it drives the game.
    /// The left stick from the view (`right` across, `forward` ahead, each -1 to 1 after its dead
    /// zone) and the cursor point's distance for its lean (pad::stickReach: under the run distance
    /// the game walks); all 0 when it's let go. walking() and walkFacing() take it as the keys (the
    /// keys first); while it walks cursorMouse puts the ground point that far out ahead.
    void setPadWalk(float right, float forward, float reach)
    {
        padRight_ = right;
        padForward_ = forward;
        padReach_ = reach;
    }
    /// The right stick's turn (radians: yaw clockwise, pitch up), while the view looks.
    void padLook(float yaw, float pitch);
    /// A cast from the pad's slot buttons: facing the crosshair through its chant (`holdMs`, at
    /// least the moment 1-5 give).
    void noteCast(std::uint64_t holdMs) { aimUntilMs_ = SDL_GetTicks() + std::max<std::uint64_t>(holdMs, kAimMs); }
    /// The camera's flat forward (x, y; length 1), for the pad's pick in front.
    SDL_FPoint forward() const { return {std::cos(yaw_), std::sin(yaw_)}; }

    /// A player's or a player-like creature's pictures, from `from` on in `out`, are of these layers (playerLayers'): the
    /// 3D view may draw it as the pack's figure in their place (view3d_people.cpp). `direction`: its AnimDir on the map.
    struct PersonIs {
        bool own = false, observer = false;
        std::optional<std::array<std::uint8_t, 3>> mono; ///< all of it in this colour
        /// A quiver on the back, in these colours: `layers` have it in some states only (it has pictures for no others).
        std::optional<SpriteCache::Materials> quiver;
    };
    void notePerson(std::vector<MapView::SceneSprite>& out, std::size_t from, std::uint16_t netCode, std::uint8_t direction, const std::vector<PlayerLayer>& layers,
                    const std::vector<SpriteCache::Materials>& materials, PersonIs is);
    /// The same of a creature's picture `out[at]`: `image` of its type's, on its way to `blend`'s, in the state `pose` has it
    /// in. Its figure in the pack goes by the type's name; one with none, or with no such move, keeps its picture.
    void noteCreature(std::vector<MapView::SceneSprite>& out, std::size_t at, std::uint16_t netCode, std::uint16_t type, std::uint8_t direction, const TypeArt& art,
                      const Pose& pose, const nox::things::ImageRef* image, const FrameBlend& blend, const SpriteCache::Materials* dyes, PersonIs is);
    /// The same of the creatures being called, fading in where they come (Effects::sceneSprites' in `out`).
    void noteSummons(std::vector<MapView::SceneSprite>& out, const Effects& effects);
    /// The same of a thing's picture that shows somebody doing something (Horvath talking).
    void noteActor(std::vector<MapView::SceneSprite>& out, std::size_t at, std::uint16_t netCode, std::uint16_t type, const TypeArt& art, const nox::things::ImageRef* image,
                   const FrameBlend& blend);
    /// The same of a thing's picture that may lie on the ground as the piece of a player's figure it is (a sword, a shirt).
    void noteItem(std::vector<MapView::SceneSprite>& out, std::size_t at, std::uint16_t type, const TypeArt& art, const SpriteCache::Materials* dyes);

    /// The area the light map is built over: the 3D view's, else `camera`.
    Camera worldCamera(const Camera& camera) const;
    /// A drawable's AnimDir (3 x 3 grid, 4 unused) for its picture as the eye sees it: the art is
    /// drawn for an eye to the south looking north, so in 3D the facing is turned by our line of
    /// sight to it (a creature running at us shows its front from any side). As it is in 2D.
    std::uint8_t seenDirection(std::uint8_t direction, float x, float y) const;

    /// The ring at the feet of what's under the crosshair, as the 2D view draws it under what's
    /// under the cursor (noxsdl's drawHoverRing works it out): its centre, radius and colour.
    struct Ring {
        float x = 0, y = 0, radius = 0;
        SDL_Color colour{255, 255, 255, 255};
    };
    /// This frame's rings (none: nothing under the crosshair or the cursor; the second the controller's, under what its
    /// A takes), drawn on the floor by draw().
    void setRings(std::optional<Ring> ring, std::optional<Ring> second = std::nullopt) { rings_ = {ring, second}; }

    enum class Reticle { Plain, Enemy, Friend, Pickup, Use, Talk, Caution, Target };
    /// The crosshair at the view's centre.
    void drawCrosshair(SDL_Renderer* renderer, Reticle reticle = Reticle::Plain) const;

    struct Frame {
        SDL_Renderer* renderer = nullptr;
        MapView& view;
        SpriteCache& sprites;
        Camera& camera; ///< noxsdl's 2D camera: its centre is the eye; the viewer's arrows move it
        LightMap* light = nullptr;
        std::span<const MapView::SceneSprite> extra; ///< the live drawables and effects (noxsdl's)
        const std::set<std::uint32_t>* liveCodes = nullptr;
        const nox::client::HeadlessClient* client = nullptr; ///< live: our equipment, for the held weapon
        ThingArt* art = nullptr;
        const nox::things::ModifierDb* modifiers = nullptr;
        double time = 0;        ///< game frames
        /// How far the camera's place may be off the true one, the server's units being whole (SteadyPlace: 0, it's
        /// exact, or not ours), and whether it moves every frame (Smoothing).
        float cell = 0;
        bool glides = false;
        bool attacking = false; ///< Action held: the held weapon swings as it goes down
        const Effects* effects = nullptr; ///< the particles, beams and glows, drawn in 3D (depth pass only)
        /// In a game: the 2D view's line of sight. Given, what the server sends (its drawables and
        /// the effects) is drawn only where the 2D view would show it: in the 2D view's rectangle
        /// (camera) and seen by its sight test. Release builds always give it, so the 3D view never
        /// shows what the 2D view hides (behind sight blockers, past the screen's edge).
        const SightMap* sight = nullptr;
        /// That rectangle, where it isn't the camera's (view3d_app.hpp's sightCamera).
        const Camera* seen = nullptr;
        /// The same from above, for the dark it lays over the floor (SightMap::drawMask).
        SightMap* mask = nullptr;
        /// From above: what's drawn on the floor under everything that lies or stands on it (the ring under the cursor's
        /// thing, a mode's own), on the camera given; and what's drawn over it all (the particles and beams; `bloom`:
        /// into the bloom).
        std::function<void(const Camera&)> onFloor;
        /// With shadows: what's drawn on the lit floor before anything that lies on it (the shade along the walls and round
        /// what stands); and the light bounced off it.
        std::function<void(const Camera&)> shade;
        BounceLight* bounce = nullptr;
        std::function<void(bool bloom)> over;
        /// Live: our own player as noxsdl draws it, for the eye's height (jumpLift): its height (z:
        /// riding an elevator, dropping into a pit), its type, and its animation state with the
        /// game frame it began (live_scene's AnimTrack: a jump's held landing in it).
        struct Self {
            float z = 0;
            std::uint16_t typeId = 0;
            std::uint8_t animState = 0;
            double animStart = 0;
        };
        std::optional<Self> self;
        /// With `light`: builds a light map over another area as noxsdl builds the frame's (a
        /// ride's old place, Ride), its lights the same.
        std::function<void(LightMap&, const Camera&)> lightAt;
        /// Live: a drawable's animation start as the 2D scene tracks it (AnimTrack; 0 if it has
        /// none), for the solid things' one-shot animations (a workstation breaking).
        std::function<double(std::uint16_t netCode)> animStart;
        Bloom* bloom = nullptr; ///< the halo round what shines, if it's on
        /// With Dynamic Shadows on (view3d_shadows.hpp): how dark they are (lightshadow::deep), and what the sun or moon
        /// goes by.
        struct Shadows {
            float deep = 1;
            bool sun = false; ///< the option
            bool relief = false; ///< and Relief
            Rgb map{};        ///< the map's own light, before the slider and the weather
            float cover = 0;  ///< how much of the sky the weather hides, 0-1
        };
        std::optional<Shadows> shadows;
        /// The weather the place is told to have (view3d_sky.hpp), reached over `fade` seconds; `serial` new each time.
        struct Air {
            sky::Weather weather;
            float fade = 0;
            std::uint32_t serial = 0;
            std::optional<Rgb> fair;          ///< the ambient light without the weather's dark (the sky has its own)
            std::optional<sky::Flash> flash; ///< the lightning that lights the ground
            AirLight::Haze haze;             ///< what hangs in the air (WeatherFx::air),
            float dust = 0;                  ///< and the dust the wind drives (WeatherFx::dust)
        } air;
    };
    /// Whether the sight lets a live drawable's sprite be seen (this frame's, once drawn).
    bool shows(const MapView::SceneSprite& e) const { return !unseen(e); }
    /// The world, in the frame's target (camera.viewWidth x viewHeight).
    void draw(const Frame& f);

private:
    /// A point in camera space: across (right +), depth (forward), up (from the eye).
    struct Cam {
        float x = 0;
        float depth = 0;
        float up = 0;
    };
    /// A vertex being clipped: camera space, texture coordinates, colour.
    struct ClipVertex {
        Cam p;
        float u = 0;
        float v = 0;
        SDL_FColor c{1, 1, 1, 1};
    };
    /// Triangles with one texture (`count` vertices of tris_ from `first`), at one depth in the
    /// drawing order.
    struct Batch {
        SDL_Texture* texture = nullptr;
        const Sprite* sprite = nullptr; ///< made ready() before it's drawn; its tint, if any
        int first = 0;
        int count = 0;
        std::uint8_t alpha = 255; ///< under 255: translucent (drawn after the opaque, blended)
        bool linear = false;      ///< filtered (HD art, the floor)
        DepthPass::Kind kind = DepthPass::Kind::Scene; ///< particles: no texture (view3d_particle)
        bool glows = false;            ///< a light's own picture (DepthPass::Draw::glows)
        /// With shadows (view3d_shadows.hlsli's `kind`): 1 a surface, 2 a picture standing at the first three, 3 the floor, 0 none.
        std::array<float, 4> foot{0, 0, 0, 1};
        std::int32_t shadowImage = -1; ///< its picture's image: its baked shadow not drawn (DepthPass::mask)
        DepthPass::Place place = DepthPass::Place::Things;
        bool soft = false; ///< blended whatever its alpha
    };
    /// Something that casts its own shadow on the floor (drawShadows): a picture's body stood at
    /// `base` (row y at height base - y), or a box (its diamond, `height` tall).
    struct Caster {
        const Sprite* sprite = nullptr; ///< null: the box
        SDL_Rect body{};                ///< in the sprite's own pixels
        float left = 0, base = 0, top = 0;
        SDL_FPoint corners[4]{};
        float height = 0;
    };
    /// A particle's quad (addParticle, addRibbon): its corners and how far it is.
    struct ParticleQuad {
        ClipVertex v[4];
        float depth = 0;
    };
    /// A billboard: a sprite in a screen rectangle.
    struct Board {
        const Sprite* sprite = nullptr;
        SDL_FRect dst{};
        Rgb light{};
        std::uint8_t alpha = 255;
        float scale = 1; ///< screen pixels per sprite pixel
    };
    struct Item {
        float depth = 0;
        bool board = false;
        int index = 0;
    };

    /// With Frame::sight: a point outside the 2D view's rectangle (a drawable's foot: some room
    /// for its picture past the sides and the bottom, which rises into the view).
    bool offView(float x, float y) const;
    /// Frame::sight's test for this frame (false without one): a point the 2D view doesn't show.
    bool unseen(float x, float y) const;
    /// How much there is of something the server sent that's in sight, 0-255: in first person it doesn't stand there at once
    /// when it comes into sight far off. (It's never there before the 2D view would show it, nor after.)
    std::uint8_t alphaOf(const MapView::SceneSprite& e);
    struct Arrival {
        double first = -1e9, last = -1e9;
    };
    std::unordered_map<std::uint32_t, Arrival> arrivals_; ///< by its sight key: in sight since, and last (arrivalClock_)
    double arrivalClock_ = 0; ///< seconds seen: a long frame counts as a short one
    /// And for a live drawable's sprite, as the 2D scene tests it (SightMap::drawableSeen).
    bool unseen(const MapView::SceneSprite& e) const;

    Cam toCam(float x, float y, float z) const;
    /// How far over who's at a place on the map is drawn: the map is flat where a building has stairs, and
    /// they stand on them as in the picture. Only what's drawn moves; and the crosshair, with it.
    struct Over {
        float x = 0, y = 0, up = 0;
        bool raised() const { return up > 1; }
    };
    Over over(float x, float y) const;
    /// And a thing standing there: a flame in one of a building's own bowls, too.
    Over overThing(float x, float y) const;
    /// The ground straight ahead of the crosshair with stairs about: how far off, or none.
    std::optional<float> stairsAhead() const;
    SDL_FPoint project(const Cam& p) const;
    float fog(float distance) const;
    SDL_FColor shade(Rgb light, float distance) const;
    /// A convex polygon added to `batch` as triangles (tris_).
    void emit(Batch& batch, const ClipVertex* poly, int n);
    /// A triangle clipped to the near plane: its corners in `out` (up to 4), how many.
    int clipTriangle(const ClipVertex* tri, ClipVertex* out) const;
    /// This frame's batches and billboards, back to front through SDL_Renderer (no depth pass).
    void drawSorted(const Frame& f);
    /// This frame's batches through the depth pass; false if it couldn't.
    bool drawDepth(const Frame& f);
    // From above (view3d_above.cpp).
    /// A picture of the 2D scene's, and where it is.
    struct Card {
        const Sprite* sprite = nullptr;
        float x = 0, y = 0;         ///< its top left on the map, less its offset
        float footX = 0, footY = 0;
        float depthY = 0;           ///< the place on the map it's as near as
        float left = -1e9f, right = 1e9f, bottom = 1e9f; ///< nothing of it past these
        float scale = 1, pivotX = std::numeric_limits<float>::quiet_NaN(), pivotY = std::numeric_limits<float>::quiet_NaN();
        Rgb light{255, 255, 255};
        std::uint8_t alpha = 255;
        bool lit = false;           ///< by the map's light at its foot
        bool glows = false;
        std::int32_t image = -1;
        int order = 0;              ///< in the scene: the later over the earlier
    };
    void sortAbove(const Frame& f);
    void gatherAbove(const Frame& f);
    bool cardOf(const Frame& f, std::size_t index, Card& c);
    void addCard(const Frame& f, const Card& c, DepthPass::Place place);
    void addWallAbove(const Frame& f, const nox::map::Wall& w, DepthPass::Place place, int order);
    void addAbove(const Frame& f);
    void drawDecalsAbove(const Frame& f, const Camera& above);
    void drawFloorAbove(const Frame& f, const Camera& above);
    void makeDark(const Frame& f);
    /// The shadows the pictures of what's drawn as models have painted in them, onto the floor (without dynamic shadows).
    void paintShadows(const Frame& f);
    std::unordered_map<std::int32_t, SDL_Texture*> painted_; ///< by image: its painted shadow alone
    void drawOver(const Frame& f);
    scene::Groups aboveGroups_;
    std::vector<std::uint8_t> aboveStood_; ///< by MapView's sceneItems_: drawn as a model
    SDL_Texture* dark_ = nullptr;          ///< how much of the floor the sight leaves black, the view's size
    bool darkOn_ = false;
    /// The sky this frame, and the colours far things fade to (skyTop_, skyHorizon_): outdoors by
    /// the ambient light and the weather (view3d_sky.hpp); indoors (the floor round the eye is rooms,
    /// caves, dungeons: outdoorShare), a dark rock gradient; eased between over about a second.
    void updateSky(const Frame& f, float dt);
    /// How much of the floor round the eye is outdoor ground (grass, dirt, water, streets)
    /// rather than indoor floor (wood, rugs, brick, tiles, cave, dungeon), 0-1; -1 none known.
    float outdoorShare(const Frame& f);
    float openShare(const Frame& f);
    void easeWeather(const Frame& f, float dt);
    float fromGround() const;
    void findExits(const Frame& f);
    void intoArch(const Frame& f, exits::Exit& e);
    /// The mist in the map's exits that are in view (view3d_mist.hpp).
    void addMist(const Frame& f);
    /// The weather's haze (view3d_fog.hpp).
    void addFog(const Frame& f);
    /// The spells, blasts and the like that aren't pictures (view3d_spells.hpp).
    void beginSpells(const Frame& f);
    void addSpells(const Frame& f);
    const looks::Look* spellLook(const TypeArt& art);
    bool addSpell(const Frame& f, const TypeArt& art, float x, float y, float z, float age, std::uint32_t seed, float much = 1,
                  const std::array<float, 4>& way = {}, float size = 1);
    struct Stand;
    void addField(const Stand& stand, const ModelStore::Matrix& at);
    bool addLiveSpell(const Frame& f, const MapView::SceneSprite& e);
    float ageOf(const Frame& f, const TypeArt& art, std::int32_t image);
    /// The rain, the snow and what the wind carries (view3d_weather.hpp).
    void addWeather(const Frame& f);
    /// The view's numbers for the shaders.
    ModelStore::View viewNumbers(const Frame& f) const;
    /// A vertical face from (ax, ay) to (bx, by), z0 to z1, split into a grid; the texture
    /// coordinates from the sprite at the line (mx0, my0) - (mx1, my1) (the face's own line, or
    /// the wall's centre line), by the oblique projection; `zScale` sprite rows per unit of height
    /// (below 1: the picture stretched taller), the rows taken from `zShift` lower down (a wall's
    /// repeated band).
    /// `nudge`: its points that share nearer the eye along their rays (the same pixels), so a layer
    /// drawn over another in the same plane wins the depth test.
    void addFace(const Sprite& s, float sx0, float sy0, float ax, float ay, float bx, float by, float mx0, float my0,
                 float mx1, float my1, float z0, float z1, const LightMap* light, bool twoSided, float zScale = 1,
                 float zShift = 0, float nudge = 0);
    /// A wall's face (addFace) taller than pictured by wallRaise_, the picture stretched evenly.
    void addWallFace(const Sprite& s, float sx0, float sy0, float ax, float ay, float bx, float by, float mx0, float my0,
                     float mx1, float my1, float height, const LightMap* light, float nudge = 0);
    /// A thing on a wall (a switch, a banner, a torch): its picture on the face of the wall it's
    /// on, as the 2D view places it there. False if there's no wall by it.
    bool addOnWall(const Frame& f, const Sprite& s, float sx, float sy, const MapView::Object& o, const LightMap* light);
    /// Where the crosshair's ray (flat forward from the eye) crosses the line through a and b:
    /// {t, u}, t the distance along the flat forward, u the point along a -> b (0 to 1 on it);
    /// nullopt when they're parallel. (The callers test the height it's at, and what it hits.)
    std::optional<std::pair<float, float>> crosshairCross(float ax, float ay, float bx, float by) const;
    /// A horizontal polygon at height z (a solid's top), textured from the sprite as addFace.
    void addCap(const Sprite& s, float sx0, float sy0, const SDL_FPoint* corners, int n, float z, const LightMap* light,
                float zScale = 1);
    /// A solid thing (IMMOBILE with a BOX extent: obelisks, fireplaces, furniture): its extent's
    /// diamond (rotated 45 degrees, as the game's boxes are) stood up to the sprite's height.
    void addSolid(const Frame& f, const Sprite& s, std::int32_t image, float sx, float sy, const TypeArt& art, float ox,
                  float oy, const LightMap* light);
    /// A round one (solidType: a barrel, a column, a pillar): its picture's lathe shape
    /// (columnFit), twelve sides round, the picture fitted to it as addFurniture's to a box.
    /// False (nothing drawn) when its picture isn't a column's (a lump wider than tall).
    bool addColumn(const Frame& f, const Sprite& s, std::int32_t image, const TypeArt& art, float ox, float oy,
                   const LightMap* light);
    /// Furniture and the like (solidType, not an obelisk; a round one addColumn): a box of the
    /// type's own EXTENT (its diamond, as the game lays boxes) and ZSIZE, with its picture fitted
    /// to the box's outline in the 2D view's projection (screen = x, y - z), so the sides seen in 2D and the top are the
    /// picture as drawn. The hidden sides take `back`'s picture (the type facing the other way:
    /// Desk1's is Desk3's) at the point turned half round the box's centre, else its own.
    /// False (nothing drawn) when its picture stands far taller than the box (a statue whose
    /// ZSIZE is its base's): it's left a billboard.
    bool addFurniture(const Frame& f, const Sprite& s, std::int32_t image, const TypeArt& art, float ox, float oy,
                      const LightMap* light, const Sprite* back, std::int32_t backImage);
    /// The type facing the other way (its numbered variant across the family: Desk1 <-> Desk3 of
    /// Desk1-4, a chair's N <-> N+4 of 1-8) with the same extent, or null. Looked up once a type.
    const TypeArt* oppositeVariant(const Frame& f, const TypeArt& art);
    std::unordered_map<const TypeArt*, const TypeArt*> opposite_;
    /// Where the crosshair's ray (flat forward, rising by the pitch) first enters an upright prism
    /// (a convex footprint, z0 to z1): its distance along the flat forward; nullopt if it misses.
    std::optional<float> rayPrism(const SDL_FPoint* poly, int n, float z0, float z1) const;
    /// A thing's 3D bounds for the crosshair: a box facing the eye round what's drawn of it (its
    /// picture's solid pixels: `across` its middle's offset to our right from the foot, `half` its
    /// half width, z0 to z1 its rows' heights), at the foot (fx, fy). A hit: the pick is its foot.
    void pickBounds(float fx, float fy, float across, float half, float z0, float z1);
    /// The same for what lies in the floor: the ground rectangle (x0, y0)-(x1, y1) it's drawn over.
    void pickFlat(float fx, float fy, float x0, float y0, float x1, float y1);
    /// An image's painted ground shadow (baked_shadow.hpp), worked out once, from its original.
    struct ShadowInfo : BakedShadow {
        /// As a round thing's picture (columnFit), measured on first asking: its side's height
        /// in rows (0: not a column), the row of its base's middle, and its half width and
        /// middle column at each of kColumnRings + 1 heights up the side, bottom first.
        mutable bool columnMeasured = false;
        mutable float columnSide = 0, columnBaseRow = 0;
        mutable std::array<float, 13> columnRadius{}, columnMiddle{};
    };
    static constexpr int kColumnRings = 12;
    const ShadowInfo& shadowInfo(const Frame& f, std::int32_t image);
    /// A round thing's picture (a barrel, a column) as a body turned on a lathe, seen in the 2D
    /// view (screen = x, y - z: a ring of radius r at height z spans r rows each way about row
    /// base - z): its half width at each ring's middle row (shadowInfo's, measured once).
    const ShadowInfo& columnFit(const Frame& f, std::int32_t image);
    std::unordered_map<std::int32_t, ShadowInfo> shadows_;
    const void* shadowMods_ = nullptr; ///< (noxcpp) the mod pictures shadows_' from kModImageBase are of
    // The models (view3d_assets.cpp): the asset pack's, on the GPU (view3d_store.hpp).
    /// A thing drawn as its model this frame.
    struct Stand {
        const TypeArt* art = nullptr;
        const AssetPack::Thing* thing = nullptr;
        const AssetPack::Variant* variant = nullptr; ///< its picture's
        const AssetPack::Variant* next = nullptr;    ///< the picture's after it, `phase` of the way there (its parts' poses)
        float phase = 0;
        std::uint32_t laps = 0; ///< how often its pictures have gone round: a wheel goes on from where they left it
        const nox::things::ImageRef* image = nullptr;
        float x = 0, y = 0, z = 0;
        std::uint32_t seed = 0;                      ///< staggers its flames
        bool lit = false;
        std::uint8_t alpha = 255;
        std::optional<Rgb> light;                    ///< instead of the map's
        std::array<Rgb, 2> dyes{{{255, 255, 255}, {255, 255, 255}}}; ///< what waves of it and the rest
        std::optional<std::uint8_t> door;            ///< a door's angle (0-31)
        // For the shadows (addStand's):
        bool live = false;                           ///< the server's: it may move
        bool still = false;                          ///< keeps its place and its look
        bool placed = false;
        ModelStore::Matrix place;
        float reach = 0;
    };
    /// A kind of wall piece's models.
    struct WallAsset {
        const AssetPack::Variant* piece = nullptr;
        const AssetPack::Variant* ends[4]{};         ///< closing the arm to the NE, SE, SW and NW corner
        const AssetPack::Variant* high = nullptr;    ///< the same for first person, a wall nobody sees over (null: the pack has none)
        const AssetPack::Variant* highEnds[4]{};
        bool cracked = false;                        ///< its piece shows that it can be broken
        float half = 0;                              ///< half its thickness
        float fit = 1;                               ///< from above as much taller, to end where its picture does
    };
    /// The pack opened (once), and put on this renderer's GPU (once each).
    void openAssets();
    bool modelsUp() const { return store_ && modelsOn_; }
    /// A frame's models begun: the map's sent for (once a map), and stands_ picked.
    void beginAssets(const Frame& f);
    void planAssets(const Frame& f);
    void gatherAssets(const Frame& f);
    /// The pack's entry for a type (null: none), looked up once a type and map.
    const AssetPack::Thing* assetOf(const TypeArt& art);
    /// A wall's models, or null: kept a kind.
    const WallAsset* wallAsset(const Frame& f, const nox::map::Wall& w);
    /// Whether a wall is drawn as its higher piece now (on the way up and down too, brought down to the other's height).
    bool wallHigh(const WallAsset& wall) const { return wall.high && above_ < 1 && store_->ready(wall.high->mesh); }
    /// How many times as tall as it is a wall's piece is drawn, that much from above; and how high it then is.
    float wallScale(const WallAsset& wall, bool high, float above) const;
    float wallTop(const WallAsset& wall, bool high, float above) const
    {
        return assets_->meshes()[(high ? wall.high : wall.piece)->mesh].hi[1] * wallScale(wall, high, above);
    }
    /// The walls over the map's doors, between walls that have higher pieces: found again with the walls.
    struct Lintel {
        float x = 0, y = 0;
        const AssetPack::Variant* piece = nullptr;
        const WallAsset* wall = nullptr; ///< one it goes on from
    };
    std::vector<Lintel> lintels_;
    void findLintels(const Frame& f);
    void addLintels();
    /// A wall's model drawn, its open arms closed (`ends`: how many arms of its wall set meet at each point); its height.
    float addWallAsset(const nox::map::Wall& w, const WallAsset& wall);
    /// And each of the pieces that make it up (its variant given to `fn`), the higher ones or the others.
    template <class Fn>
    void eachWallPiece(const nox::map::Wall& w, const WallAsset& wall, bool high, Fn&& fn) const;
    /// A stand's parts now, into standPoses_.
    void posesOf(const Stand& s);
    /// The variant of a type's picture, its model there to draw; and the picture after it (`blend`), for its parts' way there.
    bool pickStand(Stand& s, const AssetPack::Thing& thing, const nox::things::ImageRef* image, const FrameBlend& blend);
    /// Its variant alone, there or not.
    bool pickVariant(Stand& s, const AssetPack::Thing& thing, const nox::things::ImageRef* image) const;
    /// Where a stand's model goes.
    struct StandPlace {
        float x = 0, y = 0, z = 0, yaw = 0, tall = 1;
        SDL_Point leaf{0, 0}; ///< a door's
        Over over;
    };
    StandPlace placeOf(const Stand& s) const;
    static float meshReach(const AssetPack::Mesh& mesh);
    /// How much darker a plant's model has to be to be as its picture is (whose leaves lie in each other's shade): 1 for
    /// what isn't one. Worked out once a variant.
    float shadeOf(const Frame& f, const Stand& s);
    std::unordered_map<const AssetPack::Variant*, float> shades_;
    static bool movesItself(const TypeArt& art, const AssetPack::Thing& thing);
    float placementReach(const AssetPack::Placement& p) const;
    /// stands_ and the placements, drawn (after the walls: things hang on them).
    void addAssets(const Frame& f);
    void addStand(const Frame& f, Stand& s);
    void addPlaced();
    // The flames (view3d_fire.cpp).
    void stirFires(const Frame& f);
    const AssetPack::Flame& flameOf(const TypeArt& art);
    void addFire(const AssetPack::Flame& look, std::uint32_t owner, std::uint32_t seed, float x, float y, float z, float width, float height);
    void addFires(const Stand& stand, const ModelStore::Matrix& at);
    /// `z`: over the floor, but for its type's own height; `owner`: its light's (LightSource::owner).
    bool addFreeFire(const TypeArt& art, float x, float y, float z, std::uint32_t owner, std::uint32_t seed);
    /// A hung thing's place moved onto the face of the wall it's by, on the side its `own` place is; false with none by it.
    bool hangOnWall(SDL_FPoint own, float& x, float& y, float& height, const SDL_FPoint (&foot)[4]) const;
    /// A model's bounds on the map, `pad` out each way.
    void footprint(const AssetPack::Mesh& mesh, const AssetPack::Variant& v, float x, float y, float yaw, float pad,
                   SDL_FPoint (&out)[4]) const;
    /// Whether anything within `reach` of a point on the map can be in the view.
    bool inSight(float x, float y, float reach) const;
    void openFloor(const Frame& f);
    // The lava (view3d_lava.cpp).
    /// Which of the map's tiles have some, and each one's share of it (once a map).
    void planLava(const Frame& f);
    /// The floor's lava this frame: lavaMask_ drawn, its light asked for. Before the floor's things are drawn over it.
    void placeLava(const Frame& f);
    /// Something drawn on the floor (its texture at `on`): the lava isn't drawn over it.
    void coverLava(const Sprite& s, const SDL_FRect& on, std::uint8_t alpha);
    /// lavaMask_ less what lies on the floor; then the lava itself, over the floor's triangles (its batch).
    void finishLava(const Frame& f);
    void addLava(const Batch& floor);
    void releaseLava();
    struct LavaTile;
    void planShares(const Frame& f, const std::vector<bool>& molten, std::vector<LavaTile>& tiles, SDL_Texture*& shares);
    void layShares(const std::vector<LavaTile>& tiles, float x, float y, float wide, float high, float texels);
    void cutShares(const Frame& f, SDL_Texture* shares);
    // The water (view3d_water.cpp).
    void planWater(const Frame& f);
    void cutWater(const Frame& f);
    void addWater(const Frame& f, const Batch& floor);
    void releaseWater();
    float swims(const TypeArt& art, float x, float y) const;
    /// What shines in the picture just drawn, through the bloom.
    void addHalo(const Frame& f);
    void logAssets(int frames);
    /// The map's object `index`, or a live drawable, is one of stands_.
    bool stood(std::uint32_t index) const { return index < stoodObjects_.size() && stoodObjects_[index] == standFrame_; }
    bool stoodLive(std::uint32_t key) const { return std::ranges::binary_search(stoodKeys_, key); }
    /// A building's model stands for the map's painted facades.
    bool facadeModelled() const { return modelsUp() && facadePlaced_; }
    /// Whether a type is drawn as a solid (IMMOBILE with a box extent, not hung on a wall, not
    /// animated, not a floor thing).
    static bool solidType(const TypeArt& art);
    /// Whether a type is drawn into the floor (BELOW, shadows, a bridge's raised pieces).
    static bool floorType(const TypeArt& art);
    /// A roof drawn `raised` up in 2D (a tent's top), as a level at canopy height.
    void addCanopy(const Sprite& s, float sx, float sy, float raised, const LightMap* light);
    /// Whether a type is an item lying on the ground (PICKUP, not a creature or fixture, low).
    static bool itemType(const TypeArt& art);
    /// Whether the crosshair should find a type by its 3D bounds (pickBounds): an item, a
    /// creature or player, something to use.
    static bool interactiveType(const TypeArt& art);
    /// The world y an item's billboard stands on so all of it is upright (its lowest solid row).
    float standingBase(const Frame& f, std::int32_t image, float sy, float height);
    /// An image's opaque pixels' bounds (its own pixels), measured once.
    SDL_Rect opaqueBounds(const Frame& f, std::int32_t image);
    void addFloor(const Frame& f);
    /// Facades painted on the floor (floor types named *Facade*: Dun Mir's castle front), stood
    /// up: in each column of the ground they cover, their southernmost edge is where the building
    /// meets the ground, and a point a distance north of it on the floor is that far up it (the
    /// oblique projection). A standing surface there, from the floor texture (lit as drawn).
    void addFacades(const Frame& f);
    void findFacades(const Frame& f);
    void addWalls(const Frame& f);
    void addThings(const Frame& f);
    /// The effects (Effects' particles, sparks, puffs, orbs, beams and glows) as particles: at
    /// their real heights, facing the eye, lit and fogged, through the depth pass.
    void addEffects(const Frame& f);
    /// A particle at world (x, y, z) of `radius`: mode 0 glow (added), 1 core, 2 puff (`seed`).
    void addParticle(float x, float y, float z, float radius, SDL_Color colour, float alpha, int mode, int seed = 0);
    /// A glowing line from (a) to (b), `width` each side, facing the eye (added; else blended).
    void addRibbon(float ax, float ay, float az, float bx, float by, float bz, float width, SDL_Color colour, float alpha,
                   bool added = true);
    /// One of setRings' lying on the floor (a ribbon bent round its circle).
    void addRing(const Ring& r);
    /// A billboard for a sprite drawn in 2D at world top-left (sx, sy), standing at (bx, by).
    /// `shadowImage`: the picture's image, its baked shadow left out and its own cast instead
    /// (casters_); -1 drawn as it is.
    void addBoard(const Sprite& s, float sx, float sy, float bx, float by, Rgb light, std::uint8_t alpha, float bias,
                  std::int32_t shadowImage = -1, float up = 0);
    /// A sprite as the 2D view draws it at world top-left (sx, sy), lying on what's `up` there.
    void addFlat(const Sprite& s, float sx, float sy, float up, Rgb light, std::uint8_t alpha);
    /// This frame's casters' shadows into floorTexture_: each picture's body (its baked shadow
    /// left out) laid down along the light, each box's outline and its top's; dark, see-through.
    void drawShadows(const Frame& f);
    /// A picture drawn at (sx, sy) standing on `base`: when its art has a baked shadow, its body
    /// is a caster (casters_) and its image returned (for addBoard to leave that shadow out);
    /// else -1.
    /// `up`: how high it stands, on a building's stairs (its shadow lies there then).
    std::int32_t castShadow(const Frame& f, const Sprite& s, std::int32_t image, float sx, float sy, float base, float up = 0);
    // The shadows with Dynamic Shadows on (view3d_shadows.cpp), in place of the casters' above.
    /// A frame's begun: made if they're wanted and aren't there, let go if they aren't.
    void beginShadows(const Frame& f);
    void letShadowsGo();
    /// A standing picture's outline cast: its left edge, foot and top as the 2D view has them, `up` off the floor, its
    /// thing at `x`. `still`: the map's own.
    void castCard(const Sprite& s, std::int32_t image, float left, float foot, float top, float up, float x, bool still);
    struct ShadowWall {
        const nox::map::Wall* wall;
        const WallAsset* asset;
    };
    void castWall(ModelStore::Cast& out, const ShadowWall& w);
    /// Everything there is this frame in the maps, those that changed to be drawn.
    void castShadows(const Frame& f);
    void logShadows();
    static constexpr float kFloorRadius = 800; ///< the floor texture reaches this far each way from the eye
    static constexpr float kFloorLit = 1280;   ///< the floor's lit part, a side: what's in view whichever way we look fits in it
    SDL_FPoint floorLit() const;
    void drawFloorLight(const Frame& f);
    void drawFloorTexture(const Frame& f);
    void planFloor(const Frame& f);
    void askFloorAhead(const Frame& f);
    void drawHeld(const Frame& f);
    /// A held item as the pack's model (Held:<name>), its grip at (gripX, gripY) on the screen;
    /// false when the pack has none (then drawHeld draws its picture).
    bool drawHeldModel(const Frame& f, const TypeArt& a, bool shield, float gripX, float gripY, float swing, const Rgb& light);
    /// How far a jump lifts our eye now (world units, negative: the crouches), from jumpCurve_.
    float jumpLift(const Frame& f);
    /// jumpCurve_ worked out for a player type's art (once a type).
    void makeJumpCurve(const Frame& f, const TypeArt& art);
    /// One eye's view of the world (eyeX_, eyeY_, eyeZ_ with the look) into the render target:
    /// the floor texture, the geometry, then the depth pass or drawSorted. draw() runs it for our
    /// eye, and during a ride first for the old place's (drawRide).
    void drawEye(const Frame& f);
    /// A ride (Ride) begun: its eye at the old place, and which way.
    void startRide(const Frame& f, float x, float y, float z, bool up);
    /// The old place's view into rideTarget_, lit by rideLight_ (built here over it).
    void drawRide(const Frame& f);
    /// rideTarget_ laid over our view on the band's near side, and the band.
    void compositeRide(const Frame& f);
    /// The ride over: its target and light map let go.
    void endRide();
    float wallHeight(const Frame& f, std::uint8_t material);
    /// A wall's image as drawScene picks it, or nullptr.
    static const nox::things::WallImage* wallImage(const Frame& f, const nox::map::Wall& w);
    /// One picture on a wall's faces: the sprite (HD when the pack has it) and its world top-left.
    struct WallLayer {
        const Sprite* sprite = nullptr;
        float sx0 = 0, sy0 = 0;
    };
    /// A wall's pictures in the 2D view's order (each over the ones before): its own and those of
    /// the neighbours it carries straight on into, whose pictures fill its clear ends in 2D
    /// (wallPoints_ has them). Empty without a picture.
    void wallLayers(const Frame& f, const nox::map::Wall& w, std::vector<WallLayer>& out);
    WallPoints wallPoints_; ///< addWalls': the walls in range by cell, and where their arms end
    std::vector<WallLayer> wallLayers_; ///< addWalls' reused list

    bool enabled_ = false;
    bool fromAbove_ = false; ///< setFromAbove's
    int fieldOfView_ = 90;   ///< setFieldOfView's
    bool inWorld_ = false;
    bool windowWantsMouse_ = false;
    bool windowWantsKeys_ = false;
    bool altHeld_ = false;
    view3dkeys::Keys keys_ = view3dkeys::defaults();
    std::array<std::string, view3dkeys::kSlots> slotLabels_{"1", "2", "3", "4", "5"};
    std::array<std::array<bool, 2>, view3dkeys::kWalks> walkHeld_{}; ///< each walk's two keys
    std::uint32_t buttonsTaken_ = 0; ///< the mouse buttons whose press was one of our keys, by bit
    /// A key or button of ours pressed or let go: whether it's used up (handleEvent's answer).
    bool keyEvent(std::uint32_t code, bool down, bool repeat, std::string& control);
    /// The control a place's press runs (empty for a walk); a slot's turns us to the crosshair a moment.
    std::string_view pressed(view3dkeys::Place place);
    bool walkKey(view3dkeys::Control control) const;
    /// {forward, side} from the keys held, each -1, 0 or 1.
    std::pair<float, float> walkKeys() const;
    static constexpr std::uint64_t kAimMs = 500; ///< the aim after a cast from 1-5
    std::uint64_t aimUntilMs_ = 0; ///< SDL ticks: aiming till then (a cast from 1-5, or the pad's)
    float padRight_ = 0, padForward_ = 0, padReach_ = 0; ///< setPadWalk's
    /// The walk's way from the view: {forward, side} from the keys (each -1, 0 or 1), else the
    /// pad's stick (padWalks).
    std::pair<float, float> walkInput() const;
    /// The pad's stick walks (no walking key held).
    bool padWalks() const;
    float yaw_ = -1.5707964f; ///< radians, Nox's screen angles (0 east, +pi/2 south)
    /// Where the server has us (the eye trails it a little, smoothed): the crosshair's ground
    /// point is laid along the view's facing from here, so the cursor's way is exactly ours.
    float playerX_ = 0, playerY_ = 0;
    float mapX_ = 0, mapY_ = 0; ///< where the eye is on the map (eyeX_, eyeY_: drawn, on a building's stairs)
    bool aiming() const;
    // Third person (view3d_third.cpp).
    bool third_ = false;
    float thirdWay_ = 0;            ///< from our eyes (0) to over the shoulder (1), by time
    third::Reach reach_;            ///< how far the camera is from them now
    float boom_ = 0;                ///< and how far behind us
    float pickFrom_ = 0;            ///< the crosshair looks from this far before the eye on: past ourselves (0: from the eye)
    std::uint64_t boomMap_ = 0;
    std::vector<third::Block> standing_; ///< what stands about us, to keep the camera off
    std::vector<third::Face> aboutUs_;   ///< and the walls and doors
    float bodyYaw_ = 0;             ///< the way we're turned, as drawn
    bool turned_ = false;           ///< that's known
    void moveBoom(const Frame& f, float dt);
    void keepOff(const TypeArt& art, float x, float y, float low, float high);
    void aimFromBehind();
    void findBlock();
    mutable crosshair::Cache crosshair_;
    std::optional<SDL_FPoint> blocked_; ///< where a wall is in our way to what the crosshair's on
    /// What's between the camera and us, for the shaders (view3d_through.hlsli: body, room), by how the depth goes.
    std::array<float, 8> seeThrough(float zDepth, float zNear) const;
    float ownZ_ = 0; ///< our feet's height
    float aimYaw() const; ///< the way from us to what the crosshair's on; in first person the view's own
    float pitch_ = 0;         ///< radians, up positive
    float tiltTan_ = 0;       ///< setTilt's (off)
    float wallRaise_ = 0.25f;     ///< setWallRaise's
    float raised() const { return wallRaise_ * (1 - above_); } ///< this frame's: none from above, where they're as pictured

    SteadyPlace steady_; ///< our place, for the eye

    // This frame's view.
    const SightMap* sight_ = nullptr; ///< Frame::sight in a game, else null
    float seenLeft_ = 0, seenTop_ = 0, seenRight_ = 0, seenBottom_ = 0; ///< the 2D view's rectangle, with sight_
    float eyeX_ = 0, eyeY_ = 0, eyeZ_ = 49;
    /// From above: the camera this far behind and over the eye, 0 in first person. So far off that (x, y, z) lands on
    /// (x, y - z), the 2D view's projection.
    float top_ = 0;
    float above_ = 0; ///< above()
    float way_ = 0;   ///< the same before it's eased, by time (view3d_swoop.hpp)
    std::uint64_t wayMap_ = 0; ///< the map (MapView::serial) it was on
    void moveView(const Frame& f, float dt);
    float seenYaw() const; ///< the way the view looks, on the way turning from north into our own
    bool viewCut_ = false; ///< nothing drawn for a while: no way from there
    float camX_ = 0, camY_ = 0; ///< this eye's (drawEye)
    /// How much further than in first person the world is seen: all of it from above.
    float clearer() const { return 4000 * above_ * above_ * above_; }
    float camX() const { return eyeX_ - std::cos(seenYaw()) * top_; }
    float camY() const { return eyeY_ - std::sin(seenYaw()) * top_; }
    float cos_ = 1, sin_ = 0;
    float focal_ = 1;
    /// Our own arms' lens, whatever the field of view: a wide one would show where they end, a narrow one nothing of them.
    float ownFocal() const { return static_cast<float>(viewW_) / 2; } // (90 degrees)
    float centreX_ = 0;
    float horizon_ = 0;
    int viewW_ = 1024;
    int viewH_ = 768;

    std::vector<ClipVertex> tris_; ///< this frame's triangles, camera space
    std::vector<Batch> batches_;
    std::vector<Board> boards_;
    std::vector<Item> items_;
    std::vector<SDL_FPoint> solidSpots_; ///< this frame's solids, whose live copies aren't drawn too
    Sprite floorSprite_;                 ///< the floor texture as a sprite (addFacades' addFace)
    std::vector<std::uint8_t> facadeCover_; ///< addFacades' grid: the ground facade tiles cover
    std::vector<std::uint32_t> facadeTiles_; ///< findFacades': MapView's tiles
    std::pair<std::uint64_t, std::size_t> facadesOf_{}; ///< the map they're of (its serial, how many tiles)
    struct FloorSquare {
        float x, y; ///< its top left (kFloorGrid a side)
        float distance;
    };
    std::vector<FloorSquare> floorSquares_; ///< planFloor's
    int floorBand_ = 0;                     ///< askFloorAhead's
    std::vector<ParticleQuad> addedQuads_;   ///< this frame's added particles (glows, beams)
    std::vector<ParticleQuad> blendedQuads_; ///< and blended ones (cores, puffs), sorted far to near
    /// This frame's wall arms as built (their centre lines), for the things hung on walls.
    struct WallLine {
        float ax, ay, bx, by;
        float height;
        float half; ///< its thickness, half
        bool modelled = false;
    };
    // Past the near world (view3d_beyond.cpp).
    struct Further : Beyond {
        std::vector<WallLine> lines; ///< a block's, reused
    } beyond_;
    /// How far off the last is drawn, and from where on it fades.
    float seen() const { return modelsUp() ? far3d::kSeen : far3d::kNearby; }
    float fadeFrom() const { return modelsUp() ? far3d::kFadeFrom : far3d::kFadeNearby; }
    void lookBeyond(const Frame& f);
    void fillBlock(const Frame& f, int column, int row);
    void lightBeyond(const Frame& f);
    void addBeyond();
    void paintBeyond(const Frame& f);
    void paintPiece(const Frame& f, SDL_FPoint corner);
    /// Whether all within `reach` of a place on the map, up to `top`, is behind walls.
    bool hidden(float x, float y, float reach, float top) const;
    /// Seen from high up (a building's stairs, a jump), the ground behind walls dark.
    void addBehind(const Frame& f);
    static bool wallGoesOn(const Frame& f, const nox::map::Wall& w, std::size_t arm);
    /// Whether nothing's seen through a wall.
    bool wallCloses(const Frame& f, const nox::map::Wall& w) const;
    /// The tiles' shares of lava taken off the render target's alpha, whose corner's at (x, y) on the map.
    void shareLava(const Frame& f, float x, float y, float side, float texels);

    std::vector<WallLine> wallLines_;
    std::vector<std::uint32_t> wallsNear_; ///< addWalls' walls near the eye (MapView::wallGrid), reused
    std::vector<std::uint32_t> objectsNear_; ///< the floor's and addThings' map objects near the eye (MapView's object grid), reused
    std::vector<SDL_Vertex> runVerts_; ///< drawSorted's merged batches

    // The model pack (setModelPack).
    std::filesystem::path modelPath_;
    bool modelSearched_ = false; ///< findModelPack has looked
    bool assetsTried_ = false;   ///< the pack read (or not there)
    bool modelsOn_ = true;
    std::unique_ptr<AssetPack> assets_;
    std::unique_ptr<ModelStore> store_;
    bool storeTried_ = false;    ///< made (or not to be) on this renderer
    std::optional<std::uint64_t> assetMap_; ///< the map (MapView::serial) that's been planned for
    std::uint64_t assetsAskedMs_ = 0;       ///< when (the debug log's; 0 once said)
    std::uint64_t assetsThereMs_ = 0;       ///< and when all of it was there
    std::unordered_map<const TypeArt*, const AssetPack::Thing*> assetOf_;
    std::unordered_map<std::uint32_t, WallAsset> wallAssets_; ///< by set, direction, variant
    const void* wallAssetSets_ = nullptr; ///< the wall sets wallAssets_ was found for
    std::vector<const AssetPack::Placement*> placed_; ///< the map's
    bool facadePlaced_ = false;
    std::vector<const AssetPack::Placement*> stairs_; ///< those of placed_ that have them
    struct Bridge {
        bridges::Deck deck;
        std::uint32_t mesh = 0;
    };
    std::vector<Bridge> bridges_; ///< the map's bridges with a road that goes up and over
    SDL_FPoint joinedBy(const MapView::Object& o) const;
    std::unordered_map<std::uint32_t, SDL_FPoint> joined_; ///< the map's bridge pieces, by their extents: how far they go to meet
    /// The ground where a building's painted front lay: a part of a tile's diamond, drawn with another
    /// tile's picture (planGround, drawGround).
    struct Ground {
        std::uint32_t tile = 0; ///< whose picture (MapView's tiles_)
        float dx = 0, dy = 0;   ///< from it to where it's drawn
        std::uint32_t first = 0, count = 0; ///< its outline in groundPoints_
    };
    std::vector<Ground> ground_; ///< by tile
    std::vector<SDL_FPoint> groundPoints_;
    std::vector<const AssetPack::Placement*> groundOf_; ///< of these (their models ready)
    void planGround(const Frame& f);
    void drawGround(const Frame& f, SDL_Renderer* renderer, const Camera& camera);
    std::vector<const AssetPack::Placement*> spotted_; ///< those of placed_ with things of the map's to put in their place
    /// A tile with lava: its place, and its share's on lavaShares_ (kLavaCells a row).
    struct LavaTile {
        float x = 0, y = 0;
        std::uint32_t cell = 0;
    };
    static constexpr int kLavaCell = 48, kLavaCells = 21;
    std::vector<LavaTile> lavaTiles_;
    SDL_Texture* lavaShares_ = nullptr;   ///< each kind of tile's share of lava, in its alpha
    SDL_Texture* lavaMask_ = nullptr;     ///< round the eye, over floorTexture_'s place: how much of the floor is lava
    std::vector<SDL_Vertex> lavaVerts_;
    bool lavaUp_ = false;
    std::vector<LavaTile> waterTiles_;    ///< the water's likewise
    SDL_Texture* waterShares_ = nullptr;
    std::unique_ptr<WaterPass> water_;
    bool waterTried_ = false, waterUp_ = false;
    struct LavaCover {
        const Sprite* sprite = nullptr;
        SDL_FRect on{};
        std::uint8_t alpha = 255;
    };
    std::vector<LavaCover> lavaCovers_;
    std::vector<Stand> stands_;
    std::vector<std::uint32_t> stoodObjects_; ///< by the map's object: the frame (standFrame_) it was last a stand
    std::uint32_t standFrame_ = 1;
    std::vector<std::uint32_t> stoodKeys_;    ///< stands_' sight keys (SightMap::liveKey), sorted
    std::vector<std::uint8_t> stoodExtra_;    ///< by Frame::extra: drawn as a model
    std::vector<AssetPack::Pose> standPoses_, nextPoses_; ///< addStand's, reused
    std::vector<SDL_Vertex> openVerts_;       ///< openFloor's, reused
    std::vector<int> openIndices_;
    std::unordered_map<const TypeArt*, const ModelPack::Entry*> heldOf_;       ///< drawHeldModel's
    std::vector<SDL_Vertex> heldVerts_;                                        ///< drawHeldModel's, reused
    struct HeldTri {
        float depth;
        int part;
        int index[3];
    };
    std::vector<HeldTri> heldTris_; ///< drawHeldModel's, reused
    std::vector<int> heldIndices_;  ///< drawHeldModel's, reused

    std::unique_ptr<FirePass> fires_;
    bool firesTried_ = false;
    std::unique_ptr<WeatherPass> falls_;
    bool fallsTried_ = false;
    std::unordered_map<const TypeArt*, const AssetPack::Flame*> flameOf_;
    struct FireStir {
        float lately, now;
    };
    std::unordered_map<std::uint32_t, FireStir> fireStirs_; ///< by whose light it is
    double firesAt_ = -1;                                   ///< the game frame they're of

    std::unique_ptr<ShadowMaps> shadowMaps_;
    bool shadowsTried_ = false;
    bool shadowsOn_ = false; ///< this frame
    std::vector<ShadowWall> shadowWalls_; ///< the frame's walls with models
    struct ShadowCard {
        const Sprite* sprite;
        std::int32_t image;
        float x, y, up;   ///< its foot
        float left, high; ///< its left edge from there, and its top
        bool still;
    };
    std::vector<ShadowCard> shadowCards_;
    std::vector<ShadowMaps::Lamp> shadowLamps_;
    std::uint64_t sunPlace_ = 0; ///< where it was looked for open sky,
    bool sunNear_ = false;       ///< whether there's any about there,
    std::uint64_t sunAt_ = 0;    ///< and where its map is
    std::uint64_t sunLookedMs_ = 0;
    std::uint32_t shadowFrame_ = 0;
    // The lights with shadows (view3d_light.cpp).
    static constexpr float kRelief = 0.55f; ///< how much a surface's turn to the lights shows
    SDL_Texture* lightWays_ = nullptr;      ///< where they come from, half a texel a unit, laid as their sum
    SDL_GPURenderState* waysState_ = nullptr;
    SDL_GPUShader* waysShader_ = nullptr;
    SDL_GPUSampler* waysSampler_ = nullptr;
    std::uint64_t waysTable_ = 0;           ///< the shadow table waysState_ reads (LightMap::shadowTableMade)
    void drawLightWays(const Frame& f, const Camera& above);
    void letLightGo();

    // Without dynamic shadows: their fall per unit of height (the art's light: from the upper right, shadows down-left on
    // the screen), and how dark they are.
    static constexpr float kShadowX = -0.55f, kShadowY = 0.55f, kShadowAlpha = 0.42f;
    // People's from above fall as their pictures' painted ones do, and are as dark (paintShadows has the things' own).
    static constexpr std::array<float, 2> kPaintedPlayer{-0.474f, -0.355f}, kPaintedCreature{-0.68f, -0.21f};
    static constexpr float kPaintedAlpha = 0.95f;
    std::array<float, 2> shadowFall(bool creature) const
    {
        const auto& painted = creature ? kPaintedCreature : kPaintedPlayer;
        return {std::lerp(kShadowX, painted[0], above_), std::lerp(kShadowY, painted[1], above_)};
    }

    // Players as figures (view3d_people.cpp).
    struct PersonNote {
        struct Worn {
            LayerSource source;
            std::uint8_t bit; ///< its class bit's number
            SpriteCache::Materials materials;
        };
        std::uint16_t netCode = 0;
        std::int16_t who = -1; ///< the pack's figure
        std::uint8_t direction = 0, state = 0;
        bool creature = false;
        std::int16_t clip = -1;        ///< (a creature's)
        SpriteCache::Materials dyes{}; ///< (a creature's, a thing's)
        std::int16_t lies = -1;        ///< a thing on the ground: its layer of the pack's "Ground"
        float key = 0; ///< where in the action, in its frames
        PersonIs is;
        std::vector<Worn> worn;
        std::uint8_t drawn = 0;   ///< 1: as its figure, 2: not
        std::int32_t figure = -1; ///< FigurePass's number
        float x = 0, y = 0;
    };
    struct WornNow {
        int layer;
        const SpriteCache::Materials* materials;
        bool head;
        bool weapon = false;
    };
    /// One's from frame to frame.
    struct PersonState {
        using Local = std::array<float, 7>; ///< a joint's turn (x y z w) and place, from its parent's
        double seen = -1e9;                 ///< the game's time it was last drawn
        float yaw = 0;                      ///< degrees on the map
        int who = -1, clip = -1;
        double since = -1e9;     ///< when the clip began
        std::vector<Local> from; ///< the pose it was in then
        std::vector<Local> last;
    };
    void beginPeople();
    /// `alpha`: instead of its own (-1: its own).
    bool addPerson(const Frame& f, const MapView::SceneSprite& e, int alpha = -1);
    /// A creature's layers in a clip, into wornNow_.
    void wearCreature(const PersonNote& note);
    /// One out of sight: a creature's figure sent for, to be there when it comes into view.
    void expectPerson(const MapView::SceneSprite& e);
    std::vector<PersonNote> people_; ///< this frame's
    std::map<std::uint16_t, PersonState> personStates_;
    double peopleTime_ = 0, peopleSwept_ = 0;
    /// A creature's figure, and its clip for each of a creature's states (-1: its picture).
    struct Cast {
        std::int16_t who = -1;
        std::array<std::int16_t, nox::things::kMonsterStates.size()> clips{};
        std::uint16_t oneWay = 0; ///< a bit each of the states whose pictures are the same whichever way it faces
        std::int8_t acts = -1;    ///< a thing that shows somebody in an action: which (kActs), its clip the first
    };
    const Cast& castOf(std::uint16_t type, const TypeArt& art);
    /// A thing on the ground: the pack's "Ground" has one lying down by each one's name.
    bool liesReady(const MapView::SceneSprite& e) const;
    void addLying(const MapView::SceneSprite& e, std::uint8_t alpha);
    std::vector<std::int16_t> liesOfType_; ///< by type: a layer of that, -1 none, -2 not looked for yet
    std::vector<std::pair<const MapView::SceneSprite*, std::uint8_t>> lying_; ///< this frame's, and how solid
    std::vector<std::int16_t> castOfType_; ///< by type: into casts_, -1 not looked for yet
    std::vector<Cast> casts_;              ///< the first: no figure
    int player_ = -1;                      ///< the player's figure
    std::unique_ptr<FigurePass> figures_;
    bool figuresTried_ = false;
    bool outside_ = false; ///< we're seen from outside: from above (and in tests)
    float outsideTurn_ = 0;
    bool ownDrawn_ = false; ///< our own body is (what we hold with it)
    bool debugPeople_ = SDL_getenv("NOXSDL_VIEW3D_PEOPLE") != nullptr;
    std::vector<int> figureClips_, figureLayers_; ///< by the player's state; by the armour's and weapons' bits
    std::vector<worn::Kind> figureKinds_; ///< what each of its layers is
    std::vector<float> figureArms_, figureLimbs_[2]; ///< by joint: the arms, with the collar bones; worn::limbShare
    std::vector<float> limbsNow_; ///< by joint: how much nearer this character's arms count, of Person::limbs
    std::vector<float> armsUp_; ///< by clip: degrees our own arms come up in it
    float armsNow_ = 0;
    std::vector<bool> figureRight_; ///< by joint: the right arm, with what it holds
    float carryNow_ = 0;            ///< our weapon carried at our side: 0 to 1
    std::vector<ModelStore::Matrix> carried_;
    float carry(std::string_view action, bool fresh);
    int figureNeck_ = -1;
    std::array<int, 2> figureHands_{-1, -1};
    int figureChest_ = -1;
    std::uint64_t figureHead_ = 0, figureFace_ = 0; ///< the body's parts: head and neck; the head alone
    std::vector<WornNow> wornNow_;
    std::vector<worn::Item> dressed_;
    std::vector<FigurePass::Piece> pieces_;
    std::vector<std::array<float, 7>> locals_;
    std::vector<ModelStore::Matrix> globals_, skin_;

    std::unique_ptr<DepthPass> depth_; ///< the depth-buffered drawing, when the renderer's GPU allows it
    bool depthTried_ = false;
    bool letGo_ = false; ///< switched off since the last frame
    bool depthFallbackLogged_ = false; ///< (a failed depth pass said once, not every frame)
    std::vector<DepthPass::Vertex> gpuVerts_;
    // The sky (updateSky): the map it was worked out for, each 46-unit cell's floor (+ outdoor,
    // - indoor, 0 neither or none), each floor type's kind, the outdoor share eased.
    std::uint64_t skyMap_ = 0;
    std::vector<std::int8_t> outdoorCells_;
    float skyOutdoor_ = -1;
    std::unique_ptr<SkyPass> skyPass_;
    bool skyTried_ = false;
    std::unique_ptr<MistPass> mist_;
    bool mistTried_ = false;
    std::unique_ptr<FogPass> fog_;
    bool fogTried_ = false;
    std::unique_ptr<SpellPass> spells_;
    bool spellsTried_ = false, spellsOn_ = false;
    bool fieldsOn_ = false; ///< what fills an exit's arch: from above too (addField)
    std::unordered_map<const TypeArt*, const looks::Look*> spellLooks_;
    std::vector<exits::Exit> exits_;                 ///< the map's (findExits),
    std::vector<std::array<float, 3>> mistColours_;  ///< the colour each one's mist has come to,
    std::pair<std::uint64_t, std::size_t> exitsOf_{}; ///< and which map's they are: its serial, how many buildings' models it has
    sky::Weather weather_, weatherFrom_, weatherTo_; ///< as it is now (easeWeather), and between what
    float weatherPast_ = 0, weatherFade_ = 0;
    std::uint32_t weatherSerial_ = 0;
    bool weatherKnown_ = false;
    float skyDriftX_ = 0, skyDriftY_ = 0;
    std::vector<Caster> casters_; ///< this frame's (addBoard, addFurniture)
    float frameDt_ = 0;     ///< this frame's time (draw's dt, capped)
    bool sideEye_ = false;  ///< drawing the ride's old eye (drawRide)
    SDL_FColor skyTop_{0, 0, 0, 1};
    SDL_FColor skyHorizon_{0, 0, 0, 1};
    std::vector<DepthPass::Draw> gpuDraws_;

    /// The crosshair's pick: the nearest hit along the ray, and its point on the ground.
    float pickDepth_ = 0;
    std::optional<SDL_FPoint> pick_;
    bool pickThing_ = false;           ///< the pick is a thing's foot
    void nameTarget(const Frame& f);
    std::string named_;
    std::optional<SDL_FPoint> target_; ///< last frame's pick, for the mouse
    bool targetThing_ = false;
    std::array<std::optional<Ring>, 2> rings_; ///< setRings'

    SDL_Texture* floorTexture_ = nullptr;
    int floorTextureSize_ = 0;
    float floorLeft_ = 0;
    float floorTop_ = 0;
    float floorTexelsPerUnit_ = 1;
    float floorWide_ = 0, floorHigh_ = 0; ///< how much of the world it holds from there (planFloor)

    std::map<std::uint8_t, float> wallHeights_; ///< by WALL material, measured from its sprite
    std::map<std::int32_t, SDL_Rect> opaque_;   ///< opaqueBounds' by image
    const void* opaqueMods_ = nullptr;           ///< (noxcpp) the mod pictures opaque_'s from kModImageBase are of

    SDL_Texture* heldTarget_ = nullptr; ///< a held item drawn before it's turned onto the screen
    /// A jump's eye: the head of the player's JUMP animation, each frame's rise (world units) over
    /// its IDLE's (the top of its body's picture: frame top = offsetY on the shared canvas), the
    /// east and west facings averaged (their forward travel is across the screen, so the frame's
    /// rise is all height). Worked out once a player type, from its art (makeJumpCurve).
    struct JumpCurve {
        const TypeArt* art = nullptr; ///< the type it's of
        std::vector<float> rise;      ///< by frame
        float step = 2;               ///< game frames a frame
    };
    JumpCurve jumpCurve_;
    double jumpStart_ = -1; ///< the game frame our latest jump began (-1: none)

    /// A ride: an elevator carrying us to its shaft or back, or a pit dropping us at its
    /// elevator, all in one map. The client sees it as a teleport while we're well above the
    /// floor (an elevator rising: up) or below it (a shaft sinking, a pit: down). From then a band
    /// like the floor's thickness crosses the view (up: down from the top; down: up from the
    /// bottom): the new place on its far side, the old place, still live, on its near side, from
    /// a second eye at the last one before the teleport. Its target and light map exist only
    /// while it runs.
    struct Ride {
        float x = 0, y = 0, z = 0; ///< the old place's eye
        bool up = false;
        double start = 0; ///< the game frame it began
    };
    std::optional<Ride> ride_;
    SDL_Texture* rideTarget_ = nullptr;   ///< the old place's view, the view's size
    std::unique_ptr<LightMap> rideLight_; ///< the old place's light (the map's lights there, the grid's)
    float lastSelfZ_ = 0;                 ///< our height last frame
    /// A height that jumped with our place still the old one: what it and the eye's were before, and when.
    struct EarlyHeight {
        float height = 0, eye = 0;
        double at = -1e9;
    } early_;
    /// NOXSDL_VIEW3D_DEBUG: draw()'s time, outside rides and in them (ms, frames), logged.
    double drawMs_ = 0, rideDrawMs_ = 0;
    int drawFrames_ = 0, rideDrawFrames_ = 0;

    std::uint64_t lastNs_ = 0;
    float walkPhase_ = 0;   ///< the held weapon's bob
    double swingStart_ = -1; ///< SDL ticks (s) the current swing began
    bool attackWasHeld_ = false; ///< Frame::attacking last frame (a swing starts on the press)
};

} // namespace noxsdl

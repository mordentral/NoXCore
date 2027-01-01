// Draws a map's static layers from its .map file: floor tiles and their edges so far.
//
// Floor layout (server_mapRWFloorMap / tileDrawMB): a 128 x 128 grid of
// 46-unit cells, each with up to two 46 x 46 diamond tiles; the "odd" one is drawn with its
// top-left at world (46x + 12, 46y - 11), the "even" one at (46x - 11, 46y + 12)
// (tileDrawImpl draws in world units, offset by the tile buffer's origin). The
// image is the FLOR entry's image[frameOffset + variant].
//
// Edges (tileCallDrawEdges -> drawTexEdgesProbably) are drawn over
// the tile in file order, each with the same 46 x 46 diamond: the EDGE entry's
// image[frameOffset + FloorEdge::direction] masks where its own pixels go and where the
// FloorEdge's floor texture (floor, variant) shows through; elsewhere the tile stays. The game
// does this into its tile buffer every time a tile scrolls in; we composite each distinct
// tile + edge stack once into a texture.
//
// Walls (drawWalls) sit on the 23-unit wall grid. The sprite is the WALL entry's
// image[slot][direction][variant] (slot 0; +1 for a wall in front of the player, +2 for one that
// can be broken, flag 8: wall_slot.hpp), drawn with the image's own offset at
// (23x - 50 + dx, 23y - 72 - dy), where (dx, dy) is the image's thing.bin offset.
//
// Objects (the map's top-level ObjectData records) draw a still of their type (see thing_art.hpp),
// or its animation for AnimateDraw types (flames, torches).
// Walls and objects are drawn together back to front by y, a wall at its cell's centre.
#pragma once

#include "bounce_light.hpp"
#include "auto_ambient.hpp"
#include "camera.hpp"
#include "hd_water.hpp"
#include "lighting.hpp"
#include "player_art.hpp"
#include "point_grid.hpp"
#include "water_base.hpp"
#include "water_ripples.hpp"
#include "polygon_ambient.hpp"
#include "scene_order.hpp"
#include "seen_walls.hpp"
#include "sight.hpp"
#include "relief.hpp"
#include "sprite_cache.hpp"
#include "thing_art.hpp"
#include "wall_grid.hpp"

#include "noxcore/client/world.hpp"
#include "noxcore/map/objects.hpp"
#include "noxcore/mapedit/pending.hpp"
#include "noxcore/map/sections.hpp"
#include "noxcore/things/modifier.hpp"
#include "noxcore/things/thing_db.hpp"
#include "noxcore/video/tile_edges.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <algorithm>
#include <bitset>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace noxsdl {

class MapView {
    friend class View3D; // draws the map's walls and objects in 3D (view3d.hpp)
public:
    enum class ObjectSet {
        All,          ///< everything the map places (the offline viewer)
        ClientLoaded, ///< what the vanilla client loads itself (CLIENT_PERSIST or IMMOBILE types)
        None,
        /// The map editor's: everything, creatures facing the way their records say, NPCs and maidens
        /// drawn from them as the game will draw them (their colours, an NPC's worn things:
        /// recordLook), and the items' colours from every xfer that names modifiers.
        Editor,
    };

    /// ObjectSet::Editor: stands the creatures near the view as they are at setTime's time, their
    /// idle animations playing, or with `animate` false still at its start. Before sortScene.
    void poseCreatures(const Camera& camera, bool animate);

    /// `modifiers` colours the map's weapons and armour by the modifiers their xfer names.
    MapView(const nox::map::MapFile& map, const nox::things::ThingDb& things, ThingArt& art,
            const nox::things::ModifierDb& modifiers, ObjectSet objectSet = ObjectSet::All);
    ~MapView();
    MapView(const MapView&) = delete;
    MapView& operator=(const MapView&) = delete;

    /// Tiles are composited at the art's own resolution into an offscreen target covering the
    /// view, which is then scaled to the window in one draw: scaling each diamond separately
    /// leaves seams at fractional zooms.
    /// With `light`, the floor is multiplied by the light map (before scaling to the window).
    /// With `sight`, everything the eye can't see is black.
    /// After sortScene, the floor's decals it found go into the floor with the tiles, before the
    /// light and the sight: lit as the floor is, a pixel at a time (scene_order.hpp).
    void drawFloor(SDL_Renderer* renderer, const Camera& camera, SpriteCache& sprites, LightMap* light = nullptr,
                   SightMap* sight = nullptr);
    /// Subtracted from a BELOW thing's sort key (FLAGS BELOW: fire pits, plates, scorch marks), so
    /// it's drawn under everything standing on the floor, in its own y order.
    static constexpr float kBelow = scene::kBelow;
    /// Subtracted from a floor decal's sort key (TypeArt::floorDecal: the scene's second list,
    /// which the game draws with the floor), so it's under every other BELOW thing whatever their
    /// y (a cave lift's stone ring under its pit), in its own y order (scene_order.hpp).
    static constexpr float kFloorDecal = scene::kFloorDecal;
    /// What a drawable of `art` at world y sorts by in the scene (scene::sortKey).
    static float sortKey(const TypeArt& art, float y, bool plate) { return scene::sortKey(art.hanging, art.floorDecal, art.below, plate, y); }

    /// With dynamic shadows, a thing to be lit: its type, where it stands (a door's hinge and angle).
    /// No type: lit as the floor is (a puff, a dead creature).
    struct LitAs {
        const TypeArt* art = nullptr;
        float x = 0, y = 0, z = 0;
        std::uint8_t doorAngle = 0;
        bool lying = false; ///< a dead creature (with no type), at x, y: it has the relief of what lies on the floor
        bool operator==(const LitAs&) const = default;
    };
    /// A sprite to sort into the scene; (x, y) is its origin before the image's own offset, and
    /// (lightX, lightY) the point its light is sampled at (its base).
    struct SceneSprite {
        float sortY = 0;
        float x = 0;
        float y = 0;
        const Sprite* sprite = nullptr;
        float lightX = 0;
        float lightY = 0;
        std::uint8_t alpha = 255; ///< the game's draw alpha (a summon's fading-in ghost)
        /// Draws something other than a sprite in the sprite's place in the order (glows and
        /// lines round a drawable); `sprite` is then unused.
        std::function<void(SDL_Renderer*, const Camera&)> draw;
        bool words = false; ///< `draw` writes over the thing (its name, its damage): over the 3D view from above too
        bool overhead = false; ///< `draw` is a mark on the thing that first and third person have too (its health, a friend's dot)
        bool bloom = false; ///< a light source's sprite (CLASS LIGHT): its bright parts bloom
        /// Its light instead of the map's (the drawable draw's colour multiplier): white for a sprite drawn
        /// unlit, blue / white for an invulnerable creature, grey for an afraid one.
        std::optional<std::array<std::uint8_t, 3>> light;
        /// A flag's: its cloth's and its pole's colour (the 3D view's model of it is grey).
        std::array<std::array<std::uint8_t, 3>, 2> dyes{{{255, 255, 255}, {255, 255, 255}}};
        /// World y below which it isn't drawn: a drawable below the floor (z < 0, an elevator going
        /// down and its riders) sinks into it, its bottom cut by its depth (client_drawImg_bbb).
        float clipBottom = 1e9f;
        /// A drawable's sprite (its body's or its enchantments'): what its sight test
        /// (SightMap::drawableSeen at (lightX, lightY)) takes: its type, its blocker key
        /// (SightMap::liveKey), its height, a door's angle and the generic draw's last image of it.
        /// Null `sightArt`: anything else, point-tested there (SightMap::visible).
        const TypeArt* sightArt = nullptr;
        std::uint32_t sightKey = 0;
        float sightZ = 0;
        std::uint8_t sightDoorAngle = 0;
        nox::client::DrawnImage* drawnImage = nullptr;
        /// With dynamic shadows, the thing it's lit as (light_receivers.hpp).
        LitAs litAs;
        /// A body image the generic drawable draw draws: drawn, its size is noted (drawnImage).
        bool notesImage = false;
        /// A drawable's body: its Fade Objects marks (client/fade.hpp), which the scene's sort and
        /// draw keep. A drawable's body sprites come together and share them, the first's sight
        /// test deciding for all. Its enchantment effects share them too (drawn with it, never
        /// faded: `fadeKeepAlpha`). Null for anything else (other effects, icons, name plates).
        nox::client::FadeState* fade = nullptr;
        /// What the sort goes by: the general list (anything but BELOW things and wall hangings)
        /// lingers out of sight; the others are drawn only in sight, faded while lingering,
        /// but the floor's decals (`fadeNever`), which never fade.
        bool fadeGeneral = false;
        bool fadeNever = false;
        bool fadeSelf = false;     ///< our own unit's: always in sight
        bool fadeCreature = false; ///< a creature's or player's: never lingers of itself
        /// Its alpha is the invisible's look (or our own observer's), which a fade doesn't change;
        /// or its DRAW doesn't go through the generic drawable draw, which alone fades
        /// (TypeArt::fades).
        bool fadeKeepAlpha = false;
        /// Its alpha is the Ghost's own: lingering, the smaller of it and the fade.
        bool fadeMin = false;
        /// A map editor session's pending look (nox::mapedit::PendingLook: 1 pending, 2 ghost),
        /// and its video.bag image for the CPU's copy when there's no pending shader.
        std::uint8_t pendingLook = 0;
        std::int32_t pendingImage = -1;
        /// A mode's draw scale (nox.setDrawScale: a thing's body and its burst): drawn that much
        /// larger about (pivotX, pivotY) (world units; NaN: the image's own middle), one pivot for
        /// all of a drawable's images (draw_scale.hpp); its sort key and sight test as ever.
        float scale = 1.0f;
        float pivotX = std::numeric_limits<float>::quiet_NaN();
        float pivotY = std::numeric_limits<float>::quiet_NaN();
        /// The generic drawable draw's body: its video.bag image (the 3D view leaves its baked
        /// shadow out and casts its own); -1 anything else.
        std::int32_t image = -1;
        /// One of a player's layers: the 3D view's note of them all (View3D::notePerson); -1 none.
        std::int32_t person = -1;
        /// And that picture among its type's, with the one after it (the 3D view's models go by it).
        const nox::things::ImageRef* picture = nullptr;
        FrameBlend blend;
    };

    /// A sprite drawn this frame that matters to the bloom (bloomSprites), as it was drawn: a light
    /// source (its bright parts bloom), or something drawn after one (it hides what's behind it).
    struct BloomSprite {
        const Sprite* sprite = nullptr;
        SDL_FRect src{};
        SDL_FRect dst{};
        Rgb light{};
        std::uint8_t alpha = 255;
        bool source = false; ///< a light source; else an occluder
    };
    /// ObjectSet::Editor: whether the editor-only things (EDIT_VISIBLE: player starts, exits' markers)
    /// are drawn, with the picture the game's data has for them. The game never draws them.
    void setEditorMarkers(bool on) { editorMarkers_ = on; }
    /// The map editor's: below this zoom (screen pixels a world unit) drawFloor draws the original
    /// tiles even with the image pack, whose upscaled tiles' composites would each be shrunk to a
    /// few pixels (zoomed out over a big map, thousands of them, past the texture budget). 0: never.
    void setSdFloorBelow(float zoom) { sdFloorBelow_ = zoom; }
    /// The map editor's: at most this long a frame making floor tiles and their edge composites
    /// not made before; the rest are left out of that frame (black) and made in the next ones, so
    /// a first look over a big map fills in over a few frames instead of stopping in one. 0 (the
    /// game's): everything in view made at once.
    void setFloorMakeBudget(double ms) { floorMakeBudgetMs_ = ms; }
    /// Dynamic shadows' relief, which drawFloor and drawScene note what they draw for; null: none (relief.hpp).
    void setRelief(Relief* relief) { relief_ = relief; }
    /// And their bounced light, which drawFloor gives the floor; null: none (bounce_light.hpp).
    void setBounce(BounceLight* bounce) { bounce_ = bounce; }
    /// Whether drawScene notes the sprites for the bloom.
    void setCollectBloom(bool on) { collectBloom_ = on; }
    /// The game frame drawScene animates the map's objects at (flames, torches: AnimateDraw), and
    /// the one Fade Objects' sort and fade go by.
    void setTime(double gameFrames) { time_ = gameFrames; }
    /// The game frame setTime last gave.
    double time() const { return time_; }
    /// HD Spell FX's water (hd_water.hpp): whether this view draws it (on, its base made, the map
    /// has water); whether world point (x, y) is on a tile with water in it (an index lookup);
    /// and its ripples and splashes, fed each frame from the drawables in view (water_ripples.hpp).
    bool hdWaterOn() const;
    bool waterAt(float x, float y) const;
    WaterRipples& waterRipples() { return ripples_; }
    /// Fade Objects (nox.cfg FadeObjects): the live drawables seen that leave sight linger a game
    /// second, fading out (SceneSprite::fade).
    void setFadeObjects(bool on) { fadeObjects_ = on; }
    /// Dynamic shadows are on: the map's own things that cast one are drawn without the shadow painted
    /// into their pictures. (Never set on the map editor's views.)
    void setWithoutShadows(bool on) { withoutShadows_ = on; }
    /// Where our player stands (none: no player of ours in the world), for the doors' places in
    /// the scene's sort (scene::doorSortKey).
    void setSortSelf(std::optional<SDL_FPoint> at) { sortSelf_ = at; }
    /// Front walls (those facing the eye from below, frontWall) drawn last with their front image
    /// at half alpha (TranslucentFrontWalls; on, the game's look). Off (the map editor's default),
    /// no wall is a front wall: every solid wall is drawn whole and opaque, under the objects.
    void setTranslucentFrontWalls(bool on) { translucentFrontWalls_ = on; }
#ifndef NOX_NO_TEST_COMMANDS
    /// --trace-fade (tests): logs the map's objects lingering after the last drawScene, with their fade.
    void traceFade() const;
#endif
    /// In drawing order: the light sources' sprites drawScene drew this frame (things of CLASS
    /// LIGHT: flames, fireballs, explosions, torches), and every sprite drawn after the first of
    /// them (walls and objects in front can hide them), with their draw rectangles, light tint and
    /// alpha. Replayed into the bloom, the sources add their bright parts and the rest cut their
    /// silhouettes out, so only what's seen of a light blooms.
    const std::vector<BloomSprite>& bloomSprites() const { return bloom_; }
    /// The extents of the map's obelisks (IMMOBILE with VISIBLE_OBELISK, extent 0x7FFF or less)
    /// the last drawScene's sort drew: the minimap lists them (Cli_AddMinimapMarker).
    const std::vector<std::uint32_t>& drawnMarkers() const { return drawnMarkers_; }

    /// Walls, the map's objects and `extra`, back to front. Map objects whose extent is in
    /// `liveCodes` are skipped: the server has sent that object, so `extra` draws it. With
    /// `light`, each sprite is tinted by the light at its base. With `sight`, walls are drawn as
    /// the sight reaches them (drawWalls: only those it reaches, as the arms it sees make them, in
    /// the columns where their base is seen), and objects as the drawable sight test sees them.
    /// The floor's decals (scene_order.hpp) are lit as the floor under them, when sortScene sorted
    /// this frame's scene before drawFloor drew them into the floor; otherwise drawScene sorts it
    /// itself and draws them first, each lit at its base.
    void drawScene(SDL_Renderer* renderer, const Camera& camera, SpriteCache& sprites,
                   std::span<const SceneSprite> extra = {}, const std::set<std::uint32_t>* liveCodes = nullptr,
                   const LightMap* light = nullptr, const SightMap* sight = nullptr) const;
    /// The scene's sort for this frame's drawScene (what's in view and drawn, and in what order),
    /// made before drawFloor so the floor's decals go into the floor; the next drawScene draws it
    /// (taking the same camera, extra, live codes and sight) and its own arguments are not sorted again.
    void sortScene(const Camera& camera, SpriteCache& sprites, std::span<const SceneSprite> extra = {},
                   const std::set<std::uint32_t>* liveCodes = nullptr, const SightMap* sight = nullptr) const;

    /// The walls as they stand: the map's, less the broken and open ones, plus Wall-spell walls.
    const std::vector<nox::map::Wall>& walls() const { return walls_; }
    /// walls() by where they stand (wall_grid.hpp), built again with them (setWallState), for a
    /// frame's sight, scene draw and 3D view to visit only those near the view.
    const WallGrid& wallGrid() const { return wallGrid_; }
    /// Another each time walls() are made again.
    std::uint32_t wallsBuilt() const { return wallsBuilt_; }

    /// Applies the server's wall state:
    /// - `destroyed` indexes the map's DestructableWalls; broken walls are gone (flag 0x20);
    /// - `opened` / `closed` index its SecretWalls; an open secret wall is gone too (the
    ///   minimap, cliDrawMinimap, hides states 2 and 3, and nothing else of the client's draws or
    ///   blocks with them). Walls named in neither start as the map says (flag 8 = open);
    /// - `magic` are walls the Wall spell raised, by cell: (x, y) -> (material, direction, variant).
    /// The ids are the sections' indexes: server_mapRWDestructableWalls and server_mapRWSecretWalls number the walls as they load.
    void setWallState(const std::set<std::uint16_t>& destroyed, const std::set<std::uint16_t>& opened,
                      const std::set<std::uint16_t>& closed,
                      const std::vector<std::pair<std::pair<int, int>, nox::map::Wall>>& magic);
    /// The map editor's incremental update (no rebuild): the full-grid tile (gx, gy) (gx + gy
    /// even; FloorMap pair ((gx - 1) / 2, (gy + 1) / 2)'s odd tile for odd gx, (gx / 2, gy / 2)'s
    /// even one else) set to `tile`, or removed for null. Its composite is made when drawn.
    void setTile(int gx, int gy, const nox::map::FloorTile* tile);
    /// The map editor's: the map's walls replaced, with its window, breakable and secret lists
    /// (none broken, secret walls as the lists start them).
    void setWalls(const std::vector<nox::map::Wall>& walls, const nox::map::WindowWalls& windows,
                  const nox::map::DestructableWalls& breakable, const nox::map::SecretWalls& secret);
    /// The map editor's: the map's objects (and their lights and ambient sounds) made again from
    /// `map`'s ObjectTOC and ObjectData, the floor and walls left as they are.
    void setObjects(const nox::map::MapFile& map);
    /// A map editor session's pending edits as planned for this view (nox::mapedit::planPending,
    /// replaced whole): the walls, tiles and client-loaded things of the view's own it covers left
    /// out, its own drawn in their looks (greyed, or a ghost). Drawing only: walls(),
    /// sightBlockers(), useableAt() and the minimap's seen walls never take them; its walls are
    /// see-through decorations drawn where the floor under them is in sight. Empty (the default,
    /// and always outside a session): nothing is drawn differently and no time is spent on it.
    void setPending(const nox::mapedit::PendingPlan& plan);
    bool hasPending() const { return pendingActive_; }
    /// A wall of the plan's own (a decoration: never in walls()), in its look (PendingLook).
    struct PendingWall {
        nox::map::Wall wall;
        bool window = false;
        std::uint8_t look = 0;
    };
    /// For the minimap (red pending walls): the plan's own walls...
    const std::vector<PendingWall>& pendingWalls() const { return pendingWalls_; }
    /// ...the look the plan gives one of our walls at (x, y) (0: none; 2: a ghost of a removal)...
    std::uint8_t pendingWallLook(int x, int y) const
    {
        if (pendingWallLook_.empty()) return 0;
        const auto it = pendingWallLook_.find(wallKey(x, y));
        return it == pendingWallLook_.end() ? 0 : it->second;
    }
    /// ...whether the plan leaves our wall at (x, y) out...
    bool pendingHidesWall(int x, int y) const { return !pendingHideWalls_.empty() && pendingHideWalls_.contains(wallKey(x, y)); }
    /// ...and whether a decoration's cell has been drawn in sight (fog keeps unseen ones off the
    /// map, as the minimap's seen walls).
    bool pendingWallSeen(int x, int y) const { return pendingSeen_.contains(wallKey(x, y)); }
    /// A number no other MapView of this run has (what was given to which view, by those keeping track).
    std::uint64_t serial() const { return serial_; }
    /// Door angles the server sent (MSG_DOOR_ANGLE), by net code (bit 15 = a map object). Those
    /// `changed` names since the last call (the same log), or all of them (another log, or the
    /// objects made again): every one ends as it would applying all of them.
    void setDoorAngles(const std::map<std::uint16_t, std::uint8_t>& angles, const nox::client::ChangeLog& changed);
    /// What the server changed of the map's objects, by extent: whether they're enabled (a light
    /// shines only while enabled; off, a FIRE or READABLE thing isn't drawn: hiddenWhileOff), the SlaveDraw image
    /// (an obelisk's charge, a pentagram), and their light. Those `changed` names since the last
    /// call, as setDoorAngles.
    void setStatics(const std::map<std::uint16_t, nox::client::StaticObjectState>& statics, const nox::client::ChangeLog& changed);
    /// Those of them with an enchantment on, by extent: the few to draw one round.
    const std::set<std::uint16_t>& enchantedStatics() const { return enchantedStatics_; }
    /// The extents of the map's objects marked with the blinking star (kShinyStatus).
    const std::set<std::uint16_t>& shinyStatics() const { return shinyStatics_; }
    /// A quest (game flag 0x1000): DoorDraw draws a locked door's lock over it.
    void setQuestLocks(bool on) { questLocks_ = on; }
    /// A solo game (game flag 0x800): the invulnerable don't blink (statusLight).
    void setSoloGame(bool on) { soloGame_ = on; }
    /// The generic drawable draw's colouring by enchantments, of anything but a player (a
    /// creature, any other drawable, one of the map's own objects): invulnerable (23) lit blue and
    /// white by turns (white on odd game frames), but not in a solo game; else afraid (11) grey;
    /// else none (its light as ever).
    static std::optional<Rgb> statusLight(std::uint32_t buffs, std::uint32_t frame, bool solo)
    {
        constexpr std::uint32_t kAfraid = 1u << 11, kInvulnerable = 1u << 23;
        if ((buffs & kInvulnerable) && !solo) {
            return (frame & 1) ? Rgb{255, 255, 255} : Rgb{0, 0xA0, 0xFF};
        }
        if (buffs & kAfraid) {
            return Rgb{0x73, 0x73, 0x73};
        }
        return std::nullopt;
    }
    /// One of the map's own objects as the scene draws it, by extent: where it stands, its
    /// thing type (net type id, THNG index + 1) and art, its sort key and whether it's on.
    struct StaticLook {
        float x = 0;
        float y = 0;
        std::uint16_t typeId = 0;
        const TypeArt* art = nullptr;
        float sortKey = 0;
        bool enabled = true;
        bool drawn = true; ///< false: its record hides it (neverSeen)
    };
    std::optional<StaticLook> staticLook(std::uint32_t extent) const
    {
        const auto it = objectIndex_.find(extent);
        if (it == objectIndex_.end()) {
            return std::nullopt;
        }
        const Object& o = objects_[it->second];
        return StaticLook{o.x, o.y, o.typeId, o.art, sortKey(*o.art, o.y, o.plate.has_value()), o.enabled, it->second < drawnObjects_};
    }
    /// Where one of the map's own objects is, by extent (a ray's end on an obelisk: net code bit
    /// 15, Cli_GetStaticDrawableByNetCode).
    std::optional<SDL_FPoint> objectPosition(std::uint32_t extent) const
    {
        const auto it = objectIndex_.find(extent);
        if (it == objectIndex_.end()) {
            return std::nullopt;
        }
        return SDL_FPoint{objects_[it->second].x, objects_[it->second].y};
    }
    /// The map's objects that block line of sight (SHADOW things; see sight.hpp), skipping those
    /// in `liveCodes` (the server sends them), added to `out` in the map's order. With `area`
    /// (world: left, top, right, bottom; SightMap::blockerArea), only those that may reach into it
    /// (the sight leaves out any that don't), each numbered as its place in the whole list
    /// (SightMap::Blocker::id), so the sight comes out as from all of them.
    void sightBlockers(std::vector<SightMap::Blocker>& out, const std::set<std::uint32_t>* liveCodes = nullptr,
                       const std::array<float, 4>* area = nullptr) const;

    /// One of the map's objects as it stands and is drawn (dynamic shadows: light_occluders.hpp).
    struct PlacedObject {
        std::uint32_t extent = 0;
        float x = 0;
        float y = 0;
        const TypeArt& art;
        std::uint8_t doorAngle = 0; ///< a door's (0-31)
        std::uint32_t xStatus = 0;
        std::size_t index = 0; ///< its place in the map's list
        std::uint8_t frame = 0; ///< the picture the server set (a lift's height)
    };
    /// The image it's drawn with now, less its painted shadow while that's left out (setWithoutShadows); -1: none.
    std::int32_t pictureOf(const PlacedObject& o, SpriteCache& sprites) const;
    /// Whether it's drawn as seen with this sight.
    bool seen(const PlacedObject& o, const SightMap* sight) const { return objectSeen(o.index, sight); }
    /// Those that may stand within the world rectangle, or as far out of it as any of them is wide,
    /// each to `fn(const PlacedObject&)`: those a session's pending edits hide left out, and those
    /// hidden while they're off (hiddenWhileOff; drawScene draws neither).
    template <class Fn>
    void objectsNear(float left, float top, float right, float bottom, Fn&& fn) const
    {
        objectGrid_.find(left - objectWidest_, top - objectWidest_, right + objectWidest_, bottom + objectWidest_, near_);
        for (const std::size_t i : near_) {
            const Object& o = objects_[i];
            if ((i < pendingHideObject_.size() && pendingHideObject_[i]) || hiddenWhileOff(*o.art, o.enabled)) {
                continue;
            }
            fn(PlacedObject{o.extent, o.x, o.y, *o.art, o.doorAngle.value_or(0), o.xStatus, i, o.frame.value_or(std::uint8_t{0})});
        }
    }

    /// Window walls (the map's WindowWalls), keyed by wallKey(x, y).
    const std::set<std::uint16_t>& windows() const { return windows_; }
    /// The cells that hold a door's leaf, keyed by wallKey(x, y): every top-level door record's
    /// (nox::client::doorWallCell), whichever objects the view draws. Their walls are left out of
    /// the sight, so never drawn while it's on (the game marks them as the map loads).
    const DoorWalls& doorWalls() const { return doorWalls_; }

    /// Whether the wall has been seen, for the minimap: reached by the sight or drawn on screen at
    /// some point (drawBlack and drawWalls set its byte 0xC), or saved as seen in the map (a solo map).
    bool wallSeen(const nox::map::Wall& w) const
    {
        return w.unknown != 0 || seenWalls_.test(wallKey(w.x, w.y));
    }
    /// Whether the wall at grid (x, y) has been reached by the sight or drawn on screen since this
    /// map loaded (the 1 drawBlack and drawWalls store for it; HostClient::wallDrawn).
    bool wallDrawn(int x, int y) const
    {
        return x >= 0 && x < 256 && y >= 0 && y < 256 &&
               seenWalls_.test(wallKey(static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y)));
    }
    /// The wall cells (wallKey) first drawn since the last call (a co-op guest's report to its host).
    std::vector<std::uint16_t> takeDrawnWalls() { return seenWalls_.takeDrawn(); }
    /// Wall cells seen before, kept for us elsewhere (a co-op guest's, by its host), added to the
    /// minimap's seen walls.
    void markSeen(std::span<const std::uint16_t> keys) { seenWalls_.markSeen(keys); }
    /// The map's doors, where they stand and which way they face (0-31).
    struct Door {
        float x = 0;
        float y = 0;
        std::uint8_t angle = 0;
    };
    const std::vector<Door>& doors() const { return doors_; }
    /// The wall standing at cell key `key` (wallKey; the last of walls() there), or null.
    const nox::map::Wall* wallByKey(std::uint16_t key) const
    {
        const std::int32_t i = key < wallByKey_.size() ? wallByKey_[key] : -1;
        return i < 0 ? nullptr : &walls_[static_cast<std::size_t>(i)];
    }
    /// Whether a live drawable with net code `netCode` at (x, y) is the server's copy of one of
    /// our map objects (the same number as its extent, where it stands), so the map's isn't drawn
    /// twice. The number alone says nothing: the server's net codes are its own series, and a
    /// client-loaded object is named by extent | 0x8000 (a drawable numbered 2 hid door 2).
    bool duplicates(std::uint32_t netCode, float x, float y) const;
    /// The minimap group of the first map polygon containing (x, y) (polygon byte 0x82), or
    /// nullopt outside them all.
    std::optional<std::uint8_t> minimapGroupAt(float x, float y) const;
    /// The minimap's group with the view's centre at (x, y) (the player's currentPolygonByte130,
    /// which polygonDrawColor sets each frame with the ambient: 1 outside every polygon, else the
    /// group of the one the view is in, tested again only when the centre moves).
    std::uint8_t minimapGroup(float x, float y) const;
    static std::uint16_t wallKey(int x, int y) { return static_cast<std::uint16_t>((x << 8) | (y & 0xFF)); }

    /// A light the map places.
    struct MapLight {
        std::uint32_t extent = 0;
        LightSource light;
        bool clientLoaded = false; ///< loaded by the client itself (ColorLight); else the server sends it
        bool enabled = true;       ///< the map's flag, then the server's (MSG_ENABLE_OBJECT); off: dark
        std::optional<float> intensity; ///< set by the server (MSG_REPORT_LIGHT_INTENSITY, an obelisk's charge)
        std::optional<Rgb> color;       ///< set by the server (MSG_REPORT_LIGHT_COLOR)
        /// A ColorLight's animation (its InvisibleLight block): the first n non-zero keys of
        /// each kind, stepped through every `step` frames. Flags: 1 colours loop, 4 intensities
        /// loop; otherwise they run back and forth.
        std::vector<Rgb> colorKeys;
        std::uint16_t colorStep = 0;
        std::vector<std::uint8_t> intensityKeys;
        std::uint16_t intensityStep = 0;
        std::uint16_t animFlags = 0;
        /// An InvisibleLight's cone, its animation and aim (light_cone.hpp).
        std::optional<lightcone::ConeAnim> cone;

        /// The light at game frame `frame` (ColorLightUpdateDraw: colorLightAlterB0ArrayColor,
        /// colorLightAlterIntensity, then the cone's: colorLightAlterRadius, colorLightRotate,
        /// colorLightAimAtTarget).
        LightSource at(std::uint32_t frame) const;
    };
    const std::vector<MapLight>& lights() const { return lights_; }
    /// The lights (lights_ indexes, ascending: their order) that may be within `margin` of the
    /// world rectangle [left, right] x [top, bottom], counting their own reach too; the rest are
    /// further. (Good till the next call.)
    std::span<const std::uint32_t> lightsNear(float left, float top, float right, float bottom, float margin) const;

    /// A map object whose type has an AUDIOLOOP (ambient birds and wind, torches, fires, gears,
    /// generators): it plays the loop while enabled and near enough.
    struct SoundSource {
        std::uint32_t extent = 0;
        float x = 0;
        float y = 0;
        std::string sound;         ///< the AUDIOLOOP sound's name
        std::optional<std::uint32_t> soundId; ///< its id (nox::audio::soundId), nullopt for a name it doesn't know
        bool clientLoaded = false; ///< loaded by the client itself; else the server sends it
        bool enabled = true;       ///< the map's flag, then the server's
    };
    const std::vector<SoundSource>& soundSources() const { return sounds_; }
    /// The sound sources (sounds_ indexes, ascending) that may be within `reach` of world point
    /// (x, y) on either axis, and every one sharing its extent with another (one loop's key: the
    /// last named sets it); the rest are further. (Good till the next call.)
    std::span<const std::uint32_t> soundsNear(float x, float y, float reach) const
    {
        soundGrid_.find(x - reach - 1, y - reach - 1, x + reach + 1, y + reach + 1, soundsFound_);
        return soundsFound_;
    }
    /// The sound ids the map's sources play, each once (soundId's; the ones it knows).
    const std::vector<std::uint32_t>& soundIds() const { return soundIds_; }
    /// A USEABLE map object (levers, switches, buttons, chain pulls: IMMOBILE, SUBCLASS USEABLE)
    /// under world point (cx, cy), as the cursor's hover finds things (clientOnCursorHover): enabled, its
    /// shape stood up from the floor; the one furthest forward wins.
    struct Useable {
        std::uint32_t extent = 0; ///< its net code is extent | 0x8000
        float x = 0;
        float y = 0;
        float depth = 0;          ///< hoverDepth: bigger is further forward
        const TypeArt* art = nullptr;
        std::uint32_t xStatus = 0; ///< the map's, then the server's (MSG_REPORT_X_STATUS): 4 or 8 an opened chest
        bool enabled = true;       ///< off (a button used up): under the mouse all the same, but no Use hand
    };
    /// With `sight`, only those its drawable sight test sees (as the hover tests each).
    std::optional<Useable> useableAt(float cx, float cy, const SightMap* sight = nullptr) const;
    /// (noxcpp) Each enabled USEABLE map object within `reach` of world point (x, y) that `sight`
    /// sees on the screen (SightMap::drawableSeenOnScreen), to `fn(const Useable&)` (the game
    /// controller's A: what's in front of the player).
    template <class Fn>
    void useablesNear(float x, float y, float reach, const SightMap* sight, Fn&& fn) const
    {
        for (const std::size_t index : useableObjects_) {
            const Object& o = objects_[index];
            const float dx = o.x - x;
            const float dy = o.y - y;
            if (!o.enabled || o.dead || dx * dx + dy * dy > reach * reach || !objectSeen(index, sight, true)) {
                continue;
            }
            fn(Useable{o.extent, o.x, o.y, 0, o.art, o.xStatus});
        }
    }
    /// The whole view's ambient light with its centre at (x, y), called once a frame, as the game's
    /// polygonDrawColor works it out: when the centre (whole units) has moved, or nothing is
    /// known yet, the polygon it's in (the one it was in last tested first, then the rest in list
    /// order: of overlapping polygons the one entered first keeps it) gives its ambient on
    /// entering it; outside them all (or with none), the map's AmbientData (25, 25, 25 without
    /// one: the level switch's). It switches at once, no fade. Remembers the polygon it's in.
    Rgb ambientAt(float x, float y) const;
    /// The polygon (its place in the map's list + 1) whose ambient ambientAt last gave; 0 the
    /// map's own (outside every polygon), or nothing worked out yet.
    std::uint32_t ambientPolygon() const { return ambient_.polygon(); }
    /// The map editor's: the map's ambient and polygons replaced (no rebuild), the polygon the
    /// view is in forgotten. Null `ambient`: the map has no AmbientData.
    void setAmbient(const nox::map::AmbientData* ambient, const nox::map::Polygons& polygons);

    /// With dynamic shadows: the lights of its floor's crystal tiles (mana_glow.hpp).
    const std::vector<LightSource>& crystalLights() const;
    /// Those of its lava (lavaLights), likewise.
    const std::vector<LightSource>& lavaGlow() const;
    /// Whether something with a light of its own that shine.frag.hlsl shows, lava or a wall with embers, is in `view`.
    bool moltenIn(const Camera& view) const;
    /// The monster generators it places that have no light in the game (glowsUnlit), as the map has them: in a live game
    /// the server sends them.
    struct Unlit {
        float x = 0, y = 0;
        std::uint32_t extent = 0;
    };
    const std::vector<Unlit>& unlitGlows() const { return unlitGlows_; }
    /// And where it's under the open sky (outdoors.hpp), with another serial each time it's worked out.
    const std::vector<std::uint8_t>& openSky() const;
    std::uint64_t openSkySerial() const { return openSkySerial_; }
    /// And how much light its lamps and fires give round about (auto_ambient.hpp), those lit when it's first asked for.
    const Lamplight& lamplight() const;

    /// World-space centre of the tiled area, for the initial camera.
    SDL_FPoint centre() const { return centre_; }

    /// The images the map uses itself, for SpriteCache::beginMap (map_preload.cpp), most wanted
    /// first: its floor tiles and edges, its walls (every slot: the cut-away ones too, and window
    /// pieces), its doors (every angle), the scenery and objects it places (every frame of their
    /// draw), then its monsters and NPCs (every animation) with its generators' monsters.
    /// `map` is the file this view was made from: every object it places counts, the ones the
    /// server sends included. `withoutShadows`: what casts a shadow is drawn without the one painted
    /// into its pictures (they're wanted that way too).
    SpriteCache::MapImages preloadList(const nox::map::MapFile& map, ThingArt& art, SpriteCache& sprites,
                                       std::string name, bool withoutShadows = false) const;
    /// The HD floor round `camera`'s view asked for from the sprite cache's workers, nothing
    /// drawn (while the map is held back, so its first frame has them). Returns whether any in
    /// view is still on its way.
    bool prefetchFloor(const Camera& camera, SpriteCache& sprites);
    /// Without the pack's workers: the original images round `camera`'s view made ahead (its
    /// floor tiles and their edge composites, then its walls, then the map's things), nothing
    /// drawn, until SDL_GetTicksNS() passes `untilNs`; while a live map is held back, so its
    /// first frame doesn't make them all at once (a join's long frame). Returns whether any is
    /// still to make.
    bool prefetchOriginals(const Camera& camera, SpriteCache& sprites, std::uint64_t untilNs) const;

private:
    struct Tile {
        float x = 0; ///< top-left, world units
        float y = 0;
        std::uint8_t floor = 0;
        std::int16_t variant = 0;
        std::vector<nox::map::FloorEdge> edges;
        std::string key; ///< cache key of the composited tile when it has edges (or a pending look)
        std::uint8_t look = 0; ///< a session's pending look (setPending's tiles): composited greyed
        // Worked out on its first draw, for the draws after (drawTiles, hdTile): its floor image's
        // index and each edge's floor and edge image's (-1: none; kUnresolved: not yet), the HD
        // composite's key at the scale it was made for, and where the sprite cache last found its
        // composites.
        static constexpr std::int32_t kUnresolved = -2;
        mutable std::int32_t baseIndex = kUnresolved;
        mutable std::vector<std::array<std::int32_t, 2>> edgeIndexes;
        mutable std::string hdKey;
        mutable int hdKeyScale = 0;
        mutable SpriteCache::CompositeHint hdHint;
        mutable SpriteCache::CompositeHint sdHint;
        // HD water's (waterOf): -1 not looked yet, 0 no water, 1 all water (no edges), 2
        // partly (its edges blend the water in or out); and its wet composite's key and hint
        // (hdTile `wet`), as hdKey's.
        mutable std::int8_t water = -1;
        mutable std::string wetKey;
        mutable int wetKeyScale = 0;
        mutable SpriteCache::CompositeHint wetHint;
    };
    /// The tile's image indexes (Tile::baseIndex, edgeIndexes), worked out on its first call.
    void resolveTile(const Tile& tile, SpriteCache& sprites) const;

    /// PressurePlateDraw: no image, the plate's box outlined twice, the second pass a
    /// pixel to the right in the second colour; nothing if both colours are black.
    struct PlateOutline {
        float width = 0; ///< the box (TriggerXfer's size)
        float height = 0;
        std::array<Rgb, 2> colors{Rgb{90, 90, 90}, Rgb{10, 10, 10}};
    };

    struct Object {
        float x = 0;
        float y = 0;
        std::uint32_t extent = 0; ///< map-unique number; the server's net code for it
        const TypeArt* art = nullptr;
        std::optional<SpriteCache::Materials> colours; ///< weapons and armour (and, ObjectSet::Editor, maidens)
        /// ObjectSet::Editor's creatures: an NPC's NewPlayer layers in its colours, a creature's one
        /// image (lookLayers; poseCreatures), drawn in its image's place; empty for everything else.
        std::vector<std::pair<nox::things::ImageRef, std::optional<SpriteCache::Materials>>> layers;
        std::optional<std::uint8_t> doorAngle;         ///< doors: 0-31 (DoorXfer, then MSG_DOOR_ANGLE)
        std::uint8_t lock = 0;                         ///< doors: DoorXfer's lock (1 silver key)
        bool lockMark = false;                         ///< doors: locked at load till MSG_GAUNTLET 0x0F
        bool enabled = true;                           ///< off: drawn unless hiddenWhileOff (thing_art.hpp)
        /// Its record's DEAD flag (0x8000: a saved game's opened chest or sack): the hover passes it
        /// by (clientOnCursorHover), no ring, no Use hand.
        bool dead = false;
        /// SlaveDraw's image, as the server set it; a StaticRandomDraw's, its pick at load (the
        /// game's random image for each drawable it makes) till the server sets one.
        std::optional<std::uint8_t> frame;
        std::uint32_t xStatus = 0;                     ///< AnimateStateDraw's state, as the server set it
        double xStatusSince = 0;                       ///< game frame it last changed (its animation's start)
        std::optional<PlateOutline> plate;             ///< a pressure plate, drawn as an outline
        /// Its Fade Objects marks (client/fade.hpp): the client's own map objects are drawables
        /// too, and the scene's sort lingers them out of sight the same way.
        mutable nox::client::FadeState fade;
        /// The generic draw's last image of it (its sight test's box).
        mutable nox::client::DrawnImage drawn;
        std::uint8_t look = 0; ///< a session's pending look (setPending's things)
        std::uint16_t typeId = 0; ///< its thing type's net type id (THNG index + 1)
        /// Its enchantments as the server reported them (setStatics: MSG_REPORT_ENCHANTMENT),
        /// drawn on it as on any drawable (statusLight; frozen, blue).
        std::uint32_t buffs = 0;
    };
    /// The drawable sight test for the map's object `index` (SightMap::drawableSeen, or with
    /// `onScreen` SightMap::drawableSeenOnScreen); seen without `sight`.
    bool objectSeen(std::size_t index, const SightMap* sight, bool onScreen = false) const;
    /// Whether its pictures are drawn without the shadow painted into them (setWithoutShadows).
    bool goesWithoutShadow(const Object& o, SpriteCache& sprites) const;
    /// The image a picture of the object's is drawn from.
    std::int32_t pictureOf(const Object& o, const nox::things::ImageRef& ref, SpriteCache& sprites) const;
    void drawPlate(SDL_Renderer* renderer, const Camera& camera, const Object& o) const;

    /// `hd`: the pack's upscaled tiles where it has them (drawFloor: not below sdFloorBelow_).
    /// `water`: HD water drawn over the water tiles in view (prepareWater said so).
    /// `kept`: the world rectangle, in whole units, that the target holds from its corner on. With it the tiles are kept
    /// (KeptFloor), and only those of what came into view since the last frame are drawn.
    void drawTiles(SDL_Renderer* renderer, const Camera& camera, SpriteCache& sprites, bool hd = true,
                   bool water = false, const LightMap* light = nullptr, const SDL_Rect* kept = nullptr) const;
    /// The tiles laid_ lists, drawn on `camera`: HD water's first, each in the list's order. `area`: only those that
    /// reach into it (world units).
    void drawLaid(SDL_Renderer* renderer, const Camera& camera, const SDL_Rect* area = nullptr) const;
    /// keptFloor_ brought up to `view` and copied to the render target, from its corner on; false: it can't be (nothing
    /// is drawn).
    bool drawKept(SDL_Renderer* renderer, const SpriteCache& sprites, int texelsPerUnit, const SDL_Rect& view) const;

    // HD Spell FX's water (hd_water.hpp): the Water floors drawn through fx_water over the floor
    // drawTiles has drawn, at the floor target's resolution. None of it runs with HD Spell FX off.
    /// Whether HD water is drawn this frame: HD Spell FX on with its shader, the map has water,
    /// and the base is made (once, from the water's own tiles: its first call with water about).
    /// The map's tiles are looked over once (and again after setTile), never each frame.
    bool prepareWater(SDL_Renderer* renderer, SpriteCache& sprites);
    /// prepareWater's look without the GPU: whether HD water will be drawn once its base is made
    /// (HD Spell FX on, not failed, and the map has water).
    bool scanWater(SpriteCache& sprites);
    /// The tile's Tile::water, worked out on its first call.
    std::int8_t waterOf(const Tile& tile) const;
    /// The water tiles drawTiles drew wet (waterTiles_): fx_water added through each one's water
    /// share, on `camera` (the floor target's), with `light`'s lights' sheen and the ripples.
    void drawWater(SDL_Renderer* renderer, const Camera& camera, const LightMap* light) const;
    /// Draws a sprite whose origin (before its own offset) is at world (x, y), clipped to world
    /// columns [clipLeft, clipRight]. `look`: a session's pending look (its alpha, and the pending
    /// shader or, without it, the CPU's copy of video.bag image `image`). `scale`: drawn that much
    /// larger about world (pivotX, pivotY) (NaN: the image's middle; a mode's draw scale; 1 as it is).
    /// `frame`: one frame of an animation (Camera::frameToScreen).
    /// (With dynamic shadows' relief it's noted too, as what stand_ says it is.)
    void drawSprite(SDL_Renderer* renderer, SpriteCache& sprites, const Camera& camera, const Sprite& s, float x,
                    float y, Rgb light, float clipLeft = -1e9f, float clipRight = 1e9f, std::uint8_t alpha = 255,
                    bool bloom = false, float clipBottom = 1e9f, std::uint8_t look = 0, std::int32_t image = -1,
                    float scale = 1.0f, float pivotX = std::numeric_limits<float>::quiet_NaN(),
                    float pivotY = std::numeric_limits<float>::quiet_NaN(), bool frame = false) const;
    /// Without line of sight: whether a wall is a front wall seen from (eyeX, eyeY), drawn last and
    /// translucent (drawBlack's rule, for every wall in view). With it, the sight says.
    bool frontWall(const nox::map::Wall& w, float eyeX, float eyeY) const;
    void addMapLight(const TypeArt& art, const nox::map::ObjectXfer& xfer, std::size_t recordSize, bool clientLoaded);
    const Sprite* edgedTile(const Tile& tile, SpriteCache& sprites) const;
    /// The tile at the pack's upscaled floors' resolution, or nullptr (map_view.cpp); `waiting`
    /// (if given) set when that's because its pixels or composite are on their way. `wet` (HD
    /// water, a tile with water in it): at 4x pack or none, the water's colour left out (black)
    /// and its share of each pixel beside it (drawTiles draws the left half, drawWater adds
    /// fx_water through the right).
    const Sprite* hdTile(const Tile& tile, SpriteCache& sprites, bool* waiting = nullptr, bool wet = false) const;
    const nox::video::DecodedImage* floorImage(std::uint8_t floor, std::int16_t variant, SpriteCache& sprites) const;
    /// A floor's image for a tile variant, or an edge's for its direction (thing.bin's FLOR /
    /// EDGE); nullptr past their lists.
    const nox::things::ImageRef* floorRef(std::uint8_t floor, std::int16_t variant) const;
    const nox::things::ImageRef* edgeRef(const nox::map::FloorEdge& e) const;

    /// The map's objects, lights and ambient sounds from its object sections (the constructor's,
    /// setObjects').
    void loadObjects(const nox::map::MapFile& map);

    /// ObjectSet::Editor's creatures: what poseCreatures stands them by.
    struct Creature {
        std::size_t object = 0;     ///< in objects_
        std::uint8_t direction = 7; ///< AnimDir (recordFacing)
        RecordLook look;
        std::int64_t posedAt = 0;   ///< the game frame its layers are of (poseCreatures)
    };
    /// Its images standing (idle) at game frame `time`.
    std::vector<std::pair<nox::things::ImageRef, std::optional<SpriteCache::Materials>>> standing(const TypeArt& art, const Creature& c,
                                                                                                 double time) const;
    std::vector<Creature> creatures_;

    const nox::things::ThingDb& things_;
    ThingArt* art_ = nullptr;
    const nox::things::ModifierDb* modifiers_ = nullptr;
    ObjectSet objectSet_ = ObjectSet::All;
    /// The client's random picks for its own map objects (Math_RandIntVisual's: a StaticRandomDraw
    /// object's image), seeded anew for each map loaded.
    std::mt19937 visualRng_{std::random_device{}()};
    /// Each StaticRandomDraw object's pick by extent, made once: setObjects (the map editor's
    /// object changes) keeps the ones it has rather than rolling them all again.
    std::unordered_map<std::uint32_t, std::uint8_t> randomPicks_;
    std::vector<Tile> tiles_;
    /// tiles_ by full-grid position ((gy + 1) << 9 | gx), made on the first setTile.
    std::unordered_map<std::int32_t, std::size_t> tileIndex_;
    /// tiles_ by where they lie (their corners), made again before a draw after setTile changed
    /// them (tileGridStale_).
    mutable PointGrid tileGrid_;
    mutable bool tileGridStale_ = true;
    mutable std::optional<std::vector<LightSource>> crystalLights_; ///< crystalLights, till a tile changes
    mutable std::optional<std::vector<LightSource>> lavaGlow_;      ///< lavaGlow, likewise
    std::vector<Unlit> unlitGlows_;
    mutable std::optional<std::vector<std::uint8_t>> openSky_;      ///< openSky, likewise
    mutable std::uint64_t openSkySerial_ = 0;
    mutable std::optional<Lamplight> lamplight_; ///< lamplight, likewise
    /// tileGrid_ made again if stale; the tiles whose corner may be in [left, right] x [top, bottom]
    /// into near_ (tiles_ indexes, ascending).
    void tilesNear(float left, float top, float right, float bottom) const;
    std::vector<nox::map::Wall> walls_;     ///< as they stand (setWallState)
    /// walls_ by wallKey (the last there; -1: none), with them: a slot a cell, set again only for
    /// the cells of the walls that went and the walls that stand (setWallState).
    std::vector<std::int32_t> wallByKey_;
    WallGrid wallGrid_;                     ///< walls_ by block, with them
    mutable std::vector<std::uint32_t> wallsNear_; ///< drawScene's walls near the view (wallGrid_), reused
    std::uint32_t wallsBuilt_ = 0;
    /// Where the server changed something of the map's objects, in blocks of 16 cells: the 3D view's, which clears them.
    std::bitset<256> touched_;
    void touch(const Object& o)
    {
        const auto block = [](float at) { return static_cast<std::size_t>(std::clamp(at / (16 * 23.0f), 0.0f, 15.0f)); };
        touched_.set(block(o.y) * 16 + block(o.x));
    }
    std::vector<nox::map::Wall> mapWalls_;  ///< as the map places them
    std::vector<std::uint16_t> breakable_;  ///< DestructableWalls cells (wallKey), by wall id
    std::set<std::uint16_t> breakableStanding_; ///< breakable_'s cells whose map wall stands (setWallState)
    std::vector<std::pair<std::uint16_t, bool>> secret_; ///< SecretWalls cells and "starts open", by id
    std::set<std::uint16_t> windows_;
    DoorWalls doorWalls_; ///< (loadObjects)
    /// The map's things one leaves by that nothing shows (the 3D view's mist in the exits); `within`: to elsewhere on the same map.
    struct WayOut {
        float x = 0, y = 0;
        bool within = false;
    };
    std::vector<WayOut> waysOut_;
    std::vector<Object> objects_;
    std::size_t drawnObjects_ = 0; ///< how many of objects_ are ever drawn: the rest, at its end, never are (neverSeen)
    std::map<std::uint32_t, std::size_t> objectIndex_; ///< objects_ by extent
    std::vector<Door> doors_; ///< the doors among objects_, as they stand (listDoors)
    /// doors_ made again from objects_ (at load, and when setDoorAngles turns one).
    void listDoors();
    std::vector<MapLight> lights_;
    std::vector<SoundSource> sounds_;
    /// What the per-frame calls go through instead of every object (indexObjects, at load):
    /// objects_' doors (setDoorAngles), sight blockers (SHADOW: sightBlockers) and USEABLE ones
    /// (useableAt), by index in objects_' order; lights_ by extent (the first with it) and sounds_
    /// by extent (setStatics).
    std::vector<std::size_t> doorObjects_;
    /// doorObjects_ by net code ((extent & 0x7FFF) | 0x8000), sorted (setDoorAngles).
    std::vector<std::pair<std::uint16_t, std::uint32_t>> doorByCode_;
    /// How far setStatics and setDoorAngles got through their logs (ChangeLog: its id, and how
    /// many keys); id 0: none yet, apply everything (indexObjects, as objects_ are made again).
    struct LogSeen {
        std::uint64_t id = 0;
        std::size_t count = 0;
    };
    LogSeen staticsSeen_;
    std::set<std::uint16_t> enchantedStatics_;
    std::set<std::uint16_t> shinyStatics_;
    LogSeen doorAnglesSeen_;
    /// Whether to apply all of a log's map (another log, or the objects made again), then noted as seen.
    static bool applyAll(LogSeen& seen, const nox::client::ChangeLog& log);
    std::vector<std::size_t> shadowObjects_;
    std::vector<std::size_t> useableObjects_;
    std::unordered_map<std::uint32_t, std::size_t> lightByExtent_;
    std::unordered_map<std::uint32_t, std::vector<std::size_t>> soundsByExtent_;
    /// objects_ (those ever drawn), shadowObjects_, lights_ and sounds_ by where they stand (point_grid.hpp; their
    /// places never change after the load): the per-frame draws, the sight's blockers, the
    /// frame's lights and the sounds heard visit only those near.
    PointGrid objectGrid_;
    float objectWidest_ = 32; ///< how far any of objects_ reaches from its place by its extent (a door's leaf: 32)
    PointGrid shadowGrid_;
    PointGrid lightGrid_;
    PointGrid soundGrid_;
    /// sightBlockers' numbering: of shadowObjects_ before each, how many give a blocker; those
    /// that give one by extent (sorted); and how far any reaches from its place, world units.
    std::vector<std::uint32_t> shadowBlockersBefore_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> shadowBlockerExtents_;
    float shadowReach_ = 0;
    /// How far past the view a map light may light (lights_' own reach), world units.
    float lightsReach_ = 0;
    /// The sound ids sounds_ has, each once (the hearing's reach is the furthest of them).
    std::vector<std::uint32_t> soundIds_;
    mutable std::vector<std::uint32_t> lightsFound_; ///< lightsNear's, reused
    mutable std::vector<std::uint32_t> soundsFound_; ///< soundsNear's, reused
    mutable std::vector<std::uint32_t> near_;      ///< a grid's finds, reused (one thread)
    mutable std::vector<std::uint32_t> liveShadow_; ///< sightBlockers' live-sent blockers, reused
    void indexObjects();
    /// The view's ambient from the map's AmbientData and polygons (polygonDrawColor; polygon_ambient.hpp).
    mutable PolygonAmbient ambient_;
    mutable SeenWalls seenWalls_; ///< walls reached by the sight or drawn on screen so far (by wallKey)
    bool collectBloom_ = false;
    bool editorMarkers_ = true; ///< setEditorMarkers
    float sdFloorBelow_ = 0;   ///< setSdFloorBelow
    double floorMakeBudgetMs_ = 0; ///< setFloorMakeBudget
    mutable std::size_t sceneMade_ = ~std::size_t{0}; ///< the images made when the last drawScene began (imagesComing)
    mutable std::array<float, 4> sceneView_{};        ///< and its view
    bool questLocks_ = false;
    bool soloGame_ = false; ///< setSoloGame
    /// A quest door's lock images: silver SW and SE, then gold SW and SE (null: not in thing.bin).
    std::array<const nox::things::ImageRef*, 4> lockImages_{};
    double time_ = 0;
    bool fadeObjects_ = false;
    bool withoutShadows_ = false; ///< setWithoutShadows
    std::optional<SDL_FPoint> sortSelf_;
    bool translucentFrontWalls_ = true;
    Relief* relief_ = nullptr;
    BounceLight* bounce_ = nullptr;
    mutable Relief::Stand stand_;                          ///< how the next sprite drawn stands, for the relief
    mutable std::optional<Relief::Stand> standRight_;      ///< a corner's wall: right of its middle
    mutable float standSplit_ = 0;                         ///< (world x)
    mutable std::vector<BloomSprite> bloom_; ///< drawScene's light-source sprites this frame
    /// drawScene's sorted list: a see-through wall, an object or a scene sprite (with a lingering
    /// drawable's fade over its own alpha, -1 its own), or a session's pending wall.
    struct SceneItem {
        float sortY;
        const nox::map::Wall* wall;
        const Object* object;
        const SceneSprite* extra;
        std::int16_t alpha = -1;
        const PendingWall* pendingWall = nullptr;
    };
    // drawScene's lists, kept between frames for their memory.
    mutable std::vector<SceneItem> sceneItems_;
    mutable std::vector<const nox::map::Wall*> backWalls_;
    mutable std::vector<const nox::map::Wall*> frontWalls_;
    /// sortScene made the lists for the next drawScene (which clears it).
    mutable bool sceneSorted_ = false;
    /// drawFloor drew the sorted scene's floor decals into the floor (drawScene leaves out all but decalStands' ones).
    mutable bool decalsInFloor_ = false;
    /// Whether a floor decal throws a shadow of its own (a plant, dynamic shadows on): lit with the floor it would be in
    /// it, so drawScene draws it, lit as what stands is.
    bool decalStands(const SceneItem& item, SpriteCache& sprites) const;
    /// The sorted scene's other floor decals drawn on `camera` (drawFloor's target's), unlit: the floor's
    /// light goes over them after. `piece`: which of the floor's pieces it is (drawFloor), -1 for a floor
    /// that's whole. The first piece notes where each decal lies, the further ones get those that reach into them.
    void drawFloorDecals(SDL_Renderer* renderer, const Camera& camera, SpriteCache& sprites, int piece = -1) const;
    /// A part of the world, from nothing.
    struct Reach {
        float left = 1e9f;
        float top = 1e9f;
        float right = -1e9f;
        float bottom = -1e9f;
    };
    mutable std::vector<Reach> decalReach_; ///< the decals' (drawFloorDecals)
    mutable Reach drawnReach_;              ///< what drawSprite has drawn, while noteReach_
    mutable bool noteReach_ = false;
    class SceneLight; ///< the light on what the scene draws, and where each is looked at for it (map_view.cpp)
    /// One of the scene's map objects or sprites (not a wall) drawn: lit at its base by `light`
    /// (of none: unlit); `inFloor`, drawn into the floor's target (no bloom: it's under everything).
    void drawSceneThing(SDL_Renderer* renderer, const Camera& camera, SpriteCache& sprites, const SceneItem& item,
                        SceneLight& light, bool inFloor) const;
    /// Whether new images are likely in this frame: the view jumped, or the last frame or this one
    /// made some (they come in runs: a room walked into, a teleport, the first look over a big map).
    /// Then every image is made before the first is drawn, so the new ones go up to the GPU
    /// together instead of in an upload between draws each; otherwise the scene isn't gone over twice.
    bool imagesComing(const Camera& camera, const SpriteCache& sprites) const;
    /// A map object's image made (imagesComing: made before any is drawn), nothing drawn.
    void prepareSceneObject(const Object& o, SpriteCache& sprites) const;
    // drawTiles' lists, likewise.
    /// A tile in view, and what it's drawn from: the sprite's texture and its place there tell its pixels
    /// (SpriteCache::texturesLetGo).
    struct Laid {
        const Tile* tile = nullptr;
        const Sprite* sprite = nullptr; ///< (this frame's; null: it has none)
        SDL_Texture* texture = nullptr;
        float x = 0;
        float y = 0;
        SDL_ScaleMode scale = SDL_SCALEMODE_NEAREST;
        bool wet = false; ///< HD water's: the tile without the water's colour

        bool sameAs(const Laid& o) const { return texture == o.texture && x == o.x && y == o.y && scale == o.scale && wet == o.wet; }
    };
    mutable std::vector<Laid> laid_;
    mutable std::vector<const Tile*> missedTiles_;
    mutable std::vector<const Tile*> soonTiles_;
    /// The HD floor's edge masks as blend weights, made once a map (shared with the builds on the workers).
    std::shared_ptr<nox::video::EdgeWeightsCache> edgeWeights_ = std::make_shared<nox::video::EdgeWeightsCache>();
    mutable std::vector<std::uint32_t> drawnMarkers_; ///< drawScene's obelisks drawn (drawnMarkers)
    /// How far the map's objects' images drawn so far reach from their positions, at most (world
    /// units): drawScene looks that far (and a margin) past the view for them.
    mutable float objectReach_ = 0;
    SDL_Texture* floorTarget_ = nullptr;
    int floorTargetWidth_ = 0;
    int floorTargetHeight_ = 0;
    /// The floor's tiles alone, as the last frame had them in view, for the next to draw only the strips that come into
    /// view (nothing while we stand still). A tile is always drawn on whole texels, so it's the same wherever the view
    /// is. The texture goes round: a world unit is always at the same place in it, past its right edge on at its left
    /// again, so what stays in view stays where it is. As big as floorTarget_, and to its right and below it there's room
    /// for the ends of the tiles that reach past the view (the relief's shader takes in a texel of them now and then).
    /// Only where targets keep what's in them.
    struct KeptFloor {
        SDL_Texture* texture = nullptr; ///< (null with a size: there was no making it)
        int width = 0;                  ///< floorTarget_'s, in texels
        int height = 0;
        SDL_Rect view{};     ///< the world rectangle in it (empty: nothing yet)
        SDL_Point corner{};  ///< the world unit at its corner
        int texelsPerUnit = 0;
        std::vector<Laid> laid; ///< the tiles in it, as they were drawn
        // What those go by: the map's tiles, and the textures that were there.
        std::uint64_t tiles = 0;
        std::uint64_t letGo = 0;
    };
    mutable KeptFloor keptFloor_;
    mutable std::uint64_t tileGridBuilds_ = 0; ///< how often tileGrid_ was made: another number, other tiles
    // HD water (prepareWater): the floors that are water (by FLOR index; empty till looked), the
    // FLOR whose tiles make the base, whether the map has any, the base's offset for the map's
    // anchor, and the frame's water tiles and geometry (kept for their memory).
    std::vector<char> waterFloors_;
    int waterBaseFloor_ = -1;
    bool hdWaterFailed_ = false;
    std::unique_ptr<HdWater> hdWater_;
    /// Where the water is and the base's offset (scanned once a map, kept by setTile).
    water::Coverage water_;
    water::Coverage::Tile coverageTile(const Tile& t) const;
    void forEachWaterTile(const std::function<void(const water::Coverage::Tile&)>& fn) const;
    WaterRipples ripples_;
    mutable std::vector<std::pair<const Tile*, const Sprite*>> waterTiles_;
    SDL_FPoint centre_{};

    // A session's pending edits (setPending): all empty outside one.
    std::uint64_t serial_ = 0;
    mutable std::unordered_set<std::uint16_t> pendingSeen_;          ///< decorations drawn in sight so far (wallKey)
    bool pendingActive_ = false;
    std::unordered_set<std::uint16_t> pendingHideWalls_;           ///< our walls not drawn (wallKey)
    std::unordered_map<std::uint16_t, std::uint8_t> pendingWallLook_; ///< our walls drawn in a look
    std::vector<PendingWall> pendingWalls_;                          ///< decorations of the plan's own
    std::unordered_set<std::int32_t> pendingHideTiles_;             ///< our tiles not drawn (by full-grid key)
    std::vector<Tile> pendingTiles_;
    std::vector<Object> pendingObjects_;
    std::vector<nox::mapedit::PendingPlan::Object> pendingHidePlan_; ///< our things not drawn, by type and place
    std::vector<char> pendingHideObject_;                            ///< ... by objects_ index (empty: none)
    /// pendingHideObject_ worked out again from pendingHidePlan_ (setPending, setObjects).
    void matchPendingObjects();
};

/// The images any map can need, for SpriteCache::beginSession (map_preload.cpp), most wanted
/// first: the players' bodies, armour and weapons (every state, direction and frame), the things
/// carried or thrown (weapons, armour, missiles and spell effects, items and pickups: every frame
/// of their draw, their icons), thing.bin's named images and animations, the spell and ability
/// icons, then the interface's art (the pack's HD images nothing in thing.bin names, smallest
/// first, the loading screens left out: noxsdl doesn't show them). `counts` (if given) gets how many
/// of each, for the log. `withoutShadows`: as preloadList's, for the players'.
SpriteCache::MapImages sessionImages(const nox::things::ThingDb& things, ThingArt& art, SpriteCache& sprites, bool withoutShadows,
                                     std::string* counts = nullptr);

} // namespace noxsdl

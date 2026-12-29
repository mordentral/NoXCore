// How each thing type is drawn: its decoded DRAW payload and draw offset, looked up once per type.
//
// A drawable's image is drawn at (x - w/2, y - h/2 - Z - z) plus the image's own offset, where
// SIZE = w h and Z come from the THNG (SIZE stored / 2, Z as it is; copied into the drawable
// when it's made and applied as it's drawn), and z is the drawable's current height.
#pragma once

#include "camera.hpp"
#include "cursor_pick.hpp"
#include "light_cone.hpp"

#include "noxcore/map/objects.hpp"
#include "noxcore/things/draw.hpp"
#include "noxcore/things/object_class.hpp"
#include "noxcore/things/thing_db.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace noxsdl {

/// Items drawn with their weapon or armour definition's colours (WeaponDraw / ArmorDraw).
enum class ItemColours { None, Weapon, Armor };

/// The DRAW functions the client tells apart, named once when the type's art is made (from
/// TypeArt::drawName: DoorDraw is Door, NPCDraw NPC and so on); any other is Other.
enum class DrawFn : std::uint8_t {
    Other, Door, NPC, Maiden, Monster, Flag, Slave, PressurePlate, Harpoon,
    Magic, MagicMissile, Pixie, SpiderSpit, PlayerWaypoint, Arrow, WeakArrow, LevelUp, OblivionUp, BlueRain,
    Boulder, MonsterGenerator, Glyph, StaticRandom, BlackPowder,
};

/// The CLIENTUPDATE functions the effects run, named once like DrawFn (from TypeArt::clientUpdate:
/// FistUpdateDraw is Fist, ManaBombChargeClientUpdate ManaBombCharge and so on). None: it has no
/// CLIENTUPDATE; Other: one the effects don't run.
enum class UpdateFn : std::uint8_t {
    None, Other, Fist, Meteor, PitifulFireball, WeakFireball, Fireball, StrongFireball, TitanFireball,
    MagicMissile, Magic, SparkleTrail, DeathBall, DeathBallFragment, DeathBallCharge, TeleportWake,
    ManaBombCharge, Cloud, SmallCloud, VortexSource,
};

struct TypeArt {
    std::string name; ///< the thing's name
    ItemColours itemColours = ItemColours::None;
    float halfWidth = 0;
    float halfHeight = 0;
    float z = 0;
    nox::things::DrawSpec draw;
    std::optional<nox::things::ImageRef> still; ///< image for a static view (first frame, facing south)
    std::uint32_t classes = 0;   ///< CLASS bits (nox::things::ObjectClass); PICKUP if it has a WEIGHT
    std::uint32_t subclasses = 0;
    std::string xfer;            ///< XFER function name (DefaultXfer when absent)
    /// LIGHTINTENSITY (negative: an anti-light) and LIGHTCOLOR (white when unset, as the drawable's making leaves it).
    float lightIntensity = 0;
    std::array<std::uint8_t, 3> lightColor{255, 255, 255};
    /// LIGHTDIRECTION (degrees, 0-359; it makes the light a cone: LightOmni 0) and LIGHTPENUMBRA
    /// (the cone's half width, 0-179 degrees), as the drawable takes them from its type (the
    /// fireplaces, the gauntlet exits); nullopt: all round.
    std::optional<lightcone::Cone> lightCone;
    bool flicker = false;        ///< FLAGS has FLICKER
    /// Its light is only there for it to be found by: what can be picked up, but for the lamps (candles, lanterns, a burning torch).
    bool foundByGlow = false;
    /// And that light is white: armour, weapons, amulets. (A potion's, a wand's, gold's has its own colour, as if it shone.)
    bool foundByWhite = false;
    bool editorOnly = false;     ///< FLAGS has EDIT_VISIBLE: markers such as PlayerStart
    bool visibleEnable = false;  ///< CLASS has VISIBLE_ENABLE: told when it's turned on or off (drawn off: hiddenWhileOff)
    /// The DRAW and CLIENTUPDATE function names: effects.hpp runs the ones that make effects.
    std::string drawName;
    std::string clientUpdate;
    DrawFn drawFn = DrawFn::Other;       ///< drawName, as the client tells them apart
    UpdateFn updateFn = UpdateFn::None;  ///< clientUpdate, likewise
    /// Effects::stepDrawables runs it each game frame: it has a CLIENTUPDATE, or one of the effect
    /// DRAW functions handled there (any with "Magic" in its name, PixieDraw, the arrows, LevelUpDraw,
    /// OblivionUpDraw, BlueRainDraw, SpiderSpitDraw, PlayerWaypointDraw).
    bool stepsEffects = false;
    bool shadow = false;     ///< FLAGS has SHADOW (0x10000): blocks line of sight
    /// FLAGS has SIGHT_DESTROY: deleted once a frame is drawn without it in sight (client/fade.hpp).
    bool sightDestroy = false;
    bool below = false;      ///< FLAGS has BELOW (1): lies on the floor, drawn under what stands on it
    /// FLAGS has AIRBORNE and NO_COLLIDE, not EDIT_VISIBLE: a wall hanging (shields,
    /// banners, torches), drawn after the back walls and before every sorted object.
    bool hanging = false;
    /// Thrown with after-images behind it: a chakram or a shuriken in flight (WEAPON, AIRBORNE).
    bool afterImages = false;
    bool airborne = false;   ///< FLAGS has AIRBORNE: a flying creature, or a thing fixed on a wall
    /// Something bumps into it and stops: a COLLIDE function but a pickup's, and no NO_COLLIDE or
    /// ALLOW_OVERLAP (a trap's glyph, a plate, an arch) in its FLAGS.
    bool solid = false;
    /// Where its picture meets the floor (light_receivers.hpp), once it's been asked for.
    struct Foot {
        float x = 0, y = 0; ///< its middle, from the thing's place
        float radius = 0;
        float wide = 0; ///< half its picture's width, its painted shadow left out
        bool several = false; ///< it stands on thin stems apart from each other: a clump of saplings
    };
    mutable std::optional<Foot> foot;
    mutable float standing = -1; ///< standingHeight's answer (light_receivers.hpp), once it's been asked for
    mutable std::optional<bool> casts; ///< castsShadow's (light_occluders.hpp), for what's solid, likewise
    /// And for what's picked up or walked through, by the masks of so many changes (SpriteCache::masksSerial).
    mutable std::uint32_t slightFor = 0;
    mutable bool slight = false;
    mutable std::optional<bool> castersShadow; ///< shadowOfCaster's, likewise
    mutable std::optional<bool> outlined; ///< throwsOutline's (shadow_outlines.hpp), likewise
    /// A BELOW thing the scene draws with the floor's decals (the scene's second list: StaticDraw
    /// or StaticRandomDraw, not PICKUP or VISIBLE_ENABLE, ALLOW_OVERLAP, NO_COLLIDE or IMMOBILE,
    /// not OWNER_VISIBLE): Fade Objects never fades it.
    bool floorDecal = false;
    /// Its DRAW goes through the generic drawable draw (client/fade.hpp's drawFades): lingering,
    /// it fades; anything else lingers at full alpha.
    bool fades = false;
    bool ghost = false;      ///< the Ghost: the generic draw gives it its own alpha (client/fade.hpp's ghostAlpha)
    bool polyp = false;      ///< the Polyp: hovered though it's none of the hover's classes (liveSprites)
    bool mimic = false;      ///< the Mimic: still a chest in its first state (the cursor's, game_cursor.cpp)
    float extentRadius = 0; ///< EXTENT CIRCLE r, or half the larger side of a BOX
    bool extentBox = false;  ///< EXTENT is a BOX (extentWidth x extentHeight), else a CIRCLE
    float extentWidth = 0;
    float extentHeight = 0;
    /// ZSIZE as the game's drawables have it (nox::things::thingZSize: 0 to 30 without a ZSIZE line).
    float zSizeMin = 0;      ///< ZSIZE's bottom
    float zSizeMax = 30;     ///< ZSIZE's top: how tall it stands (enchantment effects sit by it)
    /// What the mouse hovers (pick::shapeOf): EXTENT and ZSIZE as the client's drawables have
    /// them, 0 to 30 high without a ZSIZE line.
    pick::Shape hover;
    /// What its name says to the 3D view (view3d.hpp): "Shadow" or "Bridge" in it (laid in the
    /// floor), "Obelisk" (a box), "Shield" (held on the left), "Barrel", "Column" or "Pillar"
    /// (a round one stands as a column).
    bool nameShadowOrBridge = false;
    bool nameObelisk = false;
    bool nameShield = false;
    bool nameRound = false;
};

/// Whether it's drawn frame by frame (Camera::frameToScreen), not as a picture of its own: that one's
/// edges stay on whole pixels, so pieces set side by side meet (Camera::toScreen).
inline bool playsFrames(const TypeArt& art)
{
    using Kind = nox::things::DrawKind;
    return art.draw.kind != Kind::Static &&
           (art.draw.kind != Kind::Random || art.drawFn == DrawFn::Slave || art.drawFn == DrawFn::Boulder);
}

/// BlackPowderDraw: a pinch of black powder on the floor, four grey dots round (x, y), unlit.
void drawBlackPowder(SDL_Renderer* renderer, const Camera& camera, float x, float y);

/// A door's leaf for each of its 32 angles (the exe's table): from the door's position to this
/// offset, 32 units long, stepping 11.25 degrees from north-west. DoorDraw draws image[angle].
SDL_Point doorLeaf(std::uint8_t angle);

/// Object flag 0x1000000: enabled (kept in map object headers).
inline constexpr std::uint32_t kObjectEnabled = 0x1000000;

/// Whether a drawable that's off (ObjFlags 0x1000000 clear) goes undrawn. The game's drawing
/// filter leaves off only a disabled drawable whose class has FIRE (an unlit candle, a flame not
/// yet started), and StaticDraw draws nothing for a disabled READABLE thing (a sign; turning one
/// off also takes its draw function away). Anything else is drawn while off: VISIBLE_ENABLE gears
/// and pulleys standing still, a sentry globe a script turned off (its beam stops, the globe
/// stays). The map's own objects and the server's drawables alike, in 2D and 3D.
inline bool hiddenWhileOff(const TypeArt& art, bool enabled)
{
    namespace oc = nox::things::ObjectClass;
    return !enabled && (art.classes & (oc::Fire | oc::Readable)) != 0;
}

/// Whether a flag moves, or is drawn at all, while off: only in Capture the Flag (AnimateDraw's
/// loop, which FlagDraw ends with). Anywhere else a flag that's off isn't drawn: a social map's
/// two while its game has no teams (issue #85).
inline bool flagShownOff(const TypeArt& art, std::uint32_t gameFlags)
{
    constexpr std::uint32_t kCaptureTheFlag = 0x20;
    return (art.classes & nox::things::ObjectClass::Flag) != 0 && (gameFlags & kCaptureTheFlag) != 0;
}

/// hiddenWhileOff for the server's drawables, with the game's flags: the flags among them (never the
/// map's own objects: the server sends every flag) go by flagShownOff.
inline bool hiddenWhileOff(const TypeArt& art, bool enabled, std::uint32_t gameFlags)
{
    return hiddenWhileOff(art, enabled) ||
           (!enabled && (art.classes & nox::things::ObjectClass::Flag) != 0 && !flagShownOff(art, gameFlags));
}

/// A map object's flags as the client has them once loaded: a new drawable starts enabled
/// (Cli_CreateDrawableAt sets 0x1000000) and only a header with details replaces that
/// (spriteLoadFromMap). Most maps' flames and torches have no details. (MapView's and the map
/// thumbnails'.)
inline std::uint32_t objectFlags(const nox::map::ObjectHeader& header)
{
    return header.details ? header.details->flags : kObjectEnabled;
}

/// A map object whose own record has the SHADOW flag though its type hasn't is never drawn (map
/// makers hide a pit or a wall of rock that way): the sight takes a drawable with the flag as seen
/// only when it's reached as a sight blocker, and only the types with the flag, and doors but
/// gates, are listed as those.
inline constexpr std::uint32_t kObjectShadow = 0x10000;
inline bool neverSeen(const TypeArt& art, std::uint32_t flags)
{
    const bool blocks = art.shadow || ((art.classes & nox::things::ObjectClass::Door) != 0 &&
                                       (art.subclasses & nox::things::ObjectSubclass::DoorGate) == 0);
    return (flags & kObjectShadow) != 0 && !blocks;
}

/// What a live drawable is doing, for picking its image.
struct Pose {
    std::uint8_t direction = 7; ///< the client's AnimDir: 3 x 3 grid index (4, the centre, is unused)
    std::uint8_t animState = 0; ///< monster or player state
    /// Random-image pick (StaticRandomDraw etc.), slave frame; BoulderDraw's roll
    /// (nox::client::BoulderRoll::image).
    std::uint32_t variant = 0;
    std::uint16_t netCode = 0;  ///< staggers looping animations between objects
    double time = 0;            ///< game frames now
    double animStart = 0;       ///< game frame the current state began (one-shot animations)
    bool enabled = true;        ///< ConditionalAnimateDraw: on, its first animation; off, its second
    std::uint32_t xStatus = 0;  ///< AnimateStateDraw: which state's animation (MSG_REPORT_X_STATUS)
    /// MonsterDraw, a live drawable's state (the server's): one its type has no art for draws
    /// nothing, as the game's MonsterDraw (a frog or a wasp lying dead: no DEAD art, gone once its
    /// DIE has played). Off (the previews', which have no state): the first state with art.
    bool serverState = false;
    /// A Slave animation's timing (its frame, `variant`, comes from the server): which way its
    /// frames go, 1 or -1 (0: not known, the frame held), and the game frame `variant` was first
    /// seen (anim_track_rules.hpp's FrameSteps). For what's drawn between two frames only.
    std::int8_t frameWay = 0;
    double frameSince = 0;
    double frameTime = 0; ///< how many game frames each of its frames takes; 0: its animation's own
    /// A script mode's animation's share gone (nox.playAnim: 0-1): the frame at that share of the
    /// animation's frames, whatever its playback. Negative: none (by its playback).
    float share = -1;
};

/// Where an animation is: the frame it shows (animationFrame's), the one it shows next, and how
/// far it is from the first to the second (0 up to 1; 0 too where it holds the frame: a one-shot's
/// last, one the server holds, a random one).
struct AnimationStep {
    std::size_t frame = 0;
    std::size_t next = 0;
    float phase = 0;
    std::uint32_t laps = 0; ///< a loop's: how often it has gone round
};

/// The image after the one picked and how far on its way there the animation is (AnimationStep),
/// for a pack's in-betweens (in_between.hpp). Null: the image is held.
struct FrameBlend {
    const nox::things::ImageRef* next = nullptr;
    float phase = 0;
    std::uint32_t laps = 0; ///< AnimationStep's, set where the image is held too
};

/// How long past its due time a Slave animation's next frame is still expected (game frames; the
/// network's unevenness): then the server is holding the frame, and it's shown itself again.
inline constexpr double kFrameLate = 3;

AnimationStep animationStep(nox::things::AnimPlayback kind, std::size_t frames, std::uint8_t frameDelay, const Pose& pose);

/// Frame index within an animation of `frames` frames, as the game picks it:
/// OneShot and OneShotRemove run once from the state's start and hold the last frame, Loop cycles
/// (offset by net code), Slave shows `variant`, Random picks per game frame, anything else
/// (LoopAndFade) the first frame. A frame lasts
/// frameDelay + 1 game frames. With a share (Pose::share), the frame at that share instead.
std::size_t animationFrame(nox::things::AnimPlayback kind, std::size_t frames, std::uint8_t frameDelay, const Pose& pose);

/// An AnimateDraw thing's LoopAndFade (smoke, the toxic cloud's puffs): its frames loop
/// from its start while it's drawn with alpha 200 - 100 t / frames (t: animation frames since the
/// start), gone after two loops (0 then). The images are opaque; the alpha is what makes them
/// gas. nullopt for anything else (drawn as it is).
std::optional<std::uint8_t> fadeAlpha(const TypeArt& art, const Pose& pose);

/// Direction slot (GridDirection order) for an AnimDir.
std::size_t directionSlot(std::uint8_t direction);

/// The image to draw for a pose (one of `art`'s own); see draw.hpp for the layouts. Not for
/// PlayerDraw (player_art.hpp). Null: nothing to draw (an AnimateStateDraw state without frames),
/// or no art at all. `blend`, if given: what comes next (FrameBlend).
const nox::things::ImageRef* pickImage(const TypeArt& art, const Pose& pose, FrameBlend* blend = nullptr);

/// What a DRAW function draws over the image pickImage gives, at the same spot, or null:
/// MonsterGeneratorDraw's fifth animation, looping, while its xStatus has neither 0x400 nor 0x800.
const nox::things::ImageRef* overImage(const TypeArt& art, const Pose& pose, FrameBlend* blend = nullptr);

/// The image the scene draws a map object with (MapView::drawScene and the 3D view alike): its
/// door angle, slave frame or animation, a StaticRandomDraw's image by `frame` (MapView's pick at
/// load, or the server's), else its still (which `art` must have); null for nothing this frame
/// (an AnimateStateDraw state without frames).
const nox::things::ImageRef* mapObjectImage(const TypeArt& art, std::uint32_t extent, std::optional<std::uint8_t> doorAngle,
                                            std::optional<std::uint8_t> frame, bool enabled, std::uint32_t xStatus,
                                            double xStatusSince, double time, FrameBlend* blend = nullptr);

class ThingArt {
public:
    explicit ThingArt(const nox::things::ThingDb& things) : things_(things) {}

    /// Art for a thing type by name, or nullptr if the type is unknown or draws nothing.
    /// PlayerDraw types are returned without a still (their layered art isn't decoded yet).
    const TypeArt* get(std::string_view name);
    /// By network type id (THNG index + 1): the same as by its name, found by name only the first
    /// time (the drawing asks for every drawable's, several times a frame).
    const TypeArt* get(std::uint16_t typeId);

    /// A type the code names itself (a skull over a player, the potions in the HUD), looked up by
    /// that name once into `slot`, which its user keeps.
    struct Named {
        const TypeArt* art = nullptr;
        bool looked = false;
    };
    const TypeArt* get(Named& slot, std::string_view name)
    {
        if (!slot.looked) {
            slot.art = get(name);
            slot.looked = true;
        }
        return slot.art;
    }
    /// Every type's art made afresh from the thing.bin as it now is (a game's own: game_data_swap.hpp).
    /// What was made is kept, never freed, so an art a Named slot or a caller still holds stays
    /// good (the old one: a slot looks up again only once it's reset itself).
    void reset()
    {
        retired_.push_back(std::move(types_));
        types_.clear();
        byId_.clear();
    }

private:
    /// The type's entry (decoded on its first call; never erased, so it stays where it is).
    const std::optional<TypeArt>& entry(std::string_view name);

    const nox::things::ThingDb& things_;
    std::map<std::string, std::optional<TypeArt>, std::less<>> types_;
    std::vector<const std::optional<TypeArt>*> byId_; ///< types_' entries by type id, as they're first asked for
    std::vector<std::map<std::string, std::optional<TypeArt>, std::less<>>> retired_; ///< (reset's: kept alive)
};

} // namespace noxsdl

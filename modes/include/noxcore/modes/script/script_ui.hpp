// A NoX Core client's side of a script mode's UI: the UI
// script the server sends (MSG_NOXCPP_MODEUI: ui_proto.hpp), run in a sandboxed Luau VM of its
// own (luau_vm.hpp: memory and time capped), in memory only, gone when the game is left.
//
// What the UI may do is narrow on purpose: declare windows (the client frames each and labels it
// as the server's: they never draw over the menus), draw boxes, outlines and text in them (in the
// game's 640 x 480 units), be told of clicks in them, send values to its server, answer an open
// choice, and read what the server sends it (data and views). No files, no OS, no network, no
// typed text, no account.
//
// The script returns a table of hooks; the toolbox is the global `nox`:
//
//   local ui = {}
//   function ui.start() nox.window("board", { title = "Board", x = 20, y = 60, w = 200, h = 120 }) end
//   function ui.draw(window) nox.box(0, 0, 200, 14, "dim") nox.text("Hello", 4, 2, "bright") end
//   function ui.click(window, x, y) nox.send({ clicked = window }) return true end
//   function ui.onMessage(value) end       -- the server's nox.send
//   function ui.onView(view) return true end -- a view (say / choice / table) as data
//   return ui
//
//   nox.window(id, {title, x, y, w, h}), nox.closeWindow(id), nox.box(x, y, w, h, colour),
//   nox.outline(x, y, w, h, colour), nox.text(text, x, y, colour), nox.textWidth(text),
//   nox.send(value), nox.answer(index), nox.time(), nox.mode()
//   (a colour: "gold", "bright", "dim", "grey", "white", "black", "red", "green", "blue", or
//   { r, g, b [, a] })
//
// UI API 2 (mode.json's "uiApi": 2; sent only to a client that names ClientFeature::ModeUi2) adds,
// beside nox.api being 2:
//   nox.image(name, x, y [, w, h])   a mod's own picture (its assets\: mod_assets.hpp), its size
//                                    or scaled to w x h
//   nox.thing(typeName, x, y)        a thing type's picture from the client's own art (thing.bin's
//                                    names), centred on (x, y)
//   nox.sound(name [, volume])       a mod's own sound; nox.gameSound(name [, volume]) the game's
//                                    (volume 0-100)
//   nox.mouse()                      window, x, y: the mouse over one of the windows; nil: not
//   nox.player()                     { name, class, level, health, maxHealth, mana, maxMana } of
//                                    our player (read-only); nil out of a game
//   ui.click(window, x, y, button)   button 1 left, 2 right
//   ui.key(window, key)              a key while the mouse is over a window and no chat or console
//                                    line is open: "0"-"9", "up", "down", "left", "right",
//                                    "enter", "escape", "tab", "space", "f1"-"f12" (true: taken)
// Its draws count against the same caps as the others.
//
// UI API 3 (mode.json's "uiApi": 3; sent only to a client at client level 3 or above that names
// ModeUi and ModeUi2: ui_proto.hpp's kUiApi3Level) adds, beside nox.api being 3:
//   nox.line(x1, y1, x2, y2, colour [, width])   a line in the window being drawn (width 1-8)
//   nox.tooltip(lines)               (inside draw) { { text, colour? }, ... } drawn at the mouse
//                                    over everything this frame, kept on the screen; the last call
//                                    of a frame wins (at most kUiMaxTooltipLines lines)
//   nox.label(object, text, colour [, opts])     a label over an object in the world: `object` its
//                                    net code (the server script's nox.object(id).netCode); opts
//                                    { show = "always" | "alt" (while Alt is held) | "near",
//                                    near = world units from our player (150), offset = pixels
//                                    above its top (4) }; false: over kUiMaxLabels. It goes when
//                                    the object leaves the client's world or a map loads (one never
//                                    there within kUiLabelWaitMs of the call, too); drawn only
//                                    where the object itself is
//   nox.clearLabel(object), nox.clearLabels()
//   NoxWindowSpec's frame (false: no frame, title or background, and any y on the screen),
//   clickThrough (true: clicks, the wheel and the mouse over it are the game's) and hud (true:
//   hidden while the game hides its HUD, and drawn under the framed windows)
//   NoxWindowSpec's anchor ("topleft", "top", "topright", "left", "right", "bottomleft",
//                                    "bottom", "bottomright"; none or "center": as before): x, y
//                                    stay its place in the 640 x 480, and on a view wider or taller
//                                    than that the window keeps its distance to that edge or corner
//                                    of the whole view instead (moved by the view's margin:
//                                    setViewMargins). A client before it ignores the field and
//                                    puts the window at x, y, as it was
//   ui.drag(window, phase, x, y, button)  a press in a window that moves 3 units or more: phase
//                                    "start" (at the press), "move", "end" (let go); x, y in the
//                                    pressed window's units (outside it too)
//   ui.mouseUp(window, x, y, button) a button let go over a window, pressed in one of them
//   ui.wheel(window, x, y, steps)    the wheel over a window: steps > 0 away from the player
//                                    (up), < 0 towards; over a window it's the UI's, taken or not
//
// UI API 4 (mode.json's "uiApi": 4; sent only to a client at client level 5 or above that names
// ModeUi and ModeUi2: ui_proto.hpp's kUiApi4Level) adds, beside nox.api being 4:
//   nox.spellIcon(name, x, y [, w, h])  (inside draw) the client's own icon for a spell
//                                    ("SPELL_FIREBALL") or a warrior's ability ("ABILITY_WARCRY"),
//                                    the book's and the bar's picture (the HD one with the HD
//                                    pack), its size or scaled to w x h; no image on the wire; an
//                                    unknown name draws nothing
//   nox.hitArea(x, y, w, h)          (inside draw) a part of a frameless window that takes the
//                                    mouse: once a window has any in a frame, input there goes to
//                                    it only inside them and is the game's elsewhere (at most
//                                    kUiMaxHitAreas a window a frame); a framed window ignores it
//   nox.label's opts.keep            true: the label stays while its object leaves the client's
//                                    world and comes back (the same net code, of the type it was
//                                    first seen as; another type there lets it go); it lasts till
//                                    nox.clearLabel or a map's load: the client can't tell away
//                                    from gone for good, so a UI clears it when its server says
//                                    the object is gone (picked up, killed, deleted)
//   ui.tick(nowMs)                   once a frame before the draws, the HUD shown or hidden, on
//                                    the call's budget like any hook; windows open, move and close
//                                    from it
//
// UI API 5 (mode.json's "uiApi": 5; sent only to a client at client level 6 or above that names
// ModeUi and ModeUi2: ui_proto.hpp's kUiApi5Level) adds, beside nox.api being 5:
//   nox.hudReserve({x, y, w, h, anchor}) a box (the 640 x 480's units, its anchor as a window's)
//                                    the game's own top-left icons (the enchantments' row) keep
//                                    out of: they start below it; nil: none (hudReserve())
//   nox.label's opts.click           true: the label's box takes a left click while it's drawn
//                                    (labelClick): the click never reaches the game (no walk,
//                                    attack or pickup), the pointer over it is the pickup hand and
//                                    the box brightens; where labels overlap the one drawn last
//                                    (topmost) takes it. A client before it ignores the field: the
//                                    label is drawn as before and a click on it is the game's
//   ui.labelClick(object)            a click on such a label: its object's net code
//   nox.text(text, x, y, colour, size) a fifth argument: the text that many times the UI's size
//                                    (1-4: 1.5, 2 for a title); nox.textWidth(text, size) its
//                                    width at that size. A client before it ignores it (the text
//                                    at the UI's size)
//   nox.overMap(on)                  true: the full map open, the UI's HUD pieces stay drawn and
//                                    take the mouse, and its labels stay drawn (and clickable);
//                                    whatever else hides the game's HUD still hides them (overMap()).
//                                    A client before it hasn't the function: call it as
//                                    `if nox.overMap then nox.overMap(true) end`
//   ui.itemTip(code, where)          each frame the game would name an item under the mouse: its
//                                    net code and "inventory" (the inventory's items, worn ones
//                                    too), "weapon" (the weapon panel's) or "ground"; nox.tooltip
//                                    in it puts its lines in the name's place (after the game's own
//                                    pause), none leaves the game's name. A client before it never
//                                    calls it (the game's name, as before)
//
// UI API 6 (mode.json's "uiApi": 6; sent only to a client at client level 11 or above that names
// ModeUi and ModeUi2: ui_proto.hpp's kUiApi6Level) adds, beside nox.api being 6:
//   nox.thing(typeName, x, y, w, h)  w, h: the picture fitted into a w x h box centred on (x, y),
//                                    its shape kept (h none: w); none: its own size, as before
//   nox.gameImage(name, x, y [, w, h])  (inside draw) any of the game's own pictures: one of
//                                    thing.bin's named images (its still, or its animation's first
//                                    frame), or with a whole number for the name the video.bag
//                                    image of that index (any frame of any animation, a wall, a
//                                    floor tile, an item's picture...), at (x, y) moved by its own
//                                    draw offset as the game draws it (scaled with it), its size or
//                                    scaled to w x h; the HD pack's picture where it has one. True:
//                                    drawn; false (nothing drawn): the client hasn't it (a name it
//                                    hasn't, an index past video.bag's or negative)
//   nox.gameImageSize(name)          its width, height and own draw offset: w, h, ox, oy (drawn at
//                                    its size at (x, y), its top left is at (x + ox, y + oy)); a
//                                    name or an index as gameImage's; nil: not there
//   nox.gameImageIndex(name [, frame])  the video.bag index of a named image's still (frame 0 or
//                                    none), or of its animation's frame `frame` (from 0); nil:
//                                    none (no such name or frame, or the client hasn't it)
//   nox.panel(x, y, w, h [, fill])   (inside draw) a box in the game's own window look: filled
//                                    (black; a colour; false: none), and the game's window border
//                                    pieces round it as its bordered windows have them (straddling
//                                    its edge, 10 units out)
//   nox.clip(x, y, w, h), nox.clip() (inside draw) the window's later draws kept inside that box
//                                    of it (and the window); no box: the whole window again
//   nox.view()                       { x, y, w, h }: the whole view in the UI's units (x, y its top
//                                    left: negative where it reaches past the 640 x 480)
//   NoxWindowSpec's bounds           a window (framed or not) may be anywhere on the whole view and
//                                    as big as it (a framed one keeps its frame and title on it),
//                                    kept to it again when the view changes
//   NoxWindowSpec's cover            true: while the window is open the game's own HUD pieces (the
//                                    spell bar, the meters and potion slots, the weapon panel, the
//                                    buffs' row, the summon cage, the mod's ability strip) are
//                                    neither drawn nor take the mouse (coversHud)
//
// UI API 7 (mode.json's "uiApi": 7; sent only to a client at client level 17 or above that names
// ModeUi and ModeUi2: ui_proto.hpp's kUiApi7Level) adds, beside nox.api being 7:
//   nox.hotkey(id, title, key [, pad]) -> given, why  a global hotkey: `key` (nox.cfg's name of a key,
//                                    "H", "F5", "KP_1"; nil: none but what the player picks) works
//                                    wherever the mouse is, while no chat or console line is typed;
//                                    `pad` ("North", "LT + North": a button alone or on the
//                                    modifier's layer) on a game controller. The program gives it
//                                    only when nothing of the game's or the player's has it (its
//                                    bindings, chat macros, the ability strip's keys, the pad's
//                                    layer), else refuses it (false and why; the player told too):
//                                    never a key taken from the player. The player may give it
//                                    another key (the Input Config's section for the mod). The same
//                                    id again changes it; at most kUiMaxHotkeys
//   nox.hotkeyName(id) -> key, pad   the key and pad button it has now (nil: none), for a UI to
//                                    show
//   ui.hotkey(id, down)              its key or button went down (true) or up (false)
//
// Whatever the UI API, a client from this build on also has (a UI tests for it: `if nox.padSpot then`;
// a client before it hasn't the function, so a UI needs no newer API for it, and nothing goes on the
// wire):
//   nox.padSpot(x, y, w, h [, start])  (inside draw) a place in the window being drawn that a click
//                                    picks (a button, a cell, a row...), for the game controller:
//                                    the client's pad steps a highlight between a window's spots,
//                                    the pointer on the one highlighted (nox.mouse, the hover and the
//                                    tooltips see it there), and its buttons click there (ui.click,
//                                    left and right), drag from one spot to another (ui.drag), send
//                                    the window's escape (ui.key) and turn the wheel (ui.wheel).
//                                    start: the highlight starts on it when the window takes the pad
//                                    (else on the spot nearest the window's top left). At most
//                                    kUiMaxPadSpots a window a frame; outside draw: nothing.
//   ui.padStep(window, way, x, y)    (a hook) asked before each of the pad's steps on a window
//                                    ("left", "right", "up" or "down"; x, y the highlight's middle
//                                    in the window's units): a UI whose window shows a part of
//                                    something (a panned canvas, a scrolled list) may move it there
//                                    so what's next that way comes into view, and give back how far
//                                    its content moved (dx, dy in its units; true: moved, by
//                                    nothing to follow): the highlight moves with it and the step
//                                    is taken among the spots drawn after. nil: the step as usual.
//   UiWindow::opened and atStart     (for that highlight: which windows are new since it last looked,
//                                    and which the UI opened as it started)
//
// Whatever the UI (or none), a client at client level 17 that named ModeUi also runs the script
// mode's client-side effects (ui_proto.hpp's kFxEmitter...; fx_sim.hpp): fx().
//
// The program calls frame() once a frame and draws windows(); a click in one goes to click().
// Without a server (the map editor's UI preview), runLocal starts a UI from its source, useAssets
// hands it a mod's assets, receive() feeds it messages as a server would, setSender takes what it
// sends.
#pragma once

#include "noxcore/modes/mode.hpp"
#include "noxcore/modes/script/fx_sim.hpp"
#include "noxcore/modes/script/luau_vm.hpp"
#include "noxcore/modes/script/mod_assets.hpp"
#include "noxcore/modes/script/ui_proto.hpp"
#include "noxcore/modes/script/weather.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nox::client {
class HeadlessClient;
}

namespace nox::things {
struct ThingDb;
}

namespace nox::strings {
class StringTable;
}

namespace nox::modes::script {

struct UiColor {
    std::uint8_t r = 255, g = 255, b = 255, a = 255;
};

/// (API 3) The most labels a UI keeps, a label's text, a tooltip's lines and a line's text (bytes),
/// and how long a label waits for an object the client hasn't been sent yet.
inline constexpr std::size_t kUiMaxLabels = 128;
inline constexpr std::size_t kUiMaxLabelText = 64;
inline constexpr std::size_t kUiMaxTooltipLines = 16;
inline constexpr std::size_t kUiMaxTooltipText = 128;
inline constexpr std::uint64_t kUiLabelWaitMs = 3000;
/// (API 4) The most hit areas a window keeps a frame (nox.hitArea; more: let go).
inline constexpr std::size_t kUiMaxHitAreas = 32;
/// (Client level 8: ui_proto.hpp's kText) The most coloured lines that wait untaken (more: let go).
inline constexpr std::size_t kUiMaxTextLines = 64;
/// (Client level 10: ui_proto.hpp's kToBars) The most quiet bar fills that wait untaken (more: let go).
inline constexpr std::size_t kUiMaxToBars = 256;

/// (Client level 5: ui_proto.hpp's kDrawScale) The most draw scales a client keeps (more: let go,
/// those things drawn as their types), how long one waits for a thing the client hasn't been sent
/// yet, how long one stays after its thing has left (its burst may come after it: a missile
/// bursts as it goes), and how near its thing's last place a burst must be to take its scale.
inline constexpr std::size_t kUiMaxDrawScales = 256;
inline constexpr std::uint64_t kUiDrawScaleWaitMs = 3000;
inline constexpr std::uint64_t kUiBurstGraceMs = 1000;
inline constexpr float kUiBurstReach = 96;

struct UiDraw {
    enum class Kind : std::uint8_t {
        Box,
        Outline,
        Text,
        Image, ///< (API 2) assets()->list[index], at (x, y), w x h
        Thing, ///< (API 2) thing type `index` (its THNG index + 1: a net type id), centred on (x, y)
        Line,  ///< (API 3) from (x, y) to (w, h) (w, h: its end), `width` wide
        /// (API 4) a spell's icon (`index` its spell id) or a warrior ability's (`index` the
        /// ability's id with client::kAbilityTag), its top left at (x, y), w x h (0: its own size)
        SpellIcon,
        /// (API 6) one of the game's pictures: video.bag's image `index` (index >= 0), else
        /// thing.bin's named image `text` (its still, or its animation's first frame); its top
        /// left at (x, y) (moved by its own offset, scaled with it), w x h (0: its own size)
        GameImage,
        /// (API 6) the window's later draws kept inside (x, y, w, h) of it; w < 0: the whole window
        Clip,
    };
    Kind kind = Kind::Box;
    float x = 0, y = 0, w = 0, h = 0; ///< (Text: its top left; Thing, API 6: the box it's fitted to, 0: none)
    UiColor color;
    std::string text;
    int index = -1;    ///< (Image, Thing, SpellIcon; GameImage: a video.bag index, -1 by `text`)
    float width = 1;   ///< (Line) 1-8 UI units
    float size = 1;    ///< (Text, API 5) times the UI's text size, 1-4
};

/// (API 3) A line of a tooltip (nox.tooltip).
struct UiTooltipLine {
    std::string text;
    UiColor color;
};

/// (API 3) Where a tooltip of w x h goes for the mouse at (mouseX, mouseY), all in the UI's 640 x
/// 480 units: below and right of the pointer, flipped to its other side where it would run off,
/// and always whole on the screen (a tooltip bigger than it: its top left at the screen's). The
/// screen: the 640 x 480 and `marginX`, `marginY` past it on each side (the view's margins).
std::pair<float, float> placeTooltip(float mouseX, float mouseY, float w, float h, float marginX = 0, float marginY = 0);

/// (API 3) A label over an object in the world (nox.label).
struct UiLabel {
    enum class Show : std::uint8_t {
        Always,
        Alt,  ///< while the player holds Alt
        Near, ///< while our player is within `near` world units of it
    };
    std::uint16_t object = 0; ///< its net code
    std::string text;         ///< (at most kUiMaxLabelText bytes, whole letters)
    UiColor color;
    Show show = Show::Always;
    float near = 150;  ///< (Near) world units
    float offset = 4;  ///< game pixels above the object's top
    bool keep = false; ///< (API 4) kept while its object is away (back with the same type: drawn again)
    bool click = false; ///< (API 5) a left click on its box is the UI's (ui.labelClick), never the game's
    // (The client's: whether its object has been in the client's world, its type then, and when
    // it was set.)
    bool seen = false;
    std::uint16_t typeId = 0;
    std::uint64_t setMs = 0;
};

/// (API 3) A drag's phase (ui.drag).
enum class UiDrag : std::uint8_t { Start, Move, End };

/// A box in a window's units (API 4's hit areas).
struct UiRect {
    float x = 0, y = 0, w = 0, h = 0;
};

/// A place in a window a click picks, for the game controller (nox.padSpot; any UI API): its box in
/// the window's units, and whether the pad's highlight starts on it.
struct UiPadSpot {
    UiRect box;
    bool start = false;
};
/// The most pad spots a window keeps a frame (more: let go).
inline constexpr std::size_t kUiMaxPadSpots = 256;

/// (Client level 8) A leaping thing's height now (ui_proto.hpp's kLeap: nox.leap).
struct UiLift {
    std::uint16_t object = 0; ///< its net code
    float lift = 0;           ///< world units above the ground
    float share = 0;          ///< how much of the leap is gone (0-1)
};
/// The most leaps a client keeps at once (more: let go).
inline constexpr std::size_t kUiMaxLeaps = 64;

/// The bars' id of a game icon by its name (nox.spellIcon's, an ability's icon): a spell's
/// ("SPELL_FIREBALL"), or a warrior's ability's ("ABILITY_WARCRY", tagged as a multiclass book
/// keeps them: Hud::icon draws either); none for any other name.
std::optional<std::uint32_t> gameIconId(std::string_view name);

/// (API 6) The longest image name nox.gameImage, gameImageSize and gameImageIndex look up (longer:
/// none).
inline constexpr std::size_t kGameImageMaxName = 64;
/// (API 6) One of the game's pictures in the program's art: its size and its own draw offset (a
/// GameImage draw at its size puts its top left at the point given plus this), in the UI's units.
struct UiGameImageSize {
    int w = 0, h = 0;
    int offsetX = 0, offsetY = 0;
};

/// (Client level 8) A spinning thing now (ui_proto.hpp's kSpin: nox.setSpin): how many eighths of
/// a turn it has gone round since it began (negative: the other way).
struct UiSpin {
    std::uint16_t object = 0;
    int eighths = 0;
};
inline constexpr std::size_t kUiMaxSpins = 64;

/// (Client level 9) A thing in a script's animation now (ui_proto.hpp's kAnim: nox.playAnim): its
/// state of `kind`'s table, how much of it is gone (or the frame held), and the weapon layer lent it.
struct UiAnim {
    std::uint16_t object = 0;
    uimsg::AnimKind kind = uimsg::AnimKind::Player;
    std::uint8_t state = 0;
    std::uint8_t weapon = uimsg::kNoWeaponLayer; ///< a weapon class bit's index; kNoWeaponLayer: none
    std::uint8_t hold = uimsg::kNoHold;          ///< the frame held: its index, kHoldLast its last; kNoHold: none
    float share = 0; ///< 0-1
};
inline constexpr std::size_t kUiMaxAnims = 64;

/// (API 7) A global hotkey a UI asked for (nox.hotkey), and what the program gave it.
struct UiHotkey {
    std::string id;    ///< (a-z, 0-9, _; at most 32 bytes)
    std::string title; ///< (at most 64 bytes)
    std::string key;   ///< the key asked for (nox.cfg's name; "": none)
    std::string pad;   ///< the pad button asked for ("North", "LT + North"; "": none)
    std::string boundKey; ///< the key it has now ("": none)
    std::string boundPad; ///< the pad button it has now ("": none)
    std::string refused;  ///< why what it asked for wasn't given ("": given, or nothing asked)
};
inline constexpr std::size_t kUiMaxHotkeys = 16;
/// What the program gives a hotkey (ScriptUiClient::setHotkeyBinder).
struct UiHotkeyBinding {
    std::string key, pad, refused;
};

/// (Client level 8) A mod ability on our strip (ui_proto.hpp's kAbilityBar: nox.grantAbility).
struct UiAbility {
    uimsg::AbilitySlot slot;
    std::uint16_t left = 0; ///< cooldown frames left now (counted down from what the server sent)
};
/// (Client level 18) Where the mode puts a mod ability on our bars (kAbilitySet's place: set 0-4,
/// slot 0-4 or uimsg::kNoBarPlace for the set's first empty), for an ability new to us.
struct UiBarPlace {
    std::string id;
    std::uint8_t set = 0;
    std::uint8_t slot = uimsg::kNoBarPlace;
};

/// (Client level 5) A thing's draw scale the server told (ui_proto.hpp's kDrawScale).
struct UiDrawScale {
    std::uint16_t object = 0; ///< its net code
    std::uint16_t type = 0;   ///< its type as the server sent it (another type at the code: not it)
    float scale = 1;          ///< 0.5-3
    // (The client's: whether its thing has been in the client's world, where it was last, when
    // the scale came and when its thing left.)
    bool seen = false;
    bool gone = false;
    bool missile = true; ///< its type a missile's (only those lend their scale to a burst)
    /// Its type's spark burst's size (its COLLIDE argument in the client's thing.bin, as MSG 0x93
    /// carries it; 0: none): only a spark burst of that size takes its scale.
    int burstSize = 0;
    float x = 0, y = 0;
    std::uint64_t setMs = 0;
    std::uint64_t goneMs = 0;
};

/// Where an object of the client's world is, and its type (ScriptUiClient::setObjectAt).
struct UiObjectAt {
    std::uint16_t type = 0;
    float x = 0, y = 0;
};

/// A sound a UI asked for this frame (API 2): the program plays it and lets it go (takeSounds).
struct UiSound {
    bool game = false;    ///< the game's own sound `name`; else the mod's, assets()->list[index]
    int index = -1;
    std::string name;
    int volume = 100;     ///< 0-100
};

/// What nox.player() gives (API 2).
struct UiPlayer {
    std::string name;
    std::uint8_t playerClass = 0; ///< 0 warrior, 1 wizard, 2 conjurer
    int level = 0;
    int health = 0, maxHealth = 0;
    int mana = 0, maxMana = 0;
};

struct UiWindow {
    std::string id;
    std::string title;
    int x = 0, y = 0, w = 0, h = 0; ///< its inside, in the game's 640 x 480 units
    std::vector<UiDraw> draws;      ///< this frame's, in its own coordinates
    // (API 3's; an API 1 or 2 UI's windows keep these defaults.)
    bool frame = true;         ///< framed and labelled as the server's (false: bare, any y)
    bool clickThrough = false; ///< clicks, the wheel and the mouse over it are the game's
    bool hud = false;          ///< hidden while the game hides its HUD; under the framed windows
    /// (API 3: NoxWindowSpec's anchor) Which edge it keeps its distance to on each axis: -1 the
    /// left or top, 0 none (centred with the 640 x 480, as before), 1 the right or bottom; and its
    /// place as nox.window gave it. x, y are that place moved by the view's margins (whole units).
    std::int8_t anchorX = 0, anchorY = 0;
    int specX = 0, specY = 0;
    /// (API 4) This frame's hit areas (nox.hitArea, in its own units): a frameless window with any
    /// takes the mouse only inside them (windowTakes).
    std::vector<UiRect> hitAreas;
    /// (API 6) Kept to the whole view (the margins' too) rather than the 640 x 480, at the size
    /// asked (specW x specH) where it fits; and `cover`: the game's HUD pieces not drawn while open.
    bool toView = false;
    int specW = 0, specH = 0;
    bool cover = false;
    /// This frame's pad spots (nox.padSpot, in its own units; any UI API).
    std::vector<UiPadSpot> padSpots;
    /// Its number among the windows the running UI opened (1 up, each new id one more; nox.window
    /// again on an open one keeps it), and whether it was opened as the UI started (its script's
    /// first run and ui.start): what the pad's highlight takes as a window newly opened.
    std::uint32_t opened = 0;
    bool atStart = false;
};

/// Whether `w` takes the mouse at (x, y) (the 640 x 480 units): inside its rectangle, and for a
/// frameless window with hit areas (API 4) inside one of them. (Its click-through and HUD state
/// aside: the callers ask those.)
bool windowTakes(const UiWindow& w, float x, float y);

class ScriptUiClient final : public ClientMode {
public:
    /// The UI client of `client` (its MSG_NOXCPP_MODEUI handler set); `client` must outlive it.
    explicit ScriptUiClient(client::HeadlessClient& client, LuauVm::Limits limits = defaultLimits());
    /// One with no server (a preview): runLocal starts its UI; what it sends goes to setSender's.
    explicit ScriptUiClient(LuauVm::Limits limits = defaultLimits());
    ~ScriptUiClient() override;
    ScriptUiClient(const ScriptUiClient&) = delete;
    ScriptUiClient& operator=(const ScriptUiClient&) = delete;

    /// A client's UI VM: 16 MB, and a frame's calls kept short.
    static LuauVm::Limits defaultLimits();

    /// How wide the program draws `text` (in the 640 x 480 units); unset: 6 a letter.
    void setTextWidth(std::function<int(std::string_view)> measure);
    /// (Client level 14) The table the server's text overlay goes over (ui_proto.hpp's kTextSet and
    /// kTextClear: nox.setText; StringTable::setOverlay, from the thread that runs the client): the
    /// program's nox.csf, whose lookups then find the mode's texts first. Null: kept nowhere. A
    /// table let go (another, or null) has its overlay cleared; the program sets null before its
    /// table or this game goes.
    void setStrings(strings::StringTable* table);
    /// Once a frame: the draw scales looked after (drawScales; a UI running or not), then (API 4)
    /// ui.tick, what the server sent handed to the UI, and each window drawn (windows()).
    void frame(std::uint64_t nowMs);
    const std::vector<UiWindow>& windows() const noexcept;
    /// A click at (x, y) inside window `id`: whether the UI took it. `button` 1 left, 2 right: an
    /// API 1 UI is told of left clicks alone (and never of the button).
    bool click(std::string_view windowId, float x, float y, int button = 1);
    /// (API 2) A key (one of the names script_ui.hpp lists; any other: false) while the mouse is
    /// over window `id`: whether the UI took it.
    bool key(std::string_view windowId, std::string_view keyName);
    /// (API 2) Where the mouse is, in the 640 x 480 units (none: off the game); nox.mouse's.
    void setMouse(std::optional<std::pair<float, float>> at);
    /// (API 2) What nox.player gives; unset: our player's from the client (none without one).
    void setPlayer(std::optional<UiPlayer> player);
    /// (API 2) The thing types nox.thing names (unset: the client's).
    void setThings(const things::ThingDb* things);
    /// (API 6) The video.bag index of thing.bin's named image `name` in the program's art: its
    /// still (frame 0 alone) or its animation's frame `frame` (none: no such image or frame, or
    /// not in the program's video.bag), for nox.gameImage, gameImageSize and gameImageIndex.
    /// Unset: by the thing types' images alone (an image they name by name: none).
    void setGameImageIndex(std::function<std::optional<std::int32_t>(std::string_view name, int frame)> index);
    /// (API 6) The size and own draw offset of video.bag's image `index` in the program's art
    /// (none: it hasn't it), for nox.gameImage and nox.gameImageSize. Unset: an index is never
    /// there, a name is when the thing types' images list it, its size unknown (nox.gameImageSize nil).
    void setGameImageSize(std::function<std::optional<UiGameImageSize>(std::int32_t index)> size);
    /// (API 6) Whether a window opened with cover = true is open: the game's HUD pieces not drawn
    /// nor taking the mouse. False with no UI running.
    bool coversHud() const noexcept;
    /// (API 2) The sounds the UI asked for since the last call.
    std::vector<UiSound> takeSounds();

    /// (API 7) The program's answer to a hotkey asked for (or asked again: rebindHotkeys): the key
    /// and pad button it gets, or why not. Unset: what it asks for, given.
    void setHotkeyBinder(std::function<UiHotkeyBinding(const UiHotkey&)> binder);
    /// (API 7) The running UI's hotkeys, in the order asked (none with no UI of API 7 running).
    const std::vector<UiHotkey>& hotkeys() const noexcept;
    /// (API 7) Each hotkey given again by the binder (the player changed a key).
    void rebindHotkeys();
    /// (API 7) Hotkey `id`'s key or button went down (or up): told to ui.hotkey; false: no such
    /// hotkey, or no hook.
    bool hotkey(std::string_view id, bool down);
    /// The mode's id as the server sent it (its UI's; "": none yet).
    const std::string& modeId() const noexcept;
    /// (Client level 17) The script mode's client-side effects (kFxEmitter...: nox.particles,
    /// nox.light), stepped in frame() whatever the UI (followed things by setObjectAt's lookup, else
    /// the client's world); a map's load on the client clears none (the server does).
    const FxSim& fx() const noexcept;
    FxSim& fx() noexcept;

    /// (API 3) A drag of `button`, pressed in window `id`, at (x, y) in its units: whether the UI
    /// took it (no ui.drag: false).
    bool drag(std::string_view windowId, UiDrag phase, float x, float y, int button);
    /// (API 3) `button` let go over window `id`: whether the UI took it.
    bool mouseUp(std::string_view windowId, float x, float y, int button);
    /// (API 3) The wheel over window `id` (steps > 0 up): whether the UI took it.
    bool wheel(std::string_view windowId, float x, float y, int steps);
    /// (Any API) The pad about to step `way` ("left", "right", "up", "down") from (x, y) in window
    /// `id`'s units: told to ui.padStep. How far the window's content moved (its units; true from
    /// the hook: none), nullopt: nothing moved (or no hook), the step as usual.
    std::optional<std::pair<float, float>> padStep(std::string_view windowId, std::string_view way, float x, float y);
    /// (API 5) A left click on the label over `object` (one set with click = true): told to
    /// ui.labelClick. The click is the UI's whatever the hook does.
    void labelClick(std::uint16_t object);
    /// The window the mouse at (x, y) (the 640 x 480 units) is over, the topmost as drawn (the
    /// others, then the hud ones): none over a clickThrough window or a hud one while the HUD is
    /// hidden.
    const UiWindow* windowAt(float x, float y) const;
    /// (API 3) Whether the game shows its HUD (false: hud windows aren't drawn, nor told of the
    /// mouse); true until told.
    void setHudShown(bool shown);
    bool hudShown() const noexcept;
    /// (API 5) nox.overMap's: whether the full map leaves the UI's HUD pieces and labels up (the
    /// program's not to count it in setHudShown). False with no UI running.
    bool overMap() const noexcept;
    /// (API 5) The item the game would name under the mouse now (its net code, 0: none) and where
    /// ("inventory", "weapon", "ground"): the next frame() asks the UI's itemTip hook about it.
    void setItemHover(std::uint16_t item, std::string_view where);
    /// (API 5) Whether the UI has an itemTip hook it hasn't been asked about `item` with yet (the
    /// game's name for it best held back a frame, till it has).
    bool itemTipPending(std::uint16_t item) const noexcept;
    /// (API 5) The tooltip the itemTip hook gave for `item` in the last frame (null: none, so the
    /// game's own name stays).
    const std::vector<UiTooltipLine>* itemTip(std::uint16_t item) const noexcept;
    /// How far the view reaches past the 640 x 480 on each side, in its units (the program's fit:
    /// 0, 0 until told, as in a 4:3 view); anchored windows (UiWindow::anchorX/Y) moved by them.
    void setViewMargins(float x, float y);
    /// (API 5) nox.hudReserve's box, in the 640 x 480's units moved by its anchor (as a window's, by
    /// the view's margins): the game's top-left icons (the enchantments' row) start below it. None:
    /// no box, or no UI running.
    std::optional<UiRect> hudReserve() const;
    /// (Client level 7) The server's ground decals (ui_proto.hpp's kDecal: nox.decal), each a mod
    /// asset (assets()'s index) drawn flat on the floor under the things; their spin and pulse the
    /// program's to run. At most uimsg::kMaxDecals.
    const std::vector<uimsg::Decal>& decals() const noexcept;
    /// (Client level 8) The server's coloured lines (ui_proto.hpp's kText: nox.textToAll and
    /// nox.tell with a colour) since the last take, in order, for the program to show as the
    /// server's plain lines are; at most kUiMaxTextLines wait (more: let go).
    std::vector<uimsg::TextLine> takeTextLines();
    /// (Client level 10) The spells and abilities the server asked put on our bars quietly
    /// (ui_proto.hpp's kToBars: nox.putOnBars) since the last take, in order; at most kUiMaxToBars
    /// wait (more: let go). Whatever the UI's state (a mode with no UI sends them too).
    std::vector<uimsg::ToBars> takeToBars();
    /// (Client level 15) The server's latest line about our character (ui_proto.hpp's
    /// kCharacterNote: nox.characterNote) since the last take, as sent (untrusted: the program
    /// cleans it); none when none came. Only the latest is kept. Whatever the UI's state.
    std::optional<std::string> takeCharacterNote();
    /// (Client level 8) The things in a leap now (ui_proto.hpp's kLeap), each its height at the
    /// last frame()'s time: 4 h t (1 - t) from the message's arrival. A leap over is let go in
    /// frame(); a new one for the same thing replaces it.
    std::vector<UiLift> lifts() const;
    /// (Client level 8) The things spinning now (kSpin), at the last frame()'s time; one past its
    /// frames is let go in frame(), a new one for the same thing replaces it, 0 frames stops it.
    std::vector<UiSpin> spins() const;
    /// (Client level 9) The things in an animation now (kAnim), at the last frame()'s time; one
    /// past its frames is let go in frame(), a new one for the same thing replaces it, 0 frames
    /// stops it.
    std::vector<UiAnim> anims() const;
    /// (Client level 8) Our mod abilities on the strip (the server's last kAbilityBar; from a server
    /// of client level 18, the slots 0-3 of its kAbilitySet's), by slot, each cooldown counted down
    /// at 30 frames a second from the last frame()'s time since its slot came.
    std::vector<UiAbility> abilities() const;
    /// (Client level 18) Every mod ability of ours (the strip's and the rest, up to
    /// uimsg::kMaxGranted), by slot, as the server sent them (their `left` as sent: abilityLeft
    /// counts it down). Valid till the next receive(); made again only when they change
    /// (abilitiesVersion).
    std::span<const uimsg::AbilitySlot> modAbilities() const;
    /// The cooldown frames left now of our ability in `slot` (0: ready, or none there).
    std::uint16_t abilityLeft(std::uint8_t slot) const;
    /// A number that changes whenever our mod abilities do (a slot set or gone).
    std::uint32_t abilitiesVersion() const noexcept;
    /// (Client level 18) Where the server asked our new mod abilities put on the bars since the
    /// last take, in order (at most uimsg::kMaxGranted wait).
    std::vector<UiBarPlace> takeBarPlaces();
    /// (Client level 18) Whether the server said our character is the mod's own (kModCharacter:
    /// nox.modCharacter), so the mod abilities' places on the bars are kept between games.
    bool modCharacter() const noexcept;
    /// (Client level 18) The id of the mode whose abilities they are (kModCharacter's; "": not told
    /// yet, or a server below 18): what their kept places are kept by.
    std::string_view abilitiesMod() const noexcept;
    /// (Client level 8) A use of the ability in `slot` sent to the server (kUseAbility): a press,
    /// or a held one's release, at the cursor's world point (x, y).
    void useAbility(std::uint8_t slot, bool release, std::uint16_t x, std::uint16_t y);
    /// A use of our ability `id` (the book's or the quickbar's): kUseAbilityId to a server of
    /// client level 18, else kUseAbility by its strip slot. False: we have no ability of that id.
    bool useAbilityId(std::string_view id, bool release, std::uint16_t x, std::uint16_t y);
    /// (API 3) This frame's tooltip (empty: none).
    const std::vector<UiTooltipLine>& tooltip() const noexcept;
    /// (API 3) The labels, in the order set.
    const std::vector<UiLabel>& labels() const noexcept;
    /// (API 3) What a label asks of the client's world: the type id of the object with net code
    /// `object` there (none: not there). Unset: the client's own world; without a client (a
    /// preview) labels stay as they're set.
    void setObjectLookup(std::function<std::optional<std::uint16_t>(std::uint16_t object)> lookup);

    /// (Client level 5) The draw scales the server told (ui_proto.hpp's kDrawScale), kept whether
    /// or not a UI runs, looked after in frame(): one goes when its thing has been gone
    /// kUiBurstGraceMs, when it never came within kUiDrawScaleWaitMs, when another type holds its
    /// code, when a map loads, or when the server tells 1.
    const std::vector<UiDrawScale>& drawScales() const noexcept;
    /// (Client level 5) The scale of a burst at (x, y) (world units): that of the scaled missile
    /// nearest it within kUiBurstReach of where it last was, in the client's world or gone within
    /// kUiBurstGraceMs. A spark burst (MSG 0x93) gives its `size`: only a missile whose type's
    /// burst is that size matches, and the match uses it up (a fireball bursts once). A lesser
    /// explosion (0x86, no size: a magic missile's, which also bursts off walls and flies on)
    /// matches any and uses none up. None: none there.
    std::optional<float> burstScaleAt(float x, float y, std::optional<int> size = std::nullopt);
    /// What the draw scales (and, without setObjectLookup, the labels) ask of the client's world:
    /// the object with net code `object`, its type and place. Unset: the client's own world;
    /// without a client either (a preview) they stay as they're told.
    void setObjectAt(std::function<std::optional<UiObjectAt>(std::uint16_t object)> lookup);

    /// Whether a UI is running, the mode's name (its windows' label), and why the last one stopped.
    bool running() const noexcept;
    const std::string& modeName() const noexcept;
    const std::string& error() const noexcept;
    /// The running UI's API (1 to kUiApi; 0: none running).
    int api() const noexcept;
    /// How many UIs have started (each start one more): a UI running now that isn't the one that
    /// ran before (a stop and a start between two looks) has another number.
    std::uint32_t runs() const noexcept;
    /// The mod's assets as they came (or useAssets gave them); null: none.
    const std::shared_ptr<const ModAssets>& assets() const noexcept;
    /// The weather the server last told (ui_proto.hpp's kWeather: nox.weather), for the program
    /// to draw: kind, strength, wind and fade, and a serial that moves with each one told. Kept
    /// whether or not a UI runs; none again once a map loads, till the server tells it again.
    const ::nox::modes::script::weather::Told& weather();

    // ---- without a server (the map editor's UI preview)
    /// `assets` the UI's from now (in place of any a server sent).
    void useAssets(std::shared_ptr<const ModAssets> assets);
    /// A UI started from `source` as one sent by a server would be (a running one stopped):
    /// false, with error(), when it fails.
    bool runLocal(std::string modeId, std::string modeName, int uiApi, std::string source);
    /// A MSG_NOXCPP_MODEUI message as from a server (data, views, a drop...).
    void receive(std::span<const std::uint8_t> message);
    /// Where the UI's own messages go (kReady, kSend, kAnswer, kFailed) in place of the client.
    void setSender(std::function<void(std::vector<std::uint8_t>)> send);

    struct Impl; ///< (script_ui.cpp's)

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace nox::modes::script

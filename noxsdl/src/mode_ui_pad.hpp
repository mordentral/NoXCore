// (noxcpp) The game controller on a script mode UI's windows in noxcore.exe (script_mode_ui.cpp's
// side; pad/pad_mod_windows.cpp is the App's), with no SDL in it so the tests drive it.
//
// A UI marks what a click picks in its windows as it draws them (nox.padSpot, any UI API); the pad
// snaps between those spots, as it does on the inventory:
//  - the D-pad and the left stick step to the nearest spot that way in the window the pad is on
//    (pad_panel_nav.hpp's pick), the pointer (nox.mouse, so hover and tooltips) at its middle; the
//    UI asked first (ui.padStep) may move what the window shows (a panned canvas) so what's next
//    that way comes into view: the highlight moves with it, the step taken on the next frame among
//    the spots drawn then;
//  - A a left click there (click, then mouseUp), X a right click, Y a drag's start there and Y
//    again its end where the highlight is then (its moves told as it steps), B the window's Escape
//    (ui.key; not taken: the pad back to play), LB / RB the window before or after among those
//    with spots, the right stick the wheel;
//  - a window the UI opens after its start, neither a HUD piece nor click-through, takes the pad
//    once it has spots (the newest of those waiting); when the window the pad is on closes, the
//    pad goes to another with spots (the one it last left, else the newest), back to play with
//    none; B its Escape doesn't take and the player's Mod Windows button (toggle) put it back to
//    play whatever is open.
#pragma once

#include "pad/pad_panel_nav.hpp"

#include "noxcore/modes/script/script_ui.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace noxsdl::modeui {

/// What a pad button does on a mod's window (by its place: South A, West X, North Y, East B, the
/// bumpers). None: not the windows' (the D-pad's directions are steps, the caller's).
enum class PadPress : std::uint8_t { None, Accept, Right, Move, Back, PreviousWindow, NextWindow };
PadPress padPressOf(pad::PadButton b);

/// A spot gathered this frame: its window (UiWindow::opened), its box in the 640 x 480 units and in
/// the window's own.
struct PadSpotAt {
    std::uint32_t window = 0;
    pad::NavBox box;
    pad::NavBox local;
    bool start = false;
};

class PadWindows {
public:
    /// Once a frame after the UI's frame: the windows opened since (`padInUse`: a new one that may
    /// take the pad is noted), the closed ones forgotten, and (`padInUse`) the spots kept.
    void gather(const nox::modes::script::ScriptUiClient& ui, bool padInUse);
    /// Once a frame the pad drives the game: whether the pad is on a window (the player stands, the
    /// buttons are the windows'). `free`: nothing of the game's has the pad (its panels, a shop's
    /// windows, a menu); else a claim is kept for later and false.
    bool frame(nox::modes::script::ScriptUiClient& ui, bool free);
    /// A step `dir` from the spot selected (a drag under way: its move there), the UI asked first
    /// (ui.padStep: its content moved, the step waits for the next frame's spots). Whether it moved.
    bool step(nox::modes::script::ScriptUiClient& ui, pad::NavDir dir);
    /// `p` on the spot selected. Whether the pad is still on the windows (false: back to play).
    bool press(nox::modes::script::ScriptUiClient& ui, PadPress p);
    /// The wheel at the spot selected (steps > 0 up).
    void wheel(nox::modes::script::ScriptUiClient& ui, int steps);
    /// The player's Mod Windows button: off the windows if on them (false), else onto the one left
    /// most recently, else the newest framed one with spots, else any with spots (true; none: false).
    bool toggle(nox::modes::script::ScriptUiClient& ui);
    /// Back to play (a drag under way ended where it is).
    void leave(nox::modes::script::ScriptUiClient& ui);
    /// Everything forgotten (a new game, another UI).
    void reset();

    /// Whether the pad is on a window (as the last frame() left it).
    bool on() const noexcept { return window_ != 0; }
    /// The window it's on (UiWindow::opened; 0 none) and the selected spot's box (640 x 480 units).
    std::uint32_t window() const noexcept { return window_; }
    std::optional<pad::NavBox> selected() const;
    bool dragging() const noexcept { return drag_.has_value(); }
    const std::vector<PadSpotAt>& spots() const noexcept { return spots_; }

private:
    struct Drag {
        std::uint32_t window = 0;
        std::string id;
        float fromX = 0, fromY = 0; ///< (its own units)
        float atX = 0, atY = 0;
    };
    /// The window opened as `opened` (none: closed).
    static const nox::modes::script::UiWindow* windowOf(const nox::modes::script::ScriptUiClient& ui, std::uint32_t opened);
    bool hasSpots(std::uint32_t window) const;
    /// The window to go to: the one left most recently that has spots, else the newest framed one
    /// with spots, else any with spots (0: none).
    std::uint32_t fallback(const nox::modes::script::ScriptUiClient& ui) const;
    /// The step's pick among the window's spots (no UI asked).
    bool pick(nox::modes::script::ScriptUiClient& ui, pad::NavDir dir);
    /// The selection on `window`: its spot remembered, else the one marked start, else the one
    /// nearest its top left.
    void enter(std::uint32_t window);
    /// The selection kept on its spot (the same box), else the nearest of the window's.
    void settle();
    /// The spot selected, in its window's units and the 640 x 480 (the UI's mouse put there first).
    struct Target {
        std::string id;
        float x = 0, y = 0;
    };
    std::optional<Target> target(nox::modes::script::ScriptUiClient& ui) const;
    /// The drag's end: `here` at the spot selected (then mouseUp, as the mouse's release), else
    /// where it started.
    void endDrag(nox::modes::script::ScriptUiClient& ui, bool here);
    void remember();

    std::uint32_t runs_ = 0;
    std::uint32_t seen_ = 0;           ///< the newest window noted
    std::vector<std::uint32_t> wants_; ///< windows opened since that may take the pad
    std::vector<PadSpotAt> spots_;     ///< this frame's, every window's
    std::uint32_t window_ = 0;         ///< the window the pad is on
    std::optional<PadSpotAt> at_;      ///< the spot selected
    /// Each window's last spot (its units), the one left most recently last.
    std::vector<std::pair<std::uint32_t, pad::NavBox>> memory_;
    std::optional<Drag> drag_;
    bool lost_ = false;                ///< the window the pad was on closed (gather): to another
    std::optional<pad::NavDir> pending_; ///< a step waiting for the spots after ui.padStep's move
    bool pendingDrawn_ = false;        ///< (they're gathered)
    std::vector<pad::NavBox> boxes_;     ///< (scratch: a step's)
    std::vector<std::size_t> picks_;     ///< (scratch: a step's, boxes_' spots)
    std::vector<std::uint32_t> order_;   ///< (scratch: LB / RB's windows)
};

} // namespace noxsdl::modeui

// (noxcpp) What the game controller's snap cursor on the game's panels keeps from frame to frame
// (App::padPanels). The functions that use it are pad_panels.hpp's.
#pragma once

#include "pad/pad_panel_nav.hpp"

#include <cstdint>
#include <iterator>
#include <optional>
#include <vector>

namespace noxsdl {
class ModeUi;
}

namespace noxsdl::pad {

/// The panel a spot is on.
enum class Panel : std::uint8_t { Inventory, Book, Bars, Traps, Summon, MapVote, Mode };

/// A spot of the snap cursor: its panel, its kind there and index (the panel's own numbers: the
/// inventory's and the book's PadSpotKind, a bar slot's set and slot...), its box this frame.
struct Spot {
    Panel panel = Panel::Inventory;
    std::uint8_t kind = 0;
    int index = 0;
    NavBox box;
    bool escapes = false; ///< (a mode's window) Escape puts it away: B sends one

    bool sameAs(const Spot& o) const { return panel == o.panel && kind == o.kind && index == o.index; }
};

/// The group a spot is in, for the right stick's jump out of it (navJump): a panel's spots of one
/// kind together (the inventory's tray, its secondary box, its special column with the journal's
/// page, its page buttons; the book's entries with its icon, its arrows, its tabs), a bar set, the
/// trap tray, the cage's creatures or its list, a window's cards.
inline int spotGroup(const Spot& s)
{
    const int panel = static_cast<int>(s.panel) * 16;
    switch (s.panel) {
    case Panel::Inventory: {
        static constexpr int kInventory[] = {0, 1, 2, 2, 3, 3}; // Cell, Secondary, Special, Journal, the two buttons
        return panel + (s.kind < std::size(kInventory) ? kInventory[s.kind] : 4);
    }
    case Panel::Book: {
        static constexpr int kBook[] = {0, 0, 1, 1, 2, 2}; // Entry, Icon, Back, Forward, the two tabs
        return panel + (s.kind < std::size(kBook) ? kBook[s.kind] : 3);
    }
    case Panel::Bars:
        return panel + s.index / 5; // (a set's five)
    default:
        return panel + s.kind;
    }
}

struct PanelState {
    /// The snap cursor has the pad this frame (a panel or a window to pick on is up, the pad is in
    /// use, nothing over the game); `still`: it has the left stick too and the player stands (the
    /// inventory, the book, a shop's or a trade's screens).
    bool active = false;
    bool still = false;
    /// The shop's, the dialog's or the trade's windows have the pad's directions (their buttons,
    /// the stock's and the offers' cells: the window system's navigation), not the snap cursor.
    bool inWindows = false;
    std::vector<Spot> spots; ///< this frame's
    std::optional<Spot> at;  ///< the one selected
    NavRepeat repeat;
    std::optional<NavDir> stick; ///< the left stick's way held
    NavRepeat jumpRepeat;        ///< the right stick's jumps out of a group, held
    std::optional<NavDir> right; ///< the right stick's way held
    /// Y's move under way: an inventory item on the cursor (the inventory's drag), or a bar's
    /// spell (App::barDrag).
    enum class Holding : std::uint8_t { None, Item, Bar };
    Holding holding = Holding::None;

    void clear()
    {
        active = false;
        still = false;
        spots.clear();
        repeat.clear();
        stick.reset();
        jumpRepeat.clear();
        right.reset();
    }
};

/// (noxcpp) The game controller on a script mode UI's windows (pad/pad_mod_windows.hpp; where it
/// is on them is the UI's own, mode_ui_pad.hpp).
struct ModWindowsState {
    bool active = false;       ///< the pad is on a mod's window this frame (the player stands)
    ModeUi* owner = nullptr;   ///< (the UI whose window it is)
    NavRepeat repeat;          ///< a held direction's (the D-pad's, the left stick's)
    std::optional<NavDir> stick;
    bool stickCentred = false; ///< (the left stick let go since the pad came: a walk's lean steps nothing)
    NavRepeat wheelRepeat;     ///< the right stick held up or down: the wheel's
    std::optional<NavDir> right;

    void clear()
    {
        active = false;
        owner = nullptr;
        repeat.clear();
        stick.reset();
        stickCentred = false;
        wheelRepeat.clear();
        right.reset();
    }
};

} // namespace noxsdl::pad

// (noxcpp) The game controller on a script mode UI's windows (pad_mod_windows.cpp): the App's side
// of mode_ui_pad.hpp. The spots are the ones the mod marked as it drew (nox.padSpot).
//
//   steps      the D-pad and the left stick, held: the nearest spot that way in the window, with
//              the panels' repeat; the pointer (so hover and tooltips) at its middle; a highlight.
//   A, X       a left click there, a right click.
//   Y          a drag's start there; Y (or A) again its end where the highlight is then; B puts it
//              back where it started.
//   B          the window's Escape (the mod's to take: its window closed or not); not taken, the
//              pad back to play.
//   LB, RB     the window before or after among those with spots.
//   right stick up or down: the wheel (a list's scroll, a map's zoom).
// Which window has the pad: one the UI opens after it started, not a HUD piece nor click-through,
// takes it once it has spots (the newest of those waiting); the player's Mod Windows button (LT +
// RB by default) goes onto the windows (the one last left, else the newest with spots) and off
// them. Back to play when that window closes, at B not taken, or by Mod Windows. The game's
// panels (the inventory, the book, the cage's list, the map vote, a mode's own cards), a shop's,
// dialog's or trade's windows, a menu, chat or a spell waiting for its target come first: the
// claim is kept and comes back after them. While the pad is on a window the player stands; the
// modifier's layer (a mod's hotkeys there too), View, Start, the triggers and the sticks' clicks
// stay the game's.
#pragma once

#include "app.hpp"

namespace noxsdl {

/// Each frame the pad drives the game (padSteer): whether the pad is on a mod's window (the player
/// stands). `free`: nothing of the game's has the pad now (padModWindowsFree); else a claim is
/// only kept.
bool padModWindowsFrame(App& app, bool free);
/// Whether nothing of the game's has the pad now (no menu, chat, panel, shop's windows, spell
/// waiting for its target...).
bool padModWindowsFree(const App& app);
/// The pad not in use any more (or gone): off the windows.
void padModWindowsIdle(App& app);
/// A pad button's press (padEventFirst, after the panels'): whether the windows took it.
bool padModWindowsPress(App& app, const pad::PadEdge& edge);
/// The Mod Windows action (its button's press): onto the mod's windows, or off them.
void padModWindowsToggle(App& app);
/// The highlight round the spot selected (drawPadOverlay's).
void drawPadModWindows(App& app);

} // namespace noxsdl

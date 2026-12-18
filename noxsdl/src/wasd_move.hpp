// (noxcpp) WASD Movement: an option (off by default) that moves the player with W A S D, as the 3D
// view's keys and the controller's left stick do, instead of only toward the cursor. No SDL here.
//
//   where kept   noxcore.cfg's "WasdMovement = 1" (no line: off), never nox.cfg: the original game
//                reads that file too. Switched in Options' Input Config (its first row).
//   the keys     by their place on the keyboard (the game's key codes are positional), so another
//                layout (AZERTY's Z Q S D) has the same four. While it's on, the controls those four
//                had are laid over the player's bindings (overlay), never written to nox.cfg: Cast
//                Spell 1-5 and the map's zoom out / in have keys of their own for it (Keys: 1-5, -
//                and = unless the player gives them others in Input Config while it's on; kept in
//                noxcore.cfg, "WasdInvokeSlot1 = 1", a line only for one changed), and no other
//                control has W A S D or any of those keys meanwhile. Turned off, the player's own
//                bindings are in use again as they were.
//   a move       the game moves a player only the way it faces, and walks to a cursor point near
//                it, so the held keys' way (one of 8 on the screen, W up) is faced, MoveForward
//                held, and the cursor point sent a run's distance out along it (decide).
//   aiming       while Action is held, or for a spell's chant after a cast or trap from a key
//                (aimMs), the keys don't move us: we face the mouse and the cursor point is the
//                mouse's, so attacks and aimed spells go where it is (no strafing in this game).
//                Right-button moving (MoveForward's binding) goes before the keys.
#pragma once

#include "noxcore/config/nox_config.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace noxsdl::wasdmove {

/// Offered in Input Config, and its noxcore.cfg setting heeded? Not for now (hidden 2026-12-18): the
/// game turns a player to the way it moves, so running on the keys turns us from the mouse. To look at
/// again once the player characters have models with animations of their own (VD-88).
inline constexpr bool kOffered = false;

/// noxcore.cfg's setting: 1 on; 0 or no line, off (the default).
inline constexpr std::string_view kSetting = "WasdMovement";

/// The move keys' codes (nox.cfg's W, A, S, D: their places on a US keyboard).
inline constexpr std::uint32_t kKeyW = 0x11, kKeyA = 0x1E, kKeyS = 0x1F, kKeyD = 0x20;
inline constexpr std::array<std::uint32_t, 4> kMoveKeys{kKeyW, kKeyA, kKeyS, kKeyD};

/// The controls laid over while it's on (Keys' order).
inline constexpr std::size_t kLaidCount = 7;
inline constexpr std::array<std::string_view, kLaidCount> kLaidControls{"InvokeSlot1", "InvokeSlot2", "InvokeSlot3", "InvokeSlot4",
                                                                        "InvokeSlot5", "MapZoomOut",  "MapZoomIn"};
/// Their keys while it's on: up to two each (Input Config's two cells), none for an empty cell.
using KeyPair = std::array<std::optional<std::uint32_t>, 2>;
using Keys = std::array<KeyPair, kLaidCount>;
/// The default: InvokeSlot1-5 on 1-5 (as in the 3D view), MapZoomOut on -, MapZoomIn on =.
Keys defaultKeys();
/// A control's place in kLaidControls; none: not laid over.
std::optional<std::size_t> laidIndex(std::string_view control);
/// noxcore.cfg's setting for a laid control's keys ("Wasd" + its name).
std::string settingName(std::size_t laid);
/// A noxcore.cfg line read into `keys`: false when `name` isn't one of theirs. The value is up to
/// two key names (nox.cfg's) with a space between, or None; one naming no key leaves them as
/// they were.
bool readSetting(std::string_view name, std::string_view value, Keys& keys);
/// noxcore.cfg's lines for them: one for each control whose keys aren't the default's.
std::string settingLines(const Keys& keys);

/// A key it takes while on: W A S D and the laid controls' keys.
bool claims(std::uint32_t code, const Keys& keys);
/// Whether a key is one of the four move keys.
bool moveKey(std::uint32_t code);
/// The bindings in use while it's on, from the player's: the laid controls on `keys` alone (their
/// own bindings left out), W A S D bound to no control (the client's own move), those first; then
/// the player's others, less any with a key it takes.
std::vector<nox::config::Binding> overlay(const std::vector<nox::config::Binding>& player, const Keys& keys);

/// Input Config's cells while it's on and off (input_config_window.hpp).
/// The key a control's cell shows: off, its own (`own`, nox.cfg's); on, a laid control's (`laid`
/// its place in Keys) its key in `keys`, and another's own unless the overlay has that key (then
/// none: kept, not in use).
std::optional<std::uint32_t> shownKey(bool on, const KeyPair& own, std::optional<std::size_t> laid, int column, const Keys& keys);
/// A cell given `code` (a key, button or wheel step): false, refused, for a move key while it's on.
/// On, a laid control's cell is its key in `keys` (taken from the other laid controls'; the own
/// keys, nox.cfg's, untouched). Else the row's own (`target`, one of `own`), taken from every own
/// cell (`own`: every row's), and while it's on from `keys` too, so it's in use at once.
bool assignCell(bool on, std::uint32_t code, const std::vector<KeyPair*>& own, KeyPair& target, std::optional<std::size_t> laid,
                int column, Keys& keys);

/// The held keys' way on the screen: x -1 left, 1 right; y -1 up, 1 down (opposite keys cancel).
struct Way {
    int x = 0;
    int y = 0;
    bool none() const { return x == 0 && y == 0; }
    bool operator==(const Way&) const = default;
};
Way way(bool up, bool left, bool down, bool right);
/// A way as a Nox facing (256 a turn: 0 east, 64 south, clockwise on the screen).
std::uint8_t facing(Way w);
/// How far out the cursor point goes while the keys move us: past the 100 under which the game
/// walks (as the 3D view's).
inline constexpr float kRunReach = 160;
/// The cursor point a run's distance from (x, y) along `w`.
std::pair<float, float> runPoint(float x, float y, Way w);

/// The aim after a cast or trap from a key: its chant (a spell's phonemes, a tenth of a second
/// each, as the controller holds its aim), at least half a second.
inline constexpr std::uint64_t kAimMs = 500;
std::uint64_t aimMs(std::size_t phonemes);

/// Berserker Charge (1) and the harpoon (3) go the way the server has us facing when they arrive:
/// from a run on the keys they wait for the server to show us facing the mouse (kHoldMs at most).
bool aimedAbility(std::uint8_t ability);
inline constexpr std::uint64_t kHoldMs = 300;
/// `facing` (256 a turn, 0 east) as the server's updates show it: the drawable's AnimDir (0 NW, 1 N,
/// 2 NE, 3 W, 5 E, 6 SW, 7 S, 8 SE).
std::uint8_t shownDirection(std::uint8_t facing);

/// What the frame has for it to go by.
struct Frame {
    bool on = false;          ///< the option
    bool mouseMode = false;   ///< the mouse plays (not the pad's mode, nor the 3D view, which has its own keys)
    bool keysFree = false;    ///< nothing has the keys (no chat line, console or in-game menu)
    bool moveForward = false; ///< MoveForward's binding held (the right button): it goes first
    bool action = false;      ///< Action's binding held: aiming
    std::uint64_t nowMs = 0;
    std::uint64_t aimUntilMs = 0; ///< after a cast from a key: aiming till then
    Way keys;                     ///< the move keys held
};
/// The facing the keys run us at this frame; none: the frame goes as it would without the option
/// (the mouse's: facing the cursor, the right button's move), so the cursor point is the mouse's.
std::optional<std::uint8_t> decide(const Frame& f);

} // namespace noxsdl::wasdmove

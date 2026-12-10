// MSG_PLAYER_INPUT (0x3F) entries: the client's control events.
//
// After `u8 size`, the message holds `size` bytes of entries. Each entry is the control code as
// a u32 (the server reads only the low byte) followed by its payload, whose size comes from the
// exe's control table at ctrlevent_code_infos ({name, hasData, size} per code; read by
// SrvNet_DecodePlayerInputEntries). The server appends the decoded batch to the
// player's 128-entry control buffer, dropping it whole if it would overflow.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace nox::net {

/// The 1.2b control codes as the stock client sends them and the server's switch takes them
/// (Cli_ProcessControlEvents, Plr_UpdateState). The exe's table (ctrlevent_code_infos: names,
/// whether data follows, its size) has no gamma pair, so from 14 on its names are two codes below
/// these (its "CastSpell1" is 0x1D, which the client sends as CastQueuedSpell). Both ends still
/// size an entry's data by the table at the code sent: see controlPayloadSize.
enum class ControlCode : std::uint8_t {
    Null = 0,
    Orientation = 1,
    MoveForward = 2,
    MoveBackward = 3,
    MoveLeft = 4,
    MoveRight = 5,
    Action = 6,
    Jump = 7,
    Chat = 8,
    TeamChat = 9,
    ReadSpellbook = 10,
    ToggleConsole = 11,
    IncreaseWindowSize = 12,
    DecreaseWindowSize = 13,
    IncreaseGamma = 14,
    DecreaseGamma = 15,
    Quit = 16,
    QuitMenu = 17,
    ReadMap = 18,
    Inventory = 19,
    SpellGestureUp = 0x14,
    SpellGestureDown = 0x15,
    SpellGestureLeft = 0x16,
    SpellGestureRight = 0x17,
    SpellGestureUpperRight = 0x18,
    SpellGestureUpperLeft = 0x19,
    SpellGestureLowerRight = 0x1A,
    SpellGestureLowerLeft = 0x1B,
    SpellPatternEnd = 0x1C,
    CastQueuedSpell = 0x1D,
    CastMostRecentSpell = 0x1E,
    CastSpell1 = 0x1F,
    CastSpell2 = 0x20,
    CastSpell3 = 0x21,
    CastSpell4 = 0x22,
    CastSpell5 = 0x23,
    MapZoomIn = 0x24,
    MapZoomOut = 0x25,
    NextWeapon = 0x26,
    QuickHealthPotion = 0x27,
    QuickManaPotion = 0x28,
    QuickCurePoisonPotion = 0x29,
    NextSpellSet = 0x2A,
    PreviousSpellSet = 0x2B,
    SelectSpellSet = 0x2C,
    BuildTrap = 0x2D,
    ServerOptions = 0x2E,
    Taunt = 0x2F,
    Laugh = 0x30,
    Point = 0x31,
    InvertSpellTarget = 0x32,
    ToggleRank = 0x33,
    ToggleNetstat = 0x34,
    ToggleGUI = 0x35,
    AutoSave = 0x36,
    AutoLoad = 0x37,
    ScreenShot = 0x38,
};

/// Codes with a name (0-0x38).
inline constexpr std::uint8_t kControlCodeCount = 57;
/// Codes on the wire: the exe's table's 55 entries (0-0x36). The stock client keeps AutoLoad
/// and ScreenShot (0x37, 0x38) to itself, as every one of its own actions (only 1-7, the hand's
/// 0x14-0x1E and Taunt / Laugh / Point 0x2F-0x31 go out); the table has no size for them.
inline constexpr std::uint8_t kWireControlCodeCount = 55;

/// The code's name (the stock client's meaning), or "" for codes past 0x38.
std::string_view controlName(ControlCode code) noexcept;

/// Payload bytes after the 4-byte code, the exe's table's at the code's value: 1 for Orientation,
/// the moves and 0x1A (SpellGestureLowerRight); 4 for 0x1B (SpellGestureLowerLeft) and 0x1C
/// (SpellPatternEnd); 0 otherwise, the queued casts (0x1D, 0x1E) too: their target never
/// arrives (an original bug, OB-059).
std::size_t controlPayloadSize(ControlCode code) noexcept;

struct ControlEntry {
    ControlCode code = ControlCode::Null;
    std::uint32_t data = 0; ///< the payload, zero-extended (orientation, spell id, ...)

    bool operator==(const ControlEntry&) const = default;
};

/// The entry bytes (the part after `u8 size`). Throws FormatError for codes past the wire's or if
/// they don't fit in the u8 size.
std::vector<std::uint8_t> encodeControls(std::span<const ControlEntry> entries);

/// Parses the entry bytes. Throws FormatError for unknown codes or a truncated entry.
std::vector<ControlEntry> decodeControls(std::span<const std::uint8_t> entries);
/// The same into `out` (emptied first: the caller's, kept to save its allocations).
void decodeControls(std::span<const std::uint8_t> entries, std::vector<ControlEntry>& out);

} // namespace nox::net

// (noxcpp, client level 18) Where a script mode's abilities sit on a character's spell bars
// (client::kModAbilityTag slots), kept between games for the mod's own characters alone: a
// character whose file lies in a mod's own folder (mods\<id>\saves\..., a campaign mod's slots and
// its co-op characters), or one whose server said it's the mod's own (nox.modCharacter). Any other
// character's mod slots last the game; the mode puts them on its bars again each game
// (nox.grantAbility's set and slot).
//
// Never in the .plr: GAME.EXE's Gui section holds the game's spells and abilities by name, which a
// stock loader reads, so a mod slot is written there as the game's invalid name (SpellBars::toGui).
// They're kept in a small text file beside the character's file ("Jack.plr" -> "Jack.modbars"),
// one block per mod:
//
//     NoXCoreModBars 1
//     mod <mod id>
//     slot <set 1-5> <slot 1-5> <ability id> TAB <title> TAB <icon>
//
// (the id, title and icon 1-64, 0-64 and 0-64 bytes of UTF-8, cleaned as read and written: no
// control characters or tabs). At most kMaxMods mods and kMaxSlots slots each; a file over
// kMaxFileBytes, or another first line, is read as none. Unknown lines are passed over.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nox::client::modbars {

inline constexpr std::size_t kMaxMods = 32;
inline constexpr std::size_t kMaxSlots = 25;
inline constexpr std::size_t kMaxText = 64;
inline constexpr std::size_t kMaxFileBytes = 64 * 1024;

/// A mod ability's place on the bars, with what it looked like when it was kept (drawn till the
/// mode grants it again).
struct Placed {
    std::uint8_t set = 0;  ///< 0-4
    std::uint8_t slot = 0; ///< 0-4
    std::string id, title, icon;
    bool operator==(const Placed&) const = default;
};

struct ModBlock {
    std::string mod;
    std::vector<Placed> slots;
    bool operator==(const ModBlock&) const = default;
};

/// The file beside `character` that holds its mod slots ("<stem>.modbars").
std::filesystem::path sidecarOf(const std::filesystem::path& character);

/// Whether `character` lies inside `folder` (a mod's saves folder: its campaign's slots and co-op
/// characters are the mod's own). Compared as written, letters' case aside; nothing on disk is
/// asked.
bool inFolder(const std::filesystem::path& character, const std::filesystem::path& folder);

/// The file's text read (see above); none at all: no blocks.
std::vector<ModBlock> decode(std::string_view text);
/// The blocks as the file's text (cleaned, bounded as decode reads them).
std::string encode(const std::vector<ModBlock>& blocks);

/// `mod`'s slots kept beside `character` (none: no file, or none for that mod).
std::vector<Placed> read(const std::filesystem::path& character, std::string_view mod);
/// `mod`'s slots kept beside `character` in place of what it had (the other mods' as they were;
/// no slots: its block gone, and the file with it when none is left). Written whole, by way of a
/// file beside it. False: it couldn't be.
bool write(const std::filesystem::path& character, std::string_view mod, const std::vector<Placed>& slots);

} // namespace nox::client::modbars

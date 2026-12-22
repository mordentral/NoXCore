// (noxcpp) Rotating copies of the player's saves, kept beside each kind of save, for the menus'
// "Restore backup...":
//
//   a character   <its folder>\Backups\Characters\<its name>\<when>.plr
//                 every character file the character store writes in a characters' folder (one
//                 named Save, or a campaign mod's characters\): network and quest characters, a
//                 co-op guest's "(Co-op).plr". Before the file is written over, the file as it
//                 was is copied there (a few KB: on the writer's own thread).
//   a saved game  <its Save folder>\Backups\Games\<slot>\<when>\
//                 a solo, co-op or mod campaign's slot (AUTOSAVE, SAVE0001-0013): before WORKING
//                 is copied over it, the slot's folder as it was is moved there (a rename, never a
//                 copy, unless the rename fails). WORKING itself never.
//
// <when> is the local time the copy was made ("2026-12-03_14-25-01"). A save written again within
// kMinGap of its newest copy takes none (autosaves on every map don't push the older copies out);
// the newest kKeepCharacters / kKeepGames are kept, older ones deleted. Restoring a copy first
// copies the file or folder there now (whatever the gap), then puts the chosen copy in its place.
// A character or a slot deleted from the menus is kept the same way first (whatever the gap): its
// copies stay, listed by the restore though the save itself is gone.
// A mod's saves\ is never read as the mod's (modes/mode.hpp), so its Backups folder isn't either.
#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace nox::player::save_backups {

/// Copies kept per character file (each a few KB).
inline constexpr int kKeepCharacters = 10;
/// Copies kept per saved game slot (each its maps: up to a few MB).
inline constexpr int kKeepGames = 5;
/// No new copy of a save while its newest is younger than this.
inline constexpr std::chrono::minutes kMinGap{5};

/// The backups' folder's name (in a characters' folder, or a Save folder).
inline constexpr const char* kFolder = "Backups";

/// Whether `plr` is a character file the backups keep: a .plr in a folder named Save or characters.
bool isCharacterFile(const std::filesystem::path& plr);
/// Where `plr`'s copies go.
std::filesystem::path characterFolder(const std::filesystem::path& plr);
/// Where a saved game slot's copies go (`slot`: <root>\Save\<slot name>).
std::filesystem::path gameFolder(const std::filesystem::path& slot);

/// The character store, before it writes `plr` whole: a copy of the file as it is, when it's a
/// character file there and its newest copy is kMinGap old or more. Never throws; a copy that
/// can't be made is let go (the write goes on).
void beforeCharacterWrite(const std::filesystem::path& plr);
/// The saves' copy, before it empties `slot` to copy WORKING into it: the slot moved to its
/// copies' folder when it holds a game (its Player.plr) and its newest copy is kMinGap old or
/// more. Never throws.
void beforeGameReplace(const std::filesystem::path& slot);

/// The menus, before they delete the character file `plr`: a copy of it kept now, whatever the gap.
/// False: none could be made (the delete goes on, as the game's does). Never throws.
bool beforeCharacterDelete(const std::filesystem::path& plr);
/// The menus, before they delete the saved game `slot`: the slot moved to its copies now (copied
/// when it can't be moved), whatever the gap; nothing for a slot without a game. False: none could
/// be kept. Never throws.
bool beforeGameDelete(const std::filesystem::path& slot);

/// The characters of the characters' folder `folder` that have copies but no file any more (deleted):
/// each one's .plr as it was (restoreCharacter puts a copy back there), the most recently copied
/// first.
std::vector<std::filesystem::path> goneCharacters(const std::filesystem::path& folder);
/// Whether a saved game slot the load list shows (AUTOSAVE, SAVE0001-SAVE0013) under `saveFolder`
/// (a Save folder) has copies.
bool anyGameCopies(const std::filesystem::path& saveFolder);

/// A copy, as the restore lists it.
struct Copy {
    std::filesystem::path path; ///< the .plr, or the slot's folder
    std::string when;           ///< its name's time: "2026-12-03_14-25-01"
};
/// The copies in `folder` (characterFolder's or gameFolder's), the newest first.
std::vector<Copy> list(const std::filesystem::path& folder);
/// The .plr of a copy to read its File Info from: the copy itself, or a slot's Player.plr.
std::filesystem::path plrOf(const Copy& copy);
/// `when` as a SYSTEMTIME's fields (solo_saves::localTime's); all 0 when it isn't such a name.
std::array<std::uint16_t, 8> timeOf(const std::string& when);

/// `copy` (one of characterFolder(plr)'s) put in `plr`'s place, the file there now copied first.
/// False: nothing changed (the copy unreadable, or the write failed).
bool restoreCharacter(const std::filesystem::path& plr, const Copy& copy);
/// `copy` (one of gameFolder(slot)'s) put in `slot`'s place, the slot there now kept first. False:
/// the slot as it was.
bool restoreGame(const std::filesystem::path& slot, const Copy& copy);

/// (Tests) The clock the copies are named and spaced by: seconds since 1970; 0 the real one.
void setClockForTests(std::int64_t secondsSince1970);

} // namespace nox::player::save_backups

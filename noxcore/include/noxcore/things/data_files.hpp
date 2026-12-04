// A mod's own game data (mods\<id>\data\): what its games read in place of the install's
// thing.bin, modifier.bin, gamedata.bin, monster.bin and soundset.bin, on the server and in each
// NoX Core client of the game (server/mode_data.hpp, MSG_NOXCPP_GAMEDATA: net/game_data_proto.hpp).
// Every other game reads the install's as always.
//
// Two forms of each file, at most one of them a file:
//   - **An override** (the primary form, small): <name>.patch, plain text holding only the records
//     and fields the mod adds or changes, in the content packs' patch formats (the Content Editor
//     writes them): thing.patch (content/thing_patch.hpp: a type's attribute lines by its name,
//     NEW <Name> LIKE <Type> for a new type), modifier.patch, gamedata.patch, monster.patch,
//     soundset.patch (content/text_table.hpp: the table's own format, each record by its name,
//     only its changed fields; "-KEY" removes a key's lines; '#' comments; monster.patch's
//     `NEW <Name> [LIKE <Record>]` a creature's record of its own, for a new type). The game's reader
//     reads the install's file, the override applied over it (mergeDataFile): field-level, so a
//     record names only what changes. Every line must apply: a record or line it can't (a type
//     that isn't there, a bad value, a broken structure) refuses it. New types go after every type
//     the install's thing.bin has, in the patch's order: their numbers are the same wherever the
//     same install's file is read, and the merged table's check (mergedCheck) proves it.
//   - **A whole file** (an option): <name>.bin, the game's file as it keeps it (encrypted), read in
//     place of the install's.
//
// What's checked of one, wherever it comes from (a mod's folder, a server): its size (not empty, at
// most its cap; a whole file in whole cipher blocks), then its reader (a whole thing.bin's strict
// reader; a text table must give a record; an override must parse without a problem). The install's
// content packs (content_pack.hpp) never apply to a mod's game: its tables are the install's raw
// files with the mod's overrides, or the mod's files, the same on the host and every client.
//
// (noxcpp, client level 18) Beside them a mod may ship its own pictures and texts, read by every
// NoX Core client of its games (never a stock one, which can't show them: such a game lets none in):
//   - video.bag + video.idx: the game's own picture archive format (video/video_bag.hpp; the
//     writer video::writeNewVideoBag makes one from PNG frames), both or neither.
//     Its images are numbered after the game's: from kModImageBase, in the index's order
//     (modImageNumber), the same on every side; thing.patch names them `mod:<name>` (MENUICON,
//     PRETTYIMAGE, and a new type's DRAW: content/thing_patch.hpp). They never go into the
//     install's video.bag, the HD pack doesn't cover them.
//   - strings.patch: texts for the mod's things (a new type's PRETTYNAME and DESCRIPTION keys), the
//     content packs' csf patch format (content/csf_document.hpp), applied over each client's own
//     string table for the game alone (its language's text where the patch gives one).
//
// (noxcpp, client level 19) And its own sounds and per-language texts:
//   - sounds\: WAV files, put in one file when the mod is read (things/mod_sounds.hpp: the "sound
//     bank", DataFile::Sounds), named by their paths ("mod:creatures/roar" in soundset.patch,
//     thing.patch's sound lines and the scripts' nox.sound / nox.soundAt), each heard as its
//     sounds\sounds.txt says (range, volume, the monsters' hearing; the game's defaults without one).
//     The server plays them to its clients in NoX Core's own message (net/game_data_proto.hpp's kSound).
//   - strings.<language>.patch (strings.ru.patch, strings.ko.patch...): strings.patch's texts in
//     that language. Each client is sent the one of its own language (the language its query
//     named: the language code, else the part before its '-') as DataFile::StringsLanguage, its
//     labels over strings.patch's (a label it lacks keeps strings.patch's text, as NoX Core's own
//     texts fall back to English); none of its language: strings.patch alone.
#pragma once

#include "noxcore/things/game_data.hpp"
#include "noxcore/things/mod_sounds.hpp"
#include "noxcore/things/modifier.hpp"
#include "noxcore/things/monster_db.hpp"
#include "noxcore/things/sound_sets.hpp"
#include "noxcore/things/thing_db.hpp"
#include "noxcore/video/video_bag.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nox::things {

/// The files, by the number the wire carries: the five whole files, then their five overrides.
enum class DataFile : std::uint8_t {
    Things = 0,    ///< thing.bin: types, images, names, spells (server and client)
    Modifiers = 1, ///< modifier.bin: weapons, armour, materials, enchantments (server and client)
    GameData = 2,  ///< gamedata.bin: the game's numbers (server and client)
    Monsters = 3,  ///< monster.bin: the creatures' numbers (the server's alone)
    SoundSets = 4, ///< soundset.bin: the creatures' sounds (the server's alone)
    ThingsPatch = 5,    ///< thing.patch
    ModifiersPatch = 6, ///< modifier.patch
    GameDataPatch = 7,  ///< gamedata.patch
    MonstersPatch = 8,  ///< monster.patch
    SoundSetsPatch = 9, ///< soundset.patch
    VideoIdx = 10,      ///< (client level 18) video.idx: the mod's pictures' index
    VideoBag = 11,      ///< (client level 18) video.bag: the mod's pictures
    StringsPatch = 12,  ///< (client level 18) strings.patch: texts for the mod's things
    Sounds = 13,        ///< (client level 19) the mod's sounds\ folder as one file (mod_sounds.hpp)
    StringsLanguage = 14, ///< (client level 19) the client's language's strings.<language>.patch
};
inline constexpr std::size_t kDataFileCount = 15;
/// The kinds a client below lobby::kModArtLevel reads (Things ... SoundSetsPatch).
inline constexpr std::size_t kGameDataFileCount = 10;
/// Whether it's one of the mod's pictures, texts or sounds (client level 18 and up:
/// lobby::kModArtLevel).
inline constexpr bool isModArtFile(DataFile file) noexcept
{
    return static_cast<std::size_t>(file) >= kGameDataFileCount;
}
/// Whether it's the mod's sounds or a per-language text (client level 19: lobby::kModSoundLevel).
inline constexpr bool isModSoundsOrLanguageFile(DataFile file) noexcept
{
    return file == DataFile::Sounds || file == DataFile::StringsLanguage;
}
/// (Client level 19) The most per-language texts a mod may have.
inline constexpr std::size_t kMaxStringsLanguages = 32;
/// (Client level 18) The first number of a mod's own pictures (its video.idx's first image), past
/// any the game's video.bag or the HD pack can have.
inline constexpr std::int32_t kModImageBase = 0x100000;
/// The most pictures a mod's video.idx may hold.
inline constexpr std::size_t kMaxModImages = 0x10000;
/// The game's files themselves (Things ... SoundSets).
inline constexpr std::size_t kDataTableCount = 5;

/// Its file's name ("thing.bin", "thing.patch"; the sounds' "sounds.bank", a per-language text's
/// "strings.lang.patch": the names they're kept by in a client's cache).
std::string_view dataFileName(DataFile file) noexcept;
/// The file a name is (any case: "Thing.BIN"); none: not one of them (nor the sounds' or a
/// per-language text's, which no file in data\ is named: stringsPatchLanguage).
std::optional<DataFile> dataFileNamed(std::string_view name) noexcept;
/// (Client level 19) The language a strings.<language>.patch's name gives ("Strings.RU.patch":
/// "ru"; 1-15 bytes of a-z, 0-9 and '-', starting with a letter); none: not one.
std::optional<std::string> stringsPatchLanguage(std::string_view name);
/// Whether it's an override (a .patch).
bool isDataPatch(DataFile file) noexcept;
/// The game's file it stands for or changes (thing.patch: Things).
DataFile dataTableOf(DataFile file) noexcept;
/// The most bytes it may have (thing.bin 8 MB; the text tables and every override 1 MB).
std::size_t dataFileMaxBytes(DataFile file) noexcept;
/// The most a set of them may have together (a level 16 or 17 client's sets: kGameDataFilesBytes),
/// the sounds aside (their own cap: kMaxModSoundBankBytes).
inline constexpr std::size_t kMaxDataFilesBytes = 80u << 20;
inline constexpr std::size_t kGameDataFilesBytes = 12u << 20;
/// Whether a client reads it (thing, modifier and gamedata, whole or override); the server reads all.
bool clientReadsDataFile(DataFile file) noexcept;

/// One file of a set, as it is on disk (a whole file encrypted, an override plain text), with its
/// CRC-32 (io::crc32) and SHA-256 (`digest`: what a copy a client already has must match, a
/// CRC-32 being easy to make collide); an override's `merged`, when known, is the check of the
/// table it gives over the install's file (mergedCheck): a client compares its own merge with the
/// host's.
struct DataFileBytes {
    DataFile kind = DataFile::Things;
    std::vector<std::uint8_t> bytes;
    std::uint32_t crc = 0;
    std::uint32_t merged = 0;
    std::array<std::uint8_t, 32> digest{};
};

/// "" when `bytes` (as on disk) can stand for `file`, else why not ("not whole cipher blocks", the
/// reader's error, "no records", an override's first problem). An override is only read here; what
/// it changes is checked when it's applied (mergeDataFile). Never throws.
std::string checkDataFile(DataFile file, std::span<const std::uint8_t> bytes);

/// The tables a set of files gives; one left out where the set has neither form of it (the
/// install's is read for that one, as for any game).
struct DataTables {
    std::optional<ThingDb> things;
    std::optional<ModifierDb> modifiers;
    std::optional<GameData> gameData;
    std::optional<MonsterDb> monsters; ///< (read for a solo game's numbers or a network game's: `solo`)
    std::optional<SoundSets> soundSets;
    /// Each override's merged check (mergedCheck), by its table (DataFile Things ... SoundSets);
    /// 0 where it has none.
    std::array<std::uint32_t, kDataTableCount> merged{};
    /// The types a thing.patch added (NEW), each with the install's type it's made like (its LIKE,
    /// or that one's when it names a type added before it), in order: what the game's class tables
    /// and modifier.bin answer them by (setAddedTypeBases).
    std::vector<std::pair<std::string, std::string>> addedBases;
    /// The creatures' records a monster.patch added (`NEW <name> [LIKE <record>]`), by name: each
    /// must be a type of the game's thing table (server::hostTables checks, else the game isn't made).
    std::vector<std::string> addedMonsters;
    /// The creatures' records whose MISSILE_NAME a monster.patch gave or that it added (NEW), by
    /// name: each one's missile must be a type of the game's thing table too (server::hostTables).
    std::vector<std::string> patchedMissiles;
    /// (Client level 18) The mod's own pictures (its video.bag in memory; numbered from
    /// kModImageBase); null: none. Read by a client (`clientOnly`) or a reader that's given the bag;
    /// the server reads the index alone (`images` then holds no bag: its names for thing.patch).
    std::shared_ptr<video::VideoBag> images;
    /// (Client level 18) The mod's strings.patch as read (its text, for the program's string table).
    std::string strings;
    /// (Client level 19) The client's language's strings.<language>.patch as read (its labels over
    /// `strings`'); empty: none.
    std::string languageStrings;
    /// (Client level 19) The mod's sounds' index (its names for soundset.patch and thing.patch:
    /// mod:<name>); null: none. A client decodes them from the set's file.
    std::shared_ptr<const ModSoundBank> sounds;
};
/// The set's tables read (`clientOnly`: the client's three alone). An override is applied over the
/// install's file in `installDir` (its raw file: no content pack). A file whose `merged` isn't 0
/// must give that check (a client's: else its install's file isn't the host's). Throws
/// std::runtime_error "<file>: <why>" for the first that won't read or apply.
DataTables readDataTables(std::span<const DataFileBytes> files, bool solo, const std::filesystem::path& installDir,
                          bool clientOnly = false);
/// (Client level 18) The mod's texts a client puts over its string table for the game (label, text),
/// each label once: (level 19) its language's strings.<language>.patch's first, then strings.patch's
/// for the labels that one lacks (as NoX Core's own texts fall back to English).
std::vector<std::pair<std::string, std::u16string>> modTextsOf(const DataTables& tables);
/// A game that reads `tables`: when they have a thing.bin (whole or patched), its added types are
/// the process's (setAddedTypeBases: a thing.patch's NEW types; none for a whole file, which is
/// read as GAME.EXE reads it, so no content pack's added type answers for a type of it by name);
/// without one, as they were (the install's thing.bin, the content packs' types). Set before the
/// game's tables are used; the program sets the content packs' again once the game is left.
void useAddedTypeBases(const DataTables& tables);

} // namespace nox::things

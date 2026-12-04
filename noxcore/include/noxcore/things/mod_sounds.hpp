// (noxcpp, client level 19) A mod's own sounds: the WAV files under its data\sounds\ folder, put in
// one file (the "sound bank") when the mod is read, and sent with the rest of its game data
// (things/data_files.hpp's DataFile::Sounds, MSG_NOXCPP_GAMEDATA) to every NoX Core client of its
// games, which keeps it in its download cache by CRC as any of them.
//
// Each sound is named by its path under sounds\ without the extension, in lower case, '/' between
// folders ("creatures/roar" for sounds\Creatures\Roar.wav); soundset.patch, a thing.patch's sound
// lines (DIE's, WandUse's, AudioEventCollide's, AUDIOLOOP) and a script's nox.sound / nox.soundAt
// name it "mod:<name>". Sound i of the bank (in name order) is number audio::kModSoundBase + i on
// every side; the server plays it to each client in earshot as the game's sounds are (the same
// range, loudness and pan), by MSG_NOXCPP_GAMEDATA's kSound.
//
// How each is heard (its range, volume and whether the monsters hear it) is the game's defaults for
// a sound with no numbers of its own (600 units, full, never by the monsters), unless the folder's
// sounds.txt (kModSoundSettingsFile) gives it its own, in the mod's text tables' word format:
//
//   # data\sounds\sounds.txt
//   creatures/roar          (a sound by its name; "mod:" before it may be given)
//       RANGE 900           (how far it carries, in world units: 1-9600; 600 when not given)
//       VOLUME 80           (percent of full: 0-100; 100 when not given)
//       MONSTERS ENEMIES    (NONE, the default: never heard; ENEMIES: from an enemy or from no
//                            one, as the game's sounds with a hearing; ALL: from a friend too)
//       MONSTERS_HEAR_AT 50 (how loud it must be where a monster stands, 0-100: 20, 50 or 89, the
//                            game's three; 50 when not given)
//   END
//
// '#' or "//" to a line's end are comments. A key the file doesn't know, a value out of its range,
// a sound the folder hasn't or a sound named twice refuses the mod (with why), as any data file's
// line that won't apply. The numbers go in the bank (every side reads the same ones): the server
// hears by the range and the hearing (the monsters by the game's own hearing rules, as for a sound
// of the game's with those numbers), each client plays at the volume (and a thing's AUDIOLOOP of it
// carries the range).
//
// The bank: "NXSB", u32 version, u32 count, then count {u8 name length, the name, u32 its WAV's
// size, and in version 2: u16 range, u8 volume, u8 hearing (the game's bits: 0 none, 1 an enemy's,
// 0x10 a friend's too, 0x20 heard at 89, 0x40 at 20)}, then the WAVs one after another in that
// order. Version 1 (every sound the defaults) is written when no sound has numbers of its own, so a
// bank without a sounds.txt is as it was. A WAV is RIFF WAVE, PCM 8 or 16 bits or IMA
// ADPCM (the game's own sounds' codec), mono or stereo, 8000-48000 Hz. Everything is bounded
// before anything is decoded: the count, each file, the bank, and what the sounds decode to (from
// their headers alone: PCM and IMA ADPCM decode to a size their headers fix, so no small file can
// decode to a large one).
#pragma once

#include "noxcore/audio/pcm.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nox::things {

/// The most sounds a mod may have.
inline constexpr std::size_t kMaxModSounds = 256;
/// The most bytes one sound's WAV file may have.
inline constexpr std::size_t kMaxModSoundFileBytes = 4u << 20;
/// The most bytes the bank may have (its own cap, beside the rest of the set's).
inline constexpr std::size_t kMaxModSoundBankBytes = 32u << 20;
/// The most bytes one sound may decode to (16-bit samples), and all of them together.
inline constexpr std::size_t kMaxModSoundDecodedBytes = 8u << 20;
inline constexpr std::size_t kMaxModSoundsDecodedBytes = 64u << 20;
/// A sound name's most bytes.
inline constexpr std::size_t kMaxModSoundName = 64;
/// How deep under sounds\ its folders go.
inline constexpr int kMaxModSoundDepth = 4;

/// The sounds' numbers file in a mod's data\sounds\ (any case).
inline constexpr std::string_view kModSoundSettingsFile = "sounds.txt";
/// Its most bytes.
inline constexpr std::size_t kMaxModSoundSettingsBytes = 256u << 10;
/// A sound's range, at most (16 x the game's default).
inline constexpr int kMaxModSoundRange = 9600;
/// The game's default range (a sound of thing.bin's with none: 600 units).
inline constexpr int kModSoundDefaultRange = 600;

/// How one sound is heard: the game's numbers for a sound (server/sound.hpp's SoundInfo).
struct ModSoundSettings {
    int range = kModSoundDefaultRange; ///< units, 1-kMaxModSoundRange
    int volume = 100;                  ///< percent, 0-100
    std::uint8_t hearing = 0;          ///< the game's bits: 0 never; 1 an enemy's; 0x10 a friend's too;
                                       ///< 0x20 heard at 89, 0x40 at 20, else 50
    bool operator==(const ModSoundSettings&) const = default;
};
/// Whether `hearing` is one a sounds.txt can give (0, or 1 with 0x10 and one of 0x20 / 0x40 or neither).
bool validModSoundHearing(std::uint8_t hearing) noexcept;

/// A sounds.txt read: each sound's numbers by its name (lower case, no "mod:").
using ModSoundSettingsTable = std::map<std::string, ModSoundSettings, std::less<>>;
/// sounds.txt's text read (the format above); none: `why` says (with its line).
std::optional<ModSoundSettingsTable> parseModSoundSettings(std::string_view text, std::string& why);

struct ModSoundEntry {
    std::string name;          ///< "creatures/roar"
    std::size_t offset = 0;    ///< its WAV's place in the bank
    std::size_t size = 0;      ///< its WAV's bytes
    std::size_t decoded = 0;   ///< what it decodes to (16-bit samples), from its header
    ModSoundSettings settings; ///< how it's heard (sounds.txt's, else the defaults)
};

/// A bank's index, read and checked (each WAV's header too).
struct ModSoundBank {
    std::vector<ModSoundEntry> sounds; ///< in name order (sound i: audio::kModSoundBase + i)

    /// A sound's place by its name ("creatures/roar", any case; a "mod:" before it is taken off);
    /// -1: none.
    int find(std::string_view name) const;
    /// The number a name ("mod:creatures/roar", any case) plays as: audio::kModSoundBase + its
    /// place; none when it isn't "mod:" and one of these.
    std::optional<std::uint32_t> number(std::string_view modName) const;
};

/// Whether a sound's name is "mod:<something>" (any case).
bool isModSoundName(std::string_view name) noexcept;

/// "" or why `name` can't name a mod's sound (1-kMaxModSoundName bytes of a-z, 0-9, _, -, '.' and
/// '/', no empty part, no "." or ".." part).
std::string checkModSoundName(std::string_view name);

/// "" or why a WAV file can't be one of a mod's sounds; `decoded` gets what it decodes to.
std::string checkModSoundWav(std::span<const std::uint8_t> wav, std::size_t* decoded = nullptr);

/// The bank's index read and checked (the format, the names in order once each, the sizes, each WAV's
/// header, the bounds above); none: `why` says.
std::optional<ModSoundBank> readModSoundBank(std::span<const std::uint8_t> bytes, std::string& why);

/// A bank made of these sounds (name, WAV bytes; any order: put in name order), each checked, with
/// `settings`' numbers (each must name one of them); empty: `why` says.
std::vector<std::uint8_t> writeModSoundBank(std::vector<std::pair<std::string, std::vector<std::uint8_t>>> sounds, std::string& why,
                                            const ModSoundSettingsTable& settings = {});

/// A bank made of the .wav files under `folder` (a mod's data\sounds\), named by their paths, with
/// its sounds.txt's numbers; empty with `why` empty: the folder has no sound (nor a sounds.txt). A
/// link or junction in it, a file over its cap, a bad name, a bad WAV or a sounds.txt that won't
/// read or apply: empty, `why` says.
std::vector<std::uint8_t> buildModSoundBank(const std::filesystem::path& folder, std::string& why);

/// One sound of a bank decoded (its WAV, checked as above). Throws std::runtime_error.
audio::Pcm decodeModSound(std::span<const std::uint8_t> wav);

} // namespace nox::things

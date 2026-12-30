// Finding noxcpp servers in the game list: a query noxsdl's browser sends a server once it has
// answered its MSG_SERVER_DISCOVER ping, which only a noxcpp server answers. (A GAME.EXE host
// started from Westwood Online answers no ping, so it's never sent one: nothing of NoX Core's
// goes to a host that hasn't shown itself, as the 1.2b client sends a listed game nothing before
// its TRY_JOIN.)
//
//   query  00 00 F0 "NXSD" u16 version, u32 token          (browser -> server)
//          [version 2: u32 the client's feature bits]
//          [version 3: then u64 its added object types' hash (content::newThingTypesHash)]
//          [version 4: then u16 its client level (kClientLevel); the hash 0 when none]
//          [version 5: then u64 a host's client key realm, 32 bytes: the client's secret for it
//           (ClientSecret: only to a host whose reply named that realm)]
//          [version 7: then u8 n, n bytes: the client's UI language ("en", "ru", "ko": lower-case
//           letters, kMaxLanguageBytes at most), after version 5's tail (its realm 0 and 32 zeros
//           when it has no secret); version 6 is the reply's alone]
//   reply  00 00 F0 "NXSV" u16 version, u32 token,         (noxcpp server -> browser)
//          u8 max substeps a frame (1-4: 30-120 Hz), u32 feature bits
//          [version 3: then u64 the host's added object types' hash, u8 n, n bytes: the ids
//           of the packs that add them, joined with ", "]
//          [version 4: then u16 the lowest client level it lets in, u16 its own level; the
//           hash and n 0 when it adds no types]
//          [version 5: then u64 its client key realm (a mode's "clientKeys": GameHost::Options::
//           clientKeyRealm); only from a host that has one]
//          [version 6: then u8 n, n bytes: the game mode's name in UTF-8 (GameHost::Options::
//           modeName: a NoX Core mode's or a mod's, as the registry names it), sent up to
//           kModeNameBytes, cut inside it only between characters; only from a host that names one]
//
// A query with no client features is version 1's, byte for byte, and one from a game whose
// content packs add no object types is version 2's at most: version 3's tail is only there when
// they do (and a reply's when the host's do), version 4's only from a client above level 0 (and
// a reply's from a host above level 0 or asking for a level; version 6's only from a host that
// names its mode, the earlier tails then sent with their zeros). A server from before version 2
// reads the token alone (it never looked at the version or past the token), and one from before
// version 3 the features alone, so a newer tail costs nothing there; a client from before a
// version asks without it, and reads a reply up to its feature bits (or its packs, its levels,
// its realm): every reader stops after the last tail it knows, so a client from before version 6
// reads a reply with a mode's name as it read the same host's reply before (its game list shows
// the mode the game flags name). No client level goes with the name: nothing to take or refuse.
//
// A reply too short for its version's tail is no reply (decodeExtendedReply: nullopt); a query
// too short for it names no types or level (extendedQueryTypesHash, extendedQueryClientLevel:
// nullopt), its token still read.
//
// Safe both ways (GAME.EXE's lobby receive): a stock server answers only 0x0C
// (discover) and hands 0x0E-0x14 to the join handshake; anything else must come from a
// connection it already has (matches the slot, address and port) or is dropped, and a
// browser's socket is never one. A stock client never sees a reply: only the query asks for one.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nox::lobby {

inline constexpr std::uint8_t kExtendedOp = 0xF0;
inline constexpr std::uint16_t kExtendedVersion = 1;

namespace ServerFeature {
inline constexpr std::uint32_t HighRate = 1;    ///< characters and spells at 60-120 Hz to noxsdl
inline constexpr std::uint32_t Compression = 2; ///< compact updates to noxsdl
inline constexpr std::uint32_t Bots = 4;        ///< in-server bots
inline constexpr std::uint32_t EditSession = 8; ///< a collaborative map editor session (the browser's pencil)
inline constexpr std::uint32_t CoopCampaign = 16; ///< a co-op campaign (a NoX Core mode's: the browser shows it so)
inline constexpr std::uint32_t NoxCoreOnly = 32;  ///< stock clients are turned away (GameHost::Options::stockRefusal)
/// A mode lets any class pick up any weapon, wand, armour or potion (World::pickupAnyClass: carried,
/// never worn): noxsdl's cursor shows the pickup hand over them, not Caution. A client before it
/// ignores the bit and shows Caution as before; a stock client never asks.
inline constexpr std::uint32_t PickupAnyClass = 64;
/// The host's text convention isn't Latin-1 (strings::wireText: a Russian fan translation's
/// install), so it recodes its stock clients' names and lines for a client of kUnicodeTextLevel
/// (unicodeTextWith). A host without it passes them on as they came, as GAME.EXE does: a client
/// there keeps its own install's convention, as a stock client of that install would.
inline constexpr std::uint32_t RecodesText = 128;
} // namespace ServerFeature

/// What a client says it takes (a version 2 query's): a server sends what needs a feature only to
/// a client that named it.
namespace ClientFeature {
inline constexpr std::uint32_t ModeUi = 1; ///< a script mode's UI (MSG_NOXCPP_MODEUI 0xF8: modes/script)
/// UI API 2 and a mod's assets on MSG_NOXCPP_MODEUI (a client that names it names ModeUi too)
inline constexpr std::uint32_t ModeUi2 = 2;
} // namespace ClientFeature

/// The version whose tail carries the added object types' hash.
inline constexpr std::uint16_t kExtendedTypesVersion = 3;
/// The version whose tail carries the client levels.
inline constexpr std::uint16_t kExtendedLevelVersion = 4;
/// The version whose tail carries a client key realm (the reply) and a client's secret for it (the query).
inline constexpr std::uint16_t kExtendedRealmVersion = 5;
/// The version whose tail carries the game mode's name (the reply only).
inline constexpr std::uint16_t kExtendedModeNameVersion = 6;
/// The most of a mode's name a reply carries (bytes of UTF-8).
inline constexpr std::size_t kModeNameBytes = 64;
/// The version whose tail carries the client's language (the query only).
inline constexpr std::uint16_t kExtendedLanguageVersion = 7;
/// The most of a language's code a query carries ("en", "pt-br").
inline constexpr std::size_t kMaxLanguageBytes = 16;

/// A NoX Core client's secret for one host realm (a mode's "clientKeys"): random, made by the client
/// the first time it meets the realm and kept in its own folder; the host keeps only a key made
/// from it (clientKeyOf), never the secret.
inline constexpr std::size_t kClientSecretBytes = 32;
struct ClientSecret {
    std::uint64_t realm = 0;
    std::array<std::uint8_t, kClientSecretBytes> secret{};
    bool operator==(const ClientSecret&) const = default;
};

/// What this build's client takes, as one number: raised by 1 in each release that adds something
/// a server may send only to a client that takes it (a feature keyed "level N or above", where a
/// ClientFeature bit would one day run out). A level means the release understands all of it
/// (every level at or below its own). The releases before levels count as level 0.
///   1  a script mode's weather (MSG_NOXCPP_MODEUI's kWeather, nox.weather: modes/script's
///      weather.hpp), sent only to a client of level 1 or above that also named ClientFeature::ModeUi
///   2  a script mode's book (MSG_NOXCPP_MODEUI's kBook, configure's bookIsTheMod), sent only to a
///      client of level 2 or above that named ModeUi
///   3  UI API 3 (mode.json's "uiApi": 3: lines, tooltips, world labels, HUD windows, drags, the
///      wheel; modes/script's script_ui.hpp), a UI of it sent only to a client of level 3 or above
///      that named ModeUi and ModeUi2 (ui_proto.hpp's kUiApi3Level)
///   4  the fast map send (kFastMapSendLevel: server/map_send.cpp): MSG_MAP_SEND_PACKET blocks of
///      up to 1018 bytes, several a frame, every frame, to a client of level 4 or above, for its
///      first two requests after each map load (a lower one, a stock one and a later request get
///      the stock stream: 512 bytes a block, one each even frame)
///   5  a script mode's draw scales (MSG_NOXCPP_MODEUI's kDrawScale, nox.setDrawScale: a thing's
///      sprite and its burst drawn larger or smaller), sent only to a client of level 5 or above
///      that named ClientFeature::ModeUi; and UI API 4 (mode.json's "uiApi": 4: nox.spellIcon,
///      nox.hitArea, ui.tick, nox.label's keep), a UI of it sent only to a client of level 5 or
///      above that named ModeUi and ModeUi2 (ui_proto.hpp's kDrawScaleLevel and kUiApi4Level)
///   6  a host's client key realm (a mode's "clientKeys"): the reply's version 5 tail read, and the
///      client's secret for it sent in its query (ClientSecret, client_keys.hpp); and a script mode's
///      big values (nox.send over 900 bytes, to 256 KB: MSG_NOXCPP_MODEUI's kDataBegin and
///      kDataChunk), sent only to a client of level 6 or above that named ModeUi (ui_proto.hpp's
///      kBigDataLevel); and UI API 5 (mode.json's "uiApi": 5: nox.hudReserve), a UI of it sent only
///      to a client of level 6 or above that named ModeUi and ModeUi2 (kUiApi5Level)
///   7  a script mode's ground decals (nox.decal: MSG_NOXCPP_MODEUI's kDecal and kDecalRemove, a mod
///      asset drawn on the floor), sent only to a client of level 7 or above that runs the mode's UI
///      with its assets (ui_proto.hpp's kDecalLevel)
///   8  a script mode's lines in a colour (nox.textToAll and nox.tell with one: MSG_NOXCPP_MODEUI's
///      kText), sent only to a client of level 8 or above that named ModeUi (ui_proto.hpp's
///      kTextLevel); any other gets the plain MSG_TEXT_MESSAGE; and a script mode's leaps (nox.leap:
///      MSG_NOXCPP_MODEUI's kLeap, the leaping thing drawn raised), sent only to a client of level 8
///      or above that named ModeUi (kLeapLevel); any other sees it move along the ground; and a
///      script mode's abilities (nox.grantAbility: MSG_NOXCPP_MODEUI's kAbilityBar, the strip of
///      buttons, and the client's kUseAbility), sent only to a client of level 8 or above that
///      named ModeUi (kAbilityLevel); any other has none; and a script mode's spins (nox.setSpin:
///      MSG_NOXCPP_MODEUI's kSpin, a body drawn turning), sent only to a client of level 8 or
///      above that named ModeUi (kSpinLevel)
///   9  a script mode's animations (nox.playAnim: MSG_NOXCPP_MODEUI's kAnim, a body drawn in one of
///      its own animations for some frames), sent only to a client of level 9 or above that named
///      ModeUi (ui_proto.hpp's kAnimLevel); any other draws it as the server's state has it
///  10  a script mode's quiet fill of the spell bars (nox.putOnBars: MSG_NOXCPP_MODEUI's kToBars, a
///      spell or ability its player knows put in the bars' first empty slot where no slot holds it,
///      with no book, sound or sparks), sent only to a client of level 10 or above that named
///      ModeUi (ui_proto.hpp's kToBarsLevel); any other is sent nothing (nox.putOnBars says false)
///  11  UI API 6 (mode.json's "uiApi": 6: nox.gameImage and nox.gameImageSize (any of the game's
///      pictures, by name or video.bag index), nox.gameImageIndex, nox.panel, nox.clip, nox.view,
///      nox.thing's size, windows the size of the whole view and cover), a UI of it sent
///      only to a client of level 11 or above that named ModeUi and ModeUi2 (ui_proto.hpp's
///      kUiApi6Level); any other gets the views as text
///  12  the game's text as real Unicode (kUnicodeTextLevel): a host of level 12 or above sends a
///      client of level 12 or above every name and line as it is (UTF-16), and reads that client's
///      names and lines so, whatever either's install keeps for the original game (a Russian fan
///      translation's Windows-1251 bytes: strings::LegacyText); any other client gets and is read
///      in the host's convention, as a stock client. The client takes it so only from a host
///      that says it recodes (ServerFeature::RecodesText, unicodeTextWith); a Latin-1 host's
///      convention is the identity, so it reads either the same
///  13  script calls in source order (kSourceOrderCallsLevel): the script compiler binds a call of
///      the map script's own function's first argument to its first parameter (a release below
///      bound it to the last), and an edit session carries the script as plain text, so an edit
///      session's host (setUpEditSession) lets in no NoX Core client below 13; every other game
///      as before. (A client of 13 can tell an older host by the reply's clientLevel.)
///  14  the client's UI language in its query (version 7's tail: the server's
///      ServerTransport::clientLanguage, a script mode's nox.player(peer).language), and a script
///      mode's text overlay (nox.setText: MSG_NOXCPP_MODEUI's kTextSet and kTextClear, texts the
///      client's string lookups find before nox.csf's, each in that client's language), sent only to
///      a client of level 14 or above that named ModeUi (ui_proto.hpp's kTextsLevel); any other is
///      sent nothing and keeps its own nox.csf's texts
///  15  a script mode's line about a player's character (nox.characterNote: MSG_NOXCPP_MODEUI's
///      kCharacterNote, kept by the client in the .plr of the character it joined with for its character
///      screens), sent only to a client of level 15 or above that named ModeUi (ui_proto.hpp's
///      kCharacterNoteLevel); any other is sent nothing (nox.characterNote says false)
///  16  a mod's own game data files (kGameDataLevel: MSG_NOXCPP_GAMEDATA, net/game_data_proto.hpp):
///      a game whose mod ships thing.bin, modifier.bin or gamedata.bin, or an override of one (server/mode_data.hpp), sends
///      them before the first map, and the client reads them for that game alone; such a game
///      lets in no NoX Core client below 16 (the too-old notice) and no stock client
///  17  UI API 7 (mode.json's "uiApi": 7: nox.hotkey and nox.hotkeyName, a UI's global hotkeys), a UI
///      of it sent only to a client of level 17 or above that named ModeUi and ModeUi2 (ui_proto.hpp's
///      kUiApi7Level), any other gets the views as text; and a script mode's client-side effects
///      (nox.particles, nox.light: MSG_NOXCPP_MODEUI's kFxEmitter, kFxStop, kFxLight, kFxLightOff,
///      particle emitters and lights the client runs and draws), sent only to a client of level 17 or
///      above that named ModeUi (ui_proto.hpp's kFxLevel); any other is sent nothing and sees none
///  18  a script mode's abilities in the spell book's mod tab and on the quickbar (up to 24 a
///      player: MSG_NOXCPP_MODEUI's kAbilitySet, kAbilityGone, kModCharacter, and kUseAbilityId
///      back; ui_proto.hpp's kModAbilityLevel; a client below it keeps the 4-button strip); and a
///      mod's own pictures (its video.bag and video.idx, numbered after the game's: kModArtLevel)
///      and its texts for new things (strings.patch), sent with its game data (MSG_NOXCPP_GAMEDATA)
///      before the first map; a game that has them lets in no NoX Core client below 18 and no
///      stock client
///  19  a mod's own sounds (its data\sounds\ WAVs as one file, MSG_NOXCPP_GAMEDATA's kind 13, played
///      by MSG_NOXCPP_GAMEDATA's kSound: soundset.patch, thing.patch and the scripts name them
///      mod:<name>) and its per-language texts (strings.<language>.patch: the client's language's
///      sent as kind 14, over strings.patch's), with its game data before the first map
///      (kModSoundLevel); a game that has them lets in no NoX Core client below 19 and no stock
///      client
///  20  places with their fractions (MSG_NOXCPP_SUBSTEP's records with a byte of fractions, marked in
///      its substeps byte: net/messages.hpp), sent only to a client of level 20 or above; any other
///      gets whole units, as before
///  21  each player's numbers in the match (MSG_NOXCPP_MATCHSTATS: net/match_stats.hpp), the scoreboard's
///      Match Stats page, sent only to a client of level 21 or above; any other is sent nothing
inline constexpr std::uint16_t kClientLevel = 21;
/// The client level that reads the players' numbers in the match (kClientLevel's list, 21).
inline constexpr std::uint16_t kMatchStatsLevel = 21;
/// The client level that reads places with their fractions (kClientLevel's list, 20).
inline constexpr std::uint16_t kExactPlacesLevel = 20;
/// The client level that reads a mod's own sounds and per-language texts with its game data
/// (kClientLevel's list, 19): a game that has them lets in none below it.
inline constexpr std::uint16_t kModSoundLevel = 19;
/// The client level that reads a mod's own pictures and texts with its game data (kClientLevel's
/// list, 18): a game that has them lets in none below it.
inline constexpr std::uint16_t kModArtLevel = 18;
/// The client level that reads a mod's own game data files (kClientLevel's list, 16): a game
/// that has them lets in none below it.
inline constexpr std::uint16_t kGameDataLevel = 16;
/// The client level whose script calls bind in source order: an edit session's lowest (kClientLevel's
/// list, 13).
inline constexpr std::uint16_t kSourceOrderCallsLevel = 13;
/// The client level whose game text goes as real Unicode both ways (kClientLevel's list, 12).
inline constexpr std::uint16_t kUnicodeTextLevel = 12;
/// The client level whose map downloads take the fast send (kClientLevel's list, 4).
inline constexpr std::uint16_t kFastMapSendLevel = 4;
/// What a client below a server's lowest level is told (the browser's prompt too), word for word.
inline constexpr std::string_view kClientTooOldNotice = "Your NoX Core is too out of date for this game.";

/// What a noxcpp server says of itself.
struct ExtendedServer {
    std::uint16_t version = kExtendedVersion;
    std::uint8_t maxMultiplier = 1;
    std::uint32_t features = 0;
    std::uint64_t typesHash = 0; ///< its content packs' added object types (0: none; version 3)
    std::string typesPacks;      ///< the packs that add them, ", "-joined (sent up to 255 bytes, cut after a whole one)
    std::uint16_t minClientLevel = 0; ///< the lowest client level it lets in (version 4; 0: any)
    std::uint16_t clientLevel = 0;    ///< its own build's kClientLevel (version 4; 0 in an older one's)
    std::uint64_t realm = 0;          ///< its client key realm (version 5; 0: none)
    /// its game mode's name, for the game list's Mode column (version 6; empty: none, the game
    /// flags' mode shown). Sent up to kModeNameBytes.
    std::string modeName;
    bool operator==(const ExtendedServer&) const = default;
};

/// Whether a client's names and lines go to and come from `host` as real Unicode (kUnicodeTextLevel):
/// a host of that level that recodes its stock clients' text (ServerFeature::RecodesText). At a
/// Latin-1 host they go in the client's own convention, so a Russian install's stock players there
/// read it and it reads them, as before; the host takes either the same way (its convention is the
/// identity). A Latin-1 install's client sends the same either way.
inline bool unicodeTextWith(const ExtendedServer& host) noexcept
{
    return host.clientLevel >= kUnicodeTextLevel && (host.features & ServerFeature::RecodesText) != 0;
}

/// The query; with client features, version 2's (none: version 1's, as before); with an added
/// object types' hash, version 3's; with a client level above 0, version 4's; with a secret,
/// version 5's; with a language (kept to kMaxLanguageBytes; one that isn't a language's code,
/// languageCode's: none), version 7's.
std::vector<std::uint8_t> encodeExtendedQuery(std::uint32_t token, std::uint32_t clientFeatures = 0, std::uint64_t typesHash = 0,
                                              std::uint16_t clientLevel = 0, const std::optional<ClientSecret>& secret = std::nullopt,
                                              std::string_view language = {});
/// `text` as a language's code: 1 to kMaxLanguageBytes of a-z, 0-9 and '-' (A-Z made small, '_'
/// a '-'), a letter first; empty when it isn't one.
std::string languageCode(std::string_view text);
/// The language a query names (version 7's, languageCode's; "" in an older one, or one whose
/// bytes aren't a code), if `datagram` is one: nullopt too for a version 7 one too short for it.
std::optional<std::string> extendedQueryLanguage(std::span<const std::uint8_t> datagram);
/// The secret a query carries (version 5's), if `datagram` is one with it (nullopt: none, too
/// short, or realm 0).
std::optional<ClientSecret> extendedQuerySecret(std::span<const std::uint8_t> datagram);
/// The key a host keeps for a secret: the first 32 hex digits (lower case) of SHA-256 over
/// "noxcore-client-key", the realm (u64, little-endian) and the secret.
std::string clientKeyOf(const ClientSecret& secret);
/// The query's token, if `datagram` is one.
std::optional<std::uint32_t> decodeExtendedQuery(std::span<const std::uint8_t> datagram);
/// The query's version, if `datagram` is one (1: a browser's bare one; 2 on: a game's).
std::optional<std::uint16_t> extendedQueryVersion(std::span<const std::uint8_t> datagram);
/// The client's feature bits a query names (version 2's; 0 in an older one's), if `datagram` is one.
std::optional<std::uint32_t> extendedQueryClientFeatures(std::span<const std::uint8_t> datagram);
/// The added object types' hash a query names (version 3's; 0 in an older one's), if `datagram`
/// is one: nullopt too for a version 3 one too short for it.
std::optional<std::uint64_t> extendedQueryTypesHash(std::span<const std::uint8_t> datagram);
/// The client level a query names (version 4's; 0 in an older one's), if `datagram` is one:
/// nullopt too for a version 4 one too short for it.
std::optional<std::uint16_t> extendedQueryClientLevel(std::span<const std::uint8_t> datagram);

std::vector<std::uint8_t> encodeExtendedReply(std::uint32_t token, const ExtendedServer& server);
struct ExtendedReply {
    std::uint32_t token = 0;
    ExtendedServer server;
};
std::optional<ExtendedReply> decodeExtendedReply(std::span<const std::uint8_t> datagram);

} // namespace nox::lobby

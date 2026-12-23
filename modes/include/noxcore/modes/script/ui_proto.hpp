// MSG_NOXCPP_MODEUI (0xF8): a script mode's UI between its server and a NoX Core client that asked
// for it (its extended query named lobby::ClientFeature::ModeUi; nobody else is ever sent one).
// Framed as every NoX Core mode message: {u8 0xF8, u8 sub, u16 the rest's length, the rest}.
//
// Server -> client:
//   kBegin  u8 api, u32 the source's size, str the mode's id, str its name   (a UI coming)
//   kChunk  u32 offset, the source's bytes there                             (in order)
//   kData   a value (value codec) for the UI's onMessage
//   kView   a view as a value ({kind = "say" | "choice" | "table", ...}) for the UI's onView
//   kDrop   (nothing)                                                        (the UI gone: run no more)
// and, only to a client that also named ClientFeature::ModeUi2, for a UI of API 2 (mode.json's
// "uiApi"), its mod's assets (mod_assets.hpp) before its kBegin, each asset's chunks in order:
//   kAssets     u16 count, u32 images' bytes, u32 sounds' bytes   (a new set: the last one gone)
//   kAsset      u16 index (0 on, in order), u8 kind (1 image, 2 sound), str name,
//               image: u16 width, u16 height; sound: u32 rate, u8 channels, u32 frames;
//               then u8 coding (0 stored, 1 NXZ), u32 the coded bytes   (an asset coming)
//   kAssetChunk u16 index, u32 offset, the coded bytes there                   (in order)
// (decoded: an image RGBA8, rows top first; a sound PCM16, interleaved). A reload's UI that
// keeps the same set sends none; a kDrop leaves the set where it is.
// A UI of API 3 (kBegin's api byte 3) and everything of it above go only to a client at client
// level 3 or above (kUiApi3Level) that named ModeUi and ModeUi2; the bytes are API 2's.
// and, only to a client at client level 1 or above that named ModeUi (any script mode, UI or none:
// nox.weather; weather.hpp), the weather it draws:
//   kWeather    u8 kind (0 none, 1 rain, 2 snow, 3 storm, 4 fog; another: none), u8 strength, u16 the
//               wind's angle (1/65536 of a turn, clockwise on screen, 0 up), u8 its speed,
//               u16 fade (server frames)                                    (7 bytes)
// and, only to a client at client level 2 or above (kBookLevel) that named ModeUi, from a script
// mode whose configure set bookIsTheMod (the host's modeOwnsBook), at each client's ready:
//   kBook       u8 1: the book is the mode's (the client's book lists only what it was granted,
//               not a network game's every spell, ability and creature); 0: the stock book
//               (bytes past the first are left for later versions)
// and, only to a client at client level 5 or above (kDrawScaleLevel) that named ModeUi, from a
// script mode that called nox.setDrawScale: a thing's draw scale, when it's set (to the clients
// that know the thing then) and when a client is first sent the thing (its record new to it):
//   kDrawScale  u16 the thing's net code, u16 its type (its net type id), u16 the scale in 1/256
//               (128-768: 0.5-3; 256: as its type's, the scale let go)    (6 bytes)
// A UI of API 4 (kBegin's api byte 4) and everything of it go only to a client at client level 5
// or above (kUiApi4Level) that named ModeUi and ModeUi2; the bytes are API 2's. So for API 5 at
// level 6 (kUiApi5Level) and API 6 at level 11 (kUiApi6Level).
// and, only to a client at client level 6 or above (kBigDataLevel), a value too big for one kData
// (nox.send over kMaxValue bytes, to kMaxBigValue), in order with the kData before and after it:
//   kDataBegin  u32 the value's bytes, u8 coding (0 stored, 1 NXZ), u32 the coded bytes
//   kDataChunk  u32 offset, the coded bytes there                            (in order)
// (decoded: a value for the UI's onMessage, read with the kBigValue limits below).
// and, only to a client at client level 7 or above (kDecalLevel) that runs the mode's UI with its
// assets, a script's ground decals (nox.decal), each map's, the set again to a client that comes:
//   kDecal        a decal set (decalMessage: 22 bytes; the same id again replaces it)
//   kDecalRemove  u16 id (0: every one)
// (a map's load lets the client's go: one set after it is the new map's).
// and, only to a client at client level 8 or above (kTextLevel) that named ModeUi, a script's line
// in a colour (nox.textToAll, nox.tell with one: everyone else gets the plain MSG_TEXT_MESSAGE):
//   kText         u8 r, u8 g, u8 b, u8 flags (none yet: 0), str the line (UTF-8)
//                 (shown as the server's line from no one is: in the middle of the screen)
// and, only to a client at client level 8 or above (kLeapLevel) that named ModeUi and knows the
// thing then, a script's leap (nox.leap: the server moves it along the ground, the client draws
// the height):
//   kLeap         u16 the thing's net code, u16 frames (server frames, 30 a second), u8 height
//                 (world units at the top), u8 flags (none yet: 0)            (6 bytes)
//                 (the client lifts it from the message's arrival: 4 h t (1 - t), t its share of
//                 the frames gone)
// and, only to a client at client level 8 or above (kAbilityLevel) that named ModeUi, its mod
// abilities (nox.grantAbility: a strip of buttons beside the quickbar), the whole bar each time it
// changes (a grant, a revoke, a use, a cooldown set):
//   kAbilityBar   u8 count (0-4), each: u8 slot (0-3), u8 target (0 point, 1 none, 2 hold),
//                 u16 cooldown (frames), u16 frames left, str id, str title, str icon
//                 (the icon a mod asset's name, or a game icon's: "ABILITY_...", "SPELL_...")
// and, only to a client at client level 8 or above (kSpinLevel) that named ModeUi and knows the
// thing then, a script's spin (nox.setSpin: the body drawn turning through its facings):
//   kSpin         u16 the thing's net code, i16 turns a second x 16 (- anticlockwise on screen),
//                 u16 frames (server frames; 0: stop now)                     (6 bytes)
// and, only to a client at client level 9 or above (kAnimLevel) that named ModeUi and knows the
// thing then, a script's animation (nox.playAnim: the body drawn in one of its own animations):
//   kAnim         u16 the thing's net code, u8 kind (0 a player's state, 1 a creature's), u8 the
//                 state (kPlayerStates' or kMonsterStates' index), u16 frames (server frames; 0:
//                 stop now), u16 frames of it already gone (a client told late), u8 the weapon
//                 layer drawn in place of what it holds (a weapon class bit's index; 0xFF: none,
//                 what it holds), u8 the frame held (0xFF: none, played through; 0xFE: its
//                 last; else its index, past the last the last)              (10 bytes)
//                 (the animation's frames spread over the frames, whatever its own speed; or the
//                 one held the while)
// and, only to a client at client level 10 or above (kToBarsLevel) that named ModeUi, a spell or
// ability its player knows to put on its spell bars quietly (nox.putOnBars; sent once the player
// is in play and the revokes owed to it have gone):
//   kToBars       u8 kind (0 a spell, 1 an ability), u8 its id (a spell 1-136, an ability 1-5)
//                 (2 bytes; in the first empty slot, only where no slot holds it: no book, no
//                 sound, no sparks, no slot moved, the set shown unchanged)
// and, only to a client at client level 14 or above (kTextsLevel) that named ModeUi, a script
// mode's text overlay (nox.setText, nox.clearText: texts its string lookups find before nox.csf's,
// each in that client's language; the whole set to a client at its first ready):
//   kTextSet      str key, u8 flags (kTextMore: the text goes on in the next kTextSet), str text
//                 (UTF-8; a long one in pieces, one after another)
//   kTextClear    str prefix (the keys that start with it gone; "": every one)
// and, only to a client at client level 15 or above (kCharacterNoteLevel) that named ModeUi, a
// script mode's line about the player's character (nox.characterNote: its level, how far it has
// come), which the client keeps in the .plr of the character it joined with for its character screens:
//   kCharacterNote str the line (UTF-8, plain text, at most kMaxCharacterNoteBytes; "": none)
// and, only to a client at client level 17 or above (kFxLevel) that named ModeUi, a script mode's
// client-side effects (nox.particles, nox.light: fx_proto.hpp has the payloads), each map's, the
// live set again to a client at its ready (each with the frames it has run):
//   kFxEmitter    a particle emitter (the same id again replaces it)
//   kFxStop       u16 id (0: every one), u8 flags (1: its particles gone now too)
//   kFxLight      a light the script made (the same id again replaces it)
//   kFxLightOff   u16 id (0: every one)
// A UI of API 7 (kBegin's api byte 7) and everything of it go only to a client at client level 17
// or above (kUiApi7Level) that named ModeUi and ModeUi2; the bytes are API 2's.
// and, only to a client at client level 18 or above (kModAbilityLevel) that named ModeUi, its mod
// abilities, up to kMaxGranted (the strip shows slots 0-3; the book's mod tab lists them all, and
// they go on the quickbar), each slot as it changes, in place of kAbilityBar:
//   kAbilitySet   u8 slot (0-23), u8 target, u16 cooldown, u16 frames left, str id, str title,
//                 str icon (as kAbilityBar's), u8 bar set (0-4; 0xFF: none), u8 bar slot (0-4;
//                 0xFF: the set's first empty) (where the mode puts it on the bars when it's new
//                 to the client and no slot holds it)
//   kAbilityGone  u8 slot (0xFF: every one)
//   kModCharacter u8 flags (1: the player's character is the mod's own: its client keeps the mod
//                 abilities' places on its bars between games), str the mode's id (1-32 of a-z,
//                 0-9, _: what the client keeps them by) (sent before the first kAbilitySet, and
//                 again when the flag changes)
// Client -> server:
//   kReady  u8 1 when the UI draws views itself (it has onView), else 0     (it runs)
//   kSend   a value from the UI, for the server script's onUiMessage
//   kAnswer u8 an open choice's answer (1-9)
//   kFailed str why (too big, a compile or run error)                        (views stay text)
//   kUseAbility u8 slot (0-3), u8 phase (0 press, 1 release), u16 x, u16 y (the cursor's world
//               point)                                       (client level 8: its kAbilityBar's)
//   kUseAbilityId str id, u8 phase, u16 x, u16 y                (client level 18: a granted one by id,
//               from the book or the quickbar)
// A str is u16 its length, then its UTF-8 bytes.
#pragma once

#include "noxcore/modes/mode_frame.hpp"
#include "noxcore/util/text.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nox::modes::script::uimsg {

inline constexpr std::uint8_t kOp = 0xF8;

enum Sub : std::uint8_t {
    kBegin = 1,
    kChunk = 2,
    kData = 3,
    kView = 4,
    kDrop = 5,
    kAssets = 6,
    kAsset = 7,
    kAssetChunk = 8,
    kWeather = 9,
    kBook = 10,
    kDrawScale = 11,
    kDataBegin = 12,
    kDataChunk = 13,
    kDecal = 14,
    kDecalRemove = 15,
    kReady = 16,
    kSend = 17,
    kAnswer = 18,
    kFailed = 19,
    kText = 20,
    kLeap = 21,
    kAbilityBar = 22,
    kUseAbility = 23,
    kSpin = 24,
    kAnim = 25,
    kToBars = 26,
    kTextSet = 27,
    kTextClear = 28,
    kCharacterNote = 29,
    kFxEmitter = 30,
    kFxStop = 31,
    kFxLight = 32,
    kFxLightOff = 33,
    kAbilitySet = 34,
    kAbilityGone = 35,
    kUseAbilityId = 36,
    kModCharacter = 37,
};

/// The most UI source a server sends, and a client takes (section 10.3's cap).
inline constexpr std::size_t kMaxSource = 256 * 1024;
/// A chunk's bytes at most (each its own reliable message, as each value is).
inline constexpr std::size_t kChunkBytes = 900;
/// A value's encoding at most (data, views, sends): each is one reliable message, and a reliable
/// packet holds about 1 KB. Bigger: nox.send errors, a view goes as its text form instead.
inline constexpr std::size_t kMaxValue = 900;

/// One message: `sub` and its payload framed (mode_frame.hpp).
inline std::vector<std::uint8_t> message(Sub sub, std::span<const std::uint8_t> payload = {})
{
    return modes::framed(kOp, sub, payload);
}

/// The lowest client level (lobby::kClientLevel's list) a server sends kBook to.
inline constexpr std::uint16_t kBookLevel = 2;
/// The lowest client level a server sends a UI of API 3 to (with ModeUi and ModeUi2 named): every
/// sub of it (its assets, kBegin, chunks, data, views). Below it the client gets the views as text.
inline constexpr std::uint16_t kUiApi3Level = 3;
/// The lowest client level a server sends a UI of API 4 to (as kUiApi3Level's for API 3).
inline constexpr std::uint16_t kUiApi4Level = 5;
/// The lowest client level a server sends a UI of API 5 to (nox.hudReserve: as kUiApi3Level's).
inline constexpr std::uint16_t kUiApi5Level = 6;
/// The lowest client level a server sends a UI of API 6 to (the game's pictures, clipping, the
/// view: as kUiApi3Level's).
inline constexpr std::uint16_t kUiApi6Level = 11;
/// The lowest client level a server sends a UI of API 7 to (global hotkeys: as kUiApi3Level's).
inline constexpr std::uint16_t kUiApi7Level = 17;
/// The lowest client level a server sends a script's client-side effects to (kFxEmitter, kFxStop,
/// kFxLight, kFxLightOff; with ModeUi named).
inline constexpr std::uint16_t kFxLevel = 17;
/// The lowest client level a server sends kDrawScale to (with ModeUi named).
inline constexpr std::uint16_t kDrawScaleLevel = 5;
/// The lowest client level a server sends kDataBegin and kDataChunk to (a big value).
inline constexpr std::uint16_t kBigDataLevel = 6;
/// A big value's bytes at most (encoded, before packing), and the depth and pairs a table it's
/// read with (the mod store's: value_codec.hpp's CodecLimits).
inline constexpr std::size_t kMaxBigValue = 256 * 1024;
inline constexpr int kBigValueDepth = 16;
inline constexpr int kBigValuePairs = 8192;

/// kBook's message: `modes` 1, the book is the mode's; 0, the stock book.
inline std::vector<std::uint8_t> bookMessage(bool modes)
{
    const std::uint8_t payload[1] = {static_cast<std::uint8_t>(modes ? 1 : 0)};
    return message(kBook, payload);
}

/// The draw scales a mode may give (nox.setDrawScale), and kDrawScale's unit (1/256).
inline constexpr float kMinDrawScale = 0.5f;
inline constexpr float kMaxDrawScale = 3.0f;
inline constexpr int kDrawScaleUnit = 256;

/// kDrawScale's payload.
struct DrawScale {
    std::uint16_t object = 0; ///< its net code
    std::uint16_t type = 0;   ///< its net type id
    float scale = 1;          ///< (1: let go)
    bool operator==(const DrawScale&) const = default;
};

/// kDrawScale's message: `scale` kept to 0.5-3 (1: as its type's), in 1/256.
inline std::vector<std::uint8_t> drawScaleMessage(std::uint16_t object, std::uint16_t type, float scale)
{
    const float s = scale == scale ? std::clamp(scale, kMinDrawScale, kMaxDrawScale) : 1.0f;
    const auto units = static_cast<std::uint16_t>(static_cast<int>(s * kDrawScaleUnit + 0.5f));
    const std::uint8_t payload[6] = {static_cast<std::uint8_t>(object), static_cast<std::uint8_t>(object >> 8),
                                     static_cast<std::uint8_t>(type),   static_cast<std::uint8_t>(type >> 8),
                                     static_cast<std::uint8_t>(units),  static_cast<std::uint8_t>(units >> 8)};
    return message(kDrawScale, payload);
}

/// A kDrawScale payload read (bytes past the 6 left for later versions); none: cut short, or no
/// object. A scale out of 0.5-3 is kept to it (a server's numbers are untrusted).
inline std::optional<DrawScale> decodeDrawScale(std::span<const std::uint8_t> payload)
{
    if (payload.size() < 6) {
        return std::nullopt;
    }
    DrawScale d;
    d.object = static_cast<std::uint16_t>(payload[0] | payload[1] << 8);
    d.type = static_cast<std::uint16_t>(payload[2] | payload[3] << 8);
    const int units = payload[4] | payload[5] << 8;
    d.scale = std::clamp(static_cast<float>(units) / kDrawScaleUnit, kMinDrawScale, kMaxDrawScale);
    if (d.object == 0) {
        return std::nullopt;
    }
    return d;
}

/// (Client level 7) A ground decal (nox.decal): a mod asset drawn flat on the floor at a world
/// point, under the things; its spin and pulse the client's to run. kDecal's payload, 22 bytes:
/// u16 id (1 on), u16 asset (its index in the set), u16 x, u16 y (world units), u16 size (across,
/// 4-1024), u8 r, g, b, a, u8 flags (kDecalGlow, kDecalPulseScale), i16 spin (degrees a second,
/// -720 to 720), u8 pulse amount (/255), u16 pulse period (ms, 100-60000; 0: none), u16 the net
/// code it follows (0: none).
inline constexpr std::uint16_t kDecalLevel = 7;
inline constexpr std::size_t kMaxDecals = 64; ///< a map's at most (a server's; a client keeps no more)
inline constexpr std::uint8_t kDecalGlow = 1;       ///< drawn additive
inline constexpr std::uint8_t kDecalPulseScale = 2; ///< the pulse swings the size (else the alpha)
struct Decal {
    std::uint16_t id = 0;
    std::uint16_t asset = 0;
    std::uint16_t x = 0, y = 0;
    std::uint16_t size = 64;
    std::uint8_t r = 255, g = 255, b = 255, a = 255;
    std::uint8_t flags = 0;
    std::int16_t spin = 0;
    std::uint8_t pulseAmount = 0;
    std::uint16_t pulsePeriodMs = 0;
    std::uint16_t follow = 0;
    bool operator==(const Decal&) const = default;
};

/// A decal's numbers kept to their bounds (a script's or a server's: untrusted either way).
inline Decal boundedDecal(Decal d)
{
    d.size = std::clamp<std::uint16_t>(d.size, 4, 1024);
    d.spin = std::clamp<std::int16_t>(d.spin, -720, 720);
    d.flags &= kDecalGlow | kDecalPulseScale;
    if (d.pulsePeriodMs != 0) {
        d.pulsePeriodMs = std::clamp<std::uint16_t>(d.pulsePeriodMs, 100, 60000);
    }
    return d;
}

inline std::vector<std::uint8_t> decalMessage(const Decal& in)
{
    const Decal d = boundedDecal(in);
    std::vector<std::uint8_t> p;
    const auto u16 = [&](std::uint16_t v) {
        p.push_back(static_cast<std::uint8_t>(v));
        p.push_back(static_cast<std::uint8_t>(v >> 8));
    };
    u16(d.id);
    u16(d.asset);
    u16(d.x);
    u16(d.y);
    u16(d.size);
    p.insert(p.end(), {d.r, d.g, d.b, d.a, d.flags});
    u16(static_cast<std::uint16_t>(d.spin));
    p.push_back(d.pulseAmount);
    u16(d.pulsePeriodMs);
    u16(d.follow);
    return message(kDecal, p);
}

/// A kDecal payload read (bytes past the 22 left for later versions), kept to its bounds; none:
/// cut short, or id 0.
inline std::optional<Decal> decodeDecal(std::span<const std::uint8_t> payload)
{
    if (payload.size() < 22) {
        return std::nullopt;
    }
    const auto u16 = [&](std::size_t at) { return static_cast<std::uint16_t>(payload[at] | payload[at + 1] << 8); };
    Decal d;
    d.id = u16(0);
    d.asset = u16(2);
    d.x = u16(4);
    d.y = u16(6);
    d.size = u16(8);
    d.r = payload[10];
    d.g = payload[11];
    d.b = payload[12];
    d.a = payload[13];
    d.flags = payload[14];
    d.spin = static_cast<std::int16_t>(u16(15));
    d.pulseAmount = payload[17];
    d.pulsePeriodMs = u16(18);
    d.follow = u16(20);
    if (d.id == 0) {
        return std::nullopt;
    }
    return boundedDecal(d);
}

/// kDecalRemove's message: the decal `id` gone (0: every one).
inline std::vector<std::uint8_t> decalRemoveMessage(std::uint16_t id)
{
    const std::uint8_t payload[2] = {static_cast<std::uint8_t>(id), static_cast<std::uint8_t>(id >> 8)};
    return message(kDecalRemove, payload);
}

/// (Client level 8) A script's line in a colour (nox.textToAll, nox.tell): kText's payload, u8 r,
/// g, b, u8 flags (0), then the line as a str. A client keeps at most kMaxTextBytes of it.
inline constexpr std::uint16_t kTextLevel = 8;
inline constexpr std::size_t kMaxTextBytes = 1024;
struct TextLine {
    std::uint8_t r = 255, g = 255, b = 255;
    std::string text; ///< UTF-8
    bool operator==(const TextLine&) const = default;
};

inline std::vector<std::uint8_t> textMessage(const TextLine& line)
{
    const std::size_t n = std::min(line.text.size(), kMaxTextBytes);
    std::vector<std::uint8_t> p = {line.r, line.g, line.b, 0, static_cast<std::uint8_t>(n), static_cast<std::uint8_t>(n >> 8)};
    p.insert(p.end(), line.text.begin(), line.text.begin() + static_cast<std::ptrdiff_t>(n));
    return message(kText, p);
}

/// A kText payload read (its flags and bytes past the line left for later versions); none: cut
/// short. A line over kMaxTextBytes is cut to it.
inline std::optional<TextLine> decodeText(std::span<const std::uint8_t> payload)
{
    if (payload.size() < 6) {
        return std::nullopt;
    }
    const std::size_t n = payload[4] | static_cast<std::size_t>(payload[5]) << 8;
    if (payload.size() < 6 + n) {
        return std::nullopt;
    }
    TextLine t{payload[0], payload[1], payload[2], {}};
    t.text.assign(payload.begin() + 6, payload.begin() + 6 + static_cast<std::ptrdiff_t>(std::min(n, kMaxTextBytes)));
    return t;
}

/// (Client level 8) A script's leap (nox.leap): kLeap's payload, 6 bytes: u16 the thing's net
/// code, u16 frames (1 on), u8 height, u8 flags (0).
inline constexpr std::uint16_t kLeapLevel = 8;
inline constexpr int kMaxLeapFrames = 300; ///< 10 s (a server's: nox.leap's bound)
struct Leap {
    std::uint16_t object = 0;
    std::uint16_t frames = 1;
    std::uint8_t height = 0;
    bool operator==(const Leap&) const = default;
};

inline std::vector<std::uint8_t> leapMessage(const Leap& l)
{
    const std::uint8_t payload[6] = {static_cast<std::uint8_t>(l.object), static_cast<std::uint8_t>(l.object >> 8),
                                     static_cast<std::uint8_t>(l.frames), static_cast<std::uint8_t>(l.frames >> 8), l.height, 0};
    return message(kLeap, payload);
}

/// A kLeap payload read (bytes past the 6 left for later versions); none: cut short, no object,
/// or no frames. Frames past kMaxLeapFrames are kept to it (a server's numbers are untrusted).
inline std::optional<Leap> decodeLeap(std::span<const std::uint8_t> payload)
{
    if (payload.size() < 6) {
        return std::nullopt;
    }
    Leap l;
    l.object = static_cast<std::uint16_t>(payload[0] | payload[1] << 8);
    l.frames = static_cast<std::uint16_t>(std::min<int>(payload[2] | payload[3] << 8, kMaxLeapFrames));
    l.height = payload[4];
    if (l.object == 0 || l.frames == 0) {
        return std::nullopt;
    }
    return l;
}

/// (Client level 8) A script's spin (nox.setSpin): kSpin's payload, 6 bytes: u16 net code, i16
/// turns a second x 16 (kept to +-kMaxSpin), u16 frames (0: stop).
inline constexpr std::uint16_t kSpinLevel = 8;
inline constexpr int kMaxSpin = 8;            ///< turns a second at most either way
inline constexpr int kMaxSpinFrames = 30 * 60; ///< a minute
struct Spin {
    std::uint16_t object = 0;
    std::int16_t rate16 = 0; ///< turns a second x 16
    std::uint16_t frames = 0;
    bool operator==(const Spin&) const = default;
};

inline std::vector<std::uint8_t> spinMessage(const Spin& s)
{
    const auto r = static_cast<std::uint16_t>(s.rate16);
    const std::uint8_t payload[6] = {static_cast<std::uint8_t>(s.object), static_cast<std::uint8_t>(s.object >> 8), static_cast<std::uint8_t>(r),
                                     static_cast<std::uint8_t>(r >> 8), static_cast<std::uint8_t>(s.frames), static_cast<std::uint8_t>(s.frames >> 8)};
    return message(kSpin, payload);
}

/// A kSpin payload read (bytes past the 6 left for later versions), kept to its bounds; none: cut
/// short or no object.
inline std::optional<Spin> decodeSpin(std::span<const std::uint8_t> payload)
{
    if (payload.size() < 6) {
        return std::nullopt;
    }
    Spin s;
    s.object = static_cast<std::uint16_t>(payload[0] | payload[1] << 8);
    s.rate16 = static_cast<std::int16_t>(std::clamp<int>(static_cast<std::int16_t>(payload[2] | payload[3] << 8), -kMaxSpin * 16, kMaxSpin * 16));
    s.frames = static_cast<std::uint16_t>(std::min<int>(payload[4] | payload[5] << 8, kMaxSpinFrames));
    if (s.object == 0) {
        return std::nullopt;
    }
    return s;
}

/// (Client level 9) A script's animation (nox.playAnim): kAnim's payload, 10 bytes: u16 net code,
/// u8 kind, u8 state, u16 frames (0: stop), u16 frames gone, u8 weapon layer (kNoWeaponLayer:
/// none), u8 the frame held (kNoHold: none; kHoldLast: its last; else its index).
inline constexpr std::uint16_t kAnimLevel = 9;
inline constexpr int kMaxAnimFrames = 30 * 60; ///< a minute
inline constexpr std::uint8_t kNoWeaponLayer = 0xFF;
inline constexpr std::uint8_t kNoHold = 0xFF;
inline constexpr std::uint8_t kHoldLast = 0xFE;
enum class AnimKind : std::uint8_t { Player = 0, Creature = 1 };
struct Anim {
    std::uint16_t object = 0;
    AnimKind kind = AnimKind::Player;
    std::uint8_t state = 0;
    std::uint16_t frames = 0;
    std::uint16_t gone = 0;
    std::uint8_t weapon = kNoWeaponLayer;
    std::uint8_t hold = kNoHold;
    bool operator==(const Anim&) const = default;
};

inline std::vector<std::uint8_t> animMessage(const Anim& a)
{
    const std::uint8_t payload[10] = {static_cast<std::uint8_t>(a.object), static_cast<std::uint8_t>(a.object >> 8),
                                      static_cast<std::uint8_t>(a.kind),   a.state,
                                      static_cast<std::uint8_t>(a.frames), static_cast<std::uint8_t>(a.frames >> 8),
                                      static_cast<std::uint8_t>(a.gone),   static_cast<std::uint8_t>(a.gone >> 8),
                                      a.weapon,                            a.hold};
    return message(kAnim, payload);
}

/// A kAnim payload read (bytes past the 10 left for later versions), kept to its bounds (frames to
/// kMaxAnimFrames, gone short of them); none: cut short, no object, or a kind or state no table
/// has (kPlayerStates' 55, kMonsterStates' 16; a weapon layer past kWeaponParts' 27 is none).
inline std::optional<Anim> decodeAnim(std::span<const std::uint8_t> payload)
{
    if (payload.size() < 10) {
        return std::nullopt;
    }
    Anim a;
    a.object = static_cast<std::uint16_t>(payload[0] | payload[1] << 8);
    if (a.object == 0 || payload[2] > 1) {
        return std::nullopt;
    }
    a.kind = static_cast<AnimKind>(payload[2]);
    a.state = payload[3];
    if (a.state >= (a.kind == AnimKind::Player ? 55 : 16)) {
        return std::nullopt;
    }
    a.frames = static_cast<std::uint16_t>(std::min<int>(payload[4] | payload[5] << 8, kMaxAnimFrames));
    a.gone = static_cast<std::uint16_t>(std::min<int>(payload[6] | payload[7] << 8, a.frames > 0 ? a.frames - 1 : 0));
    a.weapon = payload[8] < 27 && a.kind == AnimKind::Player ? payload[8] : kNoWeaponLayer;
    a.hold = payload[9];
    return a;
}

/// (Client level 10) A spell or ability put on a player's bars quietly (nox.putOnBars): kToBars's
/// payload, 2 bytes: u8 kind, u8 id.
inline constexpr std::uint16_t kToBarsLevel = 10;
enum class BarKind : std::uint8_t { Spell = 0, Ability = 1 };
struct ToBars {
    BarKind kind = BarKind::Spell;
    std::uint8_t id = 0;
    bool operator==(const ToBars&) const = default;
};

inline std::vector<std::uint8_t> toBarsMessage(const ToBars& b)
{
    const std::uint8_t payload[2] = {static_cast<std::uint8_t>(b.kind), b.id};
    return message(kToBars, payload);
}

/// A kToBars payload read (bytes past the 2 left for later versions); none: cut short, a kind past
/// an ability, or an id out of its kind's range (a spell 1-136, an ability 1-5).
inline std::optional<ToBars> decodeToBars(std::span<const std::uint8_t> payload)
{
    if (payload.size() < 2 || payload[0] > 1) {
        return std::nullopt;
    }
    ToBars b{static_cast<BarKind>(payload[0]), payload[1]};
    if (b.id == 0 || b.id > (b.kind == BarKind::Spell ? 136 : 5)) {
        return std::nullopt;
    }
    return b;
}

/// (Client level 8) A player's mod abilities (nox.grantAbility): kAbilityBar's entries, at most
/// kAbilitySlots; a use of one (kUseAbility).
inline constexpr std::uint16_t kAbilityLevel = 8;
inline constexpr std::size_t kAbilitySlots = 4;
inline constexpr std::size_t kMaxAbilityText = 64; ///< an id's, title's or icon's bytes at most
enum class AbilityTarget : std::uint8_t { Point = 0, None = 1, Hold = 2 };
struct AbilitySlot {
    std::uint8_t slot = 0;
    AbilityTarget target = AbilityTarget::Point;
    std::uint16_t cooldown = 0; ///< frames
    std::uint16_t left = 0;     ///< frames left when it was sent
    std::string id, title, icon;
    bool operator==(const AbilitySlot&) const = default;
};
struct AbilityUse {
    std::uint8_t slot = 0;
    bool release = false;
    std::uint16_t x = 0, y = 0;
    bool operator==(const AbilityUse&) const = default;
};

inline std::vector<std::uint8_t> abilityBarMessage(std::span<const AbilitySlot> bar);
/// A kAbilityBar payload read; none: cut short, more than kAbilitySlots, a slot past them or twice,
/// or a target past Hold. Texts past kMaxAbilityText are cut to it.
inline std::optional<std::vector<AbilitySlot>> decodeAbilityBar(std::span<const std::uint8_t> payload);
inline std::vector<std::uint8_t> abilityUseMessage(const AbilityUse& use);
/// A kUseAbility payload read (bytes past the 6 left for later versions); none: cut short, a slot
/// past kAbilitySlots or a phase past 1.
inline std::optional<AbilityUse> decodeAbilityUse(std::span<const std::uint8_t> payload);

/// A message's sub and payload; none: not one (or cut short).
inline std::optional<std::pair<std::uint8_t, std::span<const std::uint8_t>>> parse(std::span<const std::uint8_t> m)
{
    return modes::unframed(kOp, m);
}

/// Little-endian writing and reading for the payloads.
struct Writer {
    std::vector<std::uint8_t> out;
    void u8(std::uint8_t v) { out.push_back(v); }
    void u16(std::uint16_t v)
    {
        out.push_back(static_cast<std::uint8_t>(v));
        out.push_back(static_cast<std::uint8_t>(v >> 8));
    }
    void u32(std::uint32_t v)
    {
        for (int i = 0; i < 4; ++i) {
            out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        }
    }
    void str(std::string_view s)
    {
        const std::size_t n = std::min<std::size_t>(s.size(), 0xFFFF);
        out.push_back(static_cast<std::uint8_t>(n));
        out.push_back(static_cast<std::uint8_t>(n >> 8));
        out.insert(out.end(), s.begin(), s.begin() + static_cast<std::ptrdiff_t>(n));
    }
};

struct Reader {
    std::span<const std::uint8_t> in;
    std::size_t at = 0;
    bool ok = true;
    std::uint8_t u8()
    {
        if (at + 1 > in.size()) {
            ok = false;
            return 0;
        }
        return in[at++];
    }
    std::uint16_t u16()
    {
        if (at + 2 > in.size()) {
            ok = false;
            return 0;
        }
        const auto v = static_cast<std::uint16_t>(in[at] | in[at + 1] << 8);
        at += 2;
        return v;
    }
    std::uint32_t u32()
    {
        if (at + 4 > in.size()) {
            ok = false;
            return 0;
        }
        const std::uint32_t v = in[at] | in[at + 1] << 8 | in[at + 2] << 16 | static_cast<std::uint32_t>(in[at + 3]) << 24;
        at += 4;
        return v;
    }
    std::string str()
    {
        if (at + 2 > in.size()) {
            ok = false;
            return {};
        }
        const std::size_t n = in[at] | static_cast<std::size_t>(in[at + 1]) << 8;
        at += 2;
        if (at + n > in.size()) {
            ok = false;
            return {};
        }
        std::string s(in.begin() + static_cast<std::ptrdiff_t>(at), in.begin() + static_cast<std::ptrdiff_t>(at + n));
        at += n;
        return s;
    }
    std::span<const std::uint8_t> rest() const { return in.subspan(std::min(at, in.size())); }
};

inline std::vector<std::uint8_t> abilityBarMessage(std::span<const AbilitySlot> bar)
{
    Writer w;
    const std::size_t n = std::min(bar.size(), kAbilitySlots);
    w.u8(static_cast<std::uint8_t>(n));
    const auto text = [&](const std::string& s) { w.str(std::string_view(s).substr(0, kMaxAbilityText)); };
    for (std::size_t i = 0; i < n; ++i) {
        const AbilitySlot& a = bar[i];
        w.u8(a.slot);
        w.u8(static_cast<std::uint8_t>(a.target));
        w.u16(a.cooldown);
        w.u16(a.left);
        text(a.id);
        text(a.title);
        text(a.icon);
    }
    return message(kAbilityBar, w.out);
}

inline std::optional<std::vector<AbilitySlot>> decodeAbilityBar(std::span<const std::uint8_t> payload)
{
    Reader r{payload};
    const std::size_t n = r.u8();
    if (!r.ok || n > kAbilitySlots) {
        return std::nullopt;
    }
    std::vector<AbilitySlot> bar;
    for (std::size_t i = 0; i < n; ++i) {
        AbilitySlot a;
        a.slot = r.u8();
        const std::uint8_t target = r.u8();
        a.cooldown = r.u16();
        a.left = r.u16();
        a.id = r.str().substr(0, kMaxAbilityText);
        a.title = r.str().substr(0, kMaxAbilityText);
        a.icon = r.str().substr(0, kMaxAbilityText);
        if (!r.ok || a.slot >= kAbilitySlots || target > static_cast<std::uint8_t>(AbilityTarget::Hold) ||
            std::ranges::any_of(bar, [&](const AbilitySlot& b) { return b.slot == a.slot; })) {
            return std::nullopt;
        }
        a.target = static_cast<AbilityTarget>(target);
        bar.push_back(std::move(a));
    }
    return bar;
}

inline std::vector<std::uint8_t> abilityUseMessage(const AbilityUse& use)
{
    Writer w;
    w.u8(use.slot);
    w.u8(use.release ? 1 : 0);
    w.u16(use.x);
    w.u16(use.y);
    return message(kUseAbility, w.out);
}

inline std::optional<AbilityUse> decodeAbilityUse(std::span<const std::uint8_t> payload)
{
    Reader r{payload};
    AbilityUse u;
    u.slot = r.u8();
    const std::uint8_t phase = r.u8();
    u.x = r.u16();
    u.y = r.u16();
    if (!r.ok || u.slot >= kAbilitySlots || phase > 1) {
        return std::nullopt;
    }
    u.release = phase == 1;
    return u;
}

/// (Client level 14) A script mode's text overlay (nox.setText, nox.clearText): texts the client's
/// string lookups find before its nox.csf's (strings::StringTable::setOverlay), each already in
/// that client's language. kTextSet's payload: str the key, u8 flags (kTextMore: the text goes on in
/// the next kTextSet, of the same key, which comes right after it), str the text's piece (UTF-8, at
/// most kTextPieceBytes); kTextClear's: str a prefix (the keys starting with it gone; "": every one).
inline constexpr std::uint16_t kTextsLevel = 14;
inline constexpr std::size_t kMaxTextKeyBytes = 64;      ///< a key's bytes at most
inline constexpr std::size_t kMaxTextValueBytes = 4096;  ///< a whole text's bytes at most (a client cuts past it)
inline constexpr std::size_t kTextPieceBytes = 800;      ///< a kTextSet's piece's bytes at most
/// The most keys a mode's overlay holds (nox.setText's limit); a client keeps no more (a new key
/// past them is let go: only a host that isn't ours sends one).
inline constexpr std::size_t kMaxTextKeys = 512;
inline constexpr std::uint8_t kTextMore = 1;
struct TextPiece {
    std::string key;
    bool more = false;
    std::string text; ///< UTF-8
    bool operator==(const TextPiece&) const = default;
};

/// The kTextSet messages of one key's text: one, or a piece of up to kTextPieceBytes each (cut
/// between UTF-8 characters), all but the last kTextMore. The key cut to kMaxTextKeyBytes, the
/// text to kMaxTextValueBytes (between characters). (Bytes that aren't UTF-8, with no character's
/// start in a piece's reach: that piece cut at its bytes, so every piece takes some.)
inline std::vector<std::vector<std::uint8_t>> textSetMessages(std::string_view key, std::string_view text)
{
    key = key.substr(0, kMaxTextKeyBytes);
    text = text.substr(0, util::utf8CutLength(text, kMaxTextValueBytes));
    std::vector<std::vector<std::uint8_t>> out;
    do {
        std::size_t n = util::utf8CutLength(text, kTextPieceBytes);
        if (n == 0) {
            n = std::min(text.size(), kTextPieceBytes);
        }
        const bool more = n < text.size();
        Writer w;
        w.str(key);
        w.u8(more ? kTextMore : 0);
        w.str(text.substr(0, n));
        out.push_back(message(kTextSet, w.out));
        text.remove_prefix(n);
        if (!more) {
            break;
        }
    } while (true);
    return out;
}

/// A kTextSet payload read (bytes past the text left for later versions); none: cut short, or no
/// key. A key past kMaxTextKeyBytes is cut to it, a piece past kTextPieceBytes too.
inline std::optional<TextPiece> decodeTextSet(std::span<const std::uint8_t> payload)
{
    Reader r{payload};
    TextPiece t;
    t.key = r.str();
    t.more = (r.u8() & kTextMore) != 0;
    t.text = r.str();
    if (!r.ok || t.key.empty()) {
        return std::nullopt;
    }
    t.key.resize(std::min(t.key.size(), kMaxTextKeyBytes));
    t.text.resize(std::min(t.text.size(), kTextPieceBytes));
    return t;
}

inline std::vector<std::uint8_t> textClearMessage(std::string_view prefix)
{
    Writer w;
    w.str(prefix.substr(0, kMaxTextKeyBytes));
    return message(kTextClear, w.out);
}

/// A kTextClear payload read: its prefix ("" every key); none: cut short.
inline std::optional<std::string> decodeTextClear(std::span<const std::uint8_t> payload)
{
    Reader r{payload};
    std::string prefix = r.str();
    if (!r.ok) {
        return std::nullopt;
    }
    prefix.resize(std::min(prefix.size(), kMaxTextKeyBytes));
    return prefix;
}

/// (Client level 15) A script mode's line about a player's character (nox.characterNote): kept by
/// the client in the .plr of the character it joined with, shown on its character screens. kCharacterNote's
/// payload: str the line (UTF-8, at most kMaxCharacterNoteBytes). The client treats it as
/// untrusted: cut and cleaned again (character_notes.hpp's cleanText), shown as plain text.
inline constexpr std::uint16_t kCharacterNoteLevel = 15;
inline constexpr std::size_t kMaxCharacterNoteBytes = 80;

inline std::vector<std::uint8_t> characterNoteMessage(std::string_view line)
{
    Writer w;
    w.str(line.substr(0, util::utf8CutLength(line, kMaxCharacterNoteBytes))); // (cut between UTF-8 characters)
    return message(kCharacterNote, w.out);
}

/// A kCharacterNote payload read, its line as sent (cut to kMaxCharacterNoteBytes; bytes past it
/// left for later versions); none: cut short.
inline std::optional<std::string> decodeCharacterNote(std::span<const std::uint8_t> payload)
{
    Reader r{payload};
    std::string line = r.str();
    if (!r.ok) {
        return std::nullopt;
    }
    line.resize(std::min(line.size(), kMaxCharacterNoteBytes));
    return line;
}

/// (Client level 18) A player's mod abilities beyond the strip: up to kMaxGranted, each slot sent
/// as it changes (kAbilitySet, kAbilityGone) in place of kAbilityBar, the strip the first
/// kAbilitySlots of them; the spell book's mod tab lists them, and the quickbar holds them
/// (client::kModAbilityTag) and uses them by id (kUseAbilityId). kModCharacter: whether the
/// player's character is the mod's own (its client keeps their bar places between games).
inline constexpr std::uint16_t kModAbilityLevel = 18;
inline constexpr std::size_t kMaxGranted = 24;
inline constexpr std::uint8_t kNoBarPlace = 0xFF;
struct AbilitySet {
    AbilitySlot ability; ///< (its slot 0 to kMaxGranted - 1)
    std::uint8_t barSet = kNoBarPlace;  ///< 0-4; kNoBarPlace: none
    std::uint8_t barSlot = kNoBarPlace; ///< 0-4; kNoBarPlace: the set's first empty
    bool operator==(const AbilitySet&) const = default;
};
struct AbilityUseId {
    std::string id;
    bool release = false;
    std::uint16_t x = 0, y = 0;
    bool operator==(const AbilityUseId&) const = default;
};

inline std::vector<std::uint8_t> abilitySetMessage(const AbilitySet& s)
{
    Writer w;
    const AbilitySlot& a = s.ability;
    const auto text = [&](const std::string& t) { w.str(std::string_view(t).substr(0, kMaxAbilityText)); };
    w.u8(a.slot);
    w.u8(static_cast<std::uint8_t>(a.target));
    w.u16(a.cooldown);
    w.u16(a.left);
    text(a.id);
    text(a.title);
    text(a.icon);
    w.u8(s.barSet);
    w.u8(s.barSlot);
    return message(kAbilitySet, w.out);
}

/// A kAbilitySet payload read; none: cut short, a slot past kMaxGranted, a target past Hold, an
/// empty id, or a bar place out of its range. Texts past kMaxAbilityText are cut to it; bytes past
/// the place left for later versions.
inline std::optional<AbilitySet> decodeAbilitySet(std::span<const std::uint8_t> payload)
{
    Reader r{payload};
    AbilitySet s;
    AbilitySlot& a = s.ability;
    a.slot = r.u8();
    const std::uint8_t target = r.u8();
    a.cooldown = r.u16();
    a.left = r.u16();
    a.id = r.str().substr(0, kMaxAbilityText);
    a.title = r.str().substr(0, kMaxAbilityText);
    a.icon = r.str().substr(0, kMaxAbilityText);
    s.barSet = r.u8();
    s.barSlot = r.u8();
    if (!r.ok || a.slot >= kMaxGranted || target > static_cast<std::uint8_t>(AbilityTarget::Hold) || a.id.empty() ||
        (s.barSet != kNoBarPlace && s.barSet > 4) || (s.barSlot != kNoBarPlace && s.barSlot > 4)) {
        return std::nullopt;
    }
    a.target = static_cast<AbilityTarget>(target);
    return s;
}

inline std::vector<std::uint8_t> abilityGoneMessage(std::uint8_t slot)
{
    const std::uint8_t b[1] = {slot};
    return message(kAbilityGone, b);
}

/// A kAbilityGone payload read: the slot (kNoBarPlace's 0xFF: every one); none: cut short or a slot
/// past kMaxGranted.
inline std::optional<std::uint8_t> decodeAbilityGone(std::span<const std::uint8_t> payload)
{
    if (payload.empty() || (payload[0] >= kMaxGranted && payload[0] != 0xFF)) {
        return std::nullopt;
    }
    return payload[0];
}

inline std::vector<std::uint8_t> abilityUseIdMessage(const AbilityUseId& use)
{
    Writer w;
    w.str(std::string_view(use.id).substr(0, kMaxAbilityText));
    w.u8(use.release ? 1 : 0);
    w.u16(use.x);
    w.u16(use.y);
    return message(kUseAbilityId, w.out);
}

/// A kUseAbilityId payload read (bytes past it left for later versions); none: cut short, an id
/// empty or past kMaxAbilityText, or a phase past 1.
inline std::optional<AbilityUseId> decodeAbilityUseId(std::span<const std::uint8_t> payload)
{
    Reader r{payload};
    AbilityUseId u;
    u.id = r.str();
    const std::uint8_t phase = r.u8();
    u.x = r.u16();
    u.y = r.u16();
    if (!r.ok || u.id.empty() || u.id.size() > kMaxAbilityText || phase > 1) {
        return std::nullopt;
    }
    u.release = phase == 1;
    return u;
}

struct ModCharacter {
    bool own = false;
    std::string mod; ///< the mode's id
    bool operator==(const ModCharacter&) const = default;
};
inline constexpr std::size_t kMaxModIdBytes = 32;

inline std::vector<std::uint8_t> modCharacterMessage(const ModCharacter& m)
{
    Writer w;
    w.u8(m.own ? 1 : 0);
    w.str(std::string_view(m.mod).substr(0, kMaxModIdBytes));
    return message(kModCharacter, w.out);
}

/// A kModCharacter payload read (other flag bits, and bytes past the id, left for later
/// versions); none: cut short, or an id that isn't 1-32 of a-z, 0-9 and _.
inline std::optional<ModCharacter> decodeModCharacter(std::span<const std::uint8_t> payload)
{
    Reader r{payload};
    ModCharacter m;
    m.own = (r.u8() & 1) != 0;
    m.mod = r.str();
    if (!r.ok || m.mod.empty() || m.mod.size() > kMaxModIdBytes ||
        !std::ranges::all_of(m.mod, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; })) {
        return std::nullopt;
    }
    return m;
}

} // namespace nox::modes::script::uimsg

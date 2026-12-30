// MSG_NOXCPP_MATCHSTATS (0xFA): what each player did in this match, for the scoreboard's Match Stats
// page. From the server alone, only to a client of level 21 or above (lobby::kMatchStatsLevel),
// reliable. Framed as every noxcpp message: {0xFA, u8 sub, u16 the rest's length, the rest}.
//
//   0 kBegin: u8 flags (kCountsMonsters, kOneSide, kVersus). The numbers start afresh: every row is 0. Sent as
//             a client is ready on a map, and when the server's numbers are cleared in the middle of one.
//   1 kRows:  rows to the message's end, each {u16 net code, u16 which of its numbers follow (bit n:
//             Field n), then those in order, each a varint (7 bits a byte, the low ones first, 5 bytes
//             at most)}. The numbers are totals, not changes, so one told twice does no harm. A number
//             a client doesn't know (a later server's) is read over.
//
// A player's row goes with it (MSG_PLAYER_QUIT).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <vector>

namespace nox::net::matchstats {

inline constexpr std::uint8_t kBegin = 0;
inline constexpr std::uint8_t kRows = 1;

/// kBegin's flags: monsters are part of this game (a quest, the campaign, a mod's mode); everyone is
/// on one side (no teams to compare); players against each other, with a winner in the end (the
/// original's own such modes, and a mod's that plays as one of them): the page opens by itself then.
inline constexpr std::uint8_t kCountsMonsters = 1;
inline constexpr std::uint8_t kOneSide = 2;
inline constexpr std::uint8_t kVersus = 4;

enum class Field : std::uint8_t {
    Kills,       ///< players killed (not a team mate, not itself)
    Assists,     ///< as the kill feed names them
    Deaths,
    DamageDone,  ///< health taken off enemies, players and creatures, by it and all that is its own
    DamageTaken, ///< health it lost
    Healed,      ///< health its spells and potions gave back, to itself and its friends
    Monsters,    ///< creatures killed
    Scored,      ///< flags captured, or goals
    Returns,     ///< its own flag brought home
    Held,        ///< seconds with a flag, the ball or a crown
    Count
};
inline constexpr std::size_t kFields = static_cast<std::size_t>(Field::Count);

struct Row {
    std::array<std::uint32_t, kFields> value{};
    std::uint32_t& operator[](Field f) { return value[static_cast<std::size_t>(f)]; }
    std::uint32_t operator[](Field f) const { return value[static_cast<std::size_t>(f)]; }
    bool operator==(const Row&) const = default;
};

/// The numbers of `now` that differ from `before`, a bit each.
std::uint16_t changed(const Row& before, const Row& now);

std::vector<std::uint8_t> encodeBegin(std::uint8_t flags);

/// kRows messages, as many as the rows need (kRowsPerMessage each: always within a reliable packet).
inline constexpr std::size_t kRowsPerMessage = 16;
class RowsWriter {
public:
    /// The `fields` of `row` for the player `netCode`; nothing for no fields.
    void add(std::uint16_t netCode, std::uint16_t fields, const Row& row);
    std::vector<std::vector<std::uint8_t>> take();

private:
    std::vector<std::vector<std::uint8_t>> messages_;
    std::size_t rows_ = 0; ///< in the last message
};

/// A client's copy.
class Table {
public:
    static constexpr std::size_t kMaxRows = 64;

    /// Takes a message (from its 0xFA on). A damaged one changes nothing: false.
    bool read(std::span<const std::uint8_t> message);
    /// The server sends the numbers (a kBegin since the start of this map).
    bool on() const noexcept { return on_; }
    std::uint8_t flags() const noexcept { return flags_; }
    /// A player's numbers (all 0 for one never told of).
    Row row(std::uint16_t netCode) const;
    void forget(std::uint16_t netCode) { rows_.erase(netCode); }
    void clear() { *this = {}; }

private:
    bool on_ = false;
    std::uint8_t flags_ = 0;
    std::map<std::uint16_t, Row> rows_;
};

} // namespace nox::net::matchstats

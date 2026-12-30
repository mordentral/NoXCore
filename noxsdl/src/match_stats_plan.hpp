// What the scoreboard's Match Stats page shows, and where: the columns for the game's mode, who stands
// in which block and in what order, the three names at the foot, and a layout that always fits the room
// it's given: the text is made smaller, heads go on two lines, blocks stand side by side, and only then
// the least needed columns go. No SDL here (the tests use it); drawing is match_stats_page.cpp's.
#pragma once

#include "noxcore/client/world.hpp"
#include "noxcore/net/match_stats.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace noxsdl::matchstats {

using Field = nox::net::matchstats::Field;
using Row = nox::net::matchstats::Row;

enum class Col : std::uint8_t {
    Player, Class, Score, Lives, Captures, Goals, Returns, Carried, WithBall, Crowned, Monsters, Kills, Assists, Deaths,
    DamageDone, DamageTaken, Healed, Ping
};

struct Player {
    std::string name;
    std::string className;
    std::uint32_t team = 0;
    std::int32_t score = 0;  ///< its lessons
    std::int32_t deaths = 0; ///< as the server's own board has them (elimination's lives used)
    int lives = 0;           ///< a quest's
    int ping = 0;
    bool out = false; ///< eliminated
    bool us = false;
    Row row;

    bool operator==(const Player&) const = default;
};
struct Team {
    std::uint32_t id = 0;
    std::string name;
    std::uint8_t color = 0;
    std::int32_t score = 0;

    bool operator==(const Team&) const = default;
};
struct Game {
    std::uint32_t flags = 0;    ///< the game's (its mode)
    std::uint8_t counts = 0;    ///< the server's kBegin flags
    int limit = 0;              ///< lessons, or elimination's lives
    bool result = false;        ///< who won is said under the title
    std::vector<Player> players; ///< those playing (no observers)
    std::vector<Team> teams;

    bool operator==(const Game&) const = default;
};

/// How a match ended.
struct Result {
    enum class Kind : std::uint8_t { Unknown, Player, Team, Draw } kind = Kind::Unknown;
    std::string name;       ///< the winner's (a team's can be empty: its colour's then)
    std::uint8_t color = 0; ///< a team's

    bool operator==(const Result&) const = default;
};
/// The last winner message's, asked as it comes: the winner may leave. Unknown: a player we don't know.
Result resultOf(const nox::client::World& world);

/// The columns, left to right.
std::vector<Col> columnsFor(const Game& game);

/// A cell's number (a time in seconds), or none (a name).
std::optional<std::int64_t> number(const Game& game, const Player& p, Col c);
bool isTime(Col c);
/// Whether a column adds up to something in a team's row.
bool totalled(Col c);
std::string timeText(std::int64_t seconds);
std::string numberText(std::int64_t n, std::string_view thousands);

/// The value shown in gold in each of `cols`: the most anyone has, none when that's 0 or everyone has the
/// same (nor in a column where more is no better).
std::vector<std::optional<std::int64_t>> bestValues(const Game& game, const std::vector<Col>& cols);

struct Block {
    int team = -1;            ///< in Game::teams; none: no heading, no total
    std::vector<int> players; ///< in Game::players, best first
    bool total = false;

    bool operator==(const Block&) const = default;
};
/// A block for each team with its best first, the leading team first; one for everyone in a game without
/// teams or with everyone on one side.
std::vector<Block> blocksFor(const Game& game);

/// The names at the foot.
enum class Award : std::uint8_t { FlagRunner, TopScorer, LongestReign, MostKills, MostMonsters, MostDamage, BestHelper, MostHealed };
struct AwardLine {
    Award what = Award::MostDamage;
    int player = 0;
    bool operator==(const AwardLine&) const = default;
};
/// At most three; one nobody earned left out, and none at all for a player alone.
std::vector<AwardLine> awardsFor(const Game& game);

/// How wide a string is at a text size (pixels), in the page's text.
using Measure = std::function<float(std::string_view, int)>;

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    float right() const { return x + w; }
    float bottom() const { return y + h; }
};
struct PlacedColumn {
    Col col = Col::Player;
    std::vector<std::string> head; ///< its heading's lines
    float x = 0;                   ///< its left edge (names), or its right edge (numbers), from the block's left
    float width = 0;
};
struct PlacedBlock {
    Block block;
    Rect box;
};
struct Layout {
    float unit = 1; ///< a game pixel's size here: the text is 12.7 of them
    int text = 0;   ///< the rows' text size, and the others'
    int small = 0;
    int name = 0;
    int title = 0;
    int result = 0;
    Rect panel;
    float titleY = 0;
    float resultY = 0; ///< (Game::result)
    float subtitleY = 0;
    std::vector<PlacedColumn> columns;
    std::vector<PlacedBlock> blocks;
    float headingH = 0; ///< a team's heading above its columns' heads (0: none)
    float headLineH = 0;
    float headH = 0;
    float rowH = 0;
    float totalH = 0;
    std::vector<AwardLine> awards;
    float awardsY = 0;
    float hintY = 0;
    int unshown = 0; ///< players there was no room for at all (never, on a screen the game runs on)
};

/// The words a layout measures.
struct Words {
    std::function<std::string(Col)> head;
    std::string thousands;
};

/// The page laid out in `room` (screen pixels) at the HUD's `scale`.
Layout layOut(const Game& game, const Rect& room, float scale, const Words& words, const Measure& measure);

/// A heading on two lines, broken at the space nearest its middle (one line without a space).
std::vector<std::string> twoLines(const std::string& head);

} // namespace noxsdl::matchstats

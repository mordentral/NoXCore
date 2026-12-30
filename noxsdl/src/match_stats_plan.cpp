// The Match Stats page's columns, order and layout (match_stats_plan.hpp).
#include "match_stats_plan.hpp"

#include "text_fit.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace noxsdl::matchstats {

namespace {

// The game's mode bits.
constexpr std::uint32_t kKing = 0x10;
constexpr std::uint32_t kCtf = 0x20;
constexpr std::uint32_t kFlagBall = 0x40;
constexpr std::uint32_t kArena = 0x100;
constexpr std::uint32_t kElimination = 0x400;
constexpr std::uint32_t kQuest = 0x1000;

bool oneSide(const Game& g) { return (g.counts & nox::net::matchstats::kOneSide) != 0; }
bool monstersCount(const Game& g) { return (g.counts & nox::net::matchstats::kCountsMonsters) != 0; }

bool anyone(const Game& g, Field f)
{
    return std::ranges::any_of(g.players, [&](const Player& p) { return p.row[f] != 0; });
}

/// The player with the most by `key`, the first in `order`'s blocks among equals; none when it's 0.
template <class Key>
std::optional<int> most(const Game& g, const std::vector<int>& order, const Key& key)
{
    std::optional<int> best;
    for (const int i : order) {
        const auto k = key(g.players[static_cast<std::size_t>(i)]);
        if (k > decltype(k){} && (!best || k > key(g.players[static_cast<std::size_t>(*best)]))) {
            best = i;
        }
    }
    return best;
}

} // namespace

Result resultOf(const nox::client::World& world)
{
    const auto& game = world.game();
    Result r;
    if (game.overKind == 0x58) { // (a player's win; the others are teams')
        if (const auto p = world.players().find(game.overWinner); game.overWinner == 0) {
            r.kind = Result::Kind::Draw;
        } else if (p != world.players().end()) {
            r = {Result::Kind::Player, p->second.name, 0};
        }
    } else if (game.overKind != 0) {
        if (const auto t = world.teams().find(game.overWinner); game.overWinner != 0 && t != world.teams().end()) {
            r = {Result::Kind::Team, t->second.name, t->second.color};
        } else {
            r.kind = Result::Kind::Draw; // (as the original reads it)
        }
    }
    return r;
}

std::vector<Col> columnsFor(const Game& g)
{
    std::vector<Col> c{Col::Player, Col::Class};
    if (g.flags & kCtf) {
        c.insert(c.end(), {Col::Captures, Col::Returns, Col::Carried});
    } else if (g.flags & kFlagBall) {
        c.insert(c.end(), {Col::Goals, Col::WithBall});
    } else if (g.flags & kKing) {
        c.insert(c.end(), {Col::Score, Col::Crowned});
    } else if (g.flags & kElimination) {
        if (g.limit > 0) {
            c.push_back(Col::Lives);
        }
    } else if (g.flags & kQuest) {
        c.push_back(Col::Lives);
    } else if ((g.flags & kArena) && !oneSide(g)) {
        // The score: when it isn't just the kills over again (an assist's point, one's own death's).
        const bool differs = std::ranges::any_of(
            g.players, [&](const Player& p) { return p.score != (monstersCount(g) ? 0 : static_cast<std::int64_t>(p.row[Field::Kills])); });
        if (differs) {
            c.push_back(Col::Score);
        }
    }
    const bool fought = anyone(g, Field::Kills) || anyone(g, Field::Assists);
    if (monstersCount(g) && (oneSide(g) || !fought || anyone(g, Field::Monsters))) {
        c.push_back(Col::Monsters);
    }
    if (!monstersCount(g) || fought) {
        c.push_back(Col::Kills);
        c.push_back(Col::Assists);
    }
    c.insert(c.end(), {Col::Deaths, Col::DamageDone, Col::DamageTaken, Col::Healed, Col::Ping});
    return c;
}

std::optional<std::int64_t> number(const Game& g, const Player& p, Col c)
{
    switch (c) {
    case Col::Player:
    case Col::Class: return std::nullopt;
    case Col::Score: return p.score;
    case Col::Lives: return (g.flags & kElimination) ? std::max(0, g.limit - p.deaths) : p.lives;
    case Col::Captures:
    case Col::Goals: return p.row[Field::Scored];
    case Col::Returns: return p.row[Field::Returns];
    case Col::Carried:
    case Col::WithBall:
    case Col::Crowned: return p.row[Field::Held];
    case Col::Monsters: return p.row[Field::Monsters];
    case Col::Kills: return p.row[Field::Kills];
    case Col::Assists: return p.row[Field::Assists];
    case Col::Deaths: return p.row[Field::Deaths];
    case Col::DamageDone: return p.row[Field::DamageDone];
    case Col::DamageTaken: return p.row[Field::DamageTaken];
    case Col::Healed: return p.row[Field::Healed];
    case Col::Ping: return p.ping;
    }
    return std::nullopt;
}

bool isTime(Col c) { return c == Col::Carried || c == Col::WithBall || c == Col::Crowned; }

bool totalled(Col c) { return c != Col::Player && c != Col::Class && c != Col::Ping; }

std::string timeText(std::int64_t seconds)
{
    const std::int64_t s = seconds % 60;
    return std::to_string(seconds / 60) + (s < 10 ? ":0" : ":") + std::to_string(s);
}

std::string numberText(std::int64_t n, std::string_view thousands)
{
    std::string digits = std::to_string(n < 0 ? -n : n);
    for (std::size_t at = digits.size(); at > 3;) {
        at -= 3;
        digits.insert(at, thousands);
    }
    return n < 0 ? "-" + digits : digits;
}

std::vector<std::optional<std::int64_t>> bestValues(const Game& g, const std::vector<Col>& cols)
{
    std::vector<std::optional<std::int64_t>> best(cols.size());
    for (std::size_t i = 0; i < cols.size(); ++i) {
        const Col c = cols[i];
        if (!totalled(c) || c == Col::Deaths || c == Col::DamageTaken) {
            continue;
        }
        std::int64_t high = std::numeric_limits<std::int64_t>::min();
        std::int64_t low = std::numeric_limits<std::int64_t>::max();
        for (const Player& p : g.players) {
            const std::int64_t v = number(g, p, c).value_or(0);
            high = std::max(high, v);
            low = std::min(low, v);
        }
        if (high > 0 && low < high) {
            best[i] = high;
        }
    }
    return best;
}

std::vector<Block> blocksFor(const Game& g)
{
    const bool elimination = (g.flags & kElimination) != 0;
    const auto better = [&](int a, int b) {
        const Player& p = g.players[static_cast<std::size_t>(a)];
        const Player& q = g.players[static_cast<std::size_t>(b)];
        // As the original board: by lessons, elimination by deaths, fewest first; then by what they did.
        if (elimination && p.deaths != q.deaths) {
            return p.deaths < q.deaths;
        }
        if (!elimination && p.score != q.score) {
            return p.score > q.score;
        }
        const auto kills = [](const Player& o) { return o.row[Field::Kills] + o.row[Field::Monsters]; };
        return kills(p) != kills(q) ? kills(p) > kills(q) : p.row[Field::DamageDone] > q.row[Field::DamageDone];
    };
    std::vector<int> teams(g.teams.size());
    for (std::size_t i = 0; i < teams.size(); ++i) {
        teams[i] = static_cast<int>(i);
    }
    std::ranges::stable_sort(teams, [&](int a, int b) {
        const auto s = [&](int t) { return g.teams[static_cast<std::size_t>(t)].score; };
        return elimination ? s(a) < s(b) : s(a) > s(b);
    });
    std::vector<Block> out;
    Block rest;
    if (!oneSide(g) && g.teams.size() > 1) {
        for (const int t : teams) {
            Block b;
            b.team = t;
            b.total = true;
            for (std::size_t i = 0; i < g.players.size(); ++i) {
                if (g.players[i].team == g.teams[static_cast<std::size_t>(t)].id) {
                    b.players.push_back(static_cast<int>(i));
                }
            }
            if (!b.players.empty()) {
                std::ranges::stable_sort(b.players, better);
                out.push_back(std::move(b));
            }
        }
    }
    for (std::size_t i = 0; i < g.players.size(); ++i) {
        const bool placed = std::ranges::any_of(out, [&](const Block& b) { return std::ranges::find(b.players, static_cast<int>(i)) != b.players.end(); });
        if (!placed) {
            rest.players.push_back(static_cast<int>(i));
        }
    }
    if (!rest.players.empty()) {
        std::ranges::stable_sort(rest.players, better);
        out.push_back(std::move(rest));
    }
    return out;
}

std::vector<AwardLine> awardsFor(const Game& g)
{
    std::vector<AwardLine> out;
    if (g.players.size() < 2) {
        return out;
    }
    std::vector<int> order;
    for (const Block& b : blocksFor(g)) {
        order.insert(order.end(), b.players.begin(), b.players.end());
    }
    const auto add = [&](Award what, const std::optional<int>& who) {
        if (who) {
            out.push_back({what, *who});
        }
    };
    const auto pair = [](Field a, Field b) { return [a, b](const Player& p) { return std::pair(p.row[a], p.row[b]); }; };
    const auto one = [](Field a) { return [a](const Player& p) { return p.row[a]; }; };
    if (g.flags & kCtf) {
        add(Award::FlagRunner, most(g, order, pair(Field::Scored, Field::Held)));
    } else if (g.flags & kFlagBall) {
        add(Award::TopScorer, most(g, order, pair(Field::Scored, Field::Held)));
    } else if (g.flags & kKing) {
        add(Award::LongestReign, most(g, order, one(Field::Held)));
    } else if (monstersCount(g) && (oneSide(g) || !anyone(g, Field::Kills))) {
        add(Award::MostMonsters, most(g, order, one(Field::Monsters)));
    } else {
        add(Award::MostKills, most(g, order, one(Field::Kills)));
    }
    add(Award::MostDamage, most(g, order, one(Field::DamageDone)));
    if (anyone(g, Field::Assists)) {
        add(Award::BestHelper, most(g, order, pair(Field::Assists, Field::Healed)));
    } else {
        add(Award::MostHealed, most(g, order, one(Field::Healed)));
    }
    return out;
}

std::vector<std::string> twoLines(const std::string& head)
{
    std::optional<std::size_t> cut;
    const auto off = [&](std::size_t at) { return at > head.size() / 2 ? at - head.size() / 2 : head.size() / 2 - at; };
    for (std::size_t at = head.find(' '); at != std::string::npos; at = head.find(' ', at + 1)) {
        if (!cut || off(at) < off(*cut)) {
            cut = at;
        }
    }
    if (!cut) {
        return {head};
    }
    return {head.substr(0, *cut), head.substr(*cut + 1)};
}

namespace {

/// One way to lay the page out.
struct Way {
    float size = 1;       ///< the text against its full size
    std::size_t gone = 0; ///< how many of kLeastNeeded are left out
    bool beside = false;  ///< the blocks in two columns
    bool stacked = false; ///< the columns' heads on two lines
    bool tight = false;   ///< the rows closer
    bool awards = true;
    bool totals = true;
    float cost = 0; ///< the lowest that fits is taken
};

/// The columns that go first when there isn't room, one more each time.
constexpr Col kLeastNeeded[] = {Col::Class, Col::Ping, Col::DamageTaken, Col::Healed, Col::Returns, Col::Assists, Col::Score, Col::DamageDone};
constexpr float kSmallest = 0.42f;
constexpr float kClearCost = 40; ///< what keeping off the HUD's corners may cost
constexpr int kLeastText = 8; // pixels

constexpr float kTextUnits = 12.7f; // the rows' text, in game pixels
constexpr float kSmallUnits = 10.7f;
constexpr float kNameUnits = 14.7f;
constexpr float kTitleUnits = 22.7f;
constexpr float kResultUnits = 17.7f;
constexpr float kResultHigh = 22; // its line

const std::vector<Way>& ways()
{
    static const std::vector<Way> all = [] {
        std::vector<Way> v;
        for (float size = 1.0f; size >= kSmallest; size -= 0.04f) {
            for (std::size_t gone = 0; gone <= std::size(kLeastNeeded); ++gone) {
                for (int bits = 0; bits < 32; ++bits) {
                    Way w{size, gone, (bits & 1) != 0, (bits & 2) != 0, (bits & 4) != 0, (bits & 8) == 0, (bits & 16) == 0, 0};
                    // (Small text costs more the smaller it gets.)
                    w.cost = (1 - size) * 100 + (size < 0.7f ? (0.7f - size) * 150 : 0) + static_cast<float>(gone) * 16 + (w.beside ? 4 : 0) +
                             (w.stacked ? 2 : 0) + (w.tight ? 5 : 0) + (w.awards ? 0 : 14) + (w.totals ? 0 : 30);
                    v.push_back(w);
                }
            }
        }
        std::ranges::stable_sort(v, {}, &Way::cost);
        return v;
    }();
    return all;
}

} // namespace

Layout layOut(const Game& g, const Rect& room, float scale, const Words& words, const Measure& measure)
{
    const std::vector<Col> all = columnsFor(g);
    std::vector<Block> blocks = blocksFor(g);
    const std::vector<AwardLine> awards = awardsFor(g);
    bool sums = std::ranges::any_of(blocks, &Block::total);
    bool headings = std::ranges::any_of(blocks, [](const Block& b) { return b.team >= 0; });

    // The columns' widths at the full size, in game pixels: they shrink with the text.
    const int text = std::max(kLeastText, static_cast<int>(std::lround(kTextUnits * scale)));
    const int small = std::max(kLeastText, static_cast<int>(std::lround(kSmallUnits * scale)));
    struct Widths {
        float value = 0, head = 0, stacked = 0;
        std::vector<std::string> one, two; ///< its heading, on one line and on two
    };
    std::vector<Widths> widths;
    for (const Col c : all) {
        Widths w;
        const std::string head = words.head(c);
        w.head = measure(head, small);
        w.one = {head};
        w.two = twoLines(head);
        for (const std::string& line : w.two) {
            w.stacked = std::max(w.stacked, measure(line, small));
        }
        for (const Block& b : blocks) {
            std::int64_t total = 0;
            for (const int i : b.players) {
                const Player& p = g.players[static_cast<std::size_t>(i)];
                const auto n = number(g, p, c);
                total += n.value_or(0);
                w.value = std::max(w.value, measure(n ? isTime(c) ? timeText(*n) : numberText(*n, words.thousands) : c == Col::Player ? p.name : p.className, text));
            }
            if (b.total && totalled(c)) {
                w.value = std::max(w.value, measure(isTime(c) ? timeText(total) : numberText(total, words.thousands), text));
            }
        }
        if (c == Col::Player) {
            w.value = std::clamp(w.value, 6.0f * static_cast<float>(text), 9.5f * static_cast<float>(text)); // (a longer one is cut)
        }
        widths.push_back(std::move(w));
    }

    Layout l;
    // The page keeps off the HUD's corners (the health at the right among them) while the text needn't get much
    // smaller for it; else it takes the whole room.
    const float clear = room.w - 136 * scale;
    float most = clear;
    const auto tryWay = [&](const Way& way) {
        l = {};
        const float u = scale * way.size;
        l.unit = u;
        const auto size = [&](float units) { return std::max(1, static_cast<int>(std::floor(units * u))); };
        l.text = size(kTextUnits);
        l.small = size(kSmallUnits);
        l.name = size(kNameUnits);
        l.title = size(kTitleUnits);
        l.result = size(kResultUnits);
        l.headingH = headings ? 27 * u : 0;
        l.headLineH = 11.5f * u;
        l.headH = (way.stacked ? 2 : 1) * l.headLineH + 6 * u;
        l.rowH = (way.tight ? 15.0f : 18.7f) * u;
        l.awards = way.awards ? awards : std::vector<AwardLine>{};
        const float pad = 14 * u;
        const float gap = (way.tight ? 11.0f : 14.0f) * u; // between columns
        const float between = (way.tight ? 6.0f : 12.0f) * u;
        const float aside = 22 * u; // between blocks side by side

        const auto& last = kLeastNeeded + way.gone;
        float width = 0;
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (std::find(kLeastNeeded, last, all[i]) != last) {
                continue;
            }
            PlacedColumn c;
            c.col = all[i];
            c.head = way.stacked ? widths[i].two : widths[i].one;
            c.width = std::max(widths[i].value, way.stacked ? widths[i].stacked : widths[i].head) * way.size;
            width += c.width + (l.columns.empty() ? 0 : gap);
            l.columns.push_back(std::move(c));
        }
        l.totalH = sums && way.totals ? 20 * u : 0;

        // The blocks in one column or two; one block alone is cut in two halves.
        std::vector<std::vector<Block>> stacks;
        if (!way.beside) {
            stacks.push_back(blocks);
        } else if (blocks.size() == 1) {
            const auto& p = blocks[0].players;
            if (p.size() < 2) {
                return false;
            }
            const auto half = static_cast<std::ptrdiff_t>((p.size() + 1) / 2);
            Block left = blocks[0], right = blocks[0];
            left.players.assign(p.begin(), p.begin() + half);
            right.players.assign(p.begin() + half, p.end());
            left.total = false;
            stacks = {{left}, {right}};
        } else {
            // (Two by two, the leading teams on top.)
            stacks.resize(2);
            for (std::size_t i = 0; i < blocks.size(); ++i) {
                stacks[i % 2].push_back(blocks[i]);
            }
        }
        const auto blockH = [&](const Block& b) {
            return l.headingH + l.headH + static_cast<float>(b.players.size()) * l.rowH + (b.total ? l.totalH : 0);
        };
        float tallest = 0;
        for (const auto& stack : stacks) {
            float h = 0;
            for (const Block& b : stack) {
                h += blockH(b) + (h > 0 ? between : 0);
            }
            tallest = std::max(tallest, h);
        }
        const float resultH = g.result ? kResultHigh * u : 0;
        const float topH = 10 * u + 27 * u + resultH + 17 * u;
        const float awardsH = l.awards.empty() ? 0 : 62 * u;
        const float hintH = 20 * u;
        const float height = topH + tallest + awardsH + hintH;
        const auto n = static_cast<float>(stacks.size());
        const float wide = n * width + (n - 1) * aside + 2 * pad;
        if (wide > most || height > room.h) {
            return false;
        }
        // Room to spare goes between the columns, up to a page that still reads as a table.
        const float spare = std::min(clear, std::max(wide * 1.14f, 420 * scale * way.size)) - wide;
        const float more = spare > 0 && l.columns.size() > 1 ? spare / (n * static_cast<float>(l.columns.size() - 1)) : 0;
        const float blockW = width + more * static_cast<float>(l.columns.size() - 1);
        float x = 0;
        for (PlacedColumn& c : l.columns) {
            const bool left = c.col == Col::Player || c.col == Col::Class;
            c.x = left ? x : x + c.width;
            x += c.width + gap + more;
        }
        const float pw = n * blockW + (n - 1) * aside + 2 * pad;
        l.panel = {std::floor(room.x + (room.w - pw) / 2), std::floor(room.y + (room.h - height) / 2), std::floor(pw), std::floor(height)};
        l.titleY = l.panel.y + 9 * u;
        l.resultY = l.titleY + 26 * u;
        l.subtitleY = l.resultY + resultH;
        for (std::size_t s = 0; s < stacks.size(); ++s) {
            float y = l.panel.y + topH;
            for (Block& b : stacks[s]) {
                const float h = blockH(b);
                b.total = b.total && way.totals;
                l.blocks.push_back({b, {l.panel.x + pad + static_cast<float>(s) * (blockW + aside), y, blockW, h}});
                y += h + between;
            }
        }
        l.awardsY = l.panel.y + topH + tallest + 6 * u;
        l.hintY = l.panel.bottom() - 16 * u;
        return true;
    };
    const auto anyWayUnder = [&](float cost) {
        return std::ranges::any_of(ways(), [&](const Way& way) {
            return way.cost < cost && way.size * kTextUnits * scale >= static_cast<float>(kLeastText) && (way.awards || !awards.empty()) && (way.totals || sums) &&
                   tryWay(way);
        });
    };
    const auto anyWay = [&] {
        most = clear;
        if (anyWayUnder(kClearCost)) {
            return true;
        }
        most = room.w;
        return anyWayUnder(std::numeric_limits<float>::max());
    };
    if (anyWay()) {
        return l;
    }
    if (headings) {
        // (Many small teams on a small screen: everyone in one list, the names in their teams' colours.)
        Block one;
        for (const Block& b : blocks) {
            one.players.insert(one.players.end(), b.players.begin(), b.players.end());
        }
        blocks = {std::move(one)};
        headings = sums = false;
        if (anyWay()) {
            return l;
        }
    }
    // Nothing fits (a sliver of a window): the smallest, only the rows there is room for.
    Way least{kSmallest, std::size(kLeastNeeded), false, true, true, false, false, 0};
    if (!tryWay(least)) {
        l.columns.resize(std::min<std::size_t>(l.columns.size(), 1));
        l.panel = room;
        l.blocks.clear();
        l.awards.clear();
        l.unshown = static_cast<int>(g.players.size());
        l.titleY = room.y;
        l.resultY = l.subtitleY = l.hintY = room.bottom();
    }
    return l;
}

} // namespace noxsdl::matchstats

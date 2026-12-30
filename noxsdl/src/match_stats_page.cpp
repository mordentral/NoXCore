// The Match Stats page (match_stats_page.hpp): the match gathered from the client's world, and its drawing.
#include "match_stats_page.hpp"

#include "accessibility.hpp"
#include "draw_box.hpp"
#include "text_fit.hpp"

#include "noxcore/client/inform_text.hpp"
#include "noxcore/strings/l10n.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace noxsdl {

namespace {

using matchstats::Award;
using matchstats::Col;
using matchstats::Field;
using matchstats::Result;

constexpr SDL_Color kGold{236, 200, 110, 255};
constexpr SDL_Color kDim{150, 150, 158, 255};
constexpr SDL_Color kWhite{226, 226, 230, 255};
constexpr SDL_Color kRule{96, 84, 62, 255};
constexpr SDL_Color kSoftRule{60, 54, 42, 255};

/// A team's colour as text on the dark panel (by its colour's index): the game's own, in shades that read there.
SDL_Color onPanel(std::uint8_t color)
{
    static constexpr std::array<a11y::Rgb, 10> kColours{{
        {226, 226, 230}, // none
        {232, 92, 84},   // red
        {110, 160, 246}, // blue
        {116, 208, 116}, // green
        {92, 214, 214},  // cyan
        {238, 220, 92},  // yellow
        {190, 124, 236}, // violet
        {158, 158, 164}, // black
        {244, 244, 244}, // white
        {240, 160, 66},  // orange
    }};
    if (a11y::current().colourBlind && color != 0 && color != 7) { // (7: black, never on this panel)
        const a11y::Rgb c = a11y::teamColour(color, true);
        return {c.r, c.g, c.b, 255};
    }
    const a11y::Rgb c = kColours[color < kColours.size() ? color : 0];
    return {c.r, c.g, c.b, 255};
}

SDL_Color darker(SDL_Color c)
{
    const auto d = [](std::uint8_t v) { return static_cast<std::uint8_t>(v * 55 / 100); };
    return {d(c.r), d(c.g), d(c.b), c.a};
}

std::string awardTitle(Award a)
{
    switch (a) {
    case Award::FlagRunner: return NOX_TR("game.match_stats.flag_runner", "Flag Runner");
    case Award::TopScorer: return NOX_TR("game.match_stats.top_scorer", "Top Scorer");
    case Award::LongestReign: return NOX_TR("game.match_stats.longest_reign", "Longest Reign");
    case Award::MostKills: return NOX_TR("game.match_stats.most_kills", "Most Kills");
    case Award::MostMonsters: return NOX_TR("game.match_stats.most_monsters", "Monster Slayer");
    case Award::MostDamage: return NOX_TR("game.match_stats.most_damage", "Most Damage");
    case Award::BestHelper: return NOX_TR("game.match_stats.best_helper", "Best Helper");
    case Award::MostHealed: return NOX_TR("game.match_stats.most_healed", "Most Healed");
    }
    return {};
}

} // namespace

std::string MatchStatsPage::text(std::string_view id) const
{
    if (strings_) {
        if (const auto t = strings_->text(id)) {
            return nox::strings::toUtf8(*t);
        }
    }
    const auto colon = id.find(':');
    return std::string(colon == std::string_view::npos ? id : id.substr(colon + 1));
}

std::string MatchStatsPage::modeName(std::uint32_t f) const
{
    return text((f & 0x1000)  ? "Noxworld.c:Quest"
                : (f & 0xA00) ? "GUISave.c:Quest" // (0x800 the campaign, 0x200 with others)
                : (f & 0x20)  ? "guiserv.c:CTF"
                : (f & 0x10)  ? "guiserv.c:KotR"
                : (f & 0x40)  ? "guiserv.c:Flagball"
                : (f & 0x400) ? "guiserv.c:Highlander"
                              : "guiserv.c:Arena");
}

std::string MatchStatsPage::teamName(const std::string& told, std::uint8_t color) const
{
    // (A team told without a name, as a map's flags can make one: its colour's.)
    return told.empty() ? text(nox::client::inform::colorTitleLabel(color)) : told;
}

std::string MatchStatsPage::resultText(const matchstats::Result& result, const std::string& name) const
{
    switch (result.kind) {
    case Result::Kind::Player: {
        std::string s = text("cdecode.c:CTF_Victory"); // ("%s has won this round!")
        if (const auto at = std::min(s.find("%s"), s.find("%S")); at != std::string::npos) {
            s.replace(at, 2, name);
        }
        return s;
    }
    case Result::Kind::Team:
        return nox::l10n::format(NOX_TR("game.match_stats.team_won", "{team} team has won this round!"), {{"team", name}});
    case Result::Kind::Draw: return text("cdecode.c:DM_Tie");
    case Result::Kind::Unknown: break;
    }
    return {};
}

matchstats::Game MatchStatsPage::gather(const nox::client::World& world, std::uint16_t us) const
{
    matchstats::Game g;
    const auto& game = world.game();
    g.flags = game.gameFlags;
    g.counts = world.matchStats().flags();
    g.limit = game.fragLimit;
    const bool elimination = (g.flags & 0x400) != 0;
    static constexpr std::array<const char*, 3> kClasses{"GUISave.c:Warrior", "GUISave.c:Wizard", "GUISave.c:Conjurer"};
    for (const auto& [code, p] : world.players()) {
        // Status 1: observing; 0x20: out of an elimination game, still in the match.
        if ((p.status & 1) && !(p.status & 0x20)) {
            continue;
        }
        matchstats::Player q;
        q.name = p.name;
        q.className = text(kClasses[std::min<std::size_t>(p.playerClass, 2)]);
        q.team = p.team;
        q.score = p.lessons;
        q.deaths = p.kills; // (the original's name for what it is told second: the deaths)
        q.lives = p.questLives;
        q.ping = p.latency;
        q.out = (p.status & 0x20) != 0 || (elimination && g.limit != 0 && g.limit <= q.deaths);
        q.us = code == us;
        q.row = world.matchStats().row(code);
        g.players.push_back(std::move(q));
    }
    for (const auto& [id, t] : world.teams()) {
        g.teams.push_back({id, teamName(t.name, t.color), t.color, static_cast<std::int32_t>(t.score)});
    }
    return g;
}

void MatchStatsPage::draw(SDL_Renderer* renderer, SpriteCache& sprites, const nox::client::World& world, std::uint16_t us,
                          std::uint32_t frame, int w, int h, float scale, const Around& around)
{
    if (!font_ || !large_) {
        return;
    }
    matchstats::Words words;
    words.thousands = NOX_TR("game.match_stats.thousands", ",");
    words.head = [&](Col c) -> std::string {
        switch (c) {
        case Col::Player: return text("Guirank.c:player");
        case Col::Class: return text("Guirank.c:class");
        case Col::Ping: return text("Guirank.c:ping");
        case Col::Score: return NOX_TR("game.match_stats.score", "Score");
        case Col::Lives: return text("GUIRank.c:LivesHeading");
        case Col::Captures: return NOX_TR("game.match_stats.captures", "Captures");
        case Col::Goals: return NOX_TR("game.match_stats.goals", "Goals");
        case Col::Returns: return NOX_TR("game.match_stats.returns", "Returns");
        case Col::Carried: return NOX_TR("game.match_stats.carried", "Carried");
        case Col::WithBall: return NOX_TR("game.match_stats.with_ball", "With Ball");
        case Col::Crowned: return NOX_TR("game.match_stats.crowned", "Crowned");
        case Col::Monsters: return NOX_TR("game.match_stats.monsters", "Monsters");
        case Col::Kills: return NOX_TR("game.match_stats.kills", "Kills");
        case Col::Assists: return NOX_TR("game.match_stats.assists", "Assists");
        case Col::Deaths: return NOX_TR("game.match_stats.deaths", "Deaths");
        case Col::DamageDone: return NOX_TR("game.match_stats.damage_done", "Damage Done");
        case Col::DamageTaken: return NOX_TR("game.match_stats.damage_taken", "Damage Taken");
        case Col::Healed: return NOX_TR("game.match_stats.healed", "Healed");
        }
        return {};
    };

    // The room: the whole width, from the top (or what's taken there) to over the spell bar.
    const float top = std::max(around.top + 6 * scale, 14 * scale);
    const matchstats::Rect room{10 * scale, top, static_cast<float>(w) - 20 * scale, static_cast<float>(h) - 52 * scale - top};
    {
        matchstats::Game game = gather(world, us);
        game.result = world.game().over && around.result.kind != Result::Kind::Unknown;
        const std::uint32_t faces = font_->facesSet() + large_->facesSet();
        std::string language = NOX_TR("game.match_stats.title", "Match Stats");
        const bool same = made_ && made_->scale == scale && made_->faces == faces && made_->language == language && made_->room.y == room.y &&
                          made_->room.w == room.w && made_->room.h == room.h && made_->game == game;
        if (!same) {
            layout_ = matchstats::layOut(game, room, scale, words, [&](std::string_view s, int size) { return font_->measure(s, size); });
            std::vector<Col> cols;
            for (const auto& c : layout_.columns) {
                cols.push_back(c.col);
            }
            best_ = matchstats::bestValues(game, cols);
            made_ = Made{std::move(game), room, scale, faces, std::move(language)};
        }
    }
    const matchstats::Game& g = made_->game;
    const matchstats::Layout& l = layout_;
    const float u = l.unit;

    // The panel: a soft shadow, a dark ground and the worn gold frame.
    const SDL_FRect panel{l.panel.x, l.panel.y, l.panel.w, l.panel.h};
    const auto grown = [&](float by) { return SDL_FRect{panel.x - by, panel.y - by, panel.w + 2 * by, panel.h + 2 * by}; };
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    for (int i = 5; i >= 1; --i) {
        box::fill(renderer, grown(static_cast<float>(i) * 1.6f * scale), {0, 0, 0, 34});
    }
    box::fill(renderer, panel, {14, 15, 18, 222});
    static constexpr std::array<SDL_Color, 5> kFrame{{{24, 21, 17, 255}, {70, 60, 44, 255}, {150, 130, 92, 255}, {92, 80, 58, 255}, {22, 20, 17, 255}}};
    for (std::size_t i = 0; i < kFrame.size(); ++i) {
        box::outline(renderer, grown(static_cast<float>(i) + 1), kFrame[i]);
    }

    enum class Align { Left, Right, Middle };
    const auto put = [&](Font* font, const std::string& s, float x, float y, int size, SDL_Color c, Align align = Align::Left) {
        if (s.empty()) {
            return;
        }
        const float at = std::floor(align == Align::Left ? x : x - font->measure(s, size) / (align == Align::Right ? 1.0f : 2.0f));
        const float down = std::max(1.0f, std::round(u * 0.6f));
        font->draw(s, at + down, std::floor(y) + down, size, {0, 0, 0, c.a});
        font->draw(s, at, std::floor(y), size, c);
    };
    const auto fitted = [&](Font* font, std::string s, float width, int size) {
        return fitText(std::move(s), static_cast<int>(width), [&](const std::string& t) { return static_cast<int>(std::ceil(font->measure(t, size))); });
    };
    const auto rule = [&](float x, float y, float width, SDL_Color c) {
        box::fill(renderer, {x, std::floor(y), width, std::max(1.0f, std::floor(u * 0.7f))}, c);
    };
    const float centre = panel.x + panel.w / 2;
    const float inner = panel.w - 20 * u;

    put(large_, NOX_TR("game.match_stats.title", "Match Stats"), centre, l.titleY, l.title, kGold, Align::Middle);
    if (g.result) {
        // (A long name is cut, as in the rows; the words about it stay.)
        const Result& r = around.result;
        const std::string name = fitText(r.kind == Result::Kind::Team ? teamName(r.name, r.color) : r.name, static_cast<int>(inner),
                                         [&](const std::string& t) { return static_cast<int>(std::ceil(large_->measure(resultText(r, t), l.result))); });
        const SDL_Color color = r.kind == Result::Kind::Player ? kGold : r.kind == Result::Kind::Team ? onPanel(r.color) : kWhite;
        put(large_, resultText(r, name), centre, l.resultY, l.result, color, Align::Middle);
    }
    {
        const auto& game = world.game();
        std::string line = around.mode.empty() ? modeName(g.flags) : around.mode;
        std::string map = game.mapName;
        if (const auto dot = map.rfind('.'); dot != std::string::npos) {
            map.resize(dot);
        }
        const std::string between = "   -   ";
        if (!map.empty()) {
            line += between + map;
        }
        if (g.result) {
            // (Said above.)
        } else if (game.over) {
            line += between + NOX_TR("game.match_stats.over", "match over");
        } else if (game.timerRunning) {
            line += between + nox::l10n::format(NOX_TR("game.match_stats.time_left", "time left {time}"),
                                                {{"time", matchstats::timeText(game.timeRemainingMs(frame) / 1000)}});
        }
        put(font_, fitted(font_, std::move(line), inner, l.small), centre, l.subtitleY, l.small, kDim, Align::Middle);
    }

    const auto cell = [&](Col c, std::int64_t n) { return matchstats::isTime(c) ? matchstats::timeText(n) : matchstats::numberText(n, words.thousands); };
    const auto rowText = [&](float y) { return y + (l.rowH - font_->lineHeight(l.text)) / 2; };
    for (const auto& placed : l.blocks) {
        const matchstats::Block& b = placed.block;
        const float x = placed.box.x;
        const float width = placed.box.w;
        float y = placed.box.y;
        SDL_Color teamColor = kWhite;
        if (b.team >= 0) {
            const matchstats::Team& t = g.teams[static_cast<std::size_t>(b.team)];
            teamColor = onPanel(t.color);
            float nameX = x;
            if (g.flags & 0x20) {
                // Its flag as the corner's icons have it: at home, carried or on the ground.
                static constexpr std::array<const char*, 10> kFlags{"", "Red", "Blue", "Green", "Cyan", "Yellow", "Violet", "Black", "White", "Orange"};
                const auto& states = world.game().ctfIconStates;
                const std::uint8_t state = t.id - 1 < states.size() ? states[t.id - 1] : std::uint8_t{0};
                const std::string picture = std::string(state == 1 ? "FlagCarried" : state == 2 ? "FlagDroppedInField" : "FlagAtHome") +
                                            kFlags[t.color < kFlags.size() ? t.color : 0];
                const auto* def = things_.findImage(picture);
                const nox::things::ImageRef* ref = !def ? nullptr : def->image ? &*def->image : def->animation && !def->animation->frames.empty() ? &def->animation->frames[0] : nullptr;
                if (const Sprite* sp = ref ? sprites.get(*ref) : nullptr; sp && sp->height > 0) {
                    const float high = 24 * u;
                    const float wide = high * sp->width / sp->height;
                    sp->scale = SDL_SCALEMODE_LINEAR;
                    drawSprite(renderer, *sp, nullptr, SDL_FRect{x, y, wide, high});
                    nameX += wide + 8 * u;
                }
            }
            // (Elimination: the lives the team has left; its own score there counts the ones it lost.)
            std::string score = std::to_string(t.score);
            if (g.flags & 0x400) {
                std::int64_t left = 0;
                for (const int i : b.players) {
                    left += matchstats::number(g, g.players[static_cast<std::size_t>(i)], Col::Lives).value_or(0);
                }
                score = g.limit > 0 ? std::to_string(left) : std::string();
            }
            const float scoreW = score.empty() ? 0 : large_->measure(score, l.title);
            put(large_, fitted(large_, t.name, x + width - nameX - scoreW - 14 * u, l.name), nameX, y + (24 * u - large_->lineHeight(l.name)) / 2, l.name, teamColor);
            put(large_, score, x + width, y + (24 * u - large_->lineHeight(l.title)) / 2, l.title, teamColor, Align::Right);
            y += l.headingH;
        }
        // The heads, the last line of each at the foot.
        for (const auto& c : l.columns) {
            const bool left = c.col == Col::Player || c.col == Col::Class;
            float at = y + l.headH - 5 * u - static_cast<float>(c.head.size()) * l.headLineH;
            for (const std::string& line : c.head) {
                put(font_, line, x + c.x, at, l.small, kDim, left ? Align::Left : Align::Right);
                at += l.headLineH;
            }
        }
        y += l.headH;
        rule(x - 4 * u, y - 2 * u, width + 8 * u, kRule);
        std::vector<std::int64_t> totals(l.columns.size());
        for (std::size_t r = 0; r < b.players.size(); ++r) {
            const matchstats::Player& p = g.players[static_cast<std::size_t>(b.players[r])];
            SDL_Color nameColor = teamColor;
            if (b.team < 0 && !(g.counts & nox::net::matchstats::kOneSide)) {
                if (const auto t = std::ranges::find(g.teams, p.team, &matchstats::Team::id); p.team != 0 && t != g.teams.end()) {
                    nameColor = onPanel(t->color);
                }
            }
            const SDL_FRect band{x - 5 * u, y, width + 10 * u, l.rowH};
            if (p.us) {
                box::fill(renderer, band, {58, 52, 36, 255});
            } else if (r % 2 == 1) {
                box::fill(renderer, band, {24, 25, 29, 255});
            }
            for (std::size_t i = 0; i < l.columns.size(); ++i) {
                const auto& c = l.columns[i];
                const auto n = matchstats::number(g, p, c.col);
                totals[i] += n.value_or(0);
                SDL_Color color = c.col == Col::Player ? nameColor : c.col == Col::Class ? kDim : best_[i] && n == best_[i] ? kGold : kWhite;
                if (p.out) {
                    color = darker(color);
                }
                if (n) {
                    put(font_, cell(c.col, *n), x + c.x, rowText(y), l.text, color, Align::Right);
                } else {
                    put(font_, fitted(font_, c.col == Col::Player ? p.name : p.className, c.width + 2 * u, l.text), x + c.x, rowText(y), l.text, color);
                }
            }
            y += l.rowH;
        }
        if (b.total) {
            rule(x - 4 * u, y + u, width + 8 * u, kSoftRule);
            for (std::size_t i = 0; i < l.columns.size(); ++i) {
                const auto& c = l.columns[i];
                if (c.col == Col::Player) {
                    put(font_, NOX_TR("game.match_stats.team_total", "Team"), x + c.x, rowText(y + 2 * u), l.text, kDim);
                } else if (matchstats::totalled(c.col)) {
                    put(font_, cell(c.col, totals[i]), x + c.x, rowText(y + 2 * u), l.text, kDim, Align::Right);
                }
            }
        }
    }

    if (!l.awards.empty()) {
        rule(panel.x + 10 * u, l.awardsY, panel.w - 20 * u, kRule);
        const float share = inner / static_cast<float>(l.awards.size());
        for (std::size_t i = 0; i < l.awards.size(); ++i) {
            const matchstats::AwardLine& a = l.awards[i];
            const matchstats::Player& p = g.players[static_cast<std::size_t>(a.player)];
            const auto& row = p.row;
            const auto count = [&](Field f) { return static_cast<int>(row[f]); };
            const std::string held = matchstats::timeText(row[Field::Held]);
            const auto amount = [&](Field f) { return matchstats::numberText(row[f], words.thousands); };
            std::string what;
            switch (a.what) {
            case Award::FlagRunner:
                what = row[Field::Scored] == 0 ? nox::l10n::format(NOX_TR("game.match_stats.flag_time", "{time} with the flag"), {{"time", held}})
                                               : nox::l10n::format(NOX_TRP("game.match_stats.flag_runner_what", "{n} capture, {time} with the flag",
                                                 "{n} captures, {time} with the flag", count(Field::Scored)),
                                         {{"n", count(Field::Scored)}, {"time", held}});
                break;
            case Award::TopScorer:
                what = row[Field::Scored] == 0 ? nox::l10n::format(NOX_TR("game.match_stats.ball_time", "{time} with the ball"), {{"time", held}})
                                               : nox::l10n::format(NOX_TRP("game.match_stats.top_scorer_what", "{n} goal, {time} with the ball",
                                                 "{n} goals, {time} with the ball", count(Field::Scored)),
                                         {{"n", count(Field::Scored)}, {"time", held}});
                break;
            case Award::LongestReign:
                what = nox::l10n::format(NOX_TR("game.match_stats.longest_reign_what", "{time} with the crown"), {{"time", held}});
                break;
            case Award::MostKills:
                what = nox::l10n::format(NOX_TRP("game.match_stats.most_kills_what", "{n} kill", "{n} kills", count(Field::Kills)),
                                         {{"n", amount(Field::Kills)}});
                break;
            case Award::MostMonsters:
                what = nox::l10n::format(NOX_TRP("game.match_stats.most_monsters_what", "{n} monster killed", "{n} monsters killed", count(Field::Monsters)),
                                         {{"n", amount(Field::Monsters)}});
                break;
            case Award::MostDamage:
                what = nox::l10n::format(NOX_TR("game.match_stats.most_damage_what", "{amount} done"), {{"amount", amount(Field::DamageDone)}});
                break;
            case Award::BestHelper:
                what = row[Field::Healed] == 0 ? nox::l10n::format(NOX_TRP("game.match_stats.assists_what", "{n} assist", "{n} assists", count(Field::Assists)), {{"n", count(Field::Assists)}})
                                               : nox::l10n::format(NOX_TRP("game.match_stats.best_helper_what", "{n} assist, {healed} healed", "{n} assists, {healed} healed",
                                                 count(Field::Assists)),
                                         {{"n", count(Field::Assists)}, {"healed", amount(Field::Healed)}});
                break;
            case Award::MostHealed:
                what = nox::l10n::format(NOX_TR("game.match_stats.most_healed_what", "{amount} healed"), {{"amount", amount(Field::Healed)}});
                break;
            }
            SDL_Color color = kWhite;
            if (const auto t = std::ranges::find(g.teams, p.team, &matchstats::Team::id);
                p.team != 0 && t != g.teams.end() && !(g.counts & nox::net::matchstats::kOneSide)) {
                color = onPanel(t->color);
            }
            const float middle = panel.x + 10 * u + share * (static_cast<float>(i) + 0.5f);
            put(font_, fitted(font_, awardTitle(a.what), share - 6 * u, l.small), middle, l.awardsY + 7 * u, l.small, kGold, Align::Middle);
            put(large_, fitted(large_, p.name, share - 6 * u, l.name), middle, l.awardsY + 20 * u, l.name, color, Align::Middle);
            put(font_, fitted(font_, what, share - 6 * u, l.small), middle, l.awardsY + 39 * u, l.small, kDim, Align::Middle);
        }
    }
    if (!around.key.empty()) {
        put(font_, nox::l10n::format(NOX_TR("game.match_stats.next_page", "{key}: next page"), {{"key", around.key}}), centre, l.hintY, l.small, kDim, Align::Middle);
    }
}

} // namespace noxsdl

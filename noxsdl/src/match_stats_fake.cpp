// --fake-match-stats (tests): made-up players, teams and numbers for the Match Stats page, told to our own
// client as if the server had sent them, and a map vote beside it. Not in release packages.
#include "app.hpp"

#ifndef NOX_NO_TEST_COMMANDS

#include "noxcore/net/match_stats.hpp"
#include "noxcore/net/messages.hpp"
#include "noxcore/server/map_vote.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace noxsdl {

void fakeMatchStats(App& app)
{
    using nox::net::Op;
    using nox::net::matchstats::Field;
    auto& client = app.live->client();
    if (app.motdWindow) {
        app.live->takeNewMotd();
        app.motdWindow->close();
    }
    std::vector<std::uint8_t> m;
    const auto u16 = [&](std::uint32_t v) {
        m.push_back(static_cast<std::uint8_t>(v));
        m.push_back(static_cast<std::uint8_t>(v >> 8));
    };
    const auto u32 = [&](std::uint32_t v) {
        u16(v);
        u16(v >> 16);
    };
    const auto wide = [&](std::string_view s, std::size_t n) {
        for (std::size_t i = 0; i < n; ++i) {
            u16(i < s.size() ? static_cast<unsigned char>(s[i]) : 0u);
        }
    };
    const auto start = [&](Op op) { m.assign(1, static_cast<std::uint8_t>(op)); };
    const auto send = [&] { client.injectForTest(m); };
    static constexpr const char* kNames[] = {"Emberfall", "Tarn", "Quillon", "Brackwater", "Sable", "Osric", "Hollowmere", "Vesper", "Wren", "Thistledown the Bold",
                                             "Corvin", "Maelis", "Dun", "Ashgrove", "Pell", "Rookwood"};
    struct Colour {
        int color;
        const char* name;
    };
    static constexpr Colour kTeams[] = {{1, "Red"}, {2, "Blue"}, {3, "Green"}, {5, "Yellow"}, {4, "Cyan"}, {6, "Violet"}, {7, "Black"}, {8, "White"}};
    const auto& game = client.world().game();
    const bool elimination = (game.gameFlags & 0x400) != 0;
    const int teams = std::clamp(app.fakeStats.teams, 0, 8);
    const int players = std::clamp(app.fakeStats.players, 1, 32);
    for (int t = 0; t < teams; ++t) {
        start(Op::TeamMsg);
        m.push_back(0);
        u32(static_cast<std::uint32_t>(t + 1));
        u32(0);
        u32(static_cast<std::uint32_t>(elimination ? 6 + 5 * t : 7 - 2 * t > 0 ? 7 - 2 * t : 0));
        const std::string name = kTeams[t].name;
        m.insert(m.end(), {0, static_cast<std::uint8_t>(name.size()), static_cast<std::uint8_t>(kTeams[t].color), 1});
        wide(name, name.size());
        send();
    }
    nox::net::matchstats::RowsWriter rows;
    for (int i = 0; i < players; ++i) {
        const auto code = i == 0 ? client.netCode() : static_cast<std::uint16_t>(20000 + i);
        const auto n = static_cast<std::uint32_t>(i * 7919 + 13); // (some numbers, the same each time)
        if (i != 0) {
            start(Op::NewPlayer);
            u16(code);
            std::string name = kNames[i % 16];
            if (i >= 16) {
                name += " II";
            }
            wide(name, 33);
            m.push_back(static_cast<std::uint8_t>(i % 3));
            m.resize(129);
            send();
            start(Op::ReportAllLatency);
            u16(code);
            u16(24 + n % 80);
            send();
        }
        if (teams > 0) {
            start(Op::TeamMsg);
            m.push_back(3);
            u32(static_cast<std::uint32_t>(i % teams + 1));
            u16(code);
            u16(0);
            send();
        }
        nox::net::matchstats::Row r;
        r[Field::Kills] = n % 13;
        r[Field::Assists] = n % 11;
        r[Field::Deaths] = 1 + n % 9;
        r[Field::DamageDone] = 600 + n % 2600;
        r[Field::DamageTaken] = 700 + n % 2300;
        r[Field::Healed] = n % 5 == 0 ? 0 : n % 620;
        r[Field::Monsters] = 8 + n % 160;
        r[Field::Scored] = n % 3;
        r[Field::Returns] = n % 5;
        r[Field::Held] = n % 7 == 0 ? 0 : n % 170;
        if (client.world().matchStats().flags() & nox::net::matchstats::kCountsMonsters) {
            r[Field::Kills] = r[Field::Assists] = 0;
        }
        const std::uint32_t limit = game.fragLimit;
        const std::uint32_t deaths = elimination ? std::min(limit, r[Field::Deaths]) : r[Field::Deaths];
        r[Field::Deaths] = deaths;
        start(Op::ReportLesson);
        u16(code);
        u32((game.gameFlags & 0x60) ? r[Field::Scored] : (game.gameFlags & 0x10) ? n % 23 : r[Field::Kills] + r[Field::Assists] / 3);
        u32(deaths);
        send();
        rows.add(code, nox::net::matchstats::changed({}, r), r);
    }
    for (const auto& message : rows.take()) {
        client.injectForTest(message);
    }
    const std::string_view with = app.fakeStats.with;
    if (with == "over") {
        client.injectForTest(std::array<std::uint8_t, 8>{0x57, 1, 0, 0, 0, 0, 0, 0});
    }
    if (with != "none" && with != "over") {
        namespace vote = nox::server::mapvote;
        using Kind = nox::server::MapVote::Kind;
        const Kind kind = with == "called" ? Kind::Called : Kind::EndOfMatch;
        const auto tell = [&](const std::vector<std::uint8_t>& bytes) { client.payloadForTest(bytes, static_cast<std::uint32_t>(SDL_GetTicks())); };
        tell(vote::openMessage(kind, 25, {"Estate", "Fortress", "Bunker", "CapFlag"}));
        tell(vote::tallyMessage({3, 1, 0, 2}, 8, 0));
        app.fakeVoteEndMs = with == "result" ? SDL_GetTicks() + 500 : 0;
    }
    if (app.rankBoard && with != "big") {
        for (int i = 0; i < 8 && !app.rankBoard->matchStats(); ++i) {
            app.rankBoard->cycle((game.gameFlags & 0x1000) != 0, app.online, client.world().matchStats().on(), (game.gameFlags & 0x2000) != 0);
        }
    }
    SDL_Log("match stats: %d players, %d teams made up", players, teams);
}

} // namespace noxsdl

#endif

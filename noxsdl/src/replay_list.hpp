// (noxcpp) What the Replays screen (menus_replays.cpp) says of each replay: its date and time, map,
// mode, length and players; and the Online screen's button that opens it. No SDL here (the tests
// use it).
#pragma once

#include "mode_column.hpp"

#include "noxcore/client/replay_file.hpp"
#include "noxcore/gui/window_file.hpp"
#include "noxcore/lobby/extended.hpp"
#include "noxcore/strings/l10n.hpp"

#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <utility>

namespace noxsdl::replay_list {

/// The Online screen's "Replays" (ArnaMain.wnd, the screen Multiplay opens): its id (no game window
/// file uses it) and where it goes in the bottom half (420, from 240 down): under Network (421, at
/// 237, 16), in the same column, on the rods Network's hanger hangs down to the bar.
inline constexpr std::int32_t kOnlineBottom = 420, kNetwork = 421, kReplaysButton = 4296;
inline constexpr int kReplaysButtonX = 237, kReplaysButtonY = 100;

/// Adds the button to the Online screen's `def`: a copy of Network's (its pictures and font), its
/// text and tooltip left to the caller, first in the bottom half's children (drawn last, over the
/// hanger rods it crosses). False when the file has no Network button.
inline bool addOnlineButton(nox::gui::WindowDef& def)
{
    for (auto& half : def.children) {
        if (half.id != kOnlineBottom) {
            continue;
        }
        const nox::gui::WindowDef* network = half.find(kNetwork);
        if (!network) {
            return false;
        }
        nox::gui::WindowDef b = *network;
        b.id = kReplaysButton;
        b.x = kReplaysButtonX;
        b.y = kReplaysButtonY;
        b.text.clear();
        b.tooltip.clear();
        half.children.insert(half.children.begin(), std::move(b));
        return true;
    }
    return false;
}

/// A length as the screen shows it: "4:05", "1:02:03".
inline std::string lengthText(std::uint32_t ms)
{
    const std::uint32_t s = ms / 1000;
    char out[32];
    if (s >= 3600) {
        std::snprintf(out, sizeof(out), "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
    } else {
        std::snprintf(out, sizeof(out), "%u:%02u", s / 60, s % 60);
    }
    return out;
}

/// The replay's start, local time: the date ("2026-12-03") and the time ("14:25").
inline std::pair<std::string, std::string> whenText(std::uint64_t startUtc)
{
    const auto tt = static_cast<std::time_t>(startUtc);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &tt);
#else
    localtime_r(&tt, &tm);
#endif
    char date[16], time[16];
    std::strftime(date, sizeof(date), "%Y-%m-%d", &tm);
    std::strftime(time, sizeof(time), "%H:%M", &tm);
    return {date, time};
}

/// The game's mode as the game list's Mode column says it: a NoX Core host's mode by its name, any
/// other by the game flags.
inline std::string modeText(const nox::client::replay::Header& h)
{
    nox::lobby::ServerEntry e;
    e.game.gameFlags = h.gameFlags;
    if (!h.modeName.empty()) {
        e.extended = nox::lobby::ExtendedServer{};
        e.extended->modeName = h.modeName;
    }
    return mode_column::modeText(e);
}

/// The players as one line: "Ann, Bob" ("" with none known).
inline std::string playersText(const nox::client::replay::Summary& s)
{
    std::string out;
    for (const auto& p : s.players) {
        out += (out.empty() ? "" : ", ") + p;
    }
    return out;
}

/// What recorded a replay: "Recorded with: <its package's name>" ("a source build" for one built
/// from the source; "?" for a header without one).
inline std::string recordedWithText(const nox::client::replay::Header& h)
{
    const std::string build = h.build == "source build" ? NOX_TR("menus.replays.source_build", "a source build")
                              : h.build.empty()         ? std::string("?")
                                                        : h.build;
    return nox::l10n::format(NOX_TR("menus.replays.recorded_with", "Recorded with: {build}"), {{"build", build}});
}

/// The line above the lists for the selected replay: its players (after "Kept: " when kept), cut
/// with "..." by `fit` to what leaves room, then what recorded it, which always shows.
template <class Fit, class Width>
std::string selectedText(const nox::client::replay::Info& i, int room, const Fit& fit, const Width& width)
{
    std::string players = playersText(i.summary);
    if (i.header.kept()) {
        players = NOX_TR("menus.replays.kept_mark", "Kept") + (players.empty() ? std::string() : ": " + players);
    }
    const std::string with = recordedWithText(i.header);
    if (players.empty()) {
        return with;
    }
    const std::string gap = "  -  ";
    return fit(players, room - width(gap + with)) + gap + with;
}

/// A replay's line after its time: "Estate - arena - 4:05 - 3 players" (the maps after the first
/// as "+2 maps"), or why it can't be read.
inline std::string detailText(const nox::client::replay::Info& i)
{
    using nox::client::replay::Problem;
    if (i.problem == Problem::NewerFormat) {
        return NOX_TR("menus.replays.newer", "Recorded with a newer NoX Core");
    }
    if (i.problem == Problem::NotReplay) {
        return NOX_TR("menus.replays.unreadable", "Not a replay this version can read");
    }
    std::string line = i.header.map.empty() ? std::string("?") : i.header.map;
    if (i.summary.maps.size() > 1) {
        const auto more = static_cast<int>(i.summary.maps.size() - 1);
        line += " " + nox::l10n::format(NOX_TRP("menus.replays.more_maps", "+{n} map", "+{n} maps", more), {{"n", more}});
    }
    line += " - " + modeText(i.header);
    line += " - " + lengthText(i.summary.lengthMs);
    const auto players = static_cast<int>(i.summary.players.size());
    if (players > 0) {
        line += " - " + nox::l10n::format(NOX_TRP("menus.replays.players", "{n} player", "{n} players", players), {{"n", players}});
    }
    return line;
}

} // namespace noxsdl::replay_list

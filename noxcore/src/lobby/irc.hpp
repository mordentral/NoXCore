// The IRC-like plumbing every XWIS session shares (xwis.cpp, xwis_host.cpp, xwis_login.cpp,
// wol_chat.cpp, servserv.cpp): the login lines, splitting received bytes into lines, and words
// and names. (Internal to noxcore's lobby sources; the connection is servserv.hpp's.)
#pragma once

#include "noxcore/lobby/servserv.hpp" // (kWolSku, kWolapiSku, kWolapiVersion)
#include "noxcore/util/text.hpp"

#include <cctype>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nox::lobby::detail {

/// WOLAPI's chat login version: its file version (major << 16 | minor) plus 0xA0000, so 1.20 is
/// 11.20, sent as CVERS's "11020" and as the chat server's verchk number (720916).
inline constexpr std::uint32_t kWolapiChatVersion = kWolapiVersion + 0xA0000;

/// The login lines a session starts with, WOLAPI's block in its order: the client version (CVERS
/// "<major><minor, three digits> <SKU>"), the PASS word (the same for every login), the nick, the
/// apgar-encoded password, the USER line (whose server field WOLAPI always fills with
/// irc.westwood.com, whichever chat server it is on), the patch check (WOLAPI's product code for
/// the game's language and its chat version), and SETOPT 17,33 (others may find and page us).
/// WOLAPI's SERIAL line (the CD key) between apgar and USER is left out: NoX Core reads no CD key.
/// Nothing waits for the answers to verchk or SETOPT (see isStockLoginExtraReply).
inline std::vector<std::string> xwisLoginLines(const std::string& nick, std::string_view apgarPassword)
{
    std::string minor = std::to_string(kWolapiChatVersion & 0xFFFF);
    minor.insert(0, minor.size() < 3 ? 3 - minor.size() : 0, '0');
    return {
        "CVERS " + std::to_string(kWolapiChatVersion >> 16) + minor + " " + std::to_string(kWolSku),
        "PASS supersecret",
        "NICK " + nick,
        "apgar " + std::string(apgarPassword) + " 0",
        "USER UserName HostName irc.westwood.com :RealName",
        "verchk " + std::to_string(kWolapiSku + (kWolSku & 0xFF)) + " " + std::to_string(kWolapiChatVersion),
        "SETOPT 17,33",
    };
}

/// The line that makes and joins a hosted game's channel (WOLAPI's JOINGAME; the key, none, after
/// the reserved word, which is the map place): 1 to 32 users, Nox's game code.
inline std::string createGameLine(const std::string& channel, std::uint32_t place)
{
    return "JOINGAME " + channel + " 1 32 37 3 1 1 " + std::to_string(place) + " ";
}

/// The most bytes a server's line may have before its LF (its CR counted). IRC allows 512 with the
/// CR LF; this is far past anything a server sends. A longer line is dropped whole, however its
/// bytes arrive: a server that never ends one can't make the waiting part grow without end.
inline constexpr std::size_t kMaxIrcLine = 64 * 1024;

/// Appends `bytes` to `partial` and hands each whole line in it (CR LF or LF) to `line`; a partial
/// last line waits in `partial` for more. (`partial` is only ever what this left: no '\n' in it,
/// so the first line's end is looked for in the new bytes alone, not the waiting part again. The
/// one exception: "\n" alone while the rest of a line past kMaxIrcLine is skipped, to its end.)
template <class Line>
void splitLines(std::string& partial, std::span<const std::uint8_t> bytes, Line&& line)
{
    std::string_view in(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (partial == "\n") {
        const std::size_t end = in.find('\n');
        if (end == std::string_view::npos) {
            return; // (still the over-long line)
        }
        partial.clear();
        in.remove_prefix(end + 1);
    }
    const std::size_t waiting = partial.size();
    partial.append(in);
    std::size_t start = 0;
    for (auto end = partial.find('\n', waiting); end != std::string::npos; end = partial.find('\n', start)) {
        if (end - start <= kMaxIrcLine) {
            std::string_view l(partial.data() + start, end - start);
            if (!l.empty() && l.back() == '\r') {
                l.remove_suffix(1);
            }
            line(l);
        }
        start = end + 1;
    }
    partial.erase(0, start);
    if (partial.size() > kMaxIrcLine) {
        partial = "\n"; // (too long already: dropped, and the rest of it as it comes)
    }
}

/// The next space-separated word of `rest` (consumed).
inline std::string_view ircWord(std::string_view& rest)
{
    while (!rest.empty() && rest.front() == ' ') {
        rest.remove_prefix(1);
    }
    const auto space = rest.find(' ');
    const std::string_view w = rest.substr(0, space);
    rest = space == std::string_view::npos ? std::string_view{} : rest.substr(space + 1);
    return w;
}

/// A session's queued `lines` added to `pending`, each with its CR LF, then what `to` takes of
/// `pending` sent (nothing sent without `to`); the rest waits for the next call.
inline void sendLines(std::vector<std::string> lines, std::string& pending, XwisConnection* to)
{
    for (const auto& line : lines) {
        pending += line;
        pending += "\r\n";
    }
    if (!pending.empty() && to) {
        pending.erase(0, to->send(std::span(reinterpret_cast<const std::uint8_t*>(pending.data()), pending.size())));
    }
}

/// An IRC line's head: its optional ":prefix" (without the ':'; empty when there's none) and its
/// command word, both split off `rest`.
struct IrcHead {
    std::string_view prefix;
    std::string_view command;
};
inline IrcHead ircHead(std::string_view& rest)
{
    IrcHead h;
    if (!rest.empty() && rest.front() == ':') {
        h.prefix = ircWord(rest).substr(1);
    }
    h.command = ircWord(rest);
    return h;
}

/// Case-insensitive ASCII equality (IRC nicks and channels).
inline bool ircSameName(std::string_view a, std::string_view b)
{
    return util::equalsNoCase(a, b);
}

/// Whether `text` is an error numeric (4xx / 5xx) answering the login's verchk or SETOPT (": 421
/// us VERCHK :Unknown command" and the like). The sessions pass these over, so a server that
/// doesn't know those lines can't fail the login; their other answers (an update list, 3xx and
/// 6xx numerics) match nothing a session acts on.
inline bool isStockLoginExtraReply(std::string_view text)
{
    std::string_view rest = text;
    const std::string_view command = ircHead(rest).command; // (past the server's prefix)
    if (command.size() != 3 || (command[0] != '4' && command[0] != '5')) {
        return false;
    }
    // The parameters before the trailing one.
    for (std::string_view w = ircWord(rest); !w.empty() && w.front() != ':'; w = ircWord(rest)) {
        if (ircSameName(w, "verchk") || ircSameName(w, "SETOPT")) {
            return true;
        }
    }
    return false;
}

} // namespace nox::lobby::detail

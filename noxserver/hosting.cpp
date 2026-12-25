// Hosting a game without a window (hosting.hpp).
#include "hosting.hpp"

#include "noxcore/content/content_pack.hpp"
#include "noxcore/io/game_dir.hpp"
#include "noxcore/lobby/listing.hpp"
#include "noxcore/lobby/xwis.hpp"
#include "noxcore/lobby/xwis_host.hpp"
#include "noxcore/modes/builtin.hpp"
#include "noxcore/modes/mods.hpp"
#include "noxcore/net/udp_socket.hpp"
#include "noxcore/server/mode_data.hpp"
#include "noxcore/server/script_host.hpp"
#include "noxcore/server/server.hpp"
#include "noxcore/strings/csf_fallback.hpp"
#include "noxcore/strings/csf_language.hpp"
#include "noxcore/strings/string_table.hpp"
#include "noxcore/util/clock.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <timeapi.h>
#pragma comment(lib, "winmm.lib")
#else
#include <poll.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using namespace nox;

namespace noxserver {

namespace {

std::atomic<bool> stopAsked{false}; ///< Ctrl+C, or a service manager's stop

void printLine(const std::string& line)
{
    std::fprintf(stderr, "%s\n", line.c_str());
}

#ifdef _WIN32
/// The console's lines from stdin, read on their own thread. (Detached: it's blocked in a read
/// nothing can end, so what it writes to is shared with it and outlives the host.)
class ConsoleInput {
public:
    ConsoleInput()
    {
        std::thread([s = shared_] {
            for (std::string line; std::getline(std::cin, line);) {
                const std::lock_guard lock(s->mutex);
                s->lines.push_back(line);
            }
        }).detach();
    }
    std::deque<std::string> take()
    {
        const std::lock_guard lock(shared_->mutex);
        return std::exchange(shared_->lines, {});
    }

private:
    struct Shared {
        std::mutex mutex;
        std::deque<std::string> lines;
    };
    std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();
};
#else
// A detached getline can hold stdin's lock during process shutdown. Read only
// available bytes, including partial lines from a pipe, on the hosting thread.
class ConsoleInput {
public:
    std::deque<std::string> take()
    {
        std::deque<std::string> lines;
        pollfd input{STDIN_FILENO, POLLIN, 0};
        if (closed_) {
            return lines;
        }
        const int ready = ::poll(&input, 1, 0);
        if (ready == 0 || (ready < 0 && errno == EINTR)) {
            return lines;
        }
        char buffer[4096];
        const auto n = ready < 0 ? -1 : ::read(input.fd, buffer, sizeof(buffer));
        if (n < 0) {
            if (errno != EINTR && errno != EAGAIN) {
                std::perror("console input");
                closed_ = true;
            }
        } else if (n == 0) {
            closed_ = true;
            if (!pending_.empty()) {
                lines.push_back(std::move(pending_));
            }
        } else {
            for (char c : std::string_view(buffer, static_cast<std::size_t>(n))) {
                if (c == '\n') {
                    lines.push_back(std::exchange(pending_, {}));
                } else {
                    pending_.push_back(c);
                }
            }
        }
        return lines;
    }

private:
    bool closed_ = false;
    std::string pending_;
};
#endif

/// The game posted to XWIS, its record (players, map, closed or open) anew every 2 s.
class XwisPosting {
public:
    XwisPosting(const std::string& nick, const std::string& password)
        : host_(nick, lobby::apgar(password), util::processMs())
    {
    }
    void tick(server::GameHost& game, std::uint16_t port, std::uint32_t now)
    {
        if (static_cast<std::int32_t>(now - recordAt_) >= 0) {
            recordAt_ = now + 2000;
            const auto& world = game.server().world();
            lobby::GameListing g;
            g.name = game.options().serverName; // (a mode may rename its game as it goes)
            g.map = fs::path(world.mapName).stem().string();
            g.port = port;
            g.players = static_cast<int>(game.players().size());
            g.maxPlayers = game.options().maxPlayers;
            g.gameFlags = world.gameFlags & 0xFFFFu;
            g.questStage = world.questStage;
            g.access = game.accessSettings().closed ? lobby::GameAccess::Closed : lobby::GameAccess::Open;
            host_.setRecord(lobby::makeWolRecord(g));
        }
        host_.poll(now);
        for (const auto& line : host_.takeLog()) {
            std::printf("%s\n", line.c_str());
        }
        if (host_.hosting() != posted_) {
            posted_ = host_.hosting();
            std::printf("xwis: %s\n", posted_ ? "posted" : ("not posted " + host_.error()).c_str());
        }
    }
    void stop() { host_.stop(); } // (the game off XWIS's list)

private:
    lobby::XwisHost host_;
    std::uint32_t recordAt_ = 0;
    bool posted_ = false;
};

/// Serves the game on UDP until it's told to stop.
int run(const things::ThingDb& things, const fs::path& map, const Settings& settings, modes::ServerMode* mode, const Hooks& hooks)
{
    server::GameHost game(things, map, settings.host);
    auto socket = net::UdpSocket::open(settings.port, settings.localOnly);
    if (mode) {
        mode->setServerPort(socket.localPort()); // (a mode's own bots join here)
    }
    const ModeAttached attached(mode, game);
    std::optional<XwisPosting> xwis;
    if (!settings.xwisNick.empty()) {
        // (Not on the command line, which other users of the machine may see.)
        const char* password = std::getenv("NOXSERVER_XWIS_PASSWORD");
        if (!password || !*password) {
            std::fprintf(stderr, "error: --xwis needs the password in NOXSERVER_XWIS_PASSWORD\n");
            return 2;
        }
        xwis.emplace(settings.xwisNick, password);
        std::printf("xwis: posting as %s's_game\n", settings.xwisNick.c_str());
    }
    std::printf("hosting %s on UDP port %u as \"%s\", %d Hz (Ctrl+C or \"quit\" stops; type console commands)\n",
                map.filename().string().c_str(), settings.port, settings.host.serverName.c_str(),
                settings.host.multiplier * server::kFrameRate);
    if (mode && mode->announcesOpen()) {
        std::printf("%s: open\n", settings.modeId.c_str()); // (for a script watching: open in its lobby, locked in a run)
    }
    std::signal(SIGINT, [](int) { stopAsked = true; });
    std::signal(SIGTERM, [](int) { stopAsked = true; });

    const std::function<void(const std::string&)> command = [&](const std::string& line) {
        std::printf("> %s\n", line.c_str());
        // (A mode's own lines first.)
        const auto lines = mode ? mode->console(game, line) : std::nullopt;
        for (const auto& out : lines ? *lines : game.command(line)) {
            std::printf("%s\n", out.c_str());
        }
    };
#ifdef _WIN32
    // Windows sleeps in its timer's ticks (15.6 ms by default), which would let the frames go out
    // unevenly: a 1 ms timer while hosting.
    timeBeginPeriod(1);
    struct TimerPeriod {
        ~TimerPeriod() { timeEndPeriod(1); }
    } timerPeriod;
#endif
    ConsoleInput console;
    std::map<std::uint8_t, std::string> known; // (who's in, by peer: to say who came and went)
    std::array<std::uint8_t, 4096> buffer;
    std::vector<net::ServerTransport::Datagram> outgoing; // (each turn's, its room kept)
    if (settings.host.mapVote) {
        game.mapChoices(); // (every map's header read now, not in the tick that opens the first vote)
    }
    while (!stopAsked) {
        const std::uint32_t now = util::processMs();
        for (std::string& line : console.take()) {
            line.erase(line.find_last_not_of(" \t\r") + 1); // (a pipe's or a script's line end)
            if (line == "quit" || line == "exit") {
                stopAsked = true;
            } else if (!line.empty()) {
                command(line);
            }
        }
        if (hooks.eachTurn) {
            hooks.eachTurn(game, now, command);
        }
        for (const auto& line : game.takeConsole()) {
            std::printf("%s\n", line.c_str());
        }
        while (const auto got = socket.receive(buffer)) {
            game.receive(got->from, std::span(buffer.data(), got->size), now);
        }
        game.tick(now);
        if (mode) {
            mode->tick(game, now);
            if (mode->takeLockChanged()) {
                std::printf("%s: %s\n", settings.modeId.c_str(), mode->locked() ? "locked" : "open");
            }
        }
        if (xwis) {
            xwis->tick(game, settings.port, now);
        }
        game.takeOutgoing(outgoing);
        for (const auto& d : outgoing) {
            socket.sendTo(d.to, d.bytes);
        }
        for (const auto& [peer, p] : game.players()) {
            if (known.try_emplace(peer, p.name).second) {
                std::printf("joined: %s\n", p.name.c_str());
            }
        }
        std::erase_if(known, [&](const auto& k) {
            if (game.players().contains(k.first)) {
                return false;
            }
            std::printf("left: %s\n", k.second.c_str());
            return true;
        });
        for (const auto& [who, bytes] : game.takeChat()) {
            std::printf("chat from %s (%zu bytes)\n", who.c_str(), bytes.size());
        }
        std::fflush(stdout);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    std::printf("stopping\n");
    if (xwis) {
        xwis->stop();
    }
    return 0;
}

/// nox.csf's text (none in an install without it), as the game's client reads it.
std::optional<strings::StringTable> loadStrings(const fs::path& gameDir, const fs::path& programDir)
{
    if (!fs::exists(gameDir / "nox.csf")) {
        return std::nullopt;
    }
    auto table = strings::StringTable::load(gameDir / "nox.csf");
    // A Russian fan translation's letters (Windows-1251 bytes) decoded, and the text it sends and
    // hears converted at the wire.
    const strings::CodepageGuess guess = strings::guessLegacyCodepage(table);
    if (const auto text = strings::adoptLegacyCodepage(&table, guess, std::nullopt); !text.plain()) {
        std::printf("nox.csf: %s: text read as Windows-1251 (letters shifted %d)\n", guess.reason, text.shift);
    }
    // The labels it lacks, in its own language, from lang/csf_<code>.txt beside the program.
    const std::string language = strings::guessCsfLanguage(table, strings::wireCodepage()).code;
    if (auto fallback = strings::loadCsfFallback(programDir / "lang", language)) {
        table.setFallback(std::move(fallback));
    }
    return table;
}

/// A mode's own flag (--undead-tide; its settings' --tide-seed...) at `i`, taken with its value.
bool takeModeFlag(const std::vector<std::string>& arguments, std::size_t& i, Settings& s)
{
    const std::string& a = arguments[i];
    for (const modes::Mode* m : modes::registry().all()) {
        if (!m->info.hostFlag.empty() && a == m->info.hostFlag) {
            s.modeId = m->info.id;
            return true;
        }
        for (const modes::OptionSpec& spec : m->info.options) {
            if (spec.legacyFlag.empty() || a != spec.legacyFlag) {
                continue;
            }
            if (spec.kind == modes::OptionSpec::Kind::Toggle) {
                s.modeOptions[m->info.id][spec.key] = "1";
                return true;
            }
            if (i + 1 < arguments.size()) {
                s.modeOptions[m->info.id][spec.key] = arguments[++i];
                return true;
            }
            return false;
        }
    }
    return false;
}

} // namespace

fs::path programFolder(const char* argv0)
{
    std::error_code ec;
#ifdef _WIN32
    std::vector<wchar_t> path(32768);
    const DWORD n = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (n > 0 && n < path.size()) {
        return fs::path(std::wstring(path.data(), n)).parent_path();
    }
#elif defined(__linux__)
    if (const fs::path self = fs::read_symlink("/proc/self/exe", ec); !ec) {
        return self.parent_path();
    }
#endif
    return fs::weakly_canonical(fs::absolute(argv0 ? argv0 : ".", ec), ec).parent_path();
}

void loadMods(const fs::path& programDir)
{
    modes::registerBuiltinModes();
    const fs::path mods = modes::modsFolder(programDir);
    for (const std::string& line : modes::modsReportLines(modes::loadMods(mods, modes::registry()))) {
        printLine(line);
    }
    // Their content packs, applied to the game's data files as they load.
    content::setContentPackLog(printLine);
    for (const std::string& line : content::installContentPacks(mods)) {
        printLine(line);
    }
    // (And a map script stopped for running too long.)
    server::setScriptLog(printLine);
}

std::string usage()
{
    return "usage: noxserver --host MAP [options]\n"
           "       noxserver --mod ID [--host MAP] [options]\n"
           "\n"
           "  --host MAP            the map to host: a name from the game's maps folder, or a .map file\n"
           "  --game-dir DIR        your Nox folder (else NOX_DATA, this folder, then the usual installs)\n"
           "  --name NAME           the game's name in the list\n"
           "  --port N              the UDP port (18590)\n"
           "  --local               only this machine can join, to try things out\n"
           "  --max-players N       how many can join\n"
           "  --password PW         asked of everyone who joins\n"
           "  --mode M              arena, ctf, flagball, kotr or elimination\n"
           "  --lessons N           a match's lesson limit\n"
           "  --time MINUTES        a match's time limit\n"
           "  --teams               team play\n"
           "  --no-weapons-respawn  weapons and armour don't come back after they're taken\n"
           "  --auto-respawn        players come back without pressing a key\n"
           "  --camper-alarm        mark campers (always on in CTF and elimination)\n"
           "  --map-cycle FILE      the maps in turn (the game folder's mapcycle.txt)\n"
           "  --no-map-cycle        disable rotation even when mapcycle.txt exists\n"
           "  --no-map-vote         no map vote at a match's end\n"
           "  --kick-votes N        the votes that kick a player\n"
           "  --sysop PW            the password of the original game's sysop command (this console, from the game)\n"
           "  --motd FILE           a text file shown to each player who joins\n"
           "  --rate N              updates a second to NoX Core players: 30, 60, 90 or 120 (60)\n"
           "  --min-client-level N  the oldest NoX Core client let in\n"
           "  --nearest-maths       modern rounding in place of the original's\n"
           "  --xwis NICK           list the game on XWIS under this login (password in NOXSERVER_XWIS_PASSWORD)\n"
           "  --mod ID              a game mode or mod by its id\n"
           "  --option KEY=VALUE    a setting of that mode (as often as needed)\n"
           "\n"
           "SERVER_README.txt has examples.\n";
}

std::optional<std::string> readArguments(const std::vector<std::string>& arguments, Settings& s)
{
    server::GameHost::Options& o = s.host;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& a = arguments[i];
        // The switches, then what takes a value.
        if (a == "--teams") {
            o.gameplayFlags |= 4u;
        } else if (a == "--weapons-respawn") {
            o.serverOptions |= 2u; // (as it starts)
        } else if (a == "--no-weapons-respawn") {
            o.serverOptions &= ~2u;
        } else if (a == "--auto-respawn") {
            o.autoRespawn = true;
        } else if (a == "--camper-alarm") {
            o.serverOptions |= 0x2000u;
        } else if (a == "--no-map-cycle") {
            o.mapCycleOn = false;
        } else if (a == "--local") {
            s.localOnly = true;
        } else if (a == "--no-map-vote") {
            o.mapVote = false;
        } else if (a == "--nearest-maths") {
            o.exactMaths = false;
        } else if (takeModeFlag(arguments, i, s)) {
            // (a mode's own flag: taken)
        } else if (i + 1 >= arguments.size()) {
            return a.starts_with("--") ? "unknown option, or one with no value: " + a : "what is \"" + a + "\"? (a map goes after --host)";
        } else {
            const std::string& value = arguments[++i];
            const int number = std::atoi(value.c_str());
            if (a == "--host") {
                s.map = value;
            } else if (a == "--game-dir") {
                s.gameDir = value;
            } else if (a == "--port") {
                if (number < 1 || number > 0xFFFF) {
                    return "--port takes 1 to 65535";
                }
                s.port = static_cast<std::uint16_t>(number);
            } else if (a == "--rate") {
                s.rate = number;
            } else if (a == "--name") {
                o.serverName = value;
            } else if (a == "--max-players") {
                o.maxPlayers = number;
            } else if (a == "--password") {
                o.password = value;
            } else if (a == "--min-client-level") {
                o.minClientLevel = static_cast<std::uint16_t>(std::clamp(number, 0, 0xFFFF));
            } else if (a == "--mode") {
                // (A map that can't be played so takes the first mode it can.)
                static const std::map<std::string, std::uint32_t> kModes{
                    {"arena", 0x100}, {"ctf", 0x20}, {"flagball", 0x40}, {"kotr", 0x10}, {"elimination", 0x400}};
                const auto mode = kModes.find(value);
                if (mode == kModes.end()) {
                    return "--mode takes arena, ctf, flagball, kotr or elimination";
                }
                o.gameFlags = (o.gameFlags & ~0x17F0u) | mode->second;
            } else if (a == "--lessons") {
                o.lessonLimits.fill(static_cast<std::uint16_t>(std::clamp(number, 0, 999)));
            } else if (a == "--time") {
                o.timeLimits.fill(static_cast<std::uint8_t>(std::clamp(number, 0, 255)));
            } else if (a == "--kick-votes") {
                o.kickVotes = number;
            } else if (a == "--map-cycle") {
                o.mapCycle = value;
            } else if (a == "--sysop") {
                o.sysopPassword = strings::fromUtf8(value);
            } else if (a == "--motd") {
                std::ifstream in(value, std::ios::binary);
                if (!in) {
                    return "--motd: can't read " + value;
                }
                o.motd = std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
                o.sendMotd = true;
            } else if (a == "--xwis") {
                s.xwisNick = value;
            } else if (a == "--mod") {
                s.modeId = value;
            } else if (a == "--option") {
                const auto eq = value.find('=');
                if (eq == std::string::npos || eq == 0) {
                    return "--option takes KEY=VALUE";
                }
                s.options[value.substr(0, eq)] = value.substr(eq + 1);
            } else {
                return "unknown option: " + a;
            }
        }
    }
    if (s.map.empty() && s.modeId.empty()) {
        return "name a map with --host, or a mode with --mod";
    }
    return std::nullopt;
}

int serve(Settings settings, const Hooks& hooks)
{
    server::GameHost::Options& o = settings.host;
    fs::path& gameDir = settings.gameDir;
    if (gameDir.empty()) {
        const auto found = io::findGameDir({});
        if (!found) {
            std::fprintf(stderr, "error: no Nox install found (set NOX_DATA or pass --game-dir)\n");
            return 1;
        }
        gameDir = *found;
    }
    const modes::Mode* entry = nullptr;
    if (!settings.modeId.empty()) {
        entry = modes::registry().find(settings.modeId);
        if (!entry || !entry->makeServer) {
            std::fprintf(stderr, "error: no game mode \"%s\"\n", settings.modeId.c_str());
            return 2;
        }
        if (entry->info.playerHost) {
            std::fprintf(stderr, "error: %s is hosted from the NoX Core client only (its host plays in it)\n", entry->info.name.c_str());
            return 2;
        }
        settings.modeId = entry->info.id;
    }

    // The game's tables, a mod's own data in place of the install's where it has some.
    std::shared_ptr<const server::ModeData> modeData;
    if (entry) {
        modeData = modes::gameDataFor(modes::registry(), *entry, settings.options);
    }
    const server::HostTables tables = server::hostTables(modeData.get(), false, gameDir, nullptr);
    if (modeData) {
        std::printf("%s: its own game data (%zu files, %zu bytes) in place of the install's\n", settings.modeId.c_str(),
                    modeData->files().size(), modeData->bytes());
        o.modeDataMerged = tables.merged; // (what each client's own merge must give)
    }
    if (tables.monsters) {
        std::ranges::for_each(tables.monsters->problems, printLine);
    }
    if (tables.gameData->beforePatch) {
        std::printf("warning: these Nox files are older than the 1.2b patch; some things will be missing, and Quest needs it\n");
    }
    const things::ThingDb& things = *tables.things;
    const auto strings = loadStrings(gameDir, settings.programDir);
    o.multiplier = std::max(1, settings.rate / server::kFrameRate);
    o.gameData = &*tables.gameData;
    o.modifiers = tables.modifiers ? &*tables.modifiers : nullptr;
    o.monsterDb = tables.monsters ? &*tables.monsters : nullptr;
    o.soundSets = tables.soundSets ? &*tables.soundSets : nullptr;
    o.strings = strings ? &*strings : nullptr;
    if (o.mapCycle.empty()) {
        o.mapCycle = gameDir / "mapcycle.txt"; // (without one a finished match plays its map again)
    }
    o.mapsDir = gameDir / "maps";

    // The mode's server side. It may make maps of its own (a lobby, generated levels), deleted at
    // the start and the end; with "slot", for several servers on one game folder, only that slot's.
    std::unique_ptr<modes::ServerMode> mode;
    fs::path map = settings.map;
    int slot = 0;
    const auto sweep = [&] { return slot > 0 ? mode->sweepOwn() : entry->sweepAll ? entry->sweepAll(o.mapsDir) : 0; };
    if (entry) {
        modes::OptionValues& options = settings.modeOptions[settings.modeId];
        for (const auto& [key, value] : settings.options) {
            options[key] = value;
        }
        if (const auto s = modes::option(options, "slot")) {
            slot = std::clamp(std::atoi(std::string(*s).c_str()), 1, 99);
        }
        mode = entry->makeServer(modes::ServerContext{
            .things = &things,
            .gameDir = gameDir,
            .mapsDir = o.mapsDir,
            .seed = static_cast<std::uint32_t>(std::chrono::system_clock::now().time_since_epoch().count()),
            .options = options,
            .slot = slot,
            .log = [id = settings.modeId](
                       std::string_view line) { std::printf("%s: %.*s\n", id.c_str(), static_cast<int>(line.size()), line.data()); },
            .modData = settings.programDir / "moddata"});
        if (const int swept = sweep(); swept != 0) {
            std::printf("%s: deleted %d old generated map(s)\n", settings.modeId.c_str(), swept);
        }
        const fs::path lobby = modes::configureHost(*entry, *mode, o);
        if (map.empty()) {
            if (lobby.empty()) {
                std::fprintf(stderr, "error: %s plays on a map you name: add --host MAP\n", settings.modeId.c_str());
                return 2;
            }
            map = lobby;
        }
    }
    if (!fs::exists(map)) { // (a map's name: the game's maps folder)
        map = o.mapsDir / settings.map / (settings.map + ".map");
    }
    const int result = hooks.instead ? hooks.instead(things, map, o, mode.get()) : run(things, map, settings, mode.get(), hooks);
    if (mode) {
        sweep();
    }
    return result;
}

} // namespace noxserver

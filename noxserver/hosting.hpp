// Hosting a game without a window: the command line, the game's tables and mode, and the loop that
// serves it on UDP (noxserver's main.cpp).
#pragma once

#include "noxcore/modes/registry.hpp"
#include "noxcore/server/game_host.hpp"
#include "noxcore/things/thing_db.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace noxserver {

/// What the command line asks for.
struct Settings {
    std::string map;                   ///< --host: a map's name, or a .map file (empty: the mode's own lobby)
    std::filesystem::path gameDir;     ///< --game-dir (empty: looked for, as the client looks for it)
    std::filesystem::path programDir;  ///< the program's folder: mods/, moddata/ and lang/ are beside it
    std::uint16_t port = 18590;        ///< --port (UDP)
    bool localOnly = false;            ///< --local: only this machine can join
    int rate = 60;                     ///< --rate: updates a second to NoX Core clients (stock ones get 30)
    std::string xwisNick;              ///< --xwis: posted to XWIS under this login
    std::string modeId;                ///< --mod, or a mode's own flag
    std::map<std::string, nox::modes::OptionValues> modeOptions; ///< each mode's settings by its own flags
    nox::modes::OptionValues options;  ///< --option key=value: the hosted mode's, over its own flags
    nox::server::GameHost::Options host;

    Settings()
    {
        host.serverName = "NoX Core";
        host.serverOptions = 2u; // (taken weapons and armour come back: ItemRespawn = 1, as the game's default.cfg has it)
    }
};

/// A development tool's additions; the server itself has none.
struct Hooks {
    /// Run in place of hosting, once all is loaded; its result is serve's.
    std::function<int(const nox::things::ThingDb&, const std::filesystem::path& map, nox::server::GameHost::Options&, nox::modes::ServerMode*)>
        instead;
    /// Each turn of the loop; `run` runs a console line.
    std::function<void(nox::server::GameHost&, std::uint32_t now, const std::function<void(const std::string&)>& run)> eachTurn;
};

/// A mode attached to its host for as long as this lives: detached whichever way the run ends.
class ModeAttached {
public:
    ModeAttached(nox::modes::ServerMode* mode, nox::server::GameHost& host) : mode_(mode), host_(host)
    {
        if (mode_) {
            mode_->attach(host_);
        }
    }
    ~ModeAttached()
    {
        if (mode_) {
            mode_->detach(host_);
        }
    }
    ModeAttached(const ModeAttached&) = delete;
    ModeAttached& operator=(const ModeAttached&) = delete;

private:
    nox::modes::ServerMode* mode_;
    nox::server::GameHost& host_;
};

/// The folder the running program is in (argv[0] only where the system can't say).
std::filesystem::path programFolder(const char* argv0);

/// The built-in modes and the mods beside the program, ready to host; what loaded on stderr.
void loadMods(const std::filesystem::path& programDir);

/// The command line's help.
std::string usage();

/// The command line into `settings`; what's wrong with it, if anything. (After loadMods: a mode's
/// own flags count.)
std::optional<std::string> readArguments(const std::vector<std::string>& arguments, Settings& settings);

/// Hosts the game until "quit" on the console, or Ctrl+C; the program's exit code.
int serve(Settings settings, const Hooks& hooks = {});

} // namespace noxserver

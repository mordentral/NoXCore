// The console's commands (app.hpp): the game's table and noxsdl's own switches.
#include "app.hpp"
#include "effects_draw.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/lobby/listing.hpp"
#include "noxcore/strings/l10n.hpp"
#include "noxcore/things/object_class.hpp"
#include "noxcore/util/text.hpp"
#include "noxcore/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <utility>

namespace fs = std::filesystem;

namespace noxsdl {

/// The console's commands: the game's table (names, sub-commands and who
/// may run them, help texts ParseCmd.c:<words>help), what a client can do with them here, and
/// noxsdl's own debug switches (the command line's --no-light and such) under "noxsdl".
std::vector<Console::Command> consoleCommands(App& app)
{
    using C = Console::Command;
    using Args = Console::Args;
    Console& con = *app.console;
    // notYet: a stand-in for a command noxsdl doesn't do yet.
    const auto notYet = [&con](const char* what) {
        return [&con, what](const Args&) { con.print(std::string(what) + ": not in NoX Core yet", Grey); };
    };
    // The host's: run whole on the game we host (our player issuing it); joined to another's
    // server, nothing to run them on.
    const auto hostOnly = [&app, &con](const Args&) {
        if (!app.host) {
            con.print("a host's command: NoX Core isn't hosting this game", Grey);
            return;
        }
        const std::uint32_t me = app.live ? app.live->client().netCode() : 0;
        // (run on the server's thread; what it printed comes back at a frame's start)
        app.host->command(std::string(con.currentLine()), me, [&con](const std::vector<std::string>& lines) {
            for (const auto& line : lines) {
                con.print(line, White);
            }
        });
    };
    // onOff: a switch's new state: "on", "1", "yes" or "true" turn it on, any other word off; no word flips it.
    const auto onOff = [](const Args& a, bool now) {
        if (a.empty()) {
            return !now;
        }
        std::string v = a[0];
        std::ranges::transform(v, v.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return v == "on" || v == "1" || v == "yes" || v == "true";
    };
    // join: the words from `from` on, joined by spaces.
    const auto join = [](const Args& a, std::size_t from = 0) {
        std::string s;
        for (std::size_t i = from; i < a.size(); ++i) {
            s += (s.empty() ? "" : " ") + a[i];
        }
        return s;
    };
    const auto columns = [&con](const std::vector<std::string>& names, std::size_t perLine) {
        // A few to a line, as list maps prints them (four).
        std::string line;
        for (std::size_t i = 0; i < names.size(); ++i) {
            line += names[i] + "  ";
            if ((i + 1) % perLine == 0) {
                con.print(line, Yellow);
                line.clear();
            }
        }
        if (!line.empty()) {
            con.print(line, Yellow);
        }
    };
    // thingsOf: the names of things of class `cls`; with a subMask, only those with (wantSub) or without
    // any of those subclass bits.
    const auto thingsOf = [&app](std::uint32_t cls, std::uint32_t subMask, bool wantSub) {
        std::vector<std::string> out;
        for (const auto& t : app.things.things) {
            const std::uint32_t c = nox::things::thingClasses(t);
            if (!(c & cls)) {
                continue;
            }
            const bool sub = (nox::things::thingSubclasses(t) & subMask) != 0;
            if (subMask == 0 || sub == wantSub) {
                out.push_back(t.name);
            }
        }
        return out;
    };
    namespace OC = nox::things::ObjectClass;
    constexpr std::uint32_t kStaffs = nox::things::ObjectSubclass::StaffWands;

    // The game's table in its order: name, who may run it (Console::Command's flags: 1 host, 2 client,
    // 0x10 cheat), help id (empty: filled in below), what runs, sub-commands.
    std::vector<C> c;
    // The cheat word (the table's first entry, its name kept scrambled).
    c.push_back({"racoiaws", 0x47, "noHelp", [&app, &con](const Args&) {
                     app.cheats = !app.cheats;
                     con.print(app.cheats ? "cheats on" : "cheats off", Yellow);
                 }});
    c.push_back({"allow", 1, "", {}, {{"user", 1, "", hostOnly}, {"IP", 1, "", hostOnly}}});
    c.push_back({"audtest", 3, "", notYet("audtest (there's no sound yet)")});
    c.push_back({"ban", 1, "", hostOnly});
    c.push_back({"bind", 3, "", [&app, &con, join](const Args& a) {
                     // A chat macro: the key says the line.
                     if (a.size() < 2 || !nox::config::findKey(a[0])) {
                         con.print(con.text("bindhelp"), Red);
                         return;
                     }
                     app.macros[a[0]] = join(a, 1);
                 }});
    c.push_back({"broadcast", 1, "", hostOnly});
    c.push_back({"cheat", 0x11, "", {},
                 {{"ability", 1, "", hostOnly},
                  {"goto", 1, "", hostOnly},
                  {"health", 1, "", hostOnly},
                  {"mana", 1, "", hostOnly},
                  {"level", 1, "", hostOnly},
                  {"spells", 1, "", hostOnly},
                  {"gold", 1, "", hostOnly},
                  {"re-enter", 1, "", hostOnly}}});
    c.push_back({"clear", 3, "", [&con](const Args&) { con.clear(); }});
    c.push_back({"exec", 1, "", hostOnly});
    c.push_back({"execrul", 3, "", [&app, &con](const Args& a) {
                     // Each line of a .rul file in the game folder run as typed.
                     if (a.empty()) {
                         con.print(con.text("execrulhelp"), Red);
                         return;
                     }
                     fs::path file = app.gameDir / a[0];
                     if (!file.has_extension()) {
                         file += ".rul";
                     }
                     std::ifstream in(file);
                     if (!in) {
                         con.print("can't read " + nox::pathUtf8(file), Red);
                         return;
                     }
                     std::string line;
                     while (std::getline(in, line)) {
                         if (!line.empty() && line.back() == '\r') {
                             line.pop_back();
                         }
                         if (!line.empty()) {
                             con.run(line);
                         }
                     }
                 }});
    const auto leave = [&app](const Args&) {
        if (app.live) {
            app.live->quit(); // leave the game properly
        } else {
            app.quitRequested = true;
        }
    };
    c.push_back({"exit", 3, "", leave});
    c.push_back({"gamma", 3, "", notYet("gamma")});
    c.push_back({"help", 3, "", {}}); // (filled in below: it lists the table)
    c.push_back({"image", 3, "", notYet("image")});
    c.push_back({"kick", 1, "", hostOnly});
    c.push_back({"list", 3, "", {},
                 {{"armor", 3, "", [=](const Args&) { columns(thingsOf(OC::Armor, 0, false), 4); }},
                  {"maps", 3, "", [&app, columns](const Args&) {
                       std::vector<std::string> maps;
                       std::error_code ec;
                       for (const auto& d : fs::directory_iterator(app.gameDir / "maps", ec)) {
                           if (d.is_directory() && fs::exists(nox::resolveNoCase(d.path() / (d.path().filename() += ".map")))) {  // a map is a folder holding <name>.map (any case)
                               maps.push_back(nox::pathUtf8(d.path().filename()));
                           }
                       }
                       std::ranges::sort(maps);
                       columns(maps, 4);
                   }},
                  {"spells", 3, "", [&app, columns](const Args&) {
                       std::vector<std::string> names;
                       for (const auto& s : app.things.spells) {
                           names.push_back(s.id);
                       }
                       columns(names, 3);
                   }},
                  {"staffs", 3, "", [=](const Args&) { columns(thingsOf(OC::Weapon, kStaffs, true), 3); }},
                  {"weapons", 3, "", [=](const Args&) { columns(thingsOf(OC::Weapon, kStaffs, false), 4); }},
                  {"users", 3, "", [&app, &con](const Args&) {
                       if (!app.live) {
                           return;
                       }
                       for (const auto& [code, p] : app.live->client().world().players()) {
                           con.print(p.name + "  (" + std::to_string(code) + ")", Yellow);
                       }
                   }}}});
    c.push_back({"lock", 3, "", notYet("lock")});
    c.push_back({"load", 0x11, "", hostOnly});
    c.push_back({"log", 0x13, "", {},
                 {{"console", 3, "", [&app, &con](const Args&) {
                       con.logTo(app.gameDir / "console.log");
                       con.print("logging to " + nox::pathUtf8(app.gameDir / "console.log"), Yellow);
                   }},
                  {"file", 3, "", [&app, &con](const Args& a) {
                       const fs::path file = app.gameDir / nox::pathFromUtf8(a.empty() ? "console.log" : a[0]);
                       con.logTo(file);
                       con.print("logging to " + nox::pathUtf8(file), Yellow);
                   }},
                  {"stop", 3, "", [&con](const Args&) { con.logTo({}); }}}});
    c.push_back({"macros", 3, "", {}, {{"on", 1, "", hostOnly}, {"off", 1, "", hostOnly}}});
    c.push_back({"menu", 3, "", {},
                 {{"vidopt", 3, "", [&app, &con](const Args&) {
                       con.close(app.window);
                       openOptions(app);
                   }},
                  {"options", 3, "", [&app, &con](const Args&) {
                       con.close(app.window);
                       openOptions(app);
                   }}}});
    // mute / unmute: a player in the game, by name in any case (playerByName),
    // gets status bit 8 here only; their chat and bubbles stop.
    const auto mutePlayer = [&app, &con, join](const Args& a, bool mute) {
        if (a.empty()) {
            con.print(con.text(mute ? "mutehelp" : "unmutehelp"), Red);
            return;
        }
        const std::string name = join(a);
        if (app.live) {
            for (const auto& [code, p] : app.live->client().world().players()) {
                if (nox::util::lowered(p.name) == nox::util::lowered(name)) {
                    if (mute) {
                        app.muted.insert(code);
                    } else {
                        app.muted.erase(code);
                    }
                    con.print(con.text(mute ? "Muted" : "UnMuted", {name}), Red);
                    return;
                }
            }
        }
        con.print(con.text("UserNotFound", {name}), Red);
    };
    c.push_back({"mute", 3, "", [mutePlayer](const Args& a) { mutePlayer(a, true); }});
    c.push_back({"quit", 3, "", leave});
    c.push_back({"say", 3, "", [&app, join](const Args& a) {
                     if (app.live && !a.empty()) {
                         app.live->client().say(join(a));
                     }
                 }});
    const C quality{"quality", 3, "", {},
                    {{"modem", 3, "", notYet("set quality")},
                     {"isdn", 3, "", notYet("set quality")},
                     {"cable", 3, "", notYet("set quality")},
                     {"T1", 3, "", notYet("set quality")},
                     {"LAN", 3, "", notYet("set quality")}}};
    c.push_back({"set", 3, "", {},
                 {{"armor", 1, "", hostOnly},       {"cycle", 1, "", hostOnly},
                  {"frameratelimiter", 0x11, "", hostOnly}, {"god", 0x11, "", hostOnly},
                  {"lessons", 1, "", hostOnly},     {"monsters", 0x11, "", hostOnly},
                  {"name", 1, "", hostOnly},        {"netdebug", 0x13, "", notYet("set netdebug")},
                  {"ob", 0x13, "", notYet("set ob")}, {"players", 1, "", hostOnly},
                  quality,                          {"sage", 0x11, "", hostOnly},
                  {"savedebugcmd", 1, "", hostOnly}, {"spell", 1, "", hostOnly},
                  {"spellpoints", 0x11, "", hostOnly}, {"staff", 0x11, "", hostOnly},
                  {"staffs", 0x11, "", hostOnly},   {"sysop", 1, "", hostOnly},
                  {"time", 1, "", hostOnly},        {"weapon", 1, "", hostOnly},
                  {"weapons", 0x11, "", hostOnly},  {"team", 0x31, "", hostOnly},
                  {"mode", 0x31, "", hostOnly}}});
    // (noxcpp) "replay keep": this game's replay kept, as F8 (replay_file.hpp). While one is watched
    // (replay_view.hpp): "replay seek S" to S seconds in, "replay speed X", "replay chat" hidden or shown.
    c.push_back({"replay", 3, "", {},
                 {{"keep", 3, "", [&app, &con](const Args&) {
                      con.print(keepReplay(app) ? NOX_TR("replay.kept", "This game's replay will be kept.")
                                                : NOX_TR("replay.not_recording", "This game isn't being recorded (Options, More: Record Games)."),
                                Yellow);
                  }},
                  {"seek", 3, "", [&app](const Args& a) {
                       if (app.replay && !a.empty()) {
                           seekReplay(app, static_cast<std::uint32_t>(std::max(0.0, std::atof(a[0].c_str())) * 1000));
                       }
                   }},
                  {"speed", 3, "", [&app](const Args& a) {
                       if (app.replay && !a.empty()) {
                           const double x = std::atof(a[0].c_str());
                           auto& c = *app.replay->clock;
                           c.speedIndex = 0;
                           while (c.speedIndex + 1 < static_cast<int>(ReplayClock::kSpeeds.size()) && c.speed() < x) {
                               ++c.speedIndex;
                           }
                       }
                   }},
                  {"pause", 3, "", [&app](const Args&) {
                       if (app.replay) {
                           app.replay->clock->togglePause();
                       }
                   }},
                  {"chat", 3, "", [&app](const Args&) {
                       if (app.replay) {
                           app.replay->chatHidden = !app.replay->chatHidden;
                       }
                   }}}});
    c.push_back({"show", 3, "", {},
                 {{"bindings", 3, "", [&app, &con](const Args&) {
                       // The chat macros.
                       for (const auto& [key, line] : app.macros) {
                           con.print(key + " = " + line, White);
                       }
                   }},
                  {"game", 3, "", [&app, &con](const Args&) {
                       con.print(std::string("NoX Core ") + nox::version(), Yellow);
                       if (app.live) {
                           const auto& client = app.live->client();
                           con.print("server " + app.liveHost + ", map " + client.mapName(), Yellow);
                           con.print(std::string("game ") +
                                         std::string(nox::lobby::gameModeName(client.world().game().gameFlags)) +
                                         ", " + std::to_string(client.world().players().size()) + " players",
                                     Yellow);
                       }
                   }},
                  {"motd", 3, "", [&app, &con](const Args&) {
                       if (app.live) {
                           con.print(app.live->motd(), White);
                       }
                   }},
                  {"rank", 3, "", [&app, &con](const Args&) {
                       if (!app.live) {
                           return;
                       }
                       for (const auto& [code, p] : app.live->client().world().players()) {
                           con.print(p.name + "  kills " + std::to_string(p.kills) + "  lessons " +
                                         std::to_string(p.lessons),
                                     Yellow);
                       }
                   }},
                  {"perfmon", 3, "", [&app](const Args&) { app.showFps = !app.showFps; }},
                  {"extents", 0x13, "", notYet("show extents")},
                  {"gui", 3, "", [&app](const Args&) { app.renderGui = !app.renderGui; }},
                  {"ai", 0x11, "", hostOnly},
                  {"info", 7, "", [&app, &con](const Args&) {
                       if (!app.live) {
                           return;
                       }
                       const auto& client = app.live->client();
                       if (const auto* self = client.world().drawable(client.netCode())) {
                           con.print("net code " + std::to_string(client.netCode()) + " at " + std::to_string(self->x) +
                                         "," + std::to_string(self->y) + ", frame " + std::to_string(client.frame()),
                                     Yellow);
                       }
                   }},
                  {"mem", 0x13, "", notYet("show mem")},
                  {"netstat", 3, "", [&app, &con](const Args&) {
                       if (!app.live) {
                           return;
                       }
                       for (const auto& [code, p] : app.live->client().world().players()) {
                           con.print(p.name + "  " + std::to_string(p.latency) + " ms", Yellow);
                       }
                   }},
                  {"mmx", 3, "", [&con](const Args&) { con.print("no MMX: not used here", Yellow); }},
                  {"seq", 0x13, "", notYet("show seq")}}});
    // Left out for now: it can be abused (VD-94). Our servers still take the
    // original client's.
    c.push_back({"sysop", 7, "", notYet("sysop")});
    c.push_back({"telnet", 1, "", {}, {{"on", 1, "", hostOnly}, {"off", 1, "", hostOnly}}});
    c.push_back({"unset", 3, "", {},
                 {{"god", 1, "", hostOnly},
                  {"frameratelimiter", 1, "", hostOnly},
                  {"netdebug", 3, "", notYet("unset netdebug")},
                  {"sage", 1, "", hostOnly}}});
    c.push_back({"unmute", 3, "", [mutePlayer](const Args& a) { mutePlayer(a, false); }});
    c.push_back({"unbind", 3, "", [&app](const Args& a) {
                     if (!a.empty()) {
                         app.macros.erase(a[0]);
                     }
                 }});
    c.push_back({"unlock", 3, "", notYet("unlock")});
    c.push_back({"watch", 3, "", notYet("watch")});
    c.push_back({"window", 3, "", notYet("window")});
    c.push_back({"startSoloQuest", 5, "", hostOnly});
    c.push_back({"ques", 3, "", {}}); // (as help)
    // A weather drawn here alone, as a mod's nox.weather would set it, in place of the server's.
    c.push_back({"weather", Console::kNoxsdl,
                 "rain|snow|storm|fog|none [strength 0-1] [wind angle] [wind speed 0-1] [fade frames] | off: weather on your own screen; off: the game's",
                 [&app, &con](const Args& a) {
                     namespace wx = nox::modes::script::weather;
                     const std::string kind = a.empty() ? std::string() : a[0];
                     if (kind == "off") {
                         app.weatherHere.reset();
                         con.print("weather: the game's", Yellow);
                         return;
                     }
                     const wx::Kind k = kind == "rain" ? wx::Kind::Rain : kind == "snow" ? wx::Kind::Snow : kind == "storm" ? wx::Kind::Storm : kind == "fog" ? wx::Kind::Fog : wx::Kind::None;
                     if (k == wx::Kind::None && kind != "none") {
                         con.print("weather rain|snow|storm|fog|none [strength 0-1] [wind angle] [wind speed 0-1] [fade frames] | off", Grey);
                         return;
                     }
                     const auto number = [&a](std::size_t i, double fallback) { return a.size() > i ? std::strtod(a[i].c_str(), nullptr) : fallback; };
                     wx::Told told;
                     told.state = wx::make(k, number(1, 1.0), number(2, 0.0), number(3, 0.0));
                     told.fade = static_cast<std::uint16_t>(std::clamp(number(4, 0.0), 0.0, 65535.0));
                     told.serial = (app.weatherHere ? app.weatherHere->serial : 0x80000000u) + 1;
                     app.weatherHere = told;
                     con.print("weather " + kind + (!app.weather ? " (not drawn: no GPU shaders)" : app.weatherEffects == 0 ? " (not drawn: weather effects are off in Options)" : ""), Yellow);
                 }});
#ifndef NOX_NO_TEST_COMMANDS
    // noxcpp's test commands on the game we host (nx help): spawn, give, god, heal, goto...
    // (Not in release builds: NOX_TEST_COMMANDS=OFF leaves them out, so a host can't cheat.)
    c.push_back({"nx", Console::kNoxsdl, "noxcpp's test commands on a game NoX Core hosts (nx help)", hostOnly});
    // (Tests) something we carry put on or taken in hand, by its type's name.
    c.push_back({"wear", Console::kNoxsdl, "TYPE...: puts on what we carry of it, or takes it off (tests)", [&app](const Args& a) {
                     if (!app.live || !app.art) {
                         return;
                     }
                     auto& client = app.live->client();
                     for (const auto& name : a) {
                         for (const auto& [netCode, item] : client.world().self().inventory) {
                             const TypeArt* art = app.art->get(item.typeId);
                             if (art && art->name == name) {
                                 item.equipped ? client.unequip(netCode) : client.equip(netCode);
                                 break;
                             }
                         }
                     }
                 }});
    // (Tests) the rest of the line to the NoX Core mode we host, as its own console takes it
    // (a mod's console: "mod dd status").
    c.push_back({"mod", Console::kNoxsdl, "LINE: the line to the NoX Core mode this game hosts, its console's answer printed (tests)",
                 [&app, &con](const Args& a) {
                     if (!app.host) {
                         con.print("a host's command: NoX Core isn't hosting this game", Grey);
                         return;
                     }
                     std::string line;
                     for (const auto& w : a) {
                         line += (line.empty() ? "" : " ") + w;
                     }
                     app.host->modeCommand(line, [&con](const std::vector<std::string>& lines) {
                         if (lines.empty()) {
                             con.print("mod: no answer (no mode, or not its command)", Grey);
                         }
                         for (const auto& l : lines) {
                             con.print(l, White);
                         }
                     });
                 }});
#endif

    // noxsdl's own: the command line's debug switches, at any time.
    // A switch changed as the Options window would change it, so it's applied the same way.
    const auto extras = [&app](auto change) {
        OptionsWindow::Extras e = currentExtras(app);
        change(e);
        applyExtras(app, e);
    };
    const auto says = [&con](const char* what, bool on) { con.print(std::string(what) + (on ? " on" : " off"), Yellow); };
    // A plain switch: an App flag set (or flipped) and said.
    const auto toggle = [&app, onOff, says](const char* name, bool App::*flag) {
        return [&app, onOff, says, name, flag](const Args& a) {
            app.*flag = onOff(a, app.*flag);
            says(name, app.*flag);
        };
    };
    C noxsdl{"noxsdl", Console::kNoxsdl, "noxsdl's own switches (the command line's)", {}, {}};
    noxsdl.sub = {
#ifndef NOX_NO_TEST_COMMANDS
        // (Not in release builds: lighting and line of sight off, and the ambient light below,
        // would show a game's dark places and what's behind walls.)
        {"light", Console::kNoxsdl, "[on|off]: the lighting (--no-light)", toggle("light", &App::lighting)},
        {"sight", Console::kNoxsdl, "[on|off]: line of sight (--sight)", [&app, onOff, says](const Args& a) {
             const bool now = app.lineOfSight.value_or(app.live != nullptr);
             app.lineOfSight = onOff(a, now);
             says("sight", *app.lineOfSight);
         }},
#endif
        {"softedges", Console::kNoxsdl, "[on|off]: the sight's soft edge this session (Options' Soft Shadow Edge)",
         toggle("softedges", &App::softShadowEdge)},
        {"fade", Console::kNoxsdl, "[on|off]: what leaves sight fades out this session (Options' Fade Objects)",
         toggle("fade", &App::fadeObjects)},
        {"walls", Console::kNoxsdl, "classic [on|off]: the game's own wall culling (cuts at the view's edges, corners cut through)",
         [&app, onOff, says, &con](const Args& a) {
             if (a.empty() || a[0] != "classic") {
                 con.print("noxsdl walls classic [on|off]", Yellow);
                 return;
             }
             app.classicWalls = onOff(Args(a.begin() + 1, a.end()), app.classicWalls);
             says("walls classic", app.classicWalls);
         }},
        {"nameplates", Console::kNoxsdl, "[on|off]: names over players", toggle("nameplates", &App::namePlates)},
        {"pending", Console::kNoxsdl,
         "[shaded|final|hidden]: a map editor session's edits not yet published, in the game: greyed (shaded), as they will "
         "look (final), or not shown (hidden); remembered",
         [&app, &con](const Args& a) {
             if (!a.empty()) {
                 std::string all;
                 for (const auto& w : a) all += w; // ("as final")
                 if (const auto v = nox::mapedit::parsePendingView(all)) {
                     app.pendingView = *v;
                     saveExtras(app, currentExtras(app));
                 } else {
                     con.print("noxsdl pending [shaded|final|hidden]", Yellow);
                     return;
                 }
             }
             con.print(std::string("pending changes: ") + nox::mapedit::pendingViewName(app.pendingView) +
                           (app.editSession && app.editSession->inSession() ? "" : " (in a map editor session)"),
                       Yellow);
         }},
        {"fps", Console::kNoxsdl, "[on|off]: the frame-rate counter (--no-fps)", toggle("fps", &App::showFps)},
        {"fonts", Console::kNoxsdl,
         "[csf [size]]: each face's glyph atlas (glyphs, pages, time spent); csf first measures every text of nox.csf "
         "(as the language has it) at the HUD's text size, or `size` pixels",
         [&app, &con](const Args& a) {
             if (!app.fontFaces || !app.font || !app.largeFont) {
                 return;
             }
             if (!a.empty() && a[0] == "csf" && app.strings) {
                 const float s = Hud::scale(app.camera.viewWidth, app.camera.viewHeight);
                 const int size = a.size() > 1 ? std::max(6, std::atoi(a[1].c_str())) : app.font->gameFontSize(s);
                 const int large = a.size() > 1 ? size : app.largeFont->gameFontSize(s);
                 const std::uint64_t began = SDL_GetPerformanceCounter();
                 std::size_t texts = 0;
                 for (const auto& e : app.strings->entries()) {
                     for (const auto& v : e.variants) {
                         const std::string t = nox::strings::toUtf8(v.text);
                         app.font->measure(t, size);
                         app.largeFont->measure(t, large);
                         ++texts;
                     }
                 }
                 const double ms = static_cast<double>(SDL_GetPerformanceCounter() - began) * 1000.0 /
                                   static_cast<double>(SDL_GetPerformanceFrequency());
                 con.print("fonts: " + std::to_string(texts) + " texts measured at " + std::to_string(size) + " and " +
                               std::to_string(large) + " px in " + std::to_string(static_cast<int>(ms)) + " ms",
                           Yellow);
             }
             for (const auto& [name, st] : app.fontFaces->atlasStats()) {
                 // (one line a face; snprintf: the counts and times side by side)
                 char line[256];
                 std::snprintf(line, sizeof line, "%s: %zu glyphs, %zu pages (%zu MB), %zu uploads, %.1f ms (slowest %.2f ms)",
                               name.c_str(), st.glyphs, st.pages, st.pages * 4, st.uploads, st.milliseconds, st.slowest);
                 con.print(line, White);
                 SDL_Log("fonts: %s", line);
             }
         }},
        {"journal", Console::kNoxsdl,
         "test [N]: the journal filled with the csf's first N (all) Journal: entries, as if the server had sent them, and "
         "opened (the text's look in a language)",
         [&app, &con](const Args& a) {
             if (a.empty() || a[0] != "test" || !app.live || !app.strings || !app.inventory) {
                 return;
             }
             const std::size_t most = a.size() > 1 ? static_cast<std::size_t>(std::max(0, std::atoi(a[1].c_str()))) : SIZE_MAX;
             std::size_t added = 0;
             for (const auto& e : app.strings->entries()) {
                 constexpr std::string_view kPrefix = "Journal:";
                 if (added >= most || !e.label.starts_with(kPrefix) || e.label.ends_with("Label") ||
                     e.label.size() - kPrefix.size() >= 64) {
                     continue;
                 }
                 // MSG_JOURNAL_MSG: add (1), the entry's label (64 bytes), its type (white, quest, done, hint).
                 std::array<std::uint8_t, 68> m{0xD5, 1};
                 const std::string_view entry = std::string_view(e.label).substr(kPrefix.size());
                 std::copy(entry.begin(), entry.end(), m.begin() + 2);
                 const std::uint16_t type = std::array<std::uint16_t, 4>{1, 2, 4, 8}[added % 4];
                 m[66] = static_cast<std::uint8_t>(type);
                 app.live->client().injectForTest(m);
                 ++added;
             }
             if (!app.inventory->isOpen()) {
                 app.inventory->toggle();
             }
             app.inventory->toggleJournal();
             con.print("journal: " + std::to_string(added) + " entries", Yellow);
         }},
        {"killfeed", Console::kNoxsdl, "[on|off|test]: the kill feed (Options' Kill Feed); test shows three kills",
         [&app, onOff, says](const Args& a) {
             if (!a.empty() && a[0] == "test" && app.live) {
                 // Three made-up kills with us in them: a weapon, a damage type, a bolt's bow.
                 const auto me = app.live->client().netCode();
                 const auto frame = gameFrame(app);
                 // KillLine: attacker, assist, victim, weapon, kind (1 a thing type, 2 a damage type), frame.
                 app.kills.push_back({me, 0, me, typeIdOf(app.things, "WarHammer"), 1, frame});
                 app.kills.push_back({me, me, me, 1, 2, frame});
                 app.kills.push_back({0, 0, me, typeIdOf(app.things, "CrossBow"), 1, frame});
                 return;
             }
             app.killFeed = onOff(a, app.killFeed);
             says("killfeed", app.killFeed);
         }},
        {"banner", Console::kNoxsdl, "test [defeat]: the game-over banner with made-up words",
         [&app](const Args& a) {
             if (a.empty() || a[0] != "test" || !app.strings) {
                 return;
             }
             const bool defeat = a.size() > 1 && a[1] == "defeat";
             const auto text = [&](const char* id) { return tableText(app, id).value_or(id); };
             std::string words = text("cdecode.c:TimeLimitReached");
             words += defeat ? text("cdecode.c:DM_Loss") : text("cdecode.c:DM_MaleVictory");
             if (const auto at = words.find("%s"); at != std::string::npos) {
                 words.replace(at, 2, "Bramble");
             }
             app.banner = App::GameOverBanner{words, defeat, SDL_GetTicks()};
         }},
        {"charges", Console::kNoxsdl, "test [N MAX] | off: the weapon panel's charges bar and count with made-up numbers",
         [&app](const Args& a) {
             if (!app.inventory) {
                 return;
             }
             if (!a.empty() && a[0] == "test") {
                 const int n = a.size() > 1 ? std::atoi(a[1].c_str()) : 3;
                 const int max = a.size() > 2 ? std::atoi(a[2].c_str()) : 8;
                 app.inventory->setTestCharges(std::pair{n, max});
             } else {
                 app.inventory->setTestCharges(std::nullopt);
             }
         }},
        {"gamma", Console::kNoxsdl, "[1-10]: the brightness (Insert / Delete; noxcore.cfg's Gamma)",
         [&app, &con](const Args& a) {
             if (!a.empty()) {
                 app.gamma = std::clamp(std::atoi(a[0].c_str()), 1, 10);
             }
             con.print("gamma " + std::to_string(app.gamma) +
                           (app.shaders && app.shaders->gamma() ? "" : " (needs the GPU renderer's shaders)"),
                       Yellow);
         }},
        {"hdimages", Console::kNoxsdl, "[on|off]: images from the HD image pack (Options' Art, --hd-images)",
         [&app, &con, onOff, extras](const Args& a) {
             if (app.imagePack.empty()) {
                 con.print("no image pack (video_hd.nxp beside noxcore.exe or in the game folder, or --image-pack)", Grey);
                 return;
             }
             const bool on = onOff(a, app.sprites && app.sprites->usingPack(app.imagePack));
             extras([on](OptionsWindow::Extras& e) { e.hdImages = on; });
             con.print(std::string("hdimages ") + (app.sprites && app.sprites->usingPack(app.imagePack) ? "on" : "off"), Yellow);
         }},
        {"hdanimations", Console::kNoxsdl, "[on|off]: characters from the HD animation pack (Options' Art, --hd-animations)",
         [&app, &con, onOff, extras](const Args& a) {
             if (app.animationPack.empty()) {
                 con.print("no animation pack (video_hd_animations.nxp beside noxcore.exe or in the game folder, or --animation-pack)", Grey);
                 return;
             }
             const bool on = onOff(a, app.sprites && app.sprites->usingPack(app.animationPack));
             extras([on](OptionsWindow::Extras& e) { e.hdAnimations = on; });
             con.print(std::string("hdanimations ") + (app.sprites && app.sprites->usingPack(app.animationPack) ? "on" : "off"), Yellow);
         }},
        {"originalfonts", Console::kNoxsdl, "[on|off]: the game's text in the Nox-style fonts, off in Caudex (Options' Original Style Fonts, --original-fonts)",
         [&app, &con, onOff, extras](const Args& a) {
             const bool on = onOff(a, app.originalFonts);
             extras([on](OptionsWindow::Extras& e) { e.originalFonts = on; });
             con.print(std::string("originalfonts ") + (app.originalFonts ? "on" : "off") +
                           (app.font ? " (" + app.font->name() + ")" : std::string()),
                       Yellow);
         }},
        {"bloom", Console::kNoxsdl, "[on|off|0-1]: bloom, or how much (--no-bloom, --bloom N)",
         [&app, &con, onOff, says, extras](const Args& a) {
             if (!a.empty() && (std::isdigit(static_cast<unsigned char>(a[0][0])) || a[0][0] == '.')) {  // a number: the strength, and bloom on
                 app.bloomStrength = std::clamp(std::strtof(a[0].c_str(), nullptr), 0.0f, 1.0f);
                 app.bloom.reset(); // (made again with the new strength)
                 extras([](OptionsWindow::Extras& e) { e.bloom = true; });
                 con.print("bloom " + std::to_string(app.bloomStrength), Yellow);
                 return;
             }
             const bool on = onOff(a, app.bloom != nullptr);
             extras([on](OptionsWindow::Extras& e) { e.bloom = on; });
             says("bloom", app.bloom != nullptr);
         }},
        {"gridlight", Console::kNoxsdl, "[on|off]: the game's light grid instead of per-pixel (--grid-light)",
         [&app, onOff, says, extras](const Args& a) {
             const bool grid = onOff(a, !app.light.perPixel());
             extras([grid](OptionsWindow::Extras& e) { e.lighting = grid ? e.kLightGrid : std::max(e.lighting, e.kLightPixel); });
             says("gridlight", !app.light.perPixel());
         }},
        {"dynamicshadows", Console::kNoxsdl, "[on|off]: walls and objects stop the lights (--dynamic-shadows)",
         [&app, &con, onOff, says, extras](const Args& a) {
             const bool on = onOff(a, app.light.shadows());
             extras([on](OptionsWindow::Extras& e) { e.lighting = on ? e.kLightShadows : std::min(e.lighting, e.kLightPixel); });
             if (app.shadowSetup.waiting) {
                 con.print("dynamicshadows on, once their masks are made (it's asked about now)", Yellow);
                 return;
             }
             says("dynamicshadows", app.light.shadows());
         }},
        {"lightlooks", Console::kNoxsdl, "[LIST]: dynamic shadows' extra looks: names, all, none, or -name,+name (--light-looks)",
         [&app, &con](const Args& a) {
             if (!a.empty() && !app.dynamic.looks.set(a[0])) {
                 LightLooks all;
                 all.set("all");
                 con.print("lightlooks: names are " + all.text(), Grey);
             }
             con.print("lightlooks " + app.dynamic.looks.text() + (dynamicLightOn(app) ? "" : " (needs dynamic shadows)"), Yellow);
         }},
        {"ambientlight", Console::kNoxsdl, "[20-100|auto]: how much of a map's own light dynamic shadows leave, percent, or by the place (--ambient-light)",
         [&app, &con, extras](const Args& a) {
             if (!a.empty()) {
                 extras([&a](OptionsWindow::Extras& e) { e.setAmbient(a[0]); });
             }
             const std::string now = app.dynamic.autoAmbientOn ? "auto (" + std::to_string(app.dynamic.autoAmbient.percent()) + "% here)" : std::to_string(app.dynamic.ambientLight);
             con.print("ambientlight " + now + (dynamicLightOn(app) ? "" : " (needs dynamic shadows)"), Yellow);
         }},
        {"shadowdarkness", Console::kNoxsdl, "[0-100]: how dark dynamic shadows are, percent (--shadow-darkness)",
         [&app, &con, extras](const Args& a) {
             if (!a.empty()) {
                 extras([&a](OptionsWindow::Extras& e) { e.setShadowDarkness(a[0]); });
             }
             con.print("shadowdarkness " + std::to_string(app.dynamic.shadowDarkness) + (dynamicLightOn(app) ? "" : " (needs dynamic shadows)"), Yellow);
         }},
        {"stockeffects", Console::kNoxsdl, "[on|off]: the effects' pixel shapes and sprites: Smooth Spell FX and HD FX off (--stock-effects)",
         [onOff, says, extras](const Args& a) {
             const bool stock = onOff(a, !fxdraw::smoothOn() && !fxdraw::spellFxOn());
             extras([stock](OptionsWindow::Extras& e) {
                 e.smoothEffects = !stock;
                 e.hdSpellFx = !stock;
             });
             says("stockeffects", !fxdraw::smoothOn() && !fxdraw::spellFxOn());
         }},
#ifndef NOX_NO_TEST_COMMANDS
        {"ambient", Console::kNoxsdl, "R G B | off: the ambient light instead of the map's (--ambient)",
         [&app, &con](const Args& a) {
             if (a.size() >= 3) {
                 Rgb c{};
                 for (std::size_t i = 0; i < 3; ++i) {
                     c[i] = static_cast<std::uint8_t>(std::clamp(std::atoi(a[i].c_str()), 0, 255));
                 }
                 app.ambient = c;
             } else {
                 app.ambient.reset();
             }
             con.print(app.ambient ? "ambient set" : "ambient: the map's", Yellow);
         }},
        {"leavenotice", Console::kNoxsdl, "test | off: the leaving notice counting down, without leaving",
         [&app](const Args& a) {
             app.leavingNoticeTestMs = !a.empty() && a[0] == "test" ? std::max<std::uint64_t>(SDL_GetTicks(), 1) : 0;
         }},
        {"voice", Console::kNoxsdl, "FILE: a line's voice played as a script's ChatTimer has it played (tests: Options' Subtitles)",
         [&app, &con](const Args& a) {
             if (a.empty() || !app.cinematics) {
                 con.print("noxsdl voice FILE: in a game", Yellow);
                 return;
             }
             app.cinematics->hostClient().playVoice(a[0], 100);
         }},
#endif
        {"videomode", Console::kNoxsdl, "WxH: how much of the world a game shows (--video-mode)",
         [&app, &con](const Args& a) {
             const auto wh = a.empty() ? std::nullopt : parseSize(a[0]);
             if (!wh || !app.input) {
                 con.print("videomode " + std::to_string(app.viewWidth) + "x" + std::to_string(app.viewHeight), Yellow);
                 return;
             }
             auto config = app.input->config();
             config.set("VideoMode", std::to_string(wh->first) + " " + std::to_string(wh->second) + " 16");  // VideoMode's third word: the colour depth
             applySettings(app, config);
         }},
        {"videosize", Console::kNoxsdl, "N: the game window, 40-100% (--video-size)",
         [&app](const Args& a) {
             if (!a.empty()) {
                 stepWindowSize(app, std::atoi(a[0].c_str()) - app.windowSize);
             }
         }},
        {"zoom", Console::kNoxsdl, "Z: the viewer's zoom (--zoom; a game's view is fixed)",
         [&app, &con](const Args& a) {
             if (app.live) {
                 con.print("a game's view is fixed: videomode / videosize", Grey);
             } else if (!a.empty()) {
                 app.camera.zoom = std::clamp(std::strtof(a[0].c_str(), nullptr), 0.125f, 16.0f);
             }
         }},
        {"renderer", Console::kNoxsdl, "which one is drawing (--gpu / --no-gpu, at start)",
         [&app, &con](const Args&) {
             con.print(std::string("renderer ") + SDL_GetRendererName(app.renderer) +
                           (app.shaders ? ", with NoX Core's shaders" : ""),
                       Yellow);
         }},
    };
    c.push_back(noxsdl);
    // The world in first person (view3d.hpp); not listed by help.
    c.push_back({"view3d", Console::kNoxsdl, "[on|off|first|third] | tilt [DEGREES] | walls [PERCENT] | models [on|off] | above [on|off]: the world in first person",
                 [&app, &con, onOff, says, extras](const Args& a) {
                     if (!a.empty() && a[0] == "above") {
                         // Options' 3D Everything.
                         const bool on = onOff(Args(a.begin() + 1, a.end()), app.view3d.fromAbove());
                         extras([on](OptionsWindow::Extras& e) { e.models3d = on; });
                         says("view3d above", app.view3d.fromAbove());
                         return;
                     }
                     if (!a.empty() && (a[0] == "tilt" || a[0] == "walls")) {
                         // Its look: how far pictures lean back, how much taller walls stand.
                         const bool tilt = a[0] == "tilt";
                         if (a.size() > 1) {
                             const float v = std::strtof(a[1].c_str(), nullptr);
                             tilt ? app.view3d.setTilt(v) : app.view3d.setWallRaise(v / 100);
                         }
                         con.print(tilt ? "view3d tilt " + std::to_string(std::lround(app.view3d.tilt()))
                                        : "view3d walls " + std::to_string(std::lround(app.view3d.wallRaise() * 100)),
                                   Yellow);
                         return;
                     }
                     if (!a.empty() && a[0] == "models") {
                         // The model pack's models (view3d_models.hpp) in place of pictures, when there's a pack.
                         app.view3d.setModels(onOff(Args(a.begin() + 1, a.end()), app.view3d.models()));
                         says("view3d models", app.view3d.models());
                         if (!app.view3d.hasModelPack()) {
                             con.print("no model pack (models3d.nxm beside noxcore.exe or in the game folder)", Grey);
                         }
                         return;
                     }
#ifndef NOX_NO_TEST_COMMANDS
                     if (!a.empty() && a[0] == "sight") {
                         // (Tests: the 3D view held to the 2D view's sight, as release builds always have it.)
                         app.view3dSight = onOff(Args(a.begin() + 1, a.end()), app.view3dSight);
                         says("view3d sight", app.view3dSight);
                         return;
                     }
#endif
                     if (!a.empty() && (a[0] == "first" || a[0] == "third")) {
                         const bool third = a[0] == "third";
                         extras([third](OptionsWindow::Extras& e) {
                             e.view3d = true;
                             e.thirdPerson = third;
                         });
                         con.print("view3d: " + a[0] + " person", Yellow);
                         return;
                     }
                     const bool on = onOff(a, app.view3d.enabled());
                     extras([on](OptionsWindow::Extras& e) { e.view3d = on; });
                     says("view3d", on);
                 }});

    // The help ids: the command's words joined, then "help" (ParseCmd.c:showbindingshelp...).
    const std::function<void(std::vector<C>&, const std::string&)> helpIds = [&](std::vector<C>& t, const std::string& at) {
        for (auto& cmd : t) {
            if (cmd.help.empty() && !(cmd.flags & Console::kNoxsdl)) {
                cmd.help = at + cmd.name + "help";
            }
            helpIds(cmd.sub, at + cmd.name);
        }
    };
    helpIds(c, "");
    // help [command]: the commands, or a command's sub-commands, with their help.
    const auto help = [&app, &con](const Args& a) {
        const std::vector<C>* table = &app.console->commands();
        std::string at;
        // Each word walks down the table (matched in any case): its help printed, its sub-commands next.
        for (const auto& word : a) {
            const auto it = std::ranges::find_if(*table, [&](const C& x) { return nox::util::equalsNoCase(x.name, word); });
            if (it == table->end()) {
                break;
            }
            con.print((it->flags & Console::kNoxsdl) ? it->help : con.text(it->help), Yellow);
            table = &it->sub;
            at += it->name + " ";
        }
        for (const auto& x : *table) {
            if (x.name == "racoiaws" || x.name == "view3d") {
                continue; // (they aren't listed)
            }
            const bool ours = (x.flags & Console::kNoxsdl) != 0;
            const bool usable = ours || (x.flags & (con.client() ? Console::kClient : Console::kHost));  // grey: not for us here (a host's on a client, or the reverse)
            con.print(at + x.name + (ours ? "  -  " + x.help : ""), usable ? White : Grey);
        }
    };
    for (auto& cmd : c) {
        if (cmd.name == "help" || cmd.name == "ques") {
            cmd.run = help;
        }
    }
    return c;
}

} // namespace noxsdl

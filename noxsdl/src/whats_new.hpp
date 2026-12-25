// (noxcpp) What's New: a release's few big talking points, shown once over the main menu the first
// time it comes up after an update (a new package unzipped over the old, or the in-client updater's).
//
//   whatsnew.txt   beside noxcore.exe, shipped in every package and replaced by each one (its source
//                  copy is noxsdl/res/whatsnew.txt). UTF-8, read once at start. '#' starts a comment
//                  line. "build = 2026-12-20-3" (before any section): the package the points are
//                  for, said in the log only. "[en]", "[ru]", "[ko]", "[zh]"...: a language's
//                  section, holding an optional "title = ..." and its points, a line each starting
//                  "- ". The player's language's section is shown, else English's; a section with
//                  no points counts as none.
//
// Which build this is comes from the package's own name in updateloc.txt (update.hpp: its date and
// that day's number), so a package that keeps the version but fixes something shows its points too.
// noxcore.cfg's WhatsNewSeen keeps the build last shown. A start with no noxcore.cfg at all (a new
// install) only notes the build; one with a noxcore.cfg but no WhatsNewSeen (the update that brought
// this in) shows it. A build from source has no updateloc.txt and never shows it. Kept apart from
// SDL and the App so the tests can run it.
#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace noxsdl::whatsnew {

inline constexpr const char* kFile = "whatsnew.txt";
/// noxcore.cfg's line naming the build last shown (or noted).
inline constexpr const char* kSetting = "WhatsNewSeen";
/// The site's full patch notes (the window's second button).
inline constexpr const char* kPatchNotesUrl = "https://noxhub.net/patch-notes.html";
/// A section's points past this many are left out (the window is for the big ones); a file larger
/// than kMostBytes isn't read as one.
inline constexpr std::size_t kMostPoints = 8;
inline constexpr std::size_t kMostBytes = 64 * 1024;

struct Section {
    std::string title;               ///< may be empty
    std::vector<std::string> points; ///< never empty in a parsed Notes
};

struct Notes {
    std::string build; ///< the file's build line (empty: none)
    std::map<std::string, Section, std::less<>> sections; ///< by language code, lower case
};

/// whatsnew.txt's text; none when no section has a point (an empty, broken or oversized file).
std::optional<Notes> parse(std::string_view text);
/// `language`'s section, else English's; null with neither.
const Section* sectionFor(const Notes& notes, std::string_view language);
/// The window's text: the section's title (if any) and a blank line, then its points, a bullet
/// before each and a blank line between them.
std::string body(const Section& section);

/// updateloc.txt's text: its package's build ("2026-12-20", "2026-12-20-3"); empty without a
/// package= line that ends in one.
std::string buildOf(std::string_view updateLocation);

enum class Action {
    None,     ///< nothing shown, nothing noted
    Remember, ///< the build noted in noxcore.cfg, nothing shown (a new install)
    Show,     ///< shown, and the build noted
};
/// Whether this start shows What's New: `build` this package's (buildOf; empty: none, a build from
/// source), `settingsExisted` whether noxcore.cfg was there as the program started, `seen` its
/// WhatsNewSeen (empty: none).
Action decide(std::string_view build, bool settingsExisted, std::string_view seen);

/// noxcore.cfg's text with `name`'s line set to `value` (replacing any there, the other lines as they
/// were, each ending in a line end).
std::string withSetting(std::string_view cfgText, std::string_view name, std::string_view value);

/// The App's (whats_new_window.cpp acts on it).
struct State {
    bool settingsExisted = false; ///< noxcore.cfg (or the noxsdl.cfg it came from) was there at start
    std::string seen;             ///< noxcore.cfg's WhatsNewSeen
    bool off = false;             ///< --no-whats-new: never shown, nothing noted
    bool forced = false;          ///< --whats-new (tests): shown over the main menu whatever the build, nothing noted
    // What the main menu's first showing does (armWhatsNew):
    bool pending = false;
    std::string title, text; ///< the window's
    std::string build;       ///< noted as it's shown (empty: nothing to note)
};

} // namespace noxsdl::whatsnew

namespace noxsdl {

struct App;

/// `name`'s line in noxcore.cfg set to `value` at once, its other lines as they are.
void writeSettingLine(const App& app, const char* name, const std::string& value);

/// The command line's --no-whats-new (never shown this run, the build not noted) and, in a build
/// with the test commands, --whats-new (tests: shown over the main menu whatever the build, nothing
/// noted).
void readWhatsNewFlags(App& app, int argc, char* argv[]);
/// At start, before noxcore.cfg is read (or anything writes it): whether it's there (whats_new.hpp's
/// new install), from the settings folder `settingsDir`.
void noteWhatsNewSettings(App& app, const std::filesystem::path& settingsDir);
/// When the menus start: whether the main menu's first showing brings What's New up. `playerStart`:
/// the menus' own start-up (the start-up's movies and legal screen), never a test's or the command
/// line's (--screenshot, --menu-clicks, --browse, --host...): only then is it shown or the build
/// noted (a new install's), save --whats-new's forced showing (tests).
void armWhatsNew(App& app, bool playerStart);
/// The main menu shown (startMainMenu): What's New over it, once, if armed (noted in noxcore.cfg).
void showWhatsNew(App& app);

} // namespace noxsdl

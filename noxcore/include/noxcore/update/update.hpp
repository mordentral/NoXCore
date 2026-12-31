// (noxcpp) The in-client updater's rules: what a package says about itself, what the site says is
// newest, and which of a new package's files an update may put in place.
//
//   updateloc.txt      beside noxcore.exe in a release package (never in the source tree: a build
//                      from source has none and never asks anything). Lines "key=value", '#' a
//                      comment: package= the package's own name (noxcore-2026-12-05,
//                      noxcore-linux-2026-12-05: its version the date at its end, "-N" after it a
//                      day's Nth), platform= win or linux, url= where the site's latest.txt is
//                      (https; plain http only to this computer, for tests).
//   latest.txt         on the site: a line per kind, "<kind> <name> <version> <url> <size> <sha256>"
//                      (whitespace between), kinds win, linux and hd (the HD images pack); '#' a
//                      comment, a line not of that shape passed over.
//   package_files.txt  in a package: every file it ships, a path from the package's folder per
//                      line ('/' between folders). An update puts in place only files this list
//                      names, and of those never the player's own (protectedPath): the update's
//                      allow list is the package's own list, never "whatever the archive holds".
#pragma once

#include <array>
#include <compare>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nox::update {

inline constexpr const char* kLocationFile = "updateloc.txt";
inline constexpr const char* kFileList = "package_files.txt";
/// The updater's own folder beside noxcore.exe: downloads, the staged files, the replaced ones
/// (removed at the next start).
inline constexpr const char* kWorkFolder = "noxcore-update";

/// A package's version: its name's date, and which of that day's (1 for none).
struct Version {
    int year = 0, month = 0, day = 0, build = 1;
    auto operator<=>(const Version&) const = default;
    bool valid() const { return year > 0; }
};
/// The version at the end of a package's name ("noxcore-2026-11-25-3": 2026-11-25, 3); none
/// without one.
std::optional<Version> versionOf(std::string_view name);
/// "2026-11-25" or "2026-11-25-3".
std::string versionText(const Version& v);

/// This build's platform as updateloc.txt and latest.txt name it: "win" or "linux".
std::string_view thisPlatform();

struct Location {
    std::string package;  ///< the package's own name
    std::string platform; ///< win, linux
    std::string url;      ///< the site's latest.txt
    Version version;      ///< package's
};
/// updateloc.txt's text; none (with why) when it lacks a package with a version, a platform or a url
/// that may be asked (urlAllowed).
std::optional<Location> parseLocation(std::string_view text, std::string* why = nullptr);
/// updateloc.txt's text for `package` (the stage scripts write the same).
std::string locationText(std::string_view package, std::string_view platform, std::string_view url);
/// Whether the updater may fetch `url`: https, or plain http to 127.0.0.1 or localhost only.
bool urlAllowed(std::string_view url);

struct Release {
    std::string kind; ///< win, linux, hd (the HD images), hdanim (the HD animations), models (the 3D models)
    std::string name; ///< the package's name
    Version version;
    std::string url;
    std::uint64_t size = 0;
    std::array<std::uint8_t, 32> sha256{};
    /// The oldest package that can use it (a pack's line's seventh word, "needs=2027-01-05"; not valid(): any can).
    /// Packages from before the word was known pass such a line over, so they're never offered what they can't read.
    Version needs;
};
/// latest.txt's lines (each kind's first; lines not of the shape, or with a url urlAllowed
/// refuses, passed over).
std::vector<Release> parseLatest(std::string_view text);
/// `releases`' line for `kind`; null: none.
const Release* findRelease(const std::vector<Release>& releases, std::string_view kind);

/// package_files.txt's paths (each made '/'-separated); none when a line names a path that could
/// lead out of the package's folder (absolute, a drive, "..", an empty part, a part ending in a dot or a
/// space) or the list is empty.
std::optional<std::vector<std::string>> parseFileList(std::string_view text);
/// Whether `path` (a package path, '/'-separated) is the player's, never written by an update
/// whatever a list says: Save\, a mod's saves\ (mods\<id>\saves\) and a file loose in mods\,
/// replays\, moddata\, maps\, screenshots\, HDVideo\, the updater's own folder, the settings
/// (noxcore.cfg, nox.cfg), the log, any .plr, .cfg, .nxp or .nxs (the HD images pack and its shadow masks
/// are updated on their own; video_shadows.nxs, the game's own pictures', comes with the package) or .bmp
/// (a screenshot).
bool protectedPath(std::string_view path);

/// What an update puts in place from a package listing `listed`, into `installDir`.
struct Plan {
    std::vector<std::string> install; ///< put in place
    std::vector<std::string> left;    ///< listed but left as they are (protected, or the player's)
};
/// Every listed file but a protected one; servers.txt only when there's none (the player's edits
/// kept); a file in a mod's folder (mods\<id>\) only when the install's own list (`installed`, its
/// package_files.txt) has files in that mod's folder, or no mods\<id> is there at all (a mod new to
/// the package): a mod the package ships (Deep Delve and the others) is updated or put in, the
/// player's own or another's never; and, when the install's own list is known, a file already
/// there that list doesn't name is the player's (or the game's): left too.
Plan planInstall(const std::vector<std::string>& listed, const std::optional<std::vector<std::string>>& installed,
                 const std::filesystem::path& installDir);

} // namespace nox::update

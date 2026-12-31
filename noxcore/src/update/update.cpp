// The in-client updater's rules (update/update.hpp).
#include "noxcore/update/update.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/util/text.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <set>

namespace nox::update {

namespace fs = std::filesystem;

namespace {

std::string_view trim(std::string_view s)
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1);
    }
    return s;
}

/// `text`'s lines (without their ends), a UTF-8 mark at its start passed over.
std::vector<std::string_view> linesOf(std::string_view text)
{
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    std::vector<std::string_view> out;
    while (!text.empty()) {
        const auto end = text.find('\n');
        out.push_back(text.substr(0, end));
        if (end == std::string_view::npos) {
            break;
        }
        text.remove_prefix(end + 1);
    }
    return out;
}

/// `s`'s whitespace-separated words.
std::vector<std::string_view> words(std::string_view s)
{
    std::vector<std::string_view> out;
    std::size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r')) {
            ++i;
        }
        std::size_t j = i;
        while (j < s.size() && s[j] != ' ' && s[j] != '\t' && s[j] != '\r') {
            ++j;
        }
        if (j > i) {
            out.push_back(s.substr(i, j - i));
        }
        i = j;
    }
    return out;
}

bool digits(std::string_view s, std::size_t n)
{
    return s.size() == n && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; });
}

std::optional<std::array<std::uint8_t, 32>> hexDigest(std::string_view s)
{
    if (s.size() != 64) {
        return std::nullopt;
    }
    std::array<std::uint8_t, 32> out{};
    for (std::size_t i = 0; i < 32; ++i) {
        unsigned v = 0;
        const auto [p, ec] = std::from_chars(s.data() + i * 2, s.data() + i * 2 + 2, v, 16);
        if (ec != std::errc() || p != s.data() + i * 2 + 2) {
            return std::nullopt;
        }
        out[i] = static_cast<std::uint8_t>(v);
    }
    return out;
}

/// "mods/<id>/" when `l` (lower case) is a file inside a mod's folder.
std::optional<std::string> modFolderOf(std::string_view l)
{
    if (!l.starts_with("mods/")) {
        return std::nullopt;
    }
    const auto slash = l.find('/', 5);
    if (slash == std::string_view::npos || slash == 5) {
        return std::nullopt;
    }
    return std::string(l.substr(0, slash + 1));
}

} // namespace

std::optional<Version> versionOf(std::string_view name)
{
    // The last "YYYY-MM-DD" in the name, at its end or followed by "-N" alone.
    for (std::size_t at = name.size() >= 10 ? name.size() - 10 + 1 : 0; at-- > 0;) {
        const std::string_view d = name.substr(at, 10);
        if (!digits(d.substr(0, 4), 4) || d[4] != '-' || !digits(d.substr(5, 2), 2) || d[7] != '-' || !digits(d.substr(8, 2), 2)) {
            continue;
        }
        if (at > 0 && name[at - 1] != '-' && name[at - 1] != '_' && name[at - 1] != ' ') {
            continue;
        }
        Version v{util::leadingNumber(d.substr(0, 4)), util::leadingNumber(d.substr(5, 2)), util::leadingNumber(d.substr(8, 2)), 1};
        const std::string_view rest = name.substr(at + 10);
        if (!rest.empty()) {
            if (rest.size() < 2 || rest[0] != '-' || rest.size() > 4 || !digits(rest.substr(1), rest.size() - 1)) {
                continue;
            }
            v.build = util::leadingNumber(rest.substr(1));
        }
        if (v.month < 1 || v.month > 12 || v.day < 1 || v.day > 31 || v.build < 1) {
            return std::nullopt;
        }
        return v;
    }
    return std::nullopt;
}

std::string versionText(const Version& v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02d", v.year, v.month, v.day);
    std::string out = buf;
    if (v.build > 1) {
        out += "-" + std::to_string(v.build);
    }
    return out;
}

std::string_view thisPlatform()
{
#ifdef _WIN32
    return "win";
#else
    return "linux";
#endif
}

std::string locationText(std::string_view package, std::string_view platform, std::string_view url)
{
    return "# NoX Core: where this package looks for a newer one at start (Options: Check for Updates).\n"
           "# Delete this file to turn the update check off.\n"
           "package=" + std::string(package) + "\nplatform=" + std::string(platform) + "\nurl=" + std::string(url) + "\n";
}

bool urlAllowed(std::string_view url)
{
    const std::string l = util::lowered(url);
    if (l.starts_with("https://")) {
        return l.size() > 8;
    }
    for (const char* local : {"http://127.0.0.1:", "http://127.0.0.1/", "http://localhost:", "http://localhost/"}) {
        if (l.starts_with(local)) {
            return true;
        }
    }
    return false;
}

std::optional<Location> parseLocation(std::string_view text, std::string* why)
{
    Location loc;
    for (std::string_view line : linesOf(text)) {
        line = trim(line);
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string_view::npos) {
            continue;
        }
        const std::string key = util::lowered(trim(line.substr(0, eq)));
        const std::string_view value = trim(line.substr(eq + 1));
        if (key == "package") {
            loc.package = value;
        } else if (key == "platform") {
            loc.platform = util::lowered(value);
        } else if (key == "url") {
            loc.url = value;
        }
    }
    const auto fail = [&](const char* reason) -> std::optional<Location> {
        if (why) {
            *why = reason;
        }
        return std::nullopt;
    };
    const std::optional<Version> v = versionOf(loc.package);
    if (!v) {
        return fail("no package= with a date at its end");
    }
    loc.version = *v;
    if (loc.platform != "win" && loc.platform != "linux") {
        return fail("no platform= (win or linux)");
    }
    if (!urlAllowed(loc.url)) {
        return fail("no url= (https)");
    }
    return loc;
}

std::vector<Release> parseLatest(std::string_view text)
{
    std::vector<Release> out;
    for (std::string_view line : linesOf(text)) {
        line = trim(line);
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const std::vector<std::string_view> w = words(line);
        constexpr std::string_view kNeeds = "needs=";
        if (w.size() != 6 && !(w.size() == 7 && w[6].starts_with(kNeeds))) {
            continue;
        }
        Release r;
        if (w.size() == 7) {
            const std::optional<Version> needs = versionOf(w[6].substr(kNeeds.size()));
            if (!needs) {
                continue; // (what it asks for can't be told: not offered)
            }
            r.needs = *needs;
        }
        r.kind = util::lowered(w[0]);
        r.name = w[1];
        const std::optional<Version> v = versionOf(w[2]);
        const auto sha = hexDigest(w[5]);
        std::uint64_t size = 0;
        const auto [p, ec] = std::from_chars(w[4].data(), w[4].data() + w[4].size(), size);
        if (!v || !sha || ec != std::errc() || p != w[4].data() + w[4].size() || size == 0 || !urlAllowed(w[3]) || findRelease(out, r.kind)) {
            continue;
        }
        r.version = *v;
        r.url = w[3];
        r.size = size;
        r.sha256 = *sha;
        out.push_back(std::move(r));
    }
    return out;
}

const Release* findRelease(const std::vector<Release>& releases, std::string_view kind)
{
    const auto it = std::ranges::find_if(releases, [&](const Release& r) { return r.kind == kind; });
    return it == releases.end() ? nullptr : &*it;
}

std::optional<std::vector<std::string>> parseFileList(std::string_view text)
{
    std::vector<std::string> out;
    std::set<std::string> seen;
    for (std::string_view line : linesOf(text)) {
        line = trim(line);
        if (line.empty() || line.front() == '#') {
            continue;
        }
        std::string path(line);
        std::ranges::replace(path, '\\', '/');
        if (path.front() == '/' || path.find(':') != std::string::npos) {
            return std::nullopt;
        }
        std::string_view rest = path;
        while (!rest.empty()) {
            const auto slash = rest.find('/');
            const std::string_view part = rest.substr(0, slash);
            // (A part ending in a dot or a space is refused too: Windows drops those, so "Save./x"
            // would be Save\x past the protected folders' names.)
            if (part.empty() || part == "." || part == ".." || part.back() == '.' || part.back() == ' ') {
                return std::nullopt;
            }
            rest = slash == std::string_view::npos ? std::string_view() : rest.substr(slash + 1);
            if (slash != std::string_view::npos && rest.empty()) {
                return std::nullopt; // (a folder's line: files only)
            }
        }
        if (seen.insert(util::lowered(path)).second) {
            out.push_back(std::move(path));
        }
    }
    if (out.empty()) {
        return std::nullopt;
    }
    return out;
}

bool protectedPath(std::string_view path)
{
    const std::string l = util::lowered(path);
    const std::string_view first = std::string_view(l).substr(0, l.find('/'));
    const bool inFolder = first.size() < l.size();
    if (inFolder) {
        for (const char* folder : {"save", "replays", "moddata", "maps", "screenshots", "hdvideo", kWorkFolder}) {
            if (first == folder) {
                return true;
            }
        }
        if (first == "mods") {
            // A mod's own folder may be updated (planInstall: only a mod the package shipped); a file
            // loose in mods\ and a mod's saves\ never.
            const std::string_view rest = std::string_view(l).substr(5);
            const auto slash = rest.find('/');
            if (slash == std::string_view::npos) {
                return true;
            }
            const std::string_view inMod = rest.substr(slash + 1);
            if (inMod == "saves" || inMod.starts_with("saves/")) {
                return true;
            }
        }
    }
    for (const char* file : {"noxcore.cfg", "nox.cfg", "noxcore-log.txt"}) {
        if (l == file) {
            return true;
        }
    }
    for (const char* ext : {".plr", ".cfg", ".nxp", ".nxs", ".bmp"}) {
        if (l.ends_with(ext) && l != "video_shadows.nxs") { // (the game's own pictures' shadow masks come with the package)
            return true;
        }
    }
    return false;
}

Plan planInstall(const std::vector<std::string>& listed, const std::optional<std::vector<std::string>>& installed, const fs::path& installDir)
{
    std::set<std::string> ours;
    std::set<std::string> shippedMods; // (each "mods/<id>/" the install's own list has files in)
    if (installed) {
        for (const std::string& p : *installed) {
            ours.insert(util::lowered(p));
            if (auto mod = modFolderOf(util::lowered(p))) {
                shippedMods.insert(std::move(*mod));
            }
        }
    }
    // The mods' folders there now ("mods/<id>/", their names' case aside: a mod new to the package
    // goes in only where nothing of that name is).
    std::set<std::string> modFolders;
    {
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(installDir / "mods", ec)) {
            modFolders.insert("mods/" + util::lowered(pathUtf8(e.path().filename())) + "/");
        }
    }
    Plan plan;
    for (const std::string& p : listed) {
        std::error_code ec;
        const fs::path target = installDir / fs::path(reinterpret_cast<const char8_t*>(p.c_str()));
        const bool there = fs::exists(target, ec);
        // A mod's file only into a mod the install's own list shipped, or a mod new to the package
        // whose folder isn't there at all (never the player's own mods, nor a mod of the same name
        // the player put there: an install with no list ships none).
        const std::optional<std::string> mod = modFolderOf(util::lowered(p));
        const bool notOurMod = mod && !shippedMods.contains(*mod) && modFolders.contains(*mod);
        const bool player = protectedPath(p) || notOurMod || (there && util::equalsNoCase(p, "servers.txt")) ||
                            (there && installed && !ours.contains(util::lowered(p)));
        (player ? plan.left : plan.install).push_back(p);
    }
    return plan;
}

} // namespace nox::update

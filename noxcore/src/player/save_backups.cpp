// Rotating copies of the player's saves (save_backups.hpp).
#include "noxcore/player/save_backups.hpp"

#include "noxcore/client/mod_bars.hpp"
#include "noxcore/io/file.hpp"
#include "noxcore/player/character_store.hpp"
#include "noxcore/util/text.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <ctime>
#include <exception>
#include <mutex>
#include <optional>

namespace nox::player::save_backups {

namespace fs = std::filesystem;

namespace {

std::atomic<std::int64_t> testClock{0};

/// (Recursive: a restore's own write passes the character store's hook.)
std::recursive_mutex& lock()
{
    static std::recursive_mutex m;
    return m;
}

std::int64_t now()
{
    const std::int64_t t = testClock.load();
    return t != 0 ? t : static_cast<std::int64_t>(std::time(nullptr));
}

/// `t` (seconds since 1970) in local time as a copy's name: "2026-12-03_14-25-01".
std::string stampOf(std::int64_t t)
{
    const std::time_t tt = static_cast<std::time_t>(t);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &tt);
#else
    localtime_r(&tt, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%d_%H-%M-%S", &tm);
    return buf;
}

/// Whether `name` starts as a copy's name does (its first 19 characters a stamp).
bool isStamp(std::string_view name)
{
    if (name.size() < 19) {
        return false;
    }
    for (std::size_t i = 0; i < 19; ++i) {
        const char c = name[i];
        const bool digit = c >= '0' && c <= '9';
        const bool ok = (i == 4 || i == 7) ? c == '-' : i == 10 ? c == '_' : (i == 13 || i == 16) ? c == '-' : digit;
        if (!ok) {
            return false;
        }
    }
    return true;
}

std::string nameUtf8(const fs::path& p)
{
    return pathUtf8(p.filename());
}

/// The copies in `folder` (files when `files`, else folders) by name, the newest first.
std::vector<Copy> copiesIn(const fs::path& folder, bool files)
{
    std::vector<Copy> out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(folder, ec)) {
        const std::string name = nameUtf8(e.path());
        if (!isStamp(name) || e.is_directory(ec) == files) {
            continue;
        }
        if (files && !util::equalsNoCase(pathUtf8(e.path().extension()), ".plr")) {
            continue;
        }
        out.push_back({e.path(), name.substr(0, 19)});
    }
    std::ranges::sort(out, [](const Copy& a, const Copy& b) { return nameUtf8(a.path) > nameUtf8(b.path); });
    return out;
}

/// Whether a new copy is due in `folder`: none there, or its newest kMinGap old or more (or made at
/// a time still to come: the clock was turned back).
bool due(const fs::path& folder, bool files)
{
    const std::vector<Copy> have = copiesIn(folder, files);
    if (have.empty()) {
        return true;
    }
    const std::int64_t t = now();
    const std::string newest = have.front().when;
    return newest <= stampOf(t - std::chrono::duration_cast<std::chrono::seconds>(kMinGap).count()) || newest > stampOf(t);
}

/// A name for a new copy in `folder` not taken yet (`ext`: ".plr", or none for a folder).
fs::path freshName(const fs::path& folder, const std::string& ext)
{
    const std::string stamp = stampOf(now());
    std::error_code ec;
    for (int n = 1; n < 100; ++n) {
        const std::string name = stamp + (n == 1 ? std::string() : "_" + std::to_string(n)) + ext;
        const fs::path p = folder / fs::path(reinterpret_cast<const char8_t*>(name.c_str()));
        if (!fs::exists(p, ec)) {
            return p;
        }
    }
    return {};
}

/// The oldest copies past `keep` deleted (a character's copy with its mod places beside it).
void prune(const fs::path& folder, bool files, int keep)
{
    const std::vector<Copy> have = copiesIn(folder, files);
    std::error_code ec;
    for (std::size_t i = static_cast<std::size_t>(keep); i < have.size(); ++i) {
        fs::remove_all(have[i].path, ec);
        if (files) {
            fs::remove(client::modbars::sidecarOf(have[i].path), ec);
        }
    }
}

/// `from`'s files and folders copied into `to` (made), the .plr files among them through the
/// character store. False: one failed.
bool copyTree(const fs::path& from, const fs::path& to)
{
    std::error_code ec;
    fs::create_directories(to, ec);
    if (ec) {
        return false;
    }
    bool ok = true;
    for (const auto& e : fs::directory_iterator(from, ec)) {
        const fs::path target = to / e.path().filename();
        if (fs::is_symlink(e.symlink_status(ec))) {
            continue; // (never followed out)
        }
        if (e.is_directory(ec)) {
            ok = copyTree(e.path(), target) && ok;
            continue;
        }
        const bool characterFile = util::equalsNoCase(pathUtf8(e.path().extension()), ".plr");
        bool copied = false;
        if (characterFile) {
            copied = character_store::copy(e.path(), target);
        } else {
            copied = fs::copy_file(e.path(), target, fs::copy_options::overwrite_existing, ec);
        }
        ok = copied && ok;
    }
    return ok && !ec;
}

/// `slot` moved (else copied) into its copies' folder now: the copy; none when it couldn't be.
std::optional<fs::path> keepGame(const fs::path& slot)
{
    const fs::path folder = gameFolder(slot);
    std::error_code ec;
    fs::create_directories(folder, ec);
    const fs::path to = freshName(folder, {});
    if (to.empty()) {
        return std::nullopt;
    }
    fs::rename(slot, to, ec);
    if (ec) {
        // (a file in it held open: copied instead, the slot left for its caller to empty)
        if (!copyTree(slot, to)) {
            fs::remove_all(to, ec);
            return std::nullopt;
        }
    }
    prune(folder, false, kKeepGames);
    return to;
}

/// `plr` copied into its copies' folder now, its mod places (client/mod_bars.hpp's file beside
/// it) with it when it has them; false when the character couldn't be (its places are let go).
bool keepCharacter(const fs::path& plr)
{
    const fs::path folder = characterFolder(plr);
    std::error_code ec;
    fs::create_directories(folder, ec);
    const fs::path to = freshName(folder, ".plr");
    if (to.empty() || !character_store::copyAsIs(plr, to)) {
        return false;
    }
    const fs::path places = client::modbars::sidecarOf(plr);
    if (fs::is_regular_file(places, ec)) {
        fs::copy_file(places, client::modbars::sidecarOf(to), fs::copy_options::overwrite_existing, ec);
    }
    prune(folder, true, kKeepCharacters);
    return true;
}

bool holdsGame(const fs::path& slot)
{
    std::error_code ec;
    return fs::is_regular_file(slot / "Player.plr", ec);
}

} // namespace

bool isCharacterFile(const fs::path& plr)
{
    if (!util::equalsNoCase(pathUtf8(plr.extension()), ".plr")) {
        return false;
    }
    const std::string parent = nameUtf8(plr.parent_path());
    return util::equalsNoCase(parent, "Save") || util::equalsNoCase(parent, "characters");
}

fs::path characterFolder(const fs::path& plr)
{
    return plr.parent_path() / kFolder / "Characters" / plr.stem();
}

fs::path gameFolder(const fs::path& slot)
{
    return slot.parent_path() / kFolder / "Games" / slot.filename();
}

void beforeCharacterWrite(const fs::path& plr)
{
    try {
        if (!isCharacterFile(plr)) {
            return;
        }
        std::error_code ec;
        if (!fs::is_regular_file(plr, ec)) {
            return; // (a new character: nothing to keep)
        }
        std::lock_guard<std::recursive_mutex> guard(lock());
        if (due(characterFolder(plr), true)) {
            keepCharacter(plr);
        }
    } catch (const std::exception&) {
    }
}

void beforeGameReplace(const fs::path& slot)
{
    try {
        if (util::equalsNoCase(nameUtf8(slot), "WORKING") || !holdsGame(slot)) {
            return;
        }
        std::lock_guard<std::recursive_mutex> guard(lock());
        if (due(gameFolder(slot), false)) {
            keepGame(slot);
        }
    } catch (const std::exception&) {
    }
}

bool beforeCharacterDelete(const fs::path& plr)
{
    try {
        std::error_code ec;
        if (!util::equalsNoCase(pathUtf8(plr.extension()), ".plr") || !fs::is_regular_file(plr, ec)) {
            return false;
        }
        std::lock_guard<std::recursive_mutex> guard(lock());
        return keepCharacter(plr);
    } catch (const std::exception&) {
        return false;
    }
}

bool beforeGameDelete(const fs::path& slot)
{
    try {
        if (util::equalsNoCase(nameUtf8(slot), "WORKING") || !holdsGame(slot)) {
            return false;
        }
        std::lock_guard<std::recursive_mutex> guard(lock());
        return keepGame(slot).has_value();
    } catch (const std::exception&) {
        return false;
    }
}

std::vector<fs::path> goneCharacters(const fs::path& folder)
{
    try {
        std::vector<std::pair<std::string, fs::path>> found; // (the newest copy's name, the .plr)
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(folder / kFolder / "Characters", ec)) {
            if (!e.is_directory(ec) || fs::is_symlink(e.symlink_status(ec))) {
                continue;
            }
            fs::path plr = folder / e.path().filename();
            plr += ".plr";
            if (fs::exists(plr, ec)) {
                continue;
            }
            const std::vector<Copy> have = copiesIn(e.path(), true);
            if (!have.empty()) {
                found.emplace_back(nameUtf8(have.front().path), std::move(plr));
            }
        }
        std::ranges::sort(found, [](const auto& a, const auto& b) { return a.first > b.first; });
        std::vector<fs::path> out;
        for (auto& f : found) {
            out.push_back(std::move(f.second));
        }
        return out;
    } catch (const std::exception&) {
        return {};
    }
}

bool anyGameCopies(const fs::path& saveFolder)
{
    try {
        for (int n = 0; n <= 13; ++n) {
            char name[16];
            std::snprintf(name, sizeof name, "SAVE%04d", n);
            const fs::path slot = saveFolder / (n == 0 ? "AUTOSAVE" : name);
            if (!copiesIn(gameFolder(slot), false).empty()) {
                return true;
            }
        }
        return false;
    } catch (const std::exception&) {
        return false;
    }
}

std::vector<Copy> list(const fs::path& folder)
{
    try {
        std::vector<Copy> out = copiesIn(folder, true);
        std::vector<Copy> games = copiesIn(folder, false);
        out.insert(out.end(), games.begin(), games.end());
        std::ranges::sort(out, [](const Copy& a, const Copy& b) { return nameUtf8(a.path) > nameUtf8(b.path); });
        return out;
    } catch (const std::exception&) {
        return {};
    }
}

fs::path plrOf(const Copy& copy)
{
    std::error_code ec;
    return fs::is_directory(copy.path, ec) ? copy.path / "Player.plr" : copy.path;
}

std::array<std::uint16_t, 8> timeOf(const std::string& when)
{
    if (!isStamp(when)) {
        return {};
    }
    const auto number = [&](std::size_t at, std::size_t digits) {
        return static_cast<std::uint16_t>(std::stoi(when.substr(at, digits)));
    };
    return {number(0, 4), number(5, 2), 0, number(8, 2), number(11, 2), number(14, 2), number(17, 2), 0};
}

bool restoreCharacter(const fs::path& plr, const Copy& copy)
{
    try {
        // The copy read first: keeping the file there now may delete the oldest copy.
        std::error_code ec;
        if (!fs::is_regular_file(copy.path, ec)) {
            return false;
        }
        const std::vector<std::uint8_t> bytes = readFileBytes(copy.path);
        if (bytes.empty()) {
            return false;
        }
        // Its mod places as they were with it (none: the character had none then).
        const fs::path copyPlaces = client::modbars::sidecarOf(copy.path);
        std::optional<std::vector<std::uint8_t>> places;
        if (fs::is_regular_file(copyPlaces, ec)) {
            places = readFileBytes(copyPlaces);
        }
        std::lock_guard<std::recursive_mutex> guard(lock());
        if (fs::is_regular_file(plr, ec) && !keepCharacter(plr)) {
            return false;
        }
        if (!character_store::writeEnciphered(plr, bytes)) { // (its own copy just made: none more)
            return false;
        }
        const fs::path placesThere = client::modbars::sidecarOf(plr);
        if (places) {
            tryReplaceFileBytes(placesThere, *places, ".tmp");
        } else {
            fs::remove(placesThere, ec);
        }
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool restoreGame(const fs::path& slot, const Copy& copy)
{
    try {
        std::error_code ec;
        if (!holdsGame(copy.path)) {
            return false;
        }
        std::lock_guard<std::recursive_mutex> guard(lock());
        // The copy put beside the slot first (keeping the slot may delete the oldest copy), then the
        // slot kept, then the copy renamed into its place.
        fs::path staged = slot;
        staged += ".restoring";
        fs::remove_all(staged, ec);
        if (!copyTree(copy.path, staged)) {
            fs::remove_all(staged, ec);
            return false;
        }
        std::optional<fs::path> kept;
        if (holdsGame(slot)) {
            kept = keepGame(slot);
            if (!kept) {
                fs::remove_all(staged, ec);
                return false;
            }
        }
        // A slot still there (an empty slot's folder, or one keepGame copied rather than moved: a
        // file in it held open) is moved aside whole, never deleted a file at a time: when it can't
        // be moved it's left as it was (the copy just kept is one more copy).
        fs::path aside = slot;
        aside += ".replaced";
        fs::remove_all(aside, ec);
        const bool hadSlot = fs::exists(slot, ec);
        if (hadSlot) {
            fs::rename(slot, aside, ec);
            if (ec) {
                fs::remove_all(staged, ec);
                return false;
            }
        }
        fs::rename(staged, slot, ec);
        if (ec) {
            std::error_code back;
            if (hadSlot) {
                fs::rename(aside, slot, back); // (the slot as it was)
            } else if (kept) {
                fs::rename(*kept, slot, back);
            }
            fs::remove_all(staged, back);
            return false;
        }
        fs::remove_all(aside, ec);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

void setClockForTests(std::int64_t secondsSince1970)
{
    testClock.store(secondsSince1970);
}

} // namespace nox::player::save_backups

// (noxcpp) The updater's work on disk (update/update.hpp's rules): a release downloaded and checked
// (its size and SHA-256), its package's files extracted to a staging folder (a .zip, or the Linux
// .tar.gz; deflated entries read with miniz), then swapped in: each file there now moved aside into
// the updater's folder, the new one moved into its place, every move undone if one fails. The moved
// files go at the next start (cleanWorkFolder): a running program's own file can be moved but not
// deleted. The HD images pack is staged beside itself and put in place at the next start, before
// it's opened (applyStagedPack).
#pragma once

#include "noxcore/update/http.hpp"
#include "noxcore/update/update.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nox::update {

/// How far a long step has come (read by another thread).
struct Progress {
    std::atomic<std::uint64_t> done{0};
    std::atomic<std::uint64_t> total{0};
};

/// `path`'s SHA-256; none when it can't be read (or `cancel` was set).
std::optional<std::array<std::uint8_t, 32>> fileSha256(const std::filesystem::path& path, const std::atomic<bool>* cancel = nullptr,
                                                       Progress* progress = nullptr);

/// `release` downloaded to `to` (by way of "<to>.part"), its size and SHA-256 checked. False (with
/// why; no file left): it didn't come whole, or isn't the release named.
bool download(const Release& release, const std::filesystem::path& to, const http::Options& options, Progress* progress,
              std::string& why);

/// A package's archive opened: where its files are inside it (its package_files.txt's folder:
/// the top, or the one folder at the top: a Linux tarball's) and its file list.
struct PackageArchive {
    std::filesystem::path path;
    std::string root; ///< "" or "<folder>/"
    std::vector<std::string> files;
};
/// None (with why) when it can't be read or holds no file list (parseFileList's).
std::optional<PackageArchive> openPackage(const std::filesystem::path& archive, std::string& why);
/// `files` (from its list) extracted under `staging` (made anew); false (with why) when one isn't
/// in the archive or doesn't read whole (its CRC).
bool extractPackage(const PackageArchive& archive, const std::vector<std::string>& files, const std::filesystem::path& staging,
                    const std::atomic<bool>* cancel, Progress* progress, std::string& why);
/// A zip's entry `name` written to `to` as it's read (the HD pack: 700 MB, never in memory whole).
bool extractEntry(const std::filesystem::path& zip, std::string_view name, const std::filesystem::path& to, const std::atomic<bool>* cancel,
                  Progress* progress, std::string& why);

/// The staged `files` put in place under `installDir`, each one there now moved to `oldDir`
/// first. Any move failing undoes every one before it: the install as it was. False with why.
bool swapIn(const std::filesystem::path& staging, const std::vector<std::string>& files, const std::filesystem::path& installDir,
            const std::filesystem::path& oldDir, std::string& why);

/// The updater's folder under `installDir` gone (the last update's replaced files, its staging and
/// download); true when nothing's left of it.
bool cleanWorkFolder(const std::filesystem::path& installDir);

/// Where a new HD pack waits for the next start: "<pack>.new" (whole and checked when
/// "<pack>.new.ok" is beside it).
std::filesystem::path stagedPack(const std::filesystem::path& pack);
/// At start, before `pack` is opened: a staged pack put in its place (the old one removed). True
/// when one was.
bool applyStagedPack(const std::filesystem::path& pack);
/// At start, after applyStagedPack: what a pack's download left when the program ended in the middle
/// of it (its zip, whole or part, its part unpacked, or a staged pack never marked whole) removed. A
/// staged pack marked whole stays, and so do files another running copy is still writing on Windows
/// (held open). The bytes removed.
std::uint64_t cleanPackDownload(const std::filesystem::path& pack);
/// The release `pack` is (its file's date; none when there's no file): an HD release is newer when
/// its version's date is after it.
std::optional<Version> packVersion(const std::filesystem::path& pack);
/// A pack just unpacked gets its release's day where that's later than today (a second one of a day carries the next
/// day's), or packVersion would take it for an older one and it would be offered again.
void dateAsReleased(const std::filesystem::path& pack, const Version& release);

} // namespace nox::update

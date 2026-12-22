#include "editor/map_folders.hpp"

#include "editor/editor_text.hpp"
#include "noxcore/io/file.hpp"
#include "noxcore/util/text.hpp"

#include <algorithm>
#include <array>
#include <system_error>

namespace noxsdl::editor {

namespace fs = std::filesystem;

std::vector<FolderMap> mapsIn(const fs::path& folder)
{
    std::vector<FolderMap> out;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code bad;
        if (!it->is_directory(bad)) {
            continue;
        }
        const auto file = nox::findNoCase(it->path(), it->path().filename().concat(".map"));
        if (fs::is_regular_file(file, bad)) {
            out.push_back({nox::pathUtf8(it->path().filename()), file});
        }
    }
    std::ranges::sort(out, {}, [](const FolderMap& m) { return nox::util::lowered(m.name); });
    return out;
}

bool sameFolder(const fs::path& a, const fs::path& b)
{
    std::error_code ec;
    return a.lexically_normal() == b.lexically_normal() || (fs::equivalent(a, b, ec) && !ec);
}

std::optional<std::size_t> folderOf(const fs::path& file, const std::vector<std::string>& folders)
{
    const fs::path dir = file.parent_path();
    if (nox::util::lowered(nox::pathUtf8(dir.filename())) != nox::util::lowered(nox::pathUtf8(file.stem()))) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < folders.size(); ++i) {
        if (sameFolder(dir.parent_path(), u8path(folders[i]))) {
            return i;
        }
    }
    return std::nullopt;
}

bool removeMoved(const fs::path& fromDir, const fs::path& toDir, std::string_view name)
{
    std::error_code ec;
    const std::string base(name);
    if (sameFolder(fromDir, toDir) || !fs::is_regular_file(toDir / u8path(base + ".map"), ec)) {
        return false;
    }
    const std::string low = nox::util::lowered(base);
    const std::array ours{low + ".map", low + ".nxz", low + ".nxe"};
    std::vector<fs::path> files;
    for (fs::directory_iterator it(fromDir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code bad;
        if (fs::is_regular_file(it->symlink_status(bad))) {
            files.push_back(it->path());
        }
    }
    for (const auto& f : files) {
        std::error_code bad;
        if (std::ranges::find(ours, nox::util::lowered(nox::pathUtf8(f.filename()))) != ours.end()) {
            fs::remove(f, bad);
            continue;
        }
        // (Copied, then deleted: the folders may be on two drives. copy_file refuses one that's there.)
        if (fs::copy_file(f, toDir / f.filename(), fs::copy_options::none, bad) && !bad) {
            fs::remove(f, bad);
        }
    }
    fs::remove(fromDir, ec); // (only an empty folder goes)
    return !fs::exists(fromDir, ec);
}

} // namespace noxsdl::editor

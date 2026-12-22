// The map editor's own map folders beside the game's maps folder: where maps in progress are kept, off
// the game's map lists, until they're finished and moved there. The same layout as the game's:
// <folder>\<name>\<name>.map. No SDL or ImGui: the tests use it.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace noxsdl::editor {

struct FolderMap {
    std::string name;
    std::filesystem::path path; ///< its .map
};

/// The maps in `folder`, by name.
std::vector<FolderMap> mapsIn(const std::filesystem::path& folder);

/// Whether two paths are one folder (written alike, or the same on the disk).
bool sameFolder(const std::filesystem::path& a, const std::filesystem::path& b);

/// Which of `folders` the map at `file` is in (<folder>\<name>\<name>.map).
std::optional<std::size_t> folderOf(const std::filesystem::path& file, const std::vector<std::string>& folders);

/// After map `name` was saved in `toDir` (its own folder there): its old copy in `fromDir` gone. The
/// editor's three files (.map, .nxz, .nxe) are deleted, any other file there moved along, one `toDir`
/// already has left where it is. `fromDir` goes once it's empty. Nothing is touched unless `toDir`
/// has the .map and is another folder. True if nothing is left behind.
bool removeMoved(const std::filesystem::path& fromDir, const std::filesystem::path& toDir, std::string_view name);

} // namespace noxsdl::editor

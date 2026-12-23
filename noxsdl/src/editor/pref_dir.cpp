// The user's settings folder for the map editor (editor_settings.hpp's editorPrefDir): SDL's
// pref path, apart from the settings themselves so they build without SDL.
#include "editor/editor_settings.hpp"

#include "exe_dir.hpp"

namespace noxsdl::editor {

std::filesystem::path editorPrefDir()
{
    std::filesystem::path dir = prefFolder();
    dir = dir.empty() ? std::filesystem::current_path() / "noxsdl_editor" : dir / "editor";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

} // namespace noxsdl::editor

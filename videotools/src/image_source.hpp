// Where the game's files are, and video.bag's images decoded on request (noxcore/video/image_source.hpp).
#pragma once

#include "noxcore/video/image_source.hpp"

#include <filesystem>
#include <string_view>

namespace videotools {

struct GamePaths {
    std::filesystem::path bag;
    std::filesystem::path idx;
    std::filesystem::path thingBin;

    /// video.bag, video.idx and thing.bin in a game folder.
    static GamePaths inDir(const std::filesystem::path& gameDir);
};

/// The game folder: the build's NOX_GAME_DIR, else (left empty) the installed game as noxsdl
/// finds it from `exeDir` (noxcore io/game_dir.hpp); empty if neither.
std::filesystem::path defaultGameDir(const std::filesystem::path& exeDir = {});

/// The game folder found the way noxsdl finds it (noxcore io/game_dir.hpp: NOX_DATA, the program's
/// folder, the current folder, the installs), the build's NOX_GAME_DIR only as the last resort;
/// empty if none. For programs that run from a package on any PC.
std::filesystem::path locateGameDir(const std::filesystem::path& exeDir);

/// `name` (video_export, ai) beside the build's NOX_GAME_DIR; empty if that was left empty.
std::filesystem::path besideConfiguredGameDir(std::string_view name);

class ImageSource : public nox::video::ImageSource {
public:
    explicit ImageSource(const GamePaths& paths) : nox::video::ImageSource(paths.bag, paths.idx) {}
};

} // namespace videotools

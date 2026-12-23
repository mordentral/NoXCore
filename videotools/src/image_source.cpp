#include "image_source.hpp"

#include "noxcore/io/game_dir.hpp"

namespace videotools {

GamePaths GamePaths::inDir(const std::filesystem::path& gameDir)
{
    return {gameDir / "video.bag", gameDir / "video.idx", gameDir / "thing.bin"};
}

std::filesystem::path defaultGameDir(const std::filesystem::path& exeDir)
{
    const std::filesystem::path configured = NOXVIDEO_DEFAULT_GAME_DIR;
    if (!configured.empty()) {
        return configured;
    }
    return nox::io::findGameDir(exeDir).value_or(std::filesystem::path());
}

std::filesystem::path locateGameDir(const std::filesystem::path& exeDir)
{
    const auto found = nox::io::locateGameDir(exeDir, std::filesystem::path(NOXVIDEO_DEFAULT_GAME_DIR));
    return found ? found->dir : std::filesystem::path();
}

std::filesystem::path besideConfiguredGameDir(std::string_view name)
{
    const std::filesystem::path configured = NOXVIDEO_DEFAULT_GAME_DIR;
    return configured.empty() ? std::filesystem::path() : configured.parent_path() / name;
}

} // namespace videotools

#pragma once

// The program's own folder, and the one SDL gives it to write in where that takes no files. SDL's
// paths are UTF-8: fs::path(const char*) would read them in Windows' own code page.

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include <filesystem>

namespace noxsdl {

/// Where noxcore.exe is; empty when SDL can't tell.
inline std::filesystem::path exeFolder()
{
    const char* base = SDL_GetBasePath();
    return base ? std::filesystem::path(reinterpret_cast<const char8_t*>(base)) : std::filesystem::path();
}

/// The user's own folder for the program's files (made if missing); empty when there is none.
inline std::filesystem::path prefFolder()
{
    std::filesystem::path dir;
    if (char* pref = SDL_GetPrefPath("noxcpp", "noxsdl")) {
        dir = std::filesystem::path(reinterpret_cast<const char8_t*>(pref));
        SDL_free(pref);
    }
    return dir;
}

} // namespace noxsdl

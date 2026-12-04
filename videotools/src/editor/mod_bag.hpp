// (Client level 18) A mod's own pictures: a folder of PNGs made into the mod's data\video.bag and
// video.idx (noxcore video::writeNewVideoBag), as the Content Editor's mod page and the command-line
// tool make them.
//
// Every PNG under the folder (not the masks), in path order, is one picture, named by its path under
// the folder without its extension ("items/axe" for items\axe.png: thing.patch's mod:items/axe). A
// sidecar beside it (<stem>.json, as extract writes) gives its type, draw offsets and name; else a
// sprite (type 3) at offset 0, 0 (its top left at its type's SIZE box's, as the game's item pictures
// are). A <stem>.mask.png beside it gives its material pixels.
#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace videotools::editor {

struct ModBagFrame {
    std::filesystem::path png;
    std::string name;  ///< "items/axe" (the sidecar's name when it gives one)
    int type = 3;
    int offsetX = 0;
    int offsetY = 0;
    int width = 0;     ///< the PNG's (0 when it can't be read: `error`)
    int height = 0;
    bool sidecar = false; ///< a sidecar is beside it
    std::string error;    ///< why it can't be read ("" when it can)
};

/// The picture types a mod's picture may be (the game's sprites and full images).
inline constexpr int kModBagTypes[] = {2, 3, 4, 5, 6, 7, 8};

/// The PNGs under `folder` as frames (each PNG's size read; a bad one's `error` set). Throws
/// std::runtime_error for a folder that can't be read.
std::vector<ModBagFrame> scanModBagFolder(const std::filesystem::path& folder);

/// A frame's type and offsets written into its sidecar (made when there's none; its other fields
/// kept). Throws std::runtime_error.
void saveModBagSidecar(const ModBagFrame& frame);

struct ModBagResult {
    std::size_t pictures = 0;
    std::size_t segments = 0;
    std::vector<std::string> warnings; ///< "<name>: what was dropped or guessed"
};

/// video.bag and video.idx made in `outDir` (created) from `frames` with their types and offsets as
/// they are (edited or not). Refused (std::runtime_error, why): no frames, a frame that can't be
/// read or encoded, two of a name, a file the game's folder or a source holds.
ModBagResult buildModBag(const std::vector<ModBagFrame>& frames, const std::filesystem::path& outDir, const std::filesystem::path& gameDir);

} // namespace videotools::editor

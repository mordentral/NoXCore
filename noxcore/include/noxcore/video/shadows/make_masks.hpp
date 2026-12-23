// The shadow masks of all of the game's art, or of an HD image pack's, for their pack (noxcore/video/shadow_pack.hpp).
//
// An HD picture's shadow is looked for in the HD picture, not in the original it stands for: new art may cast another
// one, and an in-between has no original. The finder is the same, on the picture at the original's scale; what it
// finds is then traced in the HD pixels. Only where the HD picture proves to be the original enlarged, shadow and all,
// is it the original's mask (with its corrections) that's traced.
#pragma once

#include "noxcore/video/shadows/shadow_tables.hpp"

#include "noxcore/video/shadow_pack.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace nox::shadows {

/// The game's own files, which are only read.
struct GameArt {
    std::filesystem::path bag, idx, thingBin;
};

struct Made {
    std::vector<video::ShadowBits> masks; ///< by image, none empty
    std::uint32_t imageCount = 0;         ///< video.idx's, or the HD pack's
    std::uint32_t sourceIdxCrc = 0;       ///< video.idx's CRC-32
    std::uint32_t imagePack = 0;          ///< the HD pack's id (imagePackId); 0: video.bag's pictures
    std::size_t looked = 0;                    ///< how many images were looked at
    /// Each of those, if asked for: what it's of, how its shadow was found and how much of it that is.
    struct Line {
        std::int32_t image = 0;
        std::string thing, animation, how;
        int seen = 0, shadow = 0;
    };
    std::vector<Line> lines;
    std::vector<std::string> warnings;
};

/// How far it is, and its way out, for whoever waits on another thread.
struct Progress {
    std::atomic<std::size_t> done{0}, total{0}; ///< images
    std::atomic<bool> cancel{false};            ///< it stops soon, and what it returns then isn't whole
};

/// Finds them, on `threads` threads: video.bag's, or with an `hdPack` those of its HD pictures. A picture that can't be
/// read is left out, with a warning. Throws as reading the files does.
Made makeMasks(const GameArt& game, const Tables& tables, int threads, bool lines = false, Progress* progress = nullptr,
               const std::filesystem::path& hdPack = {});

} // namespace nox::shadows

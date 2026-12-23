// The shadow masks of all of the game's art, for their pack (noxcore/video/shadow_pack.hpp).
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
    std::uint32_t imageCount = 0;         ///< video.idx's
    std::uint32_t sourceIdxCrc = 0;       ///< and its CRC-32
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

/// Finds them, on `threads` threads. Throws as reading the game's files does.
Made makeMasks(const GameArt& game, const Tables& tables, int threads, bool lines = false, Progress* progress = nullptr);

} // namespace nox::shadows

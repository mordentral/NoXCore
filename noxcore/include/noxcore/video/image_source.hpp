// video.bag images decoded on request, keeping a few decompressed segments (neighbouring frames
// usually share one). Not thread-safe: give each thread its own.
#pragma once

#include "noxcore/video/sprite.hpp"
#include "noxcore/video/video_bag.hpp"

#include <cstdint>
#include <filesystem>
#include <list>
#include <utility>
#include <vector>

namespace nox::video {

class ImageSource {
public:
    ImageSource(const std::filesystem::path& bag, const std::filesystem::path& idx) : bag_(bag, idx) {}

    const VideoBag& bag() const { return bag_; }

    /// Decodes one image. Throws FormatError / std::system_error.
    DecodedImage decode(std::int32_t index);
    /// One image's bytes as stored. Throws FormatError / std::system_error.
    std::vector<std::uint8_t> imageBytes(std::int32_t index);

private:
    const std::vector<std::uint8_t>& segment(std::uint32_t index);

    VideoBag bag_;
    std::list<std::pair<std::uint32_t, std::vector<std::uint8_t>>> segments_; // most recent first
};

} // namespace nox::video

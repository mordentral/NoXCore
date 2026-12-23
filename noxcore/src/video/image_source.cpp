#include "noxcore/video/image_source.hpp"

#include "noxcore/io/byte_reader.hpp"

#include <span>
#include <string>

namespace nox::video {

namespace {
constexpr std::size_t kCachedSegments = 16;
}

const std::vector<std::uint8_t>& ImageSource::segment(std::uint32_t index)
{
    for (auto it = segments_.begin(); it != segments_.end(); ++it) {
        if (it->first == index) {
            segments_.splice(segments_.begin(), segments_, it);
            return segments_.front().second;
        }
    }
    segments_.emplace_front(index, bag_.readSegment(index));
    if (segments_.size() > kCachedSegments) {
        segments_.pop_back();
    }
    return segments_.front().second;
}

std::vector<std::uint8_t> ImageSource::imageBytes(std::int32_t index)
{
    if (index < 0 || static_cast<std::size_t>(index) >= bag_.images().size()) {
        throw FormatError("no image #" + std::to_string(index) + " in video.bag");
    }
    const auto& img = bag_.images()[static_cast<std::size_t>(index)];
    const auto& data = segment(img.segment);
    if (std::size_t{img.offset} + img.size > data.size()) {
        throw FormatError("video.bag: image " + img.name + " runs past its segment");
    }
    return {data.begin() + img.offset, data.begin() + img.offset + img.size};
}

DecodedImage ImageSource::decode(std::int32_t index)
{
    if (index < 0 || static_cast<std::size_t>(index) >= bag_.images().size()) {
        throw FormatError("no image #" + std::to_string(index) + " in video.bag");
    }
    const auto& img = bag_.images()[static_cast<std::size_t>(index)];
    const auto& data = segment(img.segment);
    if (std::size_t{img.offset} + img.size > data.size()) {
        throw FormatError("video.bag: image " + img.name + " runs past its segment");
    }
    return decodeImage(std::span(data).subspan(img.offset, img.size), img.type);
}

} // namespace nox::video

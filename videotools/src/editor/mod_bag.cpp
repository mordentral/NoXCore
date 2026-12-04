// A mod's own pictures from a folder of PNGs (mod_bag.hpp).
#include "editor/mod_bag.hpp"

#include "editor/documents.hpp"
#include "editor/image_files.hpp"

#include "common/image.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/util/text.hpp"
#include "noxcore/video/sprite_encode.hpp"
#include "noxcore/video/video_bag_writer.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <system_error>

namespace fs = std::filesystem;

namespace videotools::editor {

namespace {

fs::path sidecarOf(const fs::path& png)
{
    fs::path p = png.parent_path() / png.stem();
    p += ".json";
    return p;
}

} // namespace

std::vector<ModBagFrame> scanModBagFolder(const fs::path& folder)
{
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) {
        throw std::runtime_error(nox::pathUtf8(folder) + " isn't a folder");
    }
    std::vector<ModBagFrame> out;
    std::vector<ImageFile> files;
    try {
        files = findImageFiles(folder);
    } catch (const std::exception& ex) {
        throw std::runtime_error(nox::pathUtf8(folder) + " can't be read: " + ex.what());
    }
    for (const ImageFile& f : files) {
        ModBagFrame frame;
        frame.png = f.png;
        fs::path rel = fs::relative(f.png, folder, ec);
        if (ec) {
            rel = f.png.filename();
            ec.clear();
        }
        rel.replace_extension();
        frame.name = nox::pathUtf8(rel);
        std::ranges::replace(frame.name, '\\', '/');
        frame.sidecar = f.sidecar.has_value();
        if (f.sidecar) {
            frame.type = f.sidecar->type;
            frame.offsetX = f.sidecar->offsetX;
            frame.offsetY = f.sidecar->offsetY;
            if (!f.sidecar->name.empty()) {
                frame.name = f.sidecar->name;
            }
        }
        try {
            const RgbaImage png = readPng(f.png);
            frame.width = png.width;
            frame.height = png.height;
        } catch (const std::exception& ex) {
            frame.error = ex.what();
        }
        out.push_back(std::move(frame));
    }
    return out;
}

void saveModBagSidecar(const ModBagFrame& frame)
{
    const fs::path json = sidecarOf(frame.png);
    Sidecar s;
    std::error_code ec;
    if (fs::exists(json, ec)) {
        s = readSidecar(json); // (its other fields kept: an extracted picture's name, its masks)
    } else {
        s.width = s.pixelWidth = frame.width;
        s.height = s.pixelHeight = frame.height;
    }
    s.type = frame.type;
    s.offsetX = frame.offsetX;
    s.offsetY = frame.offsetY;
    writeSidecar(json, s);
}

ModBagResult buildModBag(const std::vector<ModBagFrame>& frames, const fs::path& outDir, const fs::path& gameDir)
{
    if (frames.empty()) {
        throw std::runtime_error("no PNG to put in it");
    }
    ModBagResult result;
    std::vector<nox::video::NewBagImage> images;
    std::set<std::string, std::less<>> names;
    std::vector<fs::path> sources;
    for (const ModBagFrame& frame : frames) {
        if (!frame.error.empty()) {
            throw std::runtime_error(frame.name + ": " + frame.error);
        }
        if (!names.insert(nox::util::lowered(frame.name)).second) {
            throw std::runtime_error(frame.name + ": two pictures of this name (a sidecar's name, or a path)");
        }
        if (std::ranges::find(kModBagTypes, frame.type) == std::end(kModBagTypes)) {
            throw std::runtime_error(frame.name + ": type " + std::to_string(frame.type) + " isn't a sprite's or a full image's");
        }
        // (The PNG with what lies beside it, the frame's type and offsets over its sidecar's.)
        ImageFile f = findImageFile(frame.png);
        if (!f.sidecar) {
            f.sidecar.emplace();
        }
        f.sidecar->offsetX = frame.offsetX;
        f.sidecar->offsetY = frame.offsetY;
        nox::video::DecodedImage current;
        current.type = static_cast<std::uint8_t>(frame.type);
        std::vector<std::string> warnings;
        try {
            const nox::video::DecodedImage img = bagImageFromFile(f, current, warnings);
            images.push_back({frame.name, img.type, nox::video::encodeImage(img)});
        } catch (const std::exception& ex) {
            throw std::runtime_error(frame.name + ": " + ex.what());
        }
        for (const std::string& w : warnings) {
            result.warnings.push_back(frame.name + ": " + w);
        }
        sources.push_back(frame.png);
    }
    std::error_code ec;
    fs::create_directories(outDir, ec);
    const fs::path bag = outDir / "video.bag";
    const fs::path idx = outDir / "video.idx";
    for (const fs::path& target : {bag, idx}) {
        if (const std::string why = checkSaveTarget(target, sources, {gameDir}); !why.empty()) {
            throw std::runtime_error("can't write " + nox::pathUtf8(target) + ": " + why);
        }
    }
    const auto r = nox::video::writeNewVideoBag(images, bag, idx);
    result.pictures = images.size();
    result.segments = r.segmentsWritten;
    return result;
}

} // namespace videotools::editor

// noxshadows: makes the shadow masks' pack, video_shadows.nxs (noxcore/video/shadow_pack.hpp), from a game folder's
// video.bag and the tables compiled in (noxcore/src/video/shadows). For whoever puts an HD image pack's
// release together: with the file in it, its players' games needn't make one (noxsdl/src/shadow_setup.hpp).
#include "image_source.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/video/image_pack.hpp"
#include "noxcore/video/shadows/make_masks.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

constexpr const char* kUsage =
    "noxshadows [--game-dir DIR] [--pack FILE] [--tables DIR] [--out FILE] [--small] [--list FILE] [--threads N]\n"
    "Makes the shadow masks' pack that dynamic shadows take the painted shadows out with.\n"
    "  --game-dir DIR  the game's folder, only read (default: the installed game)\n"
    "  --pack FILE     the HD image pack it goes with (video_hd.nxp): kept in the file, by which the game knows\n"
    "                  that it needn't make one of its own for that pack\n"
    "  --tables DIR    a folder's shadow_keys.csv and shadow_fixes.txt, not the ones compiled in (to try some)\n"
    "  --out FILE      the pack (default: video_shadows.nxs)\n"
    "  --small         pressed as small as it gets, for a pack that's passed on: takes seconds longer, and\n"
    "                  saves a sixth of it\n"
    "  --list FILE     also each image looked at, as a table (csv)\n"
    "  --threads N     default: half of the processor's\n";

} // namespace

int main(int argc, char** argv)
{
    namespace fs = std::filesystem;
    try {
        fs::path game, hdPack, tables, out = "video_shadows.nxs", list;
        auto press = nox::video::ShadowPress::Quick;
        int threads = static_cast<int>(std::max(1u, std::thread::hardware_concurrency() / 2));
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            const bool more = i + 1 < argc;
            if (arg == "--game-dir" && more) {
                game = argv[++i];
            } else if (arg == "--pack" && more) {
                hdPack = argv[++i];
            } else if (arg == "--tables" && more) {
                tables = argv[++i];
            } else if (arg == "--out" && more) {
                out = argv[++i];
            } else if (arg == "--small") {
                press = nox::video::ShadowPress::Small;
            } else if (arg == "--list" && more) {
                list = argv[++i];
            } else if (arg == "--threads" && more) {
                threads = std::clamp(std::atoi(argv[++i]), 1, 64);
            } else {
                std::fputs(kUsage, arg == "--help" || arg == "-h" ? stdout : stderr);
                return arg == "--help" || arg == "-h" ? 0 : 2;
            }
        }
        if (game.empty()) {
            game = videotools::locateGameDir(fs::absolute(fs::path(argv[0])).parent_path());
        }
        if (game.empty()) {
            std::fputs("error: no game folder found; give it with --game-dir\n", stderr);
            return 2;
        }
        const auto paths = videotools::GamePaths::inDir(game);
        const std::uint32_t packId = hdPack.empty() ? 0 : nox::video::imagePackId(hdPack);
        const auto known = tables.empty() ? nox::shadows::builtInTables() : nox::shadows::readTables(tables);
        for (const auto& stray : known.strays()) {
            std::fprintf(stderr, "warning: shadow_fixes.txt: there's no %s in the table\n", stray.c_str());
        }
        auto made = nox::shadows::makeMasks({paths.bag, paths.idx, paths.thingBin}, known, threads, !list.empty());
        for (const auto& warning : made.warnings) {
            std::fprintf(stderr, "warning: %s\n", warning.c_str());
        }
        if (!list.empty()) {
            std::ofstream to(list, std::ios::binary);
            to << "image,thing,animation,how,seen,shadow\n";
            for (const auto& l : made.lines) {
                to << l.image << ',' << l.thing << ',' << l.animation << ',' << l.how << ',' << l.seen << ',' << l.shadow << '\n';
            }
            if (!to.flush()) {
                throw std::runtime_error("can't write " + list.string());
            }
        }
        const std::size_t masks = made.masks.size();
        const auto pack = nox::video::writeShadowPack(std::move(made.masks), {made.imageCount, made.sourceIdxCrc, packId}, press);
        nox::writeFileBytes(out, pack);
        std::printf("%zu images looked at, %zu with a shadow: %s, %.1f MB, ", made.looked, masks, out.string().c_str(),
                    static_cast<double>(pack.size()) / (1 << 20));
        if (packId != 0) {
            std::printf("for %s (%08X)\n", hdPack.string().c_str(), packId);
        } else {
            std::puts("for no HD image pack");
        }
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "error: %s\n", ex.what());
        return 1;
    }
}

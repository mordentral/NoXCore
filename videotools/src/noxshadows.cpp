// noxshadows: makes the shadow masks' packs (noxcore/video/shadow_pack.hpp) from a game folder's files and the tables
// compiled in (noxcore/src/video/shadows): video_shadows.nxs, which comes with the game, and an HD image pack's own,
// which comes with that pack. With them there, players' games needn't make any (noxsdl/src/shadow_setup.hpp).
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
    "Makes the shadow masks' pack that dynamic shadows take the painted shadows out with: of the game's own\n"
    "pictures (it comes with the game), or with --pack of an HD image pack's (it comes with that pack).\n"
    "  --game-dir DIR  the game's folder, only read (default: the installed game)\n"
    "  --pack FILE     an HD image pack (video_hd.nxp): the masks of its own HD pictures\n"
    "  --tables DIR    a folder's shadow_keys.csv and shadow_fixes.txt, not the ones compiled in (to try some)\n"
    "  --out FILE      the pack (default: video_shadows.nxs; with --pack beside it,\n"
    "                  video_hd_shadows.nxs for video_hd.nxp)\n"
    "  --small         pressed as small as it gets, for a pack that's passed on: takes seconds longer, and\n"
    "                  saves a sixth of it\n"
    "  --list FILE     also each image looked at, as a table (csv)\n"
    "  --threads N     default: half of the processor's\n";

} // namespace

int main(int argc, char** argv)
{
    namespace fs = std::filesystem;
    try {
        fs::path game, hdPack, tables, out, list;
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
        if (out.empty()) {
            out = hdPack.empty() ? fs::path(nox::video::kShadowPackFile) : nox::video::hdShadowPackFile(hdPack);
        }
        const auto known = tables.empty() ? nox::shadows::builtInTables() : nox::shadows::readTables(tables);
        for (const auto& stray : known.strays()) {
            std::fprintf(stderr, "warning: shadow_fixes.txt: there's no %s in the table\n", stray.c_str());
        }
        auto made = nox::shadows::makeMasks({paths.bag, paths.idx, paths.thingBin}, known, threads, !list.empty(), nullptr, hdPack);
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
        const auto pack = nox::video::writeShadowPack(std::move(made.masks), {made.imageCount, made.sourceIdxCrc, made.imagePack}, press);
        nox::writeFileBytes(out, pack);
        std::printf("%zu images looked at, %zu with a shadow: %s, %.1f MB, ", made.looked, masks, out.string().c_str(),
                    static_cast<double>(pack.size()) / (1 << 20));
        if (made.imagePack != 0) {
            std::printf("of %s (%08X)\n", hdPack.string().c_str(), made.imagePack);
        } else {
            std::puts("of the game's own pictures");
        }
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "error: %s\n", ex.what());
        return 1;
    }
}

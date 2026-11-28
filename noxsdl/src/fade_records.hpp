// Cinematics' four screen records (cinematics.hpp: the fades, the widescreen's bars, the map intro's
// black), the parts that need no SDL: taking a free one, ending those of a kind (their callbacks
// run), finding one, and the fade from black's start.
//
//   fromBlack  Draw_FadeOutScreen: a running fade from black ended, the map intro's black ended,
//              then a free record taken for the new fade (none free or no frames: no fade).
//              (noxcpp, OB-442) The game ends the black last, after the record, and not at all
//              with none free: with the four records in use its black stayed over a drawn map.
//              Ended first, it also frees its record for the fade; with one free the outcome is
//              the game's.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <utility>

namespace noxsdl {

struct FadeRecords {
    enum class Fx : std::uint8_t {
        None,
        ToBlack,
        FromBlack,
        Bars,
        BarsOut,
        Black,
    };
    struct Record {
        std::uint32_t flags = 0; ///< 1 running, 2 lasting, 4 over the GUI
        std::int32_t frames = 0; ///< [1]
        std::int32_t acc = 0;    ///< [2] 16.16
        std::int32_t step = 0;   ///< [3]
        std::int32_t once = 0;   ///< [4]
        std::function<void()> done; ///< [5]
        Fx fx = Fx::None;           ///< [6]
    };
    static constexpr std::size_t kCount = 4;

    std::array<Record, kCount> records{};

    /// A free record (flag 1 clear), or nullptr when all are in use.
    Record* free()
    {
        for (auto& r : records) {
            if (!(r.flags & 1)) {
                return &r;
            }
        }
        return nullptr;
    }
    /// Ends every running record of kind `fx`, calling their callbacks; whether there was one.
    bool end(Fx fx)
    {
        bool any = false;
        for (auto& r : records) {
            if ((r.flags & 1) && r.fx == fx) {
                r.flags &= ~1u;
                auto done = std::move(r.done);
                r.done = {};
                if (done) {
                    done();
                }
                any = true;
            }
        }
        return any;
    }
    const Record* find(Fx fx) const
    {
        for (const auto& r : records) {
            if ((r.flags & 1) && r.fx == fx) {
                return &r;
            }
        }
        return nullptr;
    }
    /// How many records run (tests, the log).
    int running() const
    {
        int n = 0;
        for (const auto& r : records) {
            n += (r.flags & 1) ? 1 : 0;
        }
        return n;
    }
    /// Draw_FadeOutScreen (the file's header): the fade's record, or nullptr for no fade.
    Record* fromBlack(int frames, bool menu, std::function<void()> done)
    {
        end(Fx::FromBlack);
        end(Fx::Black); // (noxcpp, OB-442: first, whatever comes of the record)
        Record* r = free();
        if (!r || frames <= 0) {
            return nullptr;
        }
        r->flags = menu ? 5 : 1; // 1 running, 4 over the GUI
        r->frames = frames;
        r->acc = 0;
        r->fx = Fx::FromBlack;
        r->step = 0xFF0000 / frames; // 255 in 16.16, over `frames`
        r->done = std::move(done);
        return r;
    }
};

} // namespace noxsdl

// Where the 3D view's frame goes (NOXSDL_VIEW3D_DEBUG): the time from each lap() to the one before it, added up by
// name, the once-a-second log's. Off, a lap is one test.
#pragma once

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

namespace noxsdl {

class Laps {
public:
    explicit Laps(bool on) : on_(on) {}

    /// `name`: a literal (told apart by its address).
    void lap(const char* name)
    {
        if (!on_) {
            return;
        }
        const std::uint64_t now = SDL_GetTicksNS();
        for (Lap& l : laps_) {
            if (!l.name) {
                l.name = name;
            }
            if (l.name == name) {
                l.sum += now - last_;
                l.worst = std::max(l.worst, now - last_);
                break;
            }
        }
        last_ = now;
    }
    /// "floor 0.31 (1.2), ...": the mean of `frames` frames and the longest, in ms; counted afresh after.
    std::string text(int frames)
    {
        std::string out;
        for (Lap& l : laps_) {
            if (l.name && frames > 0) {
                char part[96];
                std::snprintf(part, sizeof(part), "%s%s %.2f (%.1f)", out.empty() ? "" : ", ", l.name,
                              static_cast<double>(l.sum) / 1e6 / frames, static_cast<double>(l.worst) / 1e6);
                out += part;
            }
            l.sum = l.worst = 0;
        }
        return out;
    }

private:
    struct Lap {
        const char* name = nullptr;
        std::uint64_t sum = 0, worst = 0;
    };
    bool on_;
    std::uint64_t last_ = 0;
    std::array<Lap, 24> laps_{};
};

/// The view's (on its thread).
inline Laps& laps()
{
    static Laps all(SDL_getenv("NOXSDL_VIEW3D_DEBUG") != nullptr);
    return all;
}

} // namespace noxsdl

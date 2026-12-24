// The eyes in the dark behind the main menu (MainBG's draw function): five pairs, each there for a few
// seconds, blinking now and then, and gone for a few.
#pragma once

#include <array>
#include <cstdint>

namespace noxsdl {

class MenuEyes {
public:
    struct Eye {
        const char* image;      ///< the lit eyes (BlinkEyeF, BlinkEyeD)
        int x, y;
        bool away;              ///< not there now
        int hereMin, hereMax;   ///< how long they stay, in frames
        int awayMin, awayMax;   ///< how long they are gone
        int timer;              ///< frames left of the stay, or of being gone
        int blink = 0;          ///< frames left of a blink: the eyes shut
        int wait = 0;           ///< frames before the next blink may come

        bool wasShown = !away && blink == 0; ///< visibility on the previous 30 Hz step
        bool shown() const { return !away && blink == 0; }
    };

    /// One of the game's frames (30 a second).
    void step();
    const std::array<Eye, 5>& eyes() const { return eyes_; }

private:
    int rand(int lo, int hi);

    std::array<Eye, 5> eyes_{{
        {"BlinkEyeF", 184, 237, false, 120, 230, 105, 200, 1},
        {"BlinkEyeD", 126, 377, true, 100, 206, 105, 196, 3},
        {"BlinkEyeF", 455, 219, true, 100, 242, 87, 182, 5},
        {"BlinkEyeD", 569, 313, true, 100, 197, 105, 188, 7},
        {"BlinkEyeF", 548, 64, false, 80, 180, 132, 224, 8},
    }};
    std::uint32_t seed_ = 0xE7E5;
};

} // namespace noxsdl

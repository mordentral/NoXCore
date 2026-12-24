#include "menu_eyes.hpp"

namespace noxsdl {

int MenuEyes::rand(int lo, int hi)
{
    seed_ = seed_ * 1103515245u + 12345u;
    return lo + static_cast<int>((seed_ >> 16) % static_cast<std::uint32_t>(hi - lo + 1));
}

void MenuEyes::step()
{
    for (auto& e : eyes_) {
        e.wasShown = e.shown();
        if (e.wait != 0) {
            --e.wait;
        }
        if (e.blink != 0) {
            --e.blink;
            e.wait = rand(60, 120);
        }
        if (--e.timer == 0) {
            if (!e.away) {
                e.away = true;
                e.timer = rand(e.awayMin, e.awayMax);
            } else {
                e.away = false;
                e.timer = rand(e.hereMin, e.hereMax);
                e.wait = rand(60, 90);
            }
        } else if (!e.away && e.wait == 0 && e.blink == 0 && rand(0, 100) > 75) {
            e.blink = rand(4, 8);
        }
    }
}

} // namespace noxsdl

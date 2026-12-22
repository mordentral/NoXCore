// Options' three sound switches (sound effects, speech, music) in the settings files. nox.cfg has no
// switch of its own: the game writes a part switched off as volume 0, and starts a part at 0 switched
// off. (noxcpp) That loses its volume, so noxcore.cfg keeps it and the slider is where it was. No SDL:
// the tests use it.
#pragma once

#include "noxcore/config/nox_config.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <string>
#include <string_view>

namespace noxsdl::soundparts {

using On = std::array<bool, 3>;
using Volumes = std::array<int, 3>;

/// nox.cfg's volumes, and the lines of noxcore.cfg that keep a switched-off part's.
inline constexpr std::array<std::string_view, 3> kVolume{"FXVolume", "DialogVolume", "MusicVolume"};
inline constexpr std::array<std::string_view, 3> kKept{"FXVolumeOff", "DialogVolumeOff", "MusicVolumeOff"};

inline int volumeOf(const nox::config::Config& c, std::size_t part)
{
    const auto v = c.setting(kVolume[part]);
    return v ? std::clamp(std::atoi(v->c_str()), 0, 0x4000) : 0x4000;
}

/// At start, with nox.cfg read: which parts are on. A part at 0 is off, its volume in `config` the
/// one kept for it, if there is one.
inline On started(nox::config::Config& config, const Volumes& kept)
{
    On on{};
    for (std::size_t i = 0; i < on.size(); ++i) {
        on[i] = volumeOf(config, i) != 0;
        if (!on[i] && kept[i] > 0) {
            config.set(std::string(kVolume[i]), std::to_string(std::min(kept[i], 0x4000)));
        }
    }
    return on;
}

/// The volumes to keep in noxcore.cfg: a switched-off part's (0: nothing to keep).
inline Volumes toKeep(const nox::config::Config& config, const On& on)
{
    Volumes kept{};
    for (std::size_t i = 0; i < on.size(); ++i) {
        kept[i] = on[i] ? 0 : volumeOf(config, i);
    }
    return kept;
}

/// nox.cfg as it's written: a switched-off part's volume 0.
inline nox::config::Config written(nox::config::Config config, const On& on)
{
    for (std::size_t i = 0; i < on.size(); ++i) {
        if (!on[i]) {
            config.set(std::string(kVolume[i]), "0");
        }
    }
    return config;
}

} // namespace noxsdl::soundparts

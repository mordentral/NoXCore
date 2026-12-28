// Dynamic shadows' extra looks. Each has a switch here, files of its own and commits of its own, so any of them
// can be turned off, or taken out, without the others. Nothing here does anything with dynamic shadows off, or in the
// 3D view. (Glowing lava and magic, coloured light and light on items have no switch: they're part of dynamic shadows.)
//
//   contact   soft shade on the floor along the walls and round what stands on it (contact_shade.hpp)
//   mood      cool shade, warm flames, and strong lights that get brighter than the art (light_mood.hpp)
//   relief    creatures, things, walls and floors lit pixel by pixel, from where each light is (relief.hpp)
//   bounce    light carried on from the floor it falls on, round corners, in its colours (bounce_light.hpp)
//   mist      low mist and dust in the air, which show where a light catches them (ground_mist.hpp)
//   sun       outdoors, the map's own light from one way: sun or moon, long shadows, clouds' shade (sun.hpp)
//
// --light-looks LIST for one run, noxsdl lightlooks LIST in the console: names with commas between ("contact,mood"),
// all, none, or changes to what's on ("-mood").
#pragma once

#include <array>
#include <string>
#include <string_view>
#include <utility>

namespace noxsdl {

struct LightLooks {
    bool contact = false;
    bool mood = false;
    bool relief = false;
    bool bounce = false;
    bool mist = false;
    bool sun = false;

    static constexpr std::array kAll{
        std::pair{std::string_view{"contact"}, &LightLooks::contact},
        std::pair{std::string_view{"mood"}, &LightLooks::mood},
        std::pair{std::string_view{"relief"}, &LightLooks::relief},
        std::pair{std::string_view{"bounce"}, &LightLooks::bounce},
        std::pair{std::string_view{"mist"}, &LightLooks::mist},
        std::pair{std::string_view{"sun"}, &LightLooks::sun},
    };

    /// Takes a list as above; false (with what's known of it done) at a name it doesn't know.
    bool set(std::string_view list)
    {
        bool known = true;
        bool first = true;
        while (!list.empty()) {
            const std::size_t comma = list.find(',');
            std::string_view one = list.substr(0, comma);
            list = comma == std::string_view::npos ? std::string_view{} : list.substr(comma + 1);
            const bool change = one.starts_with('+') || one.starts_with('-');
            const bool on = !one.starts_with('-');
            if (change) {
                one.remove_prefix(1);
            } else if (first) {
                every(false); // (a list of names is all there is)
            }
            first = false;
            if (one == "all" || one == "none") {
                every((one == "all") == on);
                continue;
            }
            bool found = false;
            for (const auto& [name, look] : kAll) {
                if (one == name) {
                    this->*look = on;
                    found = true;
                }
            }
            known = known && found;
        }
        return known;
    }
    /// Those that are on, as a list.
    std::string text() const
    {
        std::string out;
        for (const auto& [name, look] : kAll) {
            if (this->*look) {
                out += (out.empty() ? "" : ",") + std::string(name);
            }
        }
        return out.empty() ? "none" : out;
    }

private:
    void every(bool on)
    {
        for (const auto& [name, look] : kAll) {
            this->*look = on;
        }
    }
};

} // namespace noxsdl

// Team colours (materialGetTeamColor, from the colours loadDefColor makes): names over
// players, the minimap's team markers.
#pragma once

#include "accessibility.hpp"

#include "noxcore/client/world.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

namespace noxsdl {

/// A team's colour, or nullopt for no team; (noxcpp) in the colour-blind palette with Options'
/// Colour-Blind Colours (accessibility.hpp).
inline std::optional<SDL_Color> teamColor(const nox::client::World& world, std::uint32_t team)
{
    const auto t = world.teams().find(team);
    if (team == 0 || t == world.teams().end() || t->second.color >= a11y::kTeamColours.size()) {
        return std::nullopt;
    }
    const a11y::Rgb c = a11y::teamColour(t->second.color, a11y::current().colourBlind);
    return SDL_Color{c.r, c.g, c.b, 255};
}

/// A flag's colour index from its material modifier's name (the table:
/// MaterialTeamRed 1 ... MaterialTeamOrange 9), 0 for none.
inline std::uint8_t flagMaterialColor(std::string_view material)
{
    static constexpr std::array<std::pair<std::string_view, std::uint8_t>, 9> kMaterials{{
        {"MaterialTeamRed", 1},
        {"MaterialTeamBlue", 2},
        {"MaterialTeamGreen", 3},
        {"MaterialTeamYellow", 5},
        {"MaterialTeamCyan", 4},
        {"MaterialTeamViolet", 6},
        {"MaterialTeamBlack", 7},
        {"MaterialTeamWhite", 8},
        {"MaterialTeamOrange", 9},
    }};
    for (const auto& [name, colour] : kMaterials) {
        if (name == material) {
            return colour;
        }
    }
    return 0;
}

} // namespace noxsdl

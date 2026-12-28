// (noxcpp) The accessibility options (Options' More page), this client's alone: kept in
// noxcore.cfg, read only by what this client draws, never sent (other players see nothing of them).
//
//   Interface Size   the in-game HUD and its windows (the meters, the quickbar, the inventory, the
//                    book, the shop, dialog and trade windows, Server Settings...) smaller or
//                    larger: Hud::scale times it, larger as far as the original's smallest screen
//                    (640 x 480 game pixels) still fits the window, so every window the game lays
//                    out on such a screen still fits (interfaceScale). The menus fill the window
//                    already.
//   Text Size        the free text larger: names and chat bubbles over the world, the centred
//                    messages, the kill feed, the console, tooltips and the subtitles (textScale).
//                    The windows' own text, in its boxes, goes with Interface Size.
//   Colour-Blind     the team colours (names, the minimap's team markers, the dots over a team's
//   Colours          creatures, the flags) and the minimap's friend and marker dots in a palette
//                    told apart with protanopia, deuteranopia and tritanopia alike (teamColour,
//                    friendColour, markerColour).
//   Subtitles        a voiced line's text (subtitles.hpp) while it's said, when it isn't on the
//                    screen already. Off by default.
#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>

namespace noxsdl::a11y {

inline constexpr int kInterfaceMin = 50, kInterfaceMax = 125, kInterfaceStep = 5; ///< percent
inline constexpr int kTextMin = 100, kTextMax = 200, kTextStep = 10;              ///< percent

struct Settings {
    int interfaceSize = 100; ///< Interface Size, percent (kInterfaceMin-Max)
    int textSize = 100;      ///< Text Size, percent (kTextMin-Max)
    bool colourBlind = false;
    bool subtitles = false;
    bool operator==(const Settings&) const = default;
};

/// A percent on its slider's steps, within its range.
inline int stepped(int percent, int least, int most, int step)
{
    const int v = std::clamp(percent, least, most);
    return least + (v - least + step / 2) / step * step;
}
inline int interfacePercent(int percent)
{
    return stepped(percent, kInterfaceMin, kInterfaceMax, kInterfaceStep);
}
inline int textPercent(int percent)
{
    return stepped(percent, kTextMin, kTextMax, kTextStep);
}

/// The settings in use (Options' and noxcore.cfg's): the HUD's scale, the text sizes, the team
/// colours and the subtitles read them as they draw.
inline Settings& current()
{
    static Settings s;
    return s;
}

/// The Text Size in use as a factor.
inline float textScale()
{
    return static_cast<float>(current().textSize) / 100.0f;
}

/// The HUD's scale `base` (screen pixels a game pixel on a w x h screen) at Interface Size
/// `percent`: never larger than shows the original's smallest screen, 640 x 480 game pixels, in the
/// window (the scale the in-game windows' 640 x 480 layout fills it at), so everything laid out for
/// that screen keeps its room.
inline float interfaceScale(float base, int w, int h, int percent)
{
    if (percent <= 100) {
        return base * static_cast<float>(percent) / 100.0f;
    }
    const float fit = std::min(static_cast<float>(w) / 640.0f, static_cast<float>(h) / 480.0f);
    return std::max(base, std::min(base * static_cast<float>(percent) / 100.0f, fit));
}

// ---- noxcore.cfg: "InterfaceSize = 100", "TextSize = 100", "ColourBlind = 0", "Subtitles = 0"

/// Takes one noxcore.cfg line's setting (`name` and `value` trimmed) if it's one of these: true
/// when it was (a value out of range is brought into it).
inline bool readSetting(std::string_view name, std::string_view value, Settings& s)
{
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) {
        value.remove_prefix(1);
    }
    int n = 0;
    std::from_chars(value.data(), value.data() + value.size(), n); // (no number: 0)
    if (name == "InterfaceSize") {
        s.interfaceSize = interfacePercent(n);
    } else if (name == "TextSize") {
        s.textSize = textPercent(n);
    } else if (name == "ColourBlind") {
        s.colourBlind = n != 0;
    } else if (name == "Subtitles") {
        s.subtitles = n != 0;
    } else {
        return false;
    }
    return true;
}

/// The settings as noxcore.cfg's lines (what readSetting reads back).
inline std::string settingLines(const Settings& s)
{
    return "InterfaceSize = " + std::to_string(s.interfaceSize) + "\nTextSize = " + std::to_string(s.textSize) +
           "\nColourBlind = " + std::to_string(s.colourBlind ? 1 : 0) + "\nSubtitles = " + std::to_string(s.subtitles ? 1 : 0) +
           "\n";
}

// ---- colours

struct Rgb {
    std::uint8_t r = 0, g = 0, b = 0;
    bool operator==(const Rgb&) const = default;
};

/// The team colours by the team's colour index (none, red, blue, green, cyan, yellow, violet,
/// black, white, orange: materialGetTeamColor's, as the game has them).
inline constexpr std::array<Rgb, 10> kTeamColours{{
    {255, 255, 255},
    {255, 128, 128},
    {0, 160, 255},
    {128, 255, 128},
    {0, 0, 255},
    {255, 255, 0},
    {100, 0, 0},
    {0, 0, 0},
    {255, 255, 255},
    {240, 180, 42},
}};
/// The same in the colour-blind palette: each in its name's hue family (cyan and violet as their
/// names say), all light enough to read on the dark ground, and each pair of red to orange told
/// apart with any of the three colour blindnesses (simulated, at least 36 CIELAB units apart;
/// the game's own come within 24). Black and white stay.
inline constexpr std::array<Rgb, 10> kColourBlindTeamColours{{
    {255, 255, 255},
    {204, 112, 102},
    {36, 129, 178},
    {204, 255, 153},
    {77, 255, 225},
    {255, 217, 0},
    {180, 51, 255},
    {0, 0, 0},
    {255, 255, 255},
    {230, 76, 0},
}};

/// Team colour index `index`'s colour (white past the table), in the colour-blind palette or not.
inline Rgb teamColour(std::uint8_t index, bool colourBlind)
{
    const auto& table = colourBlind ? kColourBlindTeamColours : kTeamColours;
    return index < table.size() ? table[index] : Rgb{255, 255, 255};
}

/// The minimap's dots for us and our team (the game's green) and for its markers and others (red),
/// and the kill feed's own names (green); in the colour-blind palette light blue and orange.
inline Rgb friendColour(bool colourBlind)
{
    return colourBlind ? Rgb{0, 190, 255} : Rgb{0, 255, 0};
}
inline Rgb markerColour(bool colourBlind)
{
    return colourBlind ? Rgb{255, 120, 0} : Rgb{255, 0, 0};
}

} // namespace noxsdl::a11y

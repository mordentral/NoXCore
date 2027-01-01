// OptionsWindow (options_window.hpp): Options.wnd and its advanced panel, with noxsdl's own
// switches, mouse slider and drop-downs added to the panel, and the settings they change.
#include "options_window.hpp"
#include "resolutions.hpp"

#include "noxcore/strings/l10n.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <tuple>

namespace noxsdl {

namespace {

namespace st = nox::gui::status;

// Options.wnd
constexpr std::int32_t kWindow65 = 311, kWindow75 = 312, kWindow85 = 313, kWindow100 = 314;
constexpr std::int32_t kRes640 = 321, kRes1024Wide = 324; // (800x600 and 1024x768 between)
// noxsdl's resolution drop-down in their place (its rows don't fit the panel's box): its button and
// first choice.
constexpr std::int32_t kResBox = 326, kResItem = 3260;
// (noxcpp) The Language row under it, in the room the drop-down left: a label, a drop-down (its button,
// its first choice) and the note that it's taken at the next start.
constexpr std::int32_t kLangLabel = 327, kLangBox = 328, kLangNote = 329, kLangItem = 3280;
constexpr int kLangRowGap = 22;    ///< from the resolution's button down to the Language row
constexpr int kLangLabelWidth = 58; ///< the label's width; the button takes the rest of the row
constexpr std::int32_t kDepth8 = 331, kDepth16 = 332;
constexpr std::int32_t kInputConfig = 341;
constexpr std::int32_t kController = 342; ///< (noxsdl's) under Input Config, kControllerGap below it
constexpr std::int32_t kControllerArt = 343; ///< (noxsdl's) its art: Input Config's, from OptionsBG
/// Input Config's rim in OptionsBG lies outside its window: 5 px out on the left, right and top, 4
/// below and a row of shadow under that, its corners rounded. Its rows in bands: from the window's
/// top (its height 20), and how far in from the rim's sides (kRimSide out) the art starts and ends.
struct RimBand {
    int top, bottom; ///< rows [top, bottom) from the window's top
    int left, right; ///< in from the rim's left and right sides
};
constexpr int kRimSide = 5;
constexpr std::array<RimBand, 9> kRimBands{{{-5, -4, 3, 3}, {-4, -3, 3, 2}, {-3, -2, 1, 1}, {-2, -1, 1, 0}, {-1, 21, 0, 0},
                                            {21, 22, 2, 1}, {22, 23, 1, 2}, {23, 24, 3, 3}, {24, 25, 1, 1}}};
/// From Input Config's window to Controller's: Controller's rim 3 px under Input Config's shadow,
/// as the colour depth buttons are apart.
constexpr int kControllerGap = 12;
constexpr int kControllerShift = 20 + kControllerGap; ///< how far below Input Config (its height and the gap)
constexpr std::int32_t kFxVolume = 351, kDialogVolume = 352, kMusicVolume = 353;
constexpr std::int32_t kFxOn = 361, kDialogOn = 362, kMusicOn = 363;
constexpr std::int32_t kClose = 371;
// AdVidOpt.wnd
constexpr std::int32_t kAdvancedClose = 2099;
constexpr std::int32_t kAdvancedTemplate = 2040; // Render GUI: the checkbox noxsdl's are copied from
// noxsdl's switches, added below them
constexpr std::int32_t kFrameRate = 2900, kBloom = 2901, kSmoothEffects = 2903, kHdSpellFx = 2904,
                       kMouseAccel = 2906, kKillFeed = 2907, kVsync = 2908, kExactMaths = 2909,
                       kOriginalFonts = 2960, kUpdateCheck = 2961, kRecordGames = 2962, kColourBlind = 2963,
                       kSubtitles = 2964, kAutoAmbient = 2985;
/// Those switches in the order they're stacked: their label (not a string-table id) and the
/// Extras field each turns on and off.
using Extras = OptionsWindow::Extras;
struct Switch {
    std::int32_t id;
    nox::l10n::Key label;
    bool Extras::*field;
};
constexpr std::array<Switch, 14> kSwitches{{
    {kFrameRate, NOX_TRK("options.switch.frame_rate", "Frame Rate"), &Extras::frameRate},
    {kBloom, NOX_TRK("options.switch.bloom", "Bloom"), &Extras::bloom},
    {kSmoothEffects, NOX_TRK("options.switch.smooth_fx", "Smooth Spell FX"), &Extras::smoothEffects},
    {kHdSpellFx, NOX_TRK("options.switch.hd_spell_fx", "HD FX"), &Extras::hdSpellFx},
    {kKillFeed, NOX_TRK("options.switch.kill_feed", "Kill Feed"), &Extras::killFeed},
    {kMouseAccel, NOX_TRK("options.switch.mouse_accel", "Win Mouse Accel"), &Extras::mouseAccel},
    {kVsync, NOX_TRK("options.switch.vsync", "VSync"), &Extras::vsync},
    {kExactMaths, NOX_TRK("options.switch.exact_maths", "Exact Original Maths"), &Extras::exactMaths},
    {kOriginalFonts, NOX_TRK("options.switch.original_fonts", "Original Style Fonts"), &Extras::originalFonts},
    {kUpdateCheck, NOX_TRK("options.switch.update_check", "Check for Updates"), &Extras::updateCheck},
    {kRecordGames, NOX_TRK("options.switch.record_games", "Record Games"), &Extras::recordGames},
    {kColourBlind, NOX_TRK("options.switch.colour_blind", "Colour-Blind Colours"), &Extras::colourBlind},
    {kSubtitles, NOX_TRK("options.switch.subtitles", "Subtitles"), &Extras::subtitles},
    {kAutoAmbient, NOX_TRK("options.switch.auto_ambient", "Auto Ambient"), &Extras::autoAmbient}, // (the Lighting page's first)
}};
// Mouse speed: its label (with the speed) and slider (Extras::mouseSpeed, percent; with the 3D
// view on, Extras::mouseSpeed3D)
constexpr std::int32_t kMouseLabel = 2920, kMouseSlider = 2921;
// Ambient Light: the same, on the Lighting page (Extras::ambientLight, percent)
constexpr std::int32_t kAmbientLabel = 2926, kAmbientSlider = 2927;
// Shadows: the same (Extras::shadowDarkness, percent)
constexpr std::int32_t kShadowLabel = 2928, kShadowSlider = 2929;
// Field of View: the same (Extras::fieldOfView, degrees), for the 3D view
constexpr std::int32_t kFovLabel = 2946, kFovSlider = 2947;
constexpr nox::gui::Color kSliderTrack{150, 110, 40};
// (noxcpp) Interface Size and Text Size (the More page): the same, each its label and slider
// (Extras::interfaceSize, ::textSize, percent: accessibility.hpp)
constexpr std::int32_t kInterfaceLabel = 2922, kInterfaceSlider = 2923, kTextLabel = 2924, kTextSlider = 2925;
// Lighting: its label, the drop-down's button and its choices (Extras::lighting)
constexpr std::int32_t kLightLabel = 2970, kLightBox = 2971, kLightItem = 2972;
constexpr std::array<nox::l10n::Key, 3> kLightNames{NOX_TRK("options.lighting.grid", "Grid"),
                                                    NOX_TRK("options.lighting.pixel", "Pixel Light"),
                                                    NOX_TRK("options.lighting.shadows", "Dynamic Shadows")};
// Art: the same (Extras::artRow), its choices by the packs there are: every one it can have, as artchoice::Art has them
constexpr std::int32_t kArtLabel = 2990, kArtBox = 2991, kArtItem = 2992;
constexpr std::array<nox::l10n::Key, 6> kArtNames{NOX_TRK("options.art.original", "Original Art"),
                                                  NOX_TRK("options.art.images", "Upscaled Images"),
                                                  NOX_TRK("options.art.everything", "Upscaled Everything"),
                                                  NOX_TRK("options.art.models", "3D Everything"),
                                                  NOX_TRK("options.art.first_person", "First Person"),
                                                  NOX_TRK("options.art.third_person", "Third Person")};
// Smoothing: the same (Extras::smoothing)
constexpr std::int32_t kSmoothLabel = 2910, kSmoothBox = 2911, kSmoothItem = 2912;
constexpr std::array<nox::l10n::Key, 4> kSmoothNames{
    NOX_TRK("options.smoothing.off", "Off"), NOX_TRK("options.smoothing.movement", "Smooth Movement"),
    NOX_TRK("options.smoothing.network", "Smooth Network"), NOX_TRK("options.smoothing.match_server", "Match Server")};
// Display: the same (Extras::display)
constexpr std::int32_t kDisplayLabel = 2930, kDisplayBox = 2931, kDisplayItem = 2932;
constexpr std::array<nox::l10n::Key, 3> kDisplayNames{NOX_TRK("options.display.windowed", "Windowed"),
                                                      NOX_TRK("options.display.fullscreen_windowed", "Fullscreen Windowed"),
                                                      NOX_TRK("options.display.fullscreen", "Fullscreen")};
// Weather Effects: the same (Extras::weather), on the More page
constexpr std::int32_t kWeatherLabel = 2950, kWeatherBox = 2951, kWeatherItem = 2952;
constexpr std::array<nox::l10n::Key, 3> kWeatherNames{NOX_TRK("options.weather.on", "On"),
                                                      NOX_TRK("options.weather.reduced", "Reduced"),
                                                      NOX_TRK("options.weather.off", "Off")};
// Smooth Animations: the same (Extras::smoothAnimations), under Art
constexpr std::int32_t kAnimLabel = 2955, kAnimBox = 2956, kAnimItem = 2957;
constexpr std::array<nox::l10n::Key, 3> kAnimNames{NOX_TRK("options.animations.off", "Off"), NOX_TRK("options.animations.fps30", "30 FPS"),
                                                   NOX_TRK("options.animations.fps60", "60 FPS")};
// The panel's tabs (noxsdl's), and the Server Settings' Game tab whose look they copy
// (servopts.wnd: a radio button drawn with UITabs3, lit UITabs1; the one right of it: UITabs2)
constexpr std::int32_t kTabGeneral = 2940, kTabMore = 2941, kTabLighting = 2942;
constexpr std::array<std::int32_t, 3> kTabs{kTabGeneral, kTabMore, kTabLighting}; // (by page)
constexpr int kTabAcross = 58, kTabStep = 60; // (three fit across the panel, side by side)
constexpr std::int32_t kServOptsGameTab = 10160, kServOptsRightTab = 10159;
constexpr int kTabHeight = 20;
constexpr int kTabGroup = 0x7A;
constexpr int kPageTop = 3 + kTabHeight + 2; // the pages' first row, under the tabs

// Dynamic shadows' extra looks (Extras::looks), on the Lighting page: each switch's label and
// the looks it turns on and off together (Richer Light has two).
struct LookSwitch {
    std::int32_t id;
    nox::l10n::Key label;
    std::array<bool LightLooks::*, 2> looks;
};
constexpr std::int32_t kRicherLight = 2980, kRelief = 2981, kBouncedLight = 2982, kLightInAir = 2983, kSunAndMoon = 2984;
constexpr std::array<LookSwitch, 5> kLooks{{
    {kRicherLight, NOX_TRK("options.switch.richer_light", "Richer Light"), {&LightLooks::mood, &LightLooks::contact}},
    {kRelief, NOX_TRK("options.switch.relief", "Relief"), {&LightLooks::relief, &LightLooks::relief}},
    {kBouncedLight, NOX_TRK("options.switch.bounced_light", "Bounced Light"), {&LightLooks::bounce, &LightLooks::bounce}},
    {kLightInAir, NOX_TRK("options.switch.light_in_air", "Light in the Air"), {&LightLooks::mist, &LightLooks::mist}},
    {kSunAndMoon, NOX_TRK("options.switch.sun_and_moon", "Sun and Moon"), {&LightLooks::sun, &LightLooks::sun}},
}};

/// The page a row of the panel is on: the rarely changed switches on the second (More). HD Spell FX
/// and Original Style Fonts are there too: the first page is full (a row more and the Smoothing and
/// Display lists open past the panel's foot), and Bloom closes the Lighting page. (noxcpp) The accessibility options close the More
/// page: its 14 rows reach the panel's foot, the Weather Effects list opening over the sliders.
int pageOf(std::int32_t id)
{
    if (id == kLightLabel || id == kLightBox || id == kBloom || id == kAutoAmbient || id == kAmbientLabel || id == kShadowLabel || id == kFovLabel || std::ranges::find(kLooks, id, &LookSwitch::id) != kLooks.end()) {
        return 2;
    }
    return id == 2012 || id == 2016 || id == kAdvancedTemplate || id == kFrameRate || id == kHdSpellFx || id == kExactMaths ||
                   id == kOriginalFonts || id == kUpdateCheck || id == kRecordGames || id == kWeatherLabel || id == kWeatherBox ||
                   id == kColourBlind || id == kSubtitles || id == kInterfaceLabel || id == kInterfaceSlider || id == kTextLabel ||
                   id == kTextSlider
               ? 1
               : 0;
}

constexpr std::array<std::pair<std::int32_t, int>, 4> kWindowSizes{
    {{kWindow65, 65}, {kWindow75, 75}, {kWindow85, 85}, {kWindow100, 100}}};

/// AdVidOpt.wnd's checkboxes and the nox.cfg settings they show (client_advVideoOptsLoad), and whether noxsdl
/// acts on them; the others (the old renderer's) aren't shown. Front walls are always
/// translucent here (map_view.cpp).
struct Advanced {
    std::int32_t id;
    std::string_view setting; ///< empty: the game keeps it elsewhere (not in nox.cfg)
    bool acts;
};
constexpr std::array<Advanced, 14> kAdvanced{{
    {2010, "UnlockSurface", false},        // ClipWalls
    {2012, "SoftShadowEdge", true},        // titled Soft Shadow Edge (engine flag 0x400): the sight's soft edge
    {2014, "TranslucentConsole", false},
    {2015, "RenderGlow", true},            // the effects' glows
    {2016, "FadeObjects", true},           // what's seen that leaves sight fades out over a second
    {2017, "", false},                     // ShowTooltips
    {2020, "DrawFrontWalls", false},
    {2021, "TranslucentFrontWalls", false},
    {2022, "HighResFrontWalls", false},    // InterlacedFrontWalls
    {2031, "HighResFloors", false},        // InterlacedFloors
    {2032, "LockHighResFloors", false},
    {2033, "FlatShadedFloors", false},
    {2041, "RenderBubbles", true},         // chat bubbles
    {2040, "RenderGUI", true},             // the HUD
}};

// A config setting as a number (`fallback` when unset or empty).
int number(const std::optional<std::string>& s, int fallback)
{
    return s && !s->empty() ? std::atoi(s->c_str()) : fallback;
}

/// The Art box's choices' tooltips.
std::string_view artTooltip(artchoice::Art row)
{
    switch (row) {
    case artchoice::Art::Images:
        return NOX_TR("options.tip.art_images",
                      "Upscaled Images: the world, items and menus from the HD image pack.\n"
                      "Characters move as in the original.");
    case artchoice::Art::Everything:
        return NOX_TR("options.tip.art_everything",
                      "Upscaled Everything: the characters from the HD animation pack too.\n"
                      "- More memory for the graphics card.");
    case artchoice::Art::Models:
        return NOX_TR("options.tip.art_models",
                      "3D Everything: the world and everyone in it as 3D models, seen from\n"
                      "above as always. What has no model keeps the best pictures there are.\n"
                      "- More work for the graphics card.");
    case artchoice::Art::FirstPerson:
        return NOX_TR("options.tip.art_first_person",
                      "First Person: 3D Everything, seen through your own eyes. The mouse turns\n"
                      "you, W A S D or the arrows walk, 1 to 5 cast.\n"
                      "- The keys are in Input Config.");
    case artchoice::Art::ThirdPerson:
        return NOX_TR("options.tip.art_third_person",
                      "Third Person: 3D Everything, seen from over your shoulder. The mouse and\n"
                      "the keys are First Person's; you turn the way you walk.");
    default:
        return NOX_TR("options.tip.art_original", "Original Art: every picture as the original has it.");
    }
}

/// noxsdl's switches' tooltips: what each does, then its upside (+) and downside (-).
std::string_view extraTooltip(std::int32_t id)
{
    switch (id) {
    case kFrameRate:
        return NOX_TR("options.tip.frame_rate",
                      "The frame rate and frame time in the top right\n(with Smooth Motion, its delay too).");
    case kBloom:
        return NOX_TR("options.tip.bloom",
                      "A soft glow round bright effects and lights.\n+ Spells and fire look brighter.\n- A little more work for the graphics card.");
    case kLightLabel:
    case kLightBox:
        return NOX_TR("options.tip.lighting",
                      "How lights shine on the world: over the original's coarse\n"
                      "grid, on every pixel, or on every pixel with shadows.\n"
                      "- Greyed without the GPU renderer.");
    case kLightItem:
        return NOX_TR("options.tip.lighting_grid",
                      "Grid: the original's lighting, on a coarse grid of points.\n"
                      "- Its edges look blocky.");
    case kLightItem + 1:
        return NOX_TR("options.tip.lighting_pixel",
                      "Pixel Light: lights shade every pixel.\n"
                      "+ Smooth lighting with no blocky edges.");
    case kLightItem + 2:
        return NOX_TR("options.tip.lighting_shadows",
                      "Dynamic Shadows: Pixel Light, but walls and doors stop it,\n"
                      "and objects and creatures cast shadows in it.\n"
                      "+ Shadows turn and stretch as lights and creatures move.\n"
                      "- Some places are darker than in the original.\n"
                      "- More work for the graphics card.");
    case kAmbientLabel:
    case kAmbientSlider:
        return NOX_TR("options.tip.ambient_light",
                      "The map's own light, away from its lamps and fires, with\n"
                      "Dynamic Shadows: from 20% of it to all of it.\n"
                      "+ Darker: lights, spells and shadows stand out more.\n"
                      "- Darker: harder to see what's away from a light.\n"
                      "- Greyed with Auto Ambient on, and without Dynamic Shadows.");
    case kShadowLabel:
    case kShadowSlider:
        return NOX_TR("options.tip.shadow_darkness",
                      "How dark Dynamic Shadows are: from none to nearly black.\n"
                      "Darker: people and things in a shadow are harder to see.\n"
                      "- Greyed without Dynamic Shadows.");
    case kFovLabel:
    case kFovSlider:
        return NOX_TR("options.tip.field_of_view",
                      "How wide the 3D view sees, in degrees.\n"
                      "Wider: more of what's beside you, but it all looks smaller.\n"
                      "- Only with the 3D view on.");
    case kAutoAmbient:
        return NOX_TR("options.tip.auto_ambient",
                      "Darkens bright places, most where there are lamps and\n"
                      "fires to see by, and leaves dark ones as they are.\n"
                      "Used instead of the Ambient Light slider.\n"
                      "+ Lights, spells and shadows stand out on every map.\n"
                      "- Harder to see what's away from a light.\n"
                      "- Greyed without Dynamic Shadows.");
    case kRicherLight:
        return NOX_TR("options.tip.richer_light",
                      "Flames shine warm and shade is cool, strong lights get\n"
                      "brighter than the art, and there's soft shade where\n"
                      "things and walls meet the floor.\n"
                      "- Greyed without Dynamic Shadows.");
    case kRelief:
        return NOX_TR("options.tip.relief",
                      "Creatures, things, walls and floors lit pixel by pixel,\n"
                      "from the side each light is on.\n"
                      "- Greyed without Dynamic Shadows.");
    case kBouncedLight:
        return NOX_TR("options.tip.bounced_light",
                      "Light goes on from the floor it falls on, round corners,\n"
                      "in that floor's colours.\n"
                      "- Greyed without Dynamic Shadows.");
    case kLightInAir:
        return NOX_TR("options.tip.light_in_air",
                      "Low mist and drifting dust, seen where a light\n"
                      "catches them.\n"
                      "- Greyed without Dynamic Shadows.");
    case kSunAndMoon:
        return NOX_TR("options.tip.sun_and_moon",
                      "Outdoors, the map's own light comes from one side, as\n"
                      "the sun's or the moon's: long shadows, and clouds' shade.\n"
                      "- Greyed without Dynamic Shadows.");
    case kSmoothEffects:
        return NOX_TR("options.tip.smooth_fx",
                      "Sparks, rays, glows, lines and dots drawn smooth at\n"
                      "your screen's resolution, and a smoke blast as soft dust.\n"
                      "+ Cleaner sparks, rays and glows.\n"
                      "- Off: the original's pixel shapes.\n"
                      "The poison cloud and Force Field are HD FX\n"
                      "(on the More page).");
    case kHdSpellFx:
        return NOX_TR("options.tip.hd_spell_fx",
                      "Spells drawn anew in place of the original's sprites:\n"
                      "the poison cloud as soft billowing clouds and Force Field\n"
                      "as a glass barrier, smooth at your screen's resolution.\n"
                      "Water as a moving surface over the original's murk, with\n"
                      "ripples where things wade and splashes where they land.\n"
                      "+ Detailed spell effects and water at any zoom.\n"
                      "- Off: the original's sprites and water.\n"
                      "Sparks, rays and glows are Smooth Spell FX (on the General page).");
    case kSmoothLabel:
    case kSmoothBox:
        return NOX_TR("options.tip.smoothing",
                      "How movement between the server's 30 updates a second is drawn.\n"
                      "Off: in the server's 30 steps a second, at your frame rate.\n"
                      "Smooth Movement: each step spread over the frames between updates.\n"
                      "Smooth Network: everything drawn between updates (adds latency).\n"
                      "Match Server: follow server updates; normally 60 FPS in solo play.");
    case kSmoothItem:
        return NOX_TR("options.tip.smoothing_off",
                      "Off: everything is drawn where the server last said,\n"
                      "in its 30 steps a second, with no added delay.\n"
                      "- Above 30 FPS the steps can look uneven.");
    case kSmoothItem + 1:
        return NOX_TR("options.tip.smoothing_movement",
                      "Smooth Movement: when the server moves something, it glides\n"
                      "there over one update (~33 ms) instead of jumping.\n"
                      "+ Smooth at any frame rate, never past where the server says.\n"
                      "- About 17 ms behind on average (at most one update).");
    case kSmoothItem + 2:
        return NOX_TR("options.tip.smoothing_network",
                      "Smooth Network: everything you see is drawn smoothly\n"
                      "between the server's updates.\n"
                      "+ The smoothest picture: best for roleplay, video capture\n"
                      "  and for-fun servers.\n"
                      "- Everything is shown about 50 ms late (adapts to your\n"
                      "  connection), on top of your ping: lead moving targets.");
    case kSmoothItem + 3:
        return NOX_TR("options.tip.smoothing_match_server",
                      "Match Server: normally a 60 FPS lock in single-player.\n"
                      "No interpolation. Draw when a server update arrives,\n"
                      "including extra movement updates (30-120 per second).\n"
                      "Menus use their normal frame rate.");
    case kDisplayLabel:
    case kDisplayBox:
        return NOX_TR("options.tip.display",
                      "How the game is shown: in a window, filling the screen\n"
                      "as a borderless window, or fullscreen.");
    case kDisplayItem:
        return NOX_TR("options.tip.display_windowed",
                      "Windowed: a window you can move and resize.");
    case kDisplayItem + 1:
        return NOX_TR("options.tip.display_fullscreen_windowed",
                      "Fullscreen Windowed: a borderless window the size of the screen.\n"
                      "+ Alt+Tab is instant.\n"
                      "- The desktop's compositor stays on.");
    case kDisplayItem + 2:
        return NOX_TR("options.tip.display_fullscreen",
                      "Fullscreen: the screen is the game's alone, at your\n"
                      "desktop's resolution and refresh rate.\n"
                      "+ The least latency.\n"
                      "- Alt+Tab switches the screen's mode.");
    case kVsync:
        return NOX_TR("options.tip.vsync",
                      "Frames wait for the screen's refresh.\n"
                      "+ No tearing.\n"
                      "- Up to a refresh's more latency.\n"
                      "Off: as many frames as the computer can draw.");
    case kArtLabel:
    case kArtBox:
        return NOX_TR("options.tip.art",
                      "The art the game is drawn with: the original's, or that of the\n"
                      "packs installed, beside noxcore.exe or in the game folder.\n"
                      "- Greyed without the HD image pack (video_hd.nxp) or the\n"
                      "  HD animation pack (video_hd_animations.nxp).");
    case kKillFeed:
        return NOX_TR("options.tip.kill_feed",
                      "Who killed whom and with what, centred at the top of the\nscreen for a few seconds, as the original shows it.\nOff: in the console only.");
    case kMouseAccel:
        return NOX_TR("options.tip.mouse_accel",
                      "Windows' pointer speed and acceleration (Enhance Pointer\n"
                      "Precision) on the mouse's raw movement.\n"
                      "Off: the raw movement alone, one count a game pixel,\n"
                      "as the original read it (at Mouse x1.00).");
    case kMouseLabel:
    case kMouseSlider:
        return NOX_TR("options.tip.mouse_speed",
                      "How fast the cursor moves: x0.25 to x3. At x1.00 one count\n"
                      "of the mouse moves the cursor one pixel of the game's screen,\n"
                      "as the original. The cursor stays in the window while the\n"
                      "game has the focus, as the original's did.");
    case kExactMaths:
        return NOX_TR("options.tip.exact_maths",
                      "Rounds the game's maths exactly as the original game did.\n"
                      "Off, damage after armour, potion healing, carry capacity,\n"
                      "experience and wear can differ by a point now and then, and\n"
                      "movement, missile paths and sight edges very slightly.\n"
                      "+ For campaign and map-script players who want the\n"
                      "  original's exact behaviour.\n"
                      "For games you host and solo or campaign play, not games you join.\n"
                      "Takes effect from the next game.");
    case kOriginalFonts:
        return NOX_TR("options.tip.original_fonts",
                      "The game's text in Nox-style fonts: the original's letters,\n"
                      "drawn smooth with the HD images.\n"
                      "Off: Caudex, a book face, with Noto Sans for what it lacks.");
    case kUpdateCheck:
        return NOX_TR("options.tip.update_check",
                      "At start, asks the NoX Core site whether a newer release\n"
                      "(or newer HD images) is out, and offers to update.\n"
                      "Nothing is downloaded unless you say so.\n"
                      "- Greyed in a build without the release's updateloc.txt.");
    case kRecordGames:
        return NOX_TR("options.tip.record_games",
                      "Records every game you play (solo, hosted or joined) as a\n"
                      "replay, to watch again under Multiplay > Replays.\n"
                      "The last 20 are kept in the replays folder; mark one Keep\n"
                      "there (or press F8 in the game) to keep it for good.\n"
                      "A replay shows what the game sent you: chat included.");
    case kColourBlind:
        return NOX_TR("options.tip.colour_blind",
                      "Team colours (names, the map's markers, flags and the\n"
                      "dots over a team's creatures) and the map's friend and\n"
                      "enemy dots in colours told apart with red-green and\n"
                      "blue-yellow colour blindness.\n"
                      "Only on your screen: other players see their own colours.");
    case kSubtitles:
        return NOX_TR("options.tip.subtitles",
                      "A story's spoken lines written at the bottom of the screen\n"
                      "while they're said, when no dialog or chat bubble shows\n"
                      "them already. In your language.");
    case kInterfaceLabel:
    case kInterfaceSlider:
        return NOX_TR("options.tip.interface_size",
                      "The size of the game's HUD and windows (the bars, the inventory,\n"
                      "the book, shops and dialogs). They grow as far as the original's\n"
                      "smallest screen still fits your window, so nothing is cut off.\n"
                      "The menus fill the window already.");
    case kTextLabel:
    case kTextSlider:
        return NOX_TR("options.tip.text_size",
                      "The text over the world larger: names and chat bubbles, the\n"
                      "messages in the middle, the kill feed, the console,\n"
                      "tooltips and subtitles. The windows' own text grows\n"
                      "with Interface Size.");
    case kAnimLabel:
    case kAnimBox:
        return NOX_TR("options.tip.animations",
                      "Pictures between those of the HD animations: everyone moves\n"
                      "more smoothly, just as fast as before.\n"
                      "- Needs the HD animations.");
    case kAnimItem:
        return NOX_TR("options.tip.animations_off", "Off: as many pictures per move as the original game.");
    case kAnimItem + 1:
        return NOX_TR("options.tip.animations_fps30", "30 FPS: moves drawn at 30 pictures a second.");
    case kAnimItem + 2:
        return NOX_TR("options.tip.animations_fps60",
                      "60 FPS: moves drawn at 60 pictures a second, sword strikes\n"
                      "too.\n"
                      "- A little more work for the processor.");
    case kWeatherLabel:
    case kWeatherBox:
        return NOX_TR("options.tip.weather",
                      "Rain, snow, storms, fog and wind that a mod's game turns on,\n"
                      "drawn over the world (they never change the game).\n"
                      "- Greyed without the GPU renderer.");
    case kWeatherItem:
        return NOX_TR("options.tip.weather_on",
                      "On: the weather as the mod sets it, with lightning\n"
                      "flashes in storms.");
    case kWeatherItem + 1:
        return NOX_TR("options.tip.weather_reduced",
                      "Reduced: fewer raindrops and flakes, and soft, gentle\n"
                      "lightning with no flicker.\n"
                      "+ Easier on slow graphics cards and on the eyes.");
    case kWeatherItem + 2:
        return NOX_TR("options.tip.weather_off",
                      "Off: no weather is drawn.");
    case kLangLabel:
    case kLangBox:
        return NOX_TR("options.tip.language",
                      "The language of NoX Core's text and of the game's,\n"
                      "from the next start.");
    case kTabGeneral:
        return NOX_TR("options.tip.tab_general",
                      "The everyday settings.");
    case kTabMore:
        return NOX_TR("options.tip.tab_more",
                      "Settings seldom changed: the line of sight's soft edge,\n"
                      "Fade Objects, the HUD, the frame-rate counter, HD FX,\n"
                      "the original's exact maths for games you host, the\n"
                      "weather effects, the original style fonts, and the\n"
                      "accessibility options: colour-blind colours, subtitles\n"
                      "and the interface and text sizes.");
    case kTabLighting:
        return NOX_TR("options.tip.tab_lighting",
                      "How the game's lights shine, and what Dynamic Shadows\n"
                      "can add to them, each with its own switch.");
    default:
        return {};
    }
}

/// A tab narrower than the game's tab art (95 across, servopts.wnd): the art's left end and its right end, each clipped
/// to its half of the tab, and the text centred, in the small font. (Unlit, the game's art is of two tabs, each without the
/// end that's under the lit one: the left end is one's, the right end the other's, which enabledImage has.)
void drawNarrowTab(gui::Window& w, gui::Painter& p)
{
    constexpr int kArtAcross = 95;
    const SDL_Point at = w.screenPos();
    SDL_Renderer* r = p.renderer();
    SDL_Rect was{};
    const bool clipped = SDL_RenderClipEnabled(r);
    SDL_GetRenderClipRect(r, &was);
    const int half = w.rect.w / 2;
    for (const auto& [from, to, art] : {std::array{0, half, 0}, std::array{half, w.rect.w, w.rect.w - kArtAcross}}) {
        const SDL_FRect f = p.toOutput(at.x + from, at.y, to - from, w.rect.h);
        const int x0 = static_cast<int>(std::lround(f.x)), y0 = static_cast<int>(std::lround(f.y));
        const SDL_Rect clip{x0, y0, static_cast<int>(std::lround(f.x + f.w)) - x0, static_cast<int>(std::lround(f.y + f.h)) - y0};
        SDL_SetRenderClipRect(r, &clip);
        p.image(gui::isChecked(w) ? w.selectedImage : from == 0 ? w.backgroundImage : w.enabledImage, at.x + art, at.y);
    }
    SDL_SetRenderClipRect(r, clipped ? &was : nullptr);
    p.text(w.text, at.x + (w.rect.w - p.textWidth(w.text, false)) / 2, at.y + (w.rect.h - p.fontHeight(false)) / 2, false, w.textColor);
}

} // namespace

std::string OptionsWindow::tooltip() const
{
    if (!life_.isOpen()) {
        return {};
    }
    const gui::Window* w = gui_.hovered();
    if (w && w->id >= kArtItem && w->id < kArtItem + artchoice::rows(extras_.artPacks).count) {
        return std::string(artTooltip(artchoice::rows(extras_.artPacks).art[static_cast<std::size_t>(w->id - kArtItem)]));
    }
    return w ? std::string(extraTooltip(w->id)) : std::string();
}
void OptionsWindow::setExtraEnabled(std::int32_t id, bool enabled)
{
    // The game's checkboxes only dim their light when off; noxsdl's own switches grey
    // their label too, so one that can't be used now shows it.
    if (gui::Window* w = advanced_ ? advanced_->find(id) : nullptr) {
        gui::setEnabled(w, enabled);
        w->textColor = enabled ? extraText_ : nox::gui::Color{110, 110, 110};
    }
}

int OptionsWindow::choices(const DropDown& d) const
{
    return d.box == kArtBox ? artchoice::rows(extras_.artPacks).count : static_cast<int>(d.names.size());
}

nox::l10n::Key OptionsWindow::choiceName(const DropDown& d, int i) const
{
    if (d.box == kArtBox) {
        if (i < 0) {
            return NOX_TRK("options.art.animations_only", "HD Animations Only");
        }
        return kArtNames[static_cast<std::size_t>(artchoice::rows(extras_.artPacks).art[static_cast<std::size_t>(i)])];
    }
    return d.names[static_cast<std::size_t>(std::clamp(i, 0, static_cast<int>(d.names.size()) - 1))];
}

bool OptionsWindow::dropGreyed(const DropDown& d) const
{
    return (!extras_.gpu && (d.box == kLightBox || d.box == kWeatherBox)) || (d.box == kAnimBox && !extras_.artPacks.animations) || choices(d) < 2;
}

// The mouse label: the speed as a multiple (the 3D mouse look's while the 3D view is on).
void OptionsWindow::setMouseText()
{
    if (gui::Window* w = advanced_ ? advanced_->find(kMouseLabel) : nullptr) {
        char speed[32];
        std::snprintf(speed, sizeof speed, "%.2f", extras_.sliderSpeed() / 100.0);
        w->text = nox::l10n::format(extras_.view3d ? NOX_TR("options.mouse_speed_3d", "3D Mouse x{speed}")
                                                   : NOX_TR("options.mouse_speed", "Mouse x{speed}"),
                                    {{"speed", speed}});
    }
}

namespace {

/// The whole number `text` is.
std::optional<int> wholeNumber(std::string_view text)
{
    int n = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), n);
    return error == std::errc{} && end == text.data() + text.size() ? std::optional(n) : std::nullopt;
}

} // namespace

bool OptionsWindow::Extras::setShadowDarkness(std::string_view text)
{
    const std::optional<int> percent = wholeNumber(text);
    if (percent) {
        shadowDarkness = a11y::stepped(*percent, 0, 100, kShadowStep);
    }
    return percent.has_value();
}

bool OptionsWindow::Extras::setAmbient(std::string_view text)
{
    constexpr std::string_view kAuto = "auto";
    if (text == kAuto) {
        autoAmbient = true;
        return true;
    }
    const std::optional<int> percent = wholeNumber(text);
    if (!percent) {
        return false;
    }
    autoAmbient = false;
    ambientLight = a11y::stepped(*percent, kAmbientMin, kAmbientMax, kAmbientStep);
    return true;
}

void OptionsWindow::setLightTexts()
{
    const bool shadows = extras_.lighting == Extras::kLightShadows;
    for (const auto& [label, slider, usable, percent, text] :
         {std::tuple{kAmbientLabel, kAmbientSlider, shadows && !extras_.autoAmbient, extras_.ambientLight,
                     NOX_TR("options.ambient_light", "Ambient Light {percent}%")},
          std::tuple{kShadowLabel, kShadowSlider, shadows, extras_.shadowDarkness, NOX_TR("options.shadow_darkness", "Shadows {percent}%")}}) {
        setExtraEnabled(label, usable);
        setExtraEnabled(slider, usable);
        if (gui::Window* w = advanced_ ? advanced_->find(slider) : nullptr) {
            w->enabledColor = usable ? kSliderTrack : nox::gui::Color{70, 70, 70}; // (its thumb's too while it's off)
        }
        if (gui::Window* w = advanced_ ? advanced_->find(label) : nullptr) {
            w->text = nox::l10n::format(text, {{"percent", std::to_string(percent)}});
        }
    }
}

void OptionsWindow::setFovText()
{
    setExtraEnabled(kFovLabel, extras_.view3d);
    setExtraEnabled(kFovSlider, extras_.view3d);
    if (gui::Window* w = advanced_ ? advanced_->find(kFovSlider) : nullptr) {
        w->enabledColor = extras_.view3d ? kSliderTrack : nox::gui::Color{70, 70, 70};
    }
    if (gui::Window* w = advanced_ ? advanced_->find(kFovLabel) : nullptr) {
        w->text = nox::l10n::format(NOX_TR("options.field_of_view", "3D View {degrees}\u00B0"), {{"degrees", std::to_string(extras_.fieldOfView)}});
    }
}

void OptionsWindow::setLooksUsable()
{
    setExtraEnabled(kAutoAmbient, extras_.lighting == Extras::kLightShadows);
    for (const LookSwitch& l : kLooks) {
        setExtraEnabled(l.id, extras_.lighting == Extras::kLightShadows);
    }
}

// (noxcpp) Interface Size's and Text Size's labels: their sizes as multiples.
void OptionsWindow::setSizeTexts()
{
    for (const auto& [id, percent, text] :
         {std::tuple{kInterfaceLabel, extras_.interfaceSize, NOX_TR("options.interface_size", "HUD x{size}")},
          std::tuple{kTextLabel, extras_.textSize, NOX_TR("options.text_size", "Text x{size}")}}) {
        if (gui::Window* w = advanced_ ? advanced_->find(id) : nullptr) {
            char size[32];
            std::snprintf(size, sizeof size, "%.2f", percent / 100.0);
            w->text = nox::l10n::format(text, {{"size", size}});
        }
    }
}

// The drop-downs: their label, button and first choice's ids, their names, and the Extras field.
const std::array<OptionsWindow::DropDown, 6>& OptionsWindow::drops()
{
    // (In the order they're stacked. Lighting first: a list closed under it never gives it back its button.)
    static const std::array<DropDown, 6> kDrops{{
        {kLightLabel, kLightBox, kLightItem, kLightNames, &Extras::lighting},
        {kArtLabel, kArtBox, kArtItem, kArtNames, &Extras::artRow},
        {kAnimLabel, kAnimBox, kAnimItem, kAnimNames, &Extras::smoothAnimations},
        {kSmoothLabel, kSmoothBox, kSmoothItem, kSmoothNames, &Extras::smoothing},
        {kDisplayLabel, kDisplayBox, kDisplayItem, kDisplayNames, &Extras::display},
        {kWeatherLabel, kWeatherBox, kWeatherItem, kWeatherNames, &Extras::weather},
    }};
    return kDrops;
}

void OptionsWindow::showDrop(const DropDown& d, bool open)
{
    for (int i = 0; i < choices(d); ++i) {
        if (gui::Window* w = advanced_ ? advanced_->find(d.item + i) : nullptr) {
            w->show(open);
            // the one in use lit as selected
            w->state = i == extras_.*d.value ? (w->state | gui::kPressed) : (w->state & ~gui::kPressed);
        }
    }
    // The choices are drawn over the rows below (the panel's first children) but a click finds
    // the last children first: a drop-down's button the list covers is off while it's open.
    // (NoInput too: the mouse over a choice would find the button under it, with its tooltip.)
    const gui::Window* box = advanced_ ? advanced_->find(d.box) : nullptr;
    const auto cover = [&](gui::Window& below, bool greyed) {
        below.status = open || greyed ? below.status & ~nox::gui::status::Enabled : below.status | nox::gui::status::Enabled;
        below.status = open ? below.status | nox::gui::status::NoInput : below.status & ~nox::gui::status::NoInput;
    };
    // The Lighting page's rows under Lighting's list the same.
    if (d.box == kLightBox) {
        const bool shadows = extras_.lighting == Extras::kLightShadows;
        const auto row = [&](std::int32_t id, bool greyed) {
            if (gui::Window* below = advanced_ ? advanced_->find(id) : nullptr) {
                cover(*below, greyed);
            }
        };
        row(kAutoAmbient, !shadows);
        row(kAmbientSlider, !shadows || extras_.autoAmbient);
        row(kShadowSlider, !shadows);
        for (const LookSwitch& l : kLooks) {
            row(l.id, !shadows);
        }
    }
    // ((noxcpp) The More page's sliders under Weather Effects the same: a click finds them first.)
    for (const std::int32_t id : {kInterfaceSlider, kTextSlider}) {
        gui::Window* below = advanced_ ? advanced_->find(id) : nullptr;
        if (box && below && below->rect.y > box->rect.y) {
            cover(*below, false);
        }
    }
    for (const DropDown& other : drops()) {
        gui::Window* below = advanced_ && other.box != d.box ? advanced_->find(other.box) : nullptr;
        if (box && below && below->rect.y > box->rect.y) {
            cover(*below, dropGreyed(other));
        }
    }
}

void OptionsWindow::showResolutions(int inUse, bool open)
{
    resolution_ = inUse;
    for (int i = 0; i < static_cast<int>(kResolutions.size()); ++i) {
        if (gui::Window* w = window_ ? window_->find(kResItem + i) : nullptr) {
            w->show(open);
            w->state = i == inUse ? (w->state | gui::kPressed) : (w->state & ~gui::kPressed); // the one in use lit
        }
    }
    if (gui::Window* box = window_ ? window_->find(kResBox) : nullptr) {
        box->text = inUse >= 0 ? kResolutions[static_cast<std::size_t>(inUse)].name : "";
    }
    // ((noxcpp) The Language row under the open list: its own list shut.)
    if (open) {
        showLanguages(false);
    }
}

void OptionsWindow::showLanguages(bool open)
{
    for (int i = 0; i < static_cast<int>(languageCodes_.size()); ++i) {
        if (gui::Window* w = window_ ? window_->find(kLangItem + i) : nullptr) {
            w->show(open);
            w->state = i == languageShown_ ? (w->state | gui::kPressed) : (w->state & ~gui::kPressed); // (the one chosen lit)
        }
    }
}

void OptionsWindow::setLanguageText()
{
    // The language chosen, else the one the text is in now (chosen at start: nox.csf's or the system's).
    const std::string shown = extras_.language.empty() || extras_.language == "auto" ? std::string(nox::l10n::language())
                                                                                     : extras_.language;
    const auto at = std::ranges::find(languageCodes_, shown);
    languageShown_ = at != languageCodes_.end() ? static_cast<int>(at - languageCodes_.begin()) : -1;
    if (gui::Window* box = window_ ? window_->find(kLangBox) : nullptr) {
        box->text = std::string(nox::l10n::languageName(shown));
    }
    if (gui::Window* note = window_ ? window_->find(kLangNote) : nullptr) {
        note->show(shown != nox::l10n::language());
    }
}

void OptionsWindow::setDropText(const DropDown& d)
{
    if (gui::Window* w = advanced_ ? advanced_->find(d.box) : nullptr) {
        w->text = nox::l10n::tr(choiceName(d, extras_.*d.value));
    }
}

void OptionsWindow::lightingChanged(int lighting)
{
    extras_.lighting = lighting;
    if (!isOpen()) {
        return;
    }
    for (const DropDown& d : drops()) {
        if (d.value == &Extras::lighting) {
            showDrop(d, false);
            setDropText(d);
        }
    }
    setLightTexts();
    setLooksUsable();
}

OptionsWindow::OptionsWindow(gui::Resources res, std::filesystem::path windowDir, Callbacks callbacks)
    : gui_(std::move(res)), windowDir_(std::move(windowDir)), callbacks_(std::move(callbacks))
{
}

void OptionsWindow::open(const nox::config::Config& config, bool inGame, const Extras& extras, const SoundOn& sound)
{
    if (!life_.open()) {
        return;
    }
    config_ = config;
    extras_ = extras;
    sound_ = sound;
    inGame_ = inGame;
    const auto proc = [this](gui::Window&, int message, gui::Window& from) { return onMessage(message, from); };
    auto optionsDef = nox::gui::loadWindowFile(windowDir_ / "Options.wnd");
    // The resolutions: the game's radio buttons (1024x576 only in some installs) replaced by a
    // drop-down on the first one's row, as the advanced panel's: its rows don't fit the panel's
    // box. Its choices go first (drawn last, over the rows below) and start hidden.
    if (const auto first = std::ranges::find(optionsDef.children, kRes640, &nox::gui::WindowDef::id);
        first != optionsDef.children.end()) {
        nox::gui::WindowDef box = *first;
        box.id = kResBox;
        box.type = nox::gui::WindowType::PushButton;
        box.typeName = "PUSHBUTTON";
        box.status = st::Enabled | st::NoFocus;
        box.style = nox::gui::style::PushButton | nox::gui::style::MouseTrack;
        box.backgroundImage.clear();
        box.enabledImage.clear();
        box.disabledImage.clear();
        box.hiliteImage.clear();
        box.selectedImage.clear();
        box.text.clear();
        box.tooltip.clear();
        box.data = {};
        box.group = 0;
        box.height = 17;
        box.enabledColor = {150, 110, 40};
        box.hiliteColor = {240, 180, 42};
        box.backgroundColor = {16, 12, 8};
        box.selectedColor = {70, 52, 20};
        box.disabledColor = {24, 24, 24};
        std::erase_if(optionsDef.children, [](const nox::gui::WindowDef& d) { return d.id >= kRes640 && d.id <= kRes1024Wide; });
        std::vector<nox::gui::WindowDef> items;
        for (int i = 0; i < static_cast<int>(kResolutions.size()); ++i) {
            nox::gui::WindowDef item = box;
            item.id = kResItem + i;
            item.y = box.y + 17 * (i + 1);
            item.status |= st::Hidden;
            items.push_back(std::move(item));
        }
        // (noxcpp) The Language row: a label and a drop-down like the resolution's, and its note
        // under them (shown once another language is chosen). Its list goes before the rest, the
        // resolution's before it: an open list is drawn over the rows below it.
        nox::gui::WindowDef langLabel = box;
        langLabel.id = kLangLabel;
        langLabel.type = nox::gui::WindowType::StaticText;
        langLabel.typeName = "STATICTEXT";
        langLabel.status = st::Enabled | st::NoFocus | st::NoInput;
        langLabel.style = nox::gui::style::StaticText;
        langLabel.data = nox::gui::StaticTextData{};
        langLabel.y = box.y + kLangRowGap;
        langLabel.width = kLangLabelWidth - 2;
        const nox::gui::Color none{0, 0, 0, true};
        langLabel.enabledColor = langLabel.disabledColor = langLabel.backgroundColor = langLabel.hiliteColor =
            langLabel.selectedColor = none;
        nox::gui::WindowDef note = langLabel;
        note.id = kLangNote;
        note.y = langLabel.y + 19;
        note.width = box.width;
        note.status |= st::Hidden;
        nox::gui::WindowDef langBox = box;
        langBox.id = kLangBox;
        langBox.x = box.x + kLangLabelWidth;
        langBox.y = langLabel.y;
        langBox.width = box.width - kLangLabelWidth;
        languageCodes_ = extras.languages;
        if (languageCodes_.empty()) {
            languageCodes_.push_back("en");
        }
        // English, Russian, Korean, Chinese, then the rest as found (in code order).
        const auto rank = [](const std::string& code) {
            static constexpr std::array<std::string_view, 4> kFirst{"en", "ru", "ko", "zh"};
            const auto at = std::ranges::find(kFirst, code);
            return static_cast<int>(at - kFirst.begin());
        };
        std::ranges::stable_sort(languageCodes_, {}, rank);
        std::vector<nox::gui::WindowDef> langItems;
        for (int i = 0; i < static_cast<int>(languageCodes_.size()); ++i) {
            nox::gui::WindowDef item = langBox;
            item.id = kLangItem + i;
            item.y = langBox.y + 17 * (i + 1);
            item.status |= st::Hidden;
            langItems.push_back(std::move(item));
        }
        optionsDef.children.push_back(std::move(box));
        optionsDef.children.push_back(std::move(langLabel));
        optionsDef.children.push_back(std::move(note));
        optionsDef.children.push_back(std::move(langBox));
        optionsDef.children.insert(optionsDef.children.begin(), std::make_move_iterator(langItems.begin()),
                                   std::make_move_iterator(langItems.end()));
        optionsDef.children.insert(optionsDef.children.begin(), std::make_move_iterator(items.begin()),
                                   std::make_move_iterator(items.end()));
    }
    // (noxcpp) Controller: under Input Config, Input Config's own button again: its art (the part of
    // OptionsBG it sits on with its rim, under it as a window that takes no click), its lit image and
    // its text. (On the wooden bar below the panel's boxes: the rim fits on it, clear of its foot.)
    if (const auto input = std::ranges::find(optionsDef.children, kInputConfig, &nox::gui::WindowDef::id);
        input != optionsDef.children.end()) {
        nox::gui::WindowDef pad = *input;
        pad.id = kController;
        pad.y = input->y + input->height + kControllerGap;
        pad.text.clear();
        pad.tooltip.clear();
        // (the art's window after the button: drawn before it, a click passing it to the button)
        nox::gui::WindowDef art = pad;
        art.id = kControllerArt;
        art.type = nox::gui::WindowType::User;
        art.typeName = "USER";
        art.status = st::Enabled | st::NoFocus | st::NoInput;
        art.style = nox::gui::style::User;
        art.hiliteImage.clear();
        art.selectedImage.clear();
        art.text.clear();
        optionsDef.children.push_back(std::move(pad));
        optionsDef.children.push_back(std::move(art));
    }
    window_ = gui_.load(optionsDef, proc);
    if (gui::Window* w = window_->find(kController)) {
        w->text = NOX_TR("options.controller", "Controller");
    }
    if (gui::Window* art = window_->find(kControllerArt)) {
        // OptionsBG moved so Input Config's place on it lands here, clipped to the button and its
        // rim (band by band, the rounded corners leaving the art under them as it is).
        art->draw = [](gui::Window& self, gui::Painter& p) {
            const SDL_Point at = self.screenPos();
            const SDL_Point from = self.parent ? self.parent->screenPos() : SDL_Point{};
            static const std::string kOptionsBG = "OptionsBG";
            const std::string& image = self.parent ? self.parent->backgroundImage : kOptionsBG;
            SDL_Renderer* r = p.renderer();
            SDL_Rect was{};
            const bool clipped = SDL_RenderClipEnabled(r);
            SDL_GetRenderClipRect(r, &was);
            for (const RimBand& b : kRimBands) {
                const int x = at.x - kRimSide + b.left;
                const SDL_FRect clipF =
                    p.toOutput(x, at.y + b.top, self.rect.w + 2 * kRimSide - b.left - b.right, b.bottom - b.top);
                const int x0 = static_cast<int>(std::lround(clipF.x)), y0 = static_cast<int>(std::lround(clipF.y));
                const SDL_Rect clip{x0, y0, static_cast<int>(std::lround(clipF.x + clipF.w)) - x0,
                                    static_cast<int>(std::lround(clipF.y + clipF.h)) - y0};
                SDL_SetRenderClipRect(r, &clip);
                p.image(image, from.x, from.y + kControllerShift);
            }
            SDL_SetRenderClipRect(r, clipped ? &was : nullptr);
        };
    }
    // A drop-down's button and choices all in the small font, so one list never mixes faces.
    if (gui::Window* box = window_->find(kResBox)) {
        box->dropArrow = true;
        box->largeFont = false;
    }
    for (int i = 0; i < static_cast<int>(kResolutions.size()); ++i) {
        if (gui::Window* w = window_->find(kResItem + i)) {
            w->text = kResolutions[static_cast<std::size_t>(i)].name;
            w->largeFont = false;
            w->listChoice = true;
        }
    }
    // (noxcpp) The Language row: the languages each in its own name and script (all the faces
    // are in every font's chain), the label and note in the language in use.
    if (gui::Window* box = window_->find(kLangBox)) {
        box->dropArrow = true;
        box->largeFont = false;
    }
    for (int i = 0; i < static_cast<int>(languageCodes_.size()); ++i) {
        if (gui::Window* w = window_->find(kLangItem + i)) {
            w->text = std::string(nox::l10n::languageName(languageCodes_[static_cast<std::size_t>(i)]));
            w->largeFont = false;
            w->listChoice = true;
        }
    }
    for (const auto& [id, text] : {std::pair{kLangLabel, NOX_TRC("options.language", "Language")},
                                   std::pair{kLangNote, NOX_TRC("options.language_restart", "Takes effect on restart")}}) {
        if (gui::Window* w = window_->find(id)) {
            w->text = text;
            w->oneLine = true;
            w->largeFont = false;
        }
    }
    // The advanced options: the old renderer's switches for low-end hardware (surfaces, shading,
    // interlacing, front walls...) don't apply to noxsdl's and are left out; the ones it acts
    // on stay, with noxsdl's own switches after them, one a row 20 apart as the panel has them.
    auto advancedDef = nox::gui::loadWindowFile(windowDir_ / "advidopt.wnd");
    const auto templ = std::ranges::find(advancedDef.children, kAdvancedTemplate, &nox::gui::WindowDef::id);
    if (templ != advancedDef.children.end()) {
        const nox::gui::WindowDef base = *templ;
        // The checkboxes noxsdl doesn't act on dropped, the rest restacked a row each.
        std::erase_if(advancedDef.children, [](const nox::gui::WindowDef& d) {
            const auto a = std::ranges::find(kAdvanced, d.id, &Advanced::id);
            return a != kAdvanced.end() && !a->acts;
        });
        // Three pages under the tabs, each its rows 20 apart: the rarely changed switches on the
        // second (pageOf), the lighting and dynamic shadows' looks on the third, the rest on the first.
        paged_.clear();
        std::array<int, kTabs.size()> rows{};
        const auto place = [&](std::int32_t id, int page) {
            paged_.emplace_back(id, page);
            return kPageTop + 20 * rows[static_cast<std::size_t>(page)]++;
        };
        for (auto& d : advancedDef.children) {
            if (std::ranges::find(kAdvanced, d.id, &Advanced::id) != kAdvanced.end()) {
                d.y = place(d.id, pageOf(d.id));
            }
        }
        const int lightingRow = place(kLightLabel, pageOf(kLightLabel)); // (what the rest of its page goes by: first there)
        // noxsdl's switches: copies of the Render GUI checkbox, a row each below.
        const auto addSwitch = [&](std::int32_t id) {
            nox::gui::WindowDef d = base;
            d.id = id;
            d.y = place(id, pageOf(id));
            d.text.clear();
            advancedDef.children.push_back(std::move(d));
        };
        for (const Switch& s : kSwitches) {
            if (s.id != kBloom) { // (after the looks, below)
                addSwitch(s.id);
            }
        }
        // The tabs: copies of the Server Settings' Game tab (the game's tab art, narrower: drawNarrowTab),
        // along the panel's top.
        const auto servOpts = nox::gui::loadWindowFile(windowDir_ / "servopts.wnd");
        const nox::gui::WindowDef* rightTab = servOpts.find(kServOptsRightTab);
        if (const nox::gui::WindowDef* tab = servOpts.find(kServOptsGameTab)) {
            for (std::size_t i = 0; i < kTabs.size(); ++i) {
                nox::gui::WindowDef t = *tab;
                t.id = kTabs[i];
                t.x = static_cast<int>(i) * kTabStep;
                t.y = 0;
                t.width = kTabAcross;
                t.height = kTabHeight;
                t.status = st::Image | st::Enabled;
                t.group = kTabGroup; // (a group of their own: a click turns only the other off)
                t.font = base.font;  // (the panel's large font in the menus and in a game alike)
                t.enabledImage = rightTab ? rightTab->backgroundImage : t.backgroundImage; // (drawNarrowTab)
                t.text.clear();
                t.tooltip.clear();
                t.children.clear();
                advancedDef.children.push_back(std::move(t));
            }
        }
        // The template stripped of its pictures: the base of the label, slider and drop-down buttons below.
        nox::gui::WindowDef plain = base;
        plain.backgroundImage.clear();
        plain.enabledImage.clear();
        plain.disabledImage.clear();
        plain.hiliteImage.clear();
        plain.selectedImage.clear();
        plain.text.clear();
        plain.data = {};
        // A transparent static text, for the rows' labels.
        nox::gui::WindowDef label = plain;
        label.id = kSmoothLabel;
        label.type = nox::gui::WindowType::StaticText;
        label.typeName = "STATICTEXT";
        label.status = st::Enabled | st::NoFocus;
        label.style = nox::gui::style::StaticText;
        label.data = nox::gui::StaticTextData{};
        label.width = 64;
        const nox::gui::Color none{0, 0, 0, true};
        label.enabledColor = label.disabledColor = label.backgroundColor = label.hiliteColor = none;
        // A slider's row: a label with its value, and a slider across (the game's are all
        // upright volume sliders, too tall for a row).
        nox::gui::WindowDef slider = plain;
        slider.type = nox::gui::WindowType::HorzSlider;
        slider.typeName = "HORZSLIDER";
        slider.status = st::Enabled | st::NoFocus;
        slider.style = nox::gui::style::HorzSlider | nox::gui::style::MouseTrack;
        slider.height = 13;
        slider.enabledColor = kSliderTrack;
        slider.hiliteColor = {240, 180, 42};
        slider.backgroundColor = {16, 12, 8};
        slider.selectedColor = {240, 180, 42};
        slider.disabledColor = {24, 24, 24};
        const auto placeSlider = [&](std::int32_t labelId, std::int32_t sliderId, int least, int most) {
            constexpr int kLabelWidth = 90;
            const int page = pageOf(labelId);
            const int y = place(labelId, page);
            paged_.emplace_back(sliderId, page);
            nox::gui::WindowDef l = label;
            l.id = labelId;
            l.y = y;
            l.width = kLabelWidth;
            advancedDef.children.push_back(std::move(l));
            nox::gui::WindowDef s = slider;
            s.id = sliderId;
            s.data = nox::gui::SliderData{least, most};
            s.x = base.x + kLabelWidth + 2;
            s.y = y + 1;
            s.width = 180 - kLabelWidth - 2;
            advancedDef.children.push_back(std::move(s));
        };
        placeSlider(kMouseLabel, kMouseSlider, kMouseSpeedMin, kMouseSpeedMax);
        // The Lighting page: under Lighting and Auto Ambient, what that's instead of, then the extra looks.
        placeSlider(kAmbientLabel, kAmbientSlider, kAmbientMin, kAmbientMax);
        placeSlider(kShadowLabel, kShadowSlider, 0, 100);
        for (const LookSwitch& l : kLooks) {
            addSwitch(l.id);
        }
        addSwitch(kBloom);
        placeSlider(kFovLabel, kFovSlider, kFovMin, kFovMax);
        // Lighting, Art, Smoothing and Display: the game has no combo box, so a label, a button showing the
        // choice and the choices as buttons under it while it's open, in the panel's colours.
        // (The choices go first in the panel: its first child is on top, drawn last, so an open
        // list covers the rows below it; the mouse finds the last first, so showDrop turns the
        // other drop-downs' buttons off under it.)
        std::vector<nox::gui::WindowDef> lists;
        for (const DropDown& d : drops()) {
            const int y = d.label == kLightLabel ? lightingRow : place(d.label, pageOf(d.label));
            paged_.emplace_back(d.box, pageOf(d.box)); // (its choices: shown only while it's open, showDrop)
            // (Display's and Art's labels are short and their choices long: their buttons start further
            // left; Weather Effects' the other way round.)
            const int labelWidth = d.box == kDisplayBox ? 46 : d.box == kArtBox ? 34 : d.box == kWeatherBox || d.box == kAnimBox ? 108 : 64;
            nox::gui::WindowDef dropLabel = label;
            dropLabel.id = d.label;
            dropLabel.y = y;
            dropLabel.width = labelWidth;
            advancedDef.children.push_back(dropLabel);
            nox::gui::WindowDef box = plain;
            box.id = d.box;
            box.type = nox::gui::WindowType::PushButton;
            box.typeName = "PUSHBUTTON";
            box.status = st::Enabled | st::NoFocus;
            box.style = nox::gui::style::PushButton | nox::gui::style::MouseTrack;
            box.x = base.x + labelWidth + 2;
            box.y = y - 1;
            box.width = 180 - labelWidth - 2;
            box.height = 17;
            box.enabledColor = {150, 110, 40};
            box.hiliteColor = {240, 180, 42};
            box.backgroundColor = {16, 12, 8};
            box.selectedColor = {70, 52, 20};
            box.disabledColor = {24, 24, 24};
            advancedDef.children.push_back(box);
            for (int i = 0; i < static_cast<int>(d.names.size()); ++i) {
                nox::gui::WindowDef item = box;
                item.id = d.item + i;
                item.y = box.y + 17 * (i + 1);
                item.status |= st::Hidden;
                lists.push_back(item);
            }
        }
        advancedDef.children.insert(advancedDef.children.begin(), std::make_move_iterator(lists.begin()),
                                    std::make_move_iterator(lists.end()));
        // (noxcpp) Interface Size and Text Size: the last rows of the More page (under Weather
        // Effects, whose list opens over them: showDrop).
        placeSlider(kInterfaceLabel, kInterfaceSlider, a11y::kInterfaceMin, a11y::kInterfaceMax);
        placeSlider(kTextLabel, kTextSlider, a11y::kTextMin, a11y::kTextMax);
    }
    advanced_ = gui_.load(advancedDef, proc);
    for (const Switch& s : kSwitches) {
        if (gui::Window* w = advanced_->find(s.id)) {
            w->text = nox::l10n::tr(s.label); // (not string-table ids)
        }
    }
    for (const LookSwitch& l : kLooks) {
        if (gui::Window* w = advanced_->find(l.id)) {
            w->text = nox::l10n::tr(l.label);
        }
    }
    for (const auto& [id, label] : {std::pair{kLightLabel, NOX_TRC("options.label.lighting", "Lighting")},
                                    std::pair{kArtLabel, NOX_TRC("options.label.art", "Art")},
                                    std::pair{kSmoothLabel, NOX_TRC("options.label.smoothing", "Smoothing")},
                                    std::pair{kDisplayLabel, NOX_TRC("options.label.display", "Display")},
                                    std::pair{kAnimLabel, NOX_TRC("options.label.animations", "Smooth Animations")},
                                    std::pair{kWeatherLabel, NOX_TRC("options.label.weather", "Weather Effects")}}) {
        if (gui::Window* w = advanced_->find(id)) {
            w->text = label;
        }
    }
    // ((noxcpp) The labels beside a list or slider, on both pages, one line each in the small font
    // alike, whatever their lengths: none falls to the small font by its length while the one
    // beside it stays large.)
    for (const std::int32_t id :
         {kLightLabel, kAmbientLabel, kShadowLabel, kArtLabel, kSmoothLabel, kDisplayLabel, kAnimLabel, kWeatherLabel, kMouseLabel, kFovLabel, kInterfaceLabel, kTextLabel}) {
        if (gui::Window* w = advanced_->find(id)) {
            w->oneLine = true;
            w->largeFont = false;
        }
    }
    for (const DropDown& d : drops()) {
        if (gui::Window* box = advanced_->find(d.box)) {
            box->dropArrow = true; // (the game's list-box arrow on the button: it opens a list)
            box->largeFont = false; // (the small font, as its choices: one face for the whole list)
        }
        for (int i = 0; i < choices(d); ++i) {
            if (gui::Window* w = advanced_->find(d.item + i)) {
                w->text = nox::l10n::tr(choiceName(d, i));
                w->largeFont = false;
            }
        }
    }
    for (const auto& [id, label] : {std::pair{kTabGeneral, NOX_TRC("options.tab.general", "General")},
                                    std::pair{kTabMore, NOX_TRC("options.tab.more", "More")},
                                    std::pair{kTabLighting, NOX_TRC("options.tab.lighting", "Lighting")}}) {
        if (gui::Window* w = advanced_->find(id)) {
            w->text = label;
            w->draw = drawNarrowTab;
        }
    }
    advanced_->status |= nox::gui::status::Above; // (a child of the Options window in the game, over it)
    if (gui::Window* close = advanced_->find(kAdvancedClose)) {
        close->show(false); // (the Options window's own close button closes both)
    }

    // The resolution in use, and the game window's size (game_initOptionsInGame).
    int width = 1024, height = 576;
    // VideoMode reads "width height depth".
    if (const auto mode = config_.setting("VideoMode")) {
        char* end = nullptr;
        const long w = std::strtol(mode->c_str(), &end, 10);
        const long h = std::strtol(end, nullptr, 10);
        if (w > 0 && h > 0) {
            width = static_cast<int>(w);
            height = static_cast<int>(h);
        }
    }
    // (game_initOptionsInGame leaves only the resolution in use on in a game; ours can be changed in a
    // game too, a deliberate deviation.)
    const auto inUse = std::ranges::find_if(kResolutions, [&](const Resolution& r) { return r.width == width && r.height == height; });
    showResolutions(inUse != kResolutions.end() ? static_cast<int>(inUse - kResolutions.begin()) : -1, false);
    setLanguageText();
    showLanguages(false);
    const int size = number(config_.setting("VideoSize"), 100);
    for (const auto& [id, percent] : kWindowSizes) {
        gui::setChecked(window_->find(id), percent == size);
    }
    for (const std::int32_t id : {kDepth8, kDepth16}) {
        if (gui::Window* w = window_->find(id)) {
            w->labelLeft = 40; // (the row image's two-slot switch reaches 36 in; the stock x + 28 sat on it)
        }
    }
    gui::setChecked(window_->find(kDepth16), true);
    gui::setEnabled(window_->find(kDepth8), false); // (always 16-bit or better here)
    gui::setEnabled(window_->find(kDepth16), !inGame);

    // The volume sliders (0-16384, as game_initOptionsInGame sets them) with their lit thumbs.
    const std::array<std::pair<std::int32_t, std::string_view>, 3> sliders{
        {{kFxVolume, "FXVolume"}, {kDialogVolume, "DialogVolume"}, {kMusicVolume, "MusicVolume"}}};
    for (const auto& [id, name] : sliders) {
        if (gui::Window* s = window_->find(id)) {
            if (auto* data = std::get_if<nox::gui::SliderData>(&s->data)) {
                data->min = 0;
                data->max = 0x4000;
            }
            s->status |= st::Image;
            s->enabledImage = "OptionsVolumeSlider";
            s->hiliteImage = "OptionsVolumeSliderLit";
            s->nav = gui::Window::Nav::On; // ((noxcpp) upright, yet no list's scroll bar: the pad steps it)
            s->sliderValue = std::clamp(number(config_.setting(name), 0x4000), 0, 0x4000);
        }
    }
    gui::setChecked(window_->find(kFxOn), sound_[0]);
    gui::setChecked(window_->find(kDialogOn), sound_[1]);
    gui::setChecked(window_->find(kMusicOn), sound_[2]);

    for (const auto& a : kAdvanced) {
        gui::Window* w = advanced_->find(a.id);
        if (!w) {
            continue;
        }
        gui::setChecked(w, !a.setting.empty() && number(config_.setting(a.setting), 1) != 0);
    }

    if (const gui::Window* w = advanced_->find(kFrameRate)) {
        extraText_ = w->textColor; // (the switches' label colour, as the template has it)
    }
    for (const Switch& s : kSwitches) {
        gui::setChecked(advanced_->find(s.id), extras_.*s.field);
    }
    for (const LookSwitch& l : kLooks) {
        gui::setChecked(advanced_->find(l.id), std::ranges::any_of(l.looks, [this](auto look) { return extras_.looks.*look; }));
    }
    for (const DropDown& d : drops()) {
        setDropText(d);
    }
    if (gui::Window* s = advanced_->find(kMouseSlider)) {
        s->sliderValue = std::clamp(extras_.sliderSpeed(), kMouseSpeedMin, kMouseSpeedMax);
    }
    setMouseText();
    if (gui::Window* sl = advanced_->find(kAmbientSlider)) {
        sl->sliderValue = extras_.ambientLight;
    }
    if (gui::Window* sl = advanced_->find(kShadowSlider)) {
        sl->sliderValue = extras_.shadowDarkness;
    }
    if (gui::Window* sl = advanced_->find(kFovSlider)) {
        sl->sliderValue = extras_.fieldOfView;
    }
    setFovText();
    setLightTexts();
    setLooksUsable();
    if (gui::Window* sl = advanced_->find(kInterfaceSlider)) {
        sl->sliderValue = a11y::interfacePercent(extras_.interfaceSize);
    }
    if (gui::Window* sl = advanced_->find(kTextSlider)) {
        sl->sliderValue = a11y::textPercent(extras_.textSize);
    }
    setSizeTexts();
    setExtraEnabled(kUpdateCheck, extras_.updateLocation); // (noxcpp) greyed without updateloc.txt
    for (const auto id : {kBloom, kSmoothEffects, kHdSpellFx}) {
        if (!extras_.gpu) {
            setExtraEnabled(id, false); // they need the GPU renderer's shaders (off with --no-gpu)
        }
    }
    for (const DropDown& d : drops()) {
        if (dropGreyed(d)) {
            setExtraEnabled(d.box, false);
        }
    }

    showPage(0); // (it opens on General)
    // (noxcpp) The game controller's LB / RB: the panel's tabs.
    gui_.setNavTabs([this](int step) {
        std::array<gui::Window*, kTabs.size()> tabs{};
        std::ranges::transform(kTabs, tabs.begin(), [this](std::int32_t id) { return advanced_ ? advanced_->find(id) : nullptr; });
        return gui_.stepTabs(tabs, step);
    });

    // Centred across, at the top (game_initOptionsInGame), the advanced panel in its place in it.
    window_->rect.x = 0;
    window_->rect.y = 0;
    advancedHome_ = {advanced_->rect.x, advanced_->rect.y};
    slide_ = nullptr;
    if (!inGame) {
        // game_showOptions: in from 480 above (20 a frame), out at 40, as the menus' screens.
        slide_ = gui_.slideIn(window_, {0, -480}, {0, 20}, {0, -40});
        followSlide();
    }
}

void OptionsWindow::followSlide()
{
    if (window_ && advanced_) {
        advanced_->rect.x = advancedHome_.x + window_->rect.x;
        advanced_->rect.y = advancedHome_.y + window_->rect.y;
    }
}

void OptionsWindow::showPage(int page)
{
    if (!advanced_) {
        return;
    }
    for (const DropDown& d : drops()) {
        showDrop(d, false);
    }
    for (const auto& [id, on] : paged_) {
        if (gui::Window* w = advanced_->find(id)) {
            w->show(on == page);
        }
    }
    const std::int32_t lit = kTabs[static_cast<std::size_t>(std::clamp(page, 0, static_cast<int>(kTabs.size()) - 1))];
    for (const std::int32_t id : kTabs) {
        gui::setChecked(advanced_->find(id), id == lit);
    }
    // The lit tab over the others where they overlap: the earlier child is drawn last.
    auto& kids = advanced_->children;
    const auto first = std::ranges::find_if(kids, [](const auto& c) { return std::ranges::find(kTabs, c->id) != kTabs.end(); });
    const auto shown = std::ranges::find_if(kids, [lit](const auto& c) { return c->id == lit; });
    if (first != kids.end() && shown != kids.end()) {
        std::iter_swap(first, shown);
    }
}

void OptionsWindow::close()
{
    closeThen(After::Dismissed);
}

void OptionsWindow::closeThen(After after)
{
    const auto how = life_.close(slide_ != nullptr, after);
    if (how == optionstrip::WindowLife::Close::Nothing) {
        return;
    }
    const bool atOnce = how == optionstrip::WindowLife::Close::AtOnce;
    if (atOnce) {
        // In a game: gone at once, the in-game menu coming back with a click.
        takeDown();
        gui_.resources().sound(inGame_ ? 0x399 : 0x39B);
    }
    // nox.cfg saved: from the menus as it starts out (ShellSlideOut heard), in a game once it's gone.
    if (callbacks_.onClose) {
        callbacks_.onClose(config_);
    }
    if (atOnce) {
        goOn(after);
        return;
    }
    // From the menus: gone once out.
    gui_.slideOut(slide_, [this, after] {
        deferred_.push_back([this, after] {
            takeDown();
            goOn(after);
        });
    });
}

void OptionsWindow::takeDown()
{
    life_.gone();
    slide_ = nullptr;
    gui_.destroyAll();
    window_ = nullptr;
    advanced_ = nullptr;
}

void OptionsWindow::goOn(After after)
{
    if (after == After::InputConfig) {
        if (callbacks_.onInputConfig) {
            callbacks_.onInputConfig();
        }
    } else if (after == After::Controller) {
        if (callbacks_.onController) {
            callbacks_.onController();
        }
    } else if (callbacks_.onDismissed) {
        callbacks_.onDismissed();
    }
}

void OptionsWindow::setting(std::string_view name, std::string value)
{
    config_.set(name, std::move(value));
    if (callbacks_.onChange) {
        callbacks_.onChange(config_);
    }
}

bool OptionsWindow::onMessage(int message, gui::Window& from)
{
    // windowOptionsProc.
    if (message == gui::SliderChanged && from.id == kMouseSlider) {
        // In steps of 5% (x1 easy to find again), applied as it moves. With the 3D view on, its
        // mouse look's speed (kept apart from the cursor's).
        const int speed = std::clamp((from.sliderValue + 2) / 5 * 5, kMouseSpeedMin, kMouseSpeedMax);
        from.sliderValue = speed;
        if (speed != extras_.sliderSpeed()) {
            extras_.sliderSpeed() = speed;
            setMouseText();
            if (callbacks_.onExtras) {
                callbacks_.onExtras(extras_);
            }
        }
        return true;
    }
    // Ambient Light and Shadows, in their steps, applied as they move.
    if (message == gui::SliderChanged && (from.id == kAmbientSlider || from.id == kShadowSlider)) {
        const bool ambient = from.id == kAmbientSlider;
        const int percent = ambient ? a11y::stepped(from.sliderValue, kAmbientMin, kAmbientMax, kAmbientStep)
                                    : a11y::stepped(from.sliderValue, 0, 100, kShadowStep);
        from.sliderValue = percent;
        int& to = ambient ? extras_.ambientLight : extras_.shadowDarkness;
        if (percent != to) {
            to = percent;
            setLightTexts();
            if (callbacks_.onExtras) {
                callbacks_.onExtras(extras_);
            }
        }
        return true;
    }
    if (message == gui::SliderChanged && from.id == kFovSlider) {
        const int degrees = a11y::stepped(from.sliderValue, kFovMin, kFovMax, kFovStep);
        from.sliderValue = degrees;
        if (degrees != extras_.fieldOfView) {
            extras_.fieldOfView = degrees;
            setFovText();
            if (callbacks_.onExtras) {
                callbacks_.onExtras(extras_);
            }
        }
        return true;
    }
    // (noxcpp) Interface Size and Text Size, in their steps, applied as they move.
    if (message == gui::SliderChanged && (from.id == kInterfaceSlider || from.id == kTextSlider)) {
        const bool ui = from.id == kInterfaceSlider;
        const int percent = ui ? a11y::interfacePercent(from.sliderValue) : a11y::textPercent(from.sliderValue);
        from.sliderValue = percent;
        int& to = ui ? extras_.interfaceSize : extras_.textSize;
        if (percent != to) {
            to = percent;
            setSizeTexts();
            if (callbacks_.onExtras) {
                callbacks_.onExtras(extras_);
            }
        }
        return true;
    }
    // The three volume sliders, written to the config as they move.
    if (message == gui::SliderChanged) {
        const std::string value = std::to_string(from.sliderValue);
        int part = -1;
        if (from.id == kFxVolume) {
            setting("FXVolume", value);
            part = 0;
        } else if (from.id == kDialogVolume) {
            setting("DialogVolume", value);
            part = 1;
        } else if (from.id == kMusicVolume) {
            setting("MusicVolume", value);
            part = 2;
        }
        if (part >= 0) {
            // windowOptionsProc: down to nothing switches the part off, up from it switches it back on.
            const bool on = from.sliderValue != 0;
            if (on != sound_[static_cast<std::size_t>(part)]) {
                sound_[static_cast<std::size_t>(part)] = on;
                gui::setChecked(window_->find(kFxOn + part), on);
                if (callbacks_.onSound) {
                    callbacks_.onSound(sound_);
                }
            }
            if (part == 0 && on) {
                gui_.resources().sound(0x300); // LeverToggle: the new level
            }
        }
        return true;
    }
    // The advanced panel's procedure (client_advVideoOptsProc) points with ShellSelect and clicks with
    // ButtonPress; the main menu's Options point with ShellSelect too, the in-game
    // one (windowOptionsProc) doesn't; both click with ShellClick.
    bool inAdvanced = false;
    // Whether the control is in the advanced panel (it or any of its parents).
    for (const gui::Window* w = &from; w; w = w->parent) {
        inAdvanced = inAdvanced || w == advanced_;
    }
    if (message == gui::Hover) {
        if (inAdvanced || !inGame_) {
            gui_.resources().sound(0x398);
        }
        return false;
    }
    if (message != gui::Clicked) {
        return false;
    }
    gui_.resources().sound(inAdvanced ? 0x2FE : 0x399);
    if (const auto tab = std::ranges::find(kTabs, from.id); tab != kTabs.end()) {
        showPage(static_cast<int>(tab - kTabs.begin()));
        return true;
    }
    // The drop-downs: a button opens and shuts its list (shutting the other), a choice takes and
    // shuts it, a click anywhere else shuts them.
    for (const DropDown& d : drops()) {
        if (from.id == d.box) {
            const gui::Window* first = advanced_->find(d.item);
            const bool opening = first && (first->status & st::Hidden);
            for (const DropDown& other : drops()) {
                showDrop(other, false);
            }
            showDrop(d, opening);
            // ((noxcpp) the pad goes to the choice in use, and back to the button once it's shut)
            gui_.padFocus(opening ? advanced_->find(d.item + std::max(extras_.*d.value, 0)) : &from);
            return true;
        }
        if (from.id >= d.item && from.id < d.item + choices(d)) {
            if (d.box == kArtBox) {
                extras_.pickArt(from.id - d.item);
            } else {
                extras_.*d.value = from.id - d.item;
            }
            showDrop(d, false);
            gui_.padFocus(advanced_->find(d.box));
            setDropText(d);
            if (d.box == kArtBox) {
                setFovText(); // (first and third person's: the slider, and which speed the mouse's sets)
                setMouseText();
            }
            setLightTexts(); // (Lighting's: there with dynamic shadows alone)
            setLooksUsable();
            if (callbacks_.onExtras) {
                callbacks_.onExtras(extras_);
            }
            return true;
        }
    }
    for (const DropDown& d : drops()) {
        showDrop(d, false);
    }
    // The resolution drop-down: its button opens and shuts the list, a choice is written to the
    // config at once, a click anywhere else shuts it.
    if (from.id == kResBox) {
        const gui::Window* first = window_->find(kResItem);
        const bool opening = first && (first->status & st::Hidden);
        showResolutions(resolution_, opening);
        gui_.padFocus(opening ? window_->find(kResItem + std::max(resolution_, 0)) : &from);
        return true;
    }
    if (from.id >= kResItem && from.id < kResItem + static_cast<std::int32_t>(kResolutions.size())) {
        const Resolution& r = kResolutions[static_cast<std::size_t>(from.id - kResItem)];
        showResolutions(from.id - kResItem, false);
        gui_.padFocus(window_->find(kResBox));
        setting("VideoMode", std::to_string(r.width) + " " + std::to_string(r.height) + " 16");
        return true;
    }
    showResolutions(resolution_, false);
    // (noxcpp) The Language drop-down likewise; a choice is noxcore.cfg's Language (onExtras),
    // taken at the next start.
    if (from.id == kLangBox) {
        const gui::Window* first = window_->find(kLangItem);
        const bool opening = first && (first->status & st::Hidden);
        showLanguages(opening);
        gui_.padFocus(opening ? window_->find(kLangItem + std::max(languageShown_, 0)) : &from);
        return true;
    }
    if (from.id >= kLangItem && from.id < kLangItem + static_cast<std::int32_t>(languageCodes_.size())) {
        extras_.language = languageCodes_[static_cast<std::size_t>(from.id - kLangItem)];
        showLanguages(false);
        gui_.padFocus(window_->find(kLangBox));
        setLanguageText();
        if (callbacks_.onExtras) {
            callbacks_.onExtras(extras_);
        }
        return true;
    }
    showLanguages(false);
    // The sound switches (FX, dialog, music: ids in that order, like sound_).
    if (from.id == kFxOn || from.id == kDialogOn || from.id == kMusicOn) {
        sound_[static_cast<std::size_t>(from.id - kFxOn)] = (from.state & gui::kPressed) != 0;
        if (callbacks_.onSound) {
            callbacks_.onSound(sound_);
        }
        return true;
    }
    // A window size or a resolution: written to the config at once.
    for (const auto& [id, percent] : kWindowSizes) {
        if (from.id == id) {
            setting("VideoSize", std::to_string(percent));
            return true;
        }
    }
    // The stock switches that are kept write their config setting as 1 or 0.
    for (const auto& a : kAdvanced) {
        if (from.id == a.id && !a.setting.empty()) {
            setting(a.setting, (from.state & gui::kPressed) ? "1" : "0");
            return true;
        }
    }
    if (const auto s = std::ranges::find(kSwitches, from.id, &Switch::id); s != kSwitches.end()) {
        extras_.*s->field = (from.state & gui::kPressed) != 0;
        setLightTexts(); // (greyed with Auto Ambient)
        if (callbacks_.onExtras) {
            callbacks_.onExtras(extras_);
        }
        return true;
    }
    if (const auto l = std::ranges::find(kLooks, from.id, &LookSwitch::id); l != kLooks.end()) {
        for (const auto look : l->looks) {
            extras_.looks.*look = (from.state & gui::kPressed) != 0;
        }
        if (callbacks_.onExtras) {
            callbacks_.onExtras(extras_);
        }
        return true;
    }
    if (from.id == kClose) {
        deferred_.push_back([this] { close(); });
        return true;
    }
    if (from.id == kInputConfig) {
        // (From the menus: once Options has slid out.)
        deferred_.push_back([this] { closeThen(After::InputConfig); });
        return true;
    }
    if (from.id == kController) {
        deferred_.push_back([this] { closeThen(After::Controller); });
        return true;
    }
    return false;
}

void OptionsWindow::update(std::uint64_t nowMs)
{
    gui_.update(nowMs);
    followSlide();
    gui::runQueued(deferred_);
}

void OptionsWindow::draw(SDL_Renderer* renderer, int width, int height)
{
    if (life_.isOpen()) {
        gui_.draw(renderer, width, height);
    }
}

bool OptionsWindow::handleEvent(const SDL_Event& event, int width, int height)
{
    if (!life_.isOpen()) {
        return false;
    }
    if (life_.closing()) {
        return true; // (sliding out: nothing more to press)
    }
    if (gui::padEscape(event) && !event.key.repeat) {
        // (noxcpp) The game controller's Back with a drop-down open: it shut, the pad on its button.
        if (const gui::Window* first = window_ ? window_->find(kResItem) : nullptr; first && !first->hidden()) {
            showResolutions(resolution_, false);
            gui_.padFocus(window_->find(kResBox));
            return true;
        }
        if (const gui::Window* first = window_ ? window_->find(kLangItem) : nullptr; first && !first->hidden()) {
            showLanguages(false);
            gui_.padFocus(window_->find(kLangBox));
            return true;
        }
        for (const DropDown& d : drops()) {
            if (const gui::Window* first = advanced_ ? advanced_->find(d.item) : nullptr; first && !first->hidden()) {
                showDrop(d, false);
                gui_.padFocus(advanced_->find(d.box));
                return true;
            }
        }
    }
    if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE && !event.key.repeat) {
        close();
        return true;
    }
    gui_.handleEvent(event, width, height);
    return true;
}

} // namespace noxsdl

// (noxcpp) The 3D view's own keys in first person: walking, the spell bar's five slots and the spell
// sets. They come before the game's bindings in first and third person, with the inventory or another window
// up too, and those keep their keys everywhere else, so one key may do one thing here and another there. The one that turns the
// view on and off is the other way: it has one key everywhere, which nothing else may have. No SDL here.
//
//   where kept   noxcore.cfg ("View3DForwardKey = W", "View3DForwardKey2 = UP_ARROW"; None: no
//                key), a line only for a key that isn't the default.
//   where set    Options' Input Config: a "3D View" section, two keys each (mod_hotkeys.hpp's Row).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace noxsdl::view3dkeys {

/// The walks first: read while held; the rest act on the press.
enum class Control : std::uint8_t { Forward, Back, Left, Right, Slot1, Slot2, Slot3, Slot4, Slot5, PreviousSet, NextSet, Toggle };
inline constexpr std::size_t kCount = 12;
inline constexpr std::size_t kWalks = 4;
inline constexpr std::size_t kSlots = 5;
inline constexpr std::size_t kFirstSlot = static_cast<std::size_t>(Control::Slot1);

/// A control's keys: game codes (InputBindings::keyCode's and mouseCode's).
using Cells = std::array<std::optional<std::uint32_t>, 2>;
using Keys = std::array<Cells, kCount>;

/// W A S D and the arrows, 1-5, E and R; the toggle has none.
const Keys& defaults();

/// The game's control a press runs ("InvokeSlot1", "NextSpellSet"); empty for a walk and the toggle.
std::string_view gameControl(std::size_t control);

/// A key's place: its control and cell.
struct Place {
    std::size_t control = 0;
    std::size_t cell = 0;
};
/// The place `code` is a key of in first person; none: not one of these (nor the toggle's).
std::optional<Place> find(const Keys& keys, std::uint32_t code);

/// noxcore.cfg's setting for a place ("View3DForwardKey2"), and back.
std::string settingName(Place place);
std::optional<Place> placeOfSetting(std::string_view setting);

/// A noxcore.cfg line read into `keys`: false when `name` isn't one of these settings. A value that
/// names no key leaves that one as it was.
bool readSetting(std::string_view name, std::string_view value, Keys& keys);
/// noxcore.cfg's lines for the keys that aren't the default (what readSetting reads back).
std::string settingLines(const Keys& keys);

} // namespace noxsdl::view3dkeys

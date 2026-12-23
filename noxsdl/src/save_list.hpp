// (noxcpp) The saved games as the save screens list them (the main menu's Load Game, the in-game
// Save/Load menu, the copies to restore): the game's three lists side by side, a short line for each
// save that always stays on one row.
#pragma once

#include "gui.hpp"

#include "noxcore/client/solo_saves.hpp"

#include <string>
#include <vector>

namespace noxsdl::savelist {

/// The screen's three lists: the whole width (it holds the clicks), the dates, the names.
struct Lists {
    gui::Window* whole = nullptr;
    gui::Window* dates = nullptr;
    gui::Window* names = nullptr;
    explicit operator bool() const { return whole && dates && names; }
};

/// `text` cut with "..." to one row of `list`. A line that wraps stands taller than its row in the
/// lists beside it, whose selection is then drawn on another save's row.
std::string fit(gui::Gui& gui, const std::string& text, const gui::Window& list);
/// "<name> the <class> - <rest>" on one row of `list`, `pattern` the language's "%s the %s": a long
/// name is cut before the class and the rest are.
std::string fitLine(gui::Gui& gui, const std::string& name, const std::string& pattern, const std::string& className,
                    const std::string& rest, const gui::Window& list);

/// The dates in the small font, in a column as narrow as they are; the names get the room.
void setColumns(const Lists& lists);
/// The lists filled with `slots`, the newest selected. `campaign`: a mod's campaign's title (the
/// screen's heading says it, the lines don't); empty for the game's own.
void fill(gui::Gui& gui, const Lists& lists, const std::vector<nox::client::solo_saves::Slot>& slots, const std::string& campaign);

} // namespace noxsdl::savelist

// (noxcpp) The game's message box (dlg.wnd) made to a size of its own, with big buttons: for the questions the game
// has no window for.
#pragma once

#include "gui.hpp"

#include <filesystem>

namespace noxsdl {

// dlg.wnd's
inline constexpr std::int32_t kDlgText = 4004, kDlgTitle = 4005, kDlgNo = 4006, kDlgYes = 4007;

struct ChoiceBox {
    nox::gui::WindowDef box;    ///< its title and text kept, where they go left to who asks; none of its small buttons
    nox::gui::WindowDef button; ///< one to copy, given its id and place: QuitMenu.wnd's large one (dlg.wnd's hold a short word)
};

/// Throws std::runtime_error with no dlg.wnd. (With no QuitMenu.wnd the buttons are plain.)
ChoiceBox loadChoiceBox(const std::filesystem::path& windowDir, int width, int height, int buttonWidth, int buttonHeight);

} // namespace noxsdl

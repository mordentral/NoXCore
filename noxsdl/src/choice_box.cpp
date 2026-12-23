// The message box with big buttons (choice_box.hpp).
#include "choice_box.hpp"

#include <exception>

namespace noxsdl {

namespace st = nox::gui::status;

ChoiceBox loadChoiceBox(const std::filesystem::path& windowDir, int width, int height, int buttonWidth, int buttonHeight)
{
    constexpr std::int32_t kQuitButton = 9001;
    ChoiceBox out{nox::gui::loadWindowFile(windowDir / "dlg.wnd"), {}};
    out.box.width = width;
    out.box.height = height;
    std::erase_if(out.box.children, [](const nox::gui::WindowDef& c) { return c.id != kDlgTitle && c.id != kDlgText; });

    nox::gui::WindowDef& b = out.button;
    b.type = nox::gui::WindowType::PushButton;
    b.typeName = "PUSHBUTTON";
    b.style = nox::gui::style::MouseTrack;
    try {
        const auto quit = nox::gui::loadWindowFile(windowDir / "QuitMenu.wnd");
        if (const auto* large = quit.find(kQuitButton)) {
            b = *large;
        }
    } catch (const std::exception& ex) {
        SDL_Log("a question's buttons: %s", ex.what());
    }
    b.width = buttonWidth;
    b.height = buttonHeight;
    b.status = (b.status | st::Enabled) & ~st::Hidden;
    b.text.clear();
    b.tooltip.clear();
    b.children.clear();
    return out;
}

} // namespace noxsdl

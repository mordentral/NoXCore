// (noxcpp) The warning about unpatched Nox files (patch_warning.hpp).
#include "patch_warning.hpp"

#include "app.hpp"
#include "menus.hpp"
#include "whats_new.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/strings/l10n.hpp"

#include <SDL3/SDL.h>

#include <system_error>
#include <utility>

namespace noxsdl {

void checkPatched(App& app)
{
    std::string& missing = app.patchWarning.missing;
    missing = app.gameData.beforePatch ? "gamedata.bin" : "";
    for (const char* name : {"GGOver.wnd", "SKey.wnd"}) {
        std::error_code ec;
        if (!std::filesystem::exists(nox::resolveNoCase(app.gameDir / "window" / name), ec)) {
            missing += std::string(missing.empty() ? "" : ", ") + "window/" + name;
        }
    }
    if (!missing.empty()) {
        SDL_Log("game files: older than the 1.2b patch (missing or incomplete: %s)", missing.c_str());
    }
}

void showPatchWarning(App& app, std::function<void()> then)
{
    if (!std::exchange(app.patchWarning.pending, false) || !app.menus) {
        then();
        return;
    }
    app.menus->wideDialog(NOX_TR("patch_warning.title", "Old Nox Files"),
                          NOX_TR("patch_warning.text",
                                 "Your Nox files are missing parts of the last official patch, 1.2b.\n\nMost of the game will work, but some "
                                 "things can be missing or wrong, and Quest needs the patch.\n\nInstall the official 1.2b patch, or use the "
                                 "GOG or Origin version."),
                          NOX_TR("patch_warning.hide", "Don't Show Again"),
                          [&app, then] {
                              app.patchWarning.hidden = true;
                              writeSettingLine(app, patchwarning::kSetting, "0");
                              then();
                          },
                          then);
}

} // namespace noxsdl

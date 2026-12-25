// (noxcpp) A warning over the main menu when the Nox files aren't the full 1.2b version: installs
// from the original CDs without the last official patch lack numbers and windows a game uses.
#pragma once

#include <functional>
#include <string>

namespace noxsdl {

struct App;

namespace patchwarning {

/// noxcore.cfg's line for Don't Show Again: 0 (written only then).
inline constexpr const char* kSetting = "PatchWarning";

struct State {
    std::string missing;  ///< what the install lacks, for the log (empty: it's patched)
    bool hidden = false;  ///< Don't Show Again
    bool pending = false; ///< the main menu's first showing brings it up
};

} // namespace patchwarning

/// Once the game's files are read: what they lack of the 1.2b patch's, noted and logged.
void checkPatched(App& app);
/// The main menu shown: the warning over it if it's pending (once a start), then `then`.
void showPatchWarning(App& app, std::function<void()> then);

} // namespace noxsdl

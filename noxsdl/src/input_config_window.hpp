// The game's input configuration window (InputCfg.wnd, GuiInput.c: setup its buttons
// the list the key capture), from Options' Input Config button.
//
//   list       every control but ToggleQuitMenu in the game's order: its title
//              (bindevent:<name>) and the first keys of its first two bindings (keybind:<key>),
//              in three columns that scroll together (the wheel).
//   a key      clicking a key cell opens the "press a key" box over it (980, modal): the next
//              key, mouse button or wheel step goes in the cell and is taken out of every other
//              cell; Escape leaves it as it was.
//   buttons    Reset: nox.cfg's bindings again; Defaults: default.cfg's; Back: the bindings
//              rebuilt from the cells, a key each (each control's second key, then its first),
//              with Esc = ToggleQuitMenu, written to nox.cfg; the radios:
//              the mouse button that picks items up (MousePickup).
// Rebuilt this way a control keeps at most two single-key bindings, as in the game.
// (noxcpp) In a game whose mod UI has hotkeys (UI API 7, mod_hotkeys.hpp), a section for the mod
// after the game's controls: its name, then each hotkey with its key (a cell like the others: a key
// put there leaves every other cell, and one put elsewhere leaves it) and its pad button (shown, not
// set here). Back gives the hotkeys whose key changed to onSaveModKeys (noxcore.cfg's, never nox.cfg).
// NoX Core's own controls are rows of that kind too: the replay keep key in a "NoX Core" section, and
// Select Spell Set 1-5 straight after the game's Select Spell Set (modkeys::Row::after).
// (noxcpp) WASD Movement (wasd_move.hpp) is the list's first row, On or Off (a click on it switches
// it), with a line under it saying what it does; Back gives a change to it or its keys to
// onSaveWasd (noxcore.cfg's). While it's on the rows show the keys as they work: Cast Spell 1-5 and
// the map's zoom their WASD keys (wasdmove::Keys), set here like any other and kept in noxcore.cfg
// (their own, nox.cfg's, stay as they were for when it's off); a key the overlay has shows in no
// other row. Another control's key is set as ever (nox.cfg's), and leaves every cell it was in, the
// WASD keys' too. W A S D can't be given to anything while it's on (the box says so and waits for
// another key). Off, the window is as it always was (the WASD keys kept as they are).
#pragma once

#include "gui.hpp"
#include "mod_hotkeys.hpp"
#include "wasd_move.hpp"

#include "noxcore/config/nox_config.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace noxsdl {

class InputConfigWindow {
public:
    struct Callbacks {
        /// Back: the bindings as the cells have them (written to nox.cfg by the caller).
        std::function<void(const nox::config::Config&)> onSave;
        /// The window went (after Back or Escape): Options comes back.
        std::function<void()> onClose;
        /// (noxcpp) Back: the mod hotkeys whose key changed, by setting name (none: no key); told
        /// before onSave, which follows it.
        std::function<void(const std::vector<std::pair<std::string, std::optional<std::uint32_t>>>&)> onSaveModKeys;
        /// (noxcpp) Back: WASD Movement switched on or off, or its keys changed; told before onSave.
        std::function<void(bool, const wasdmove::Keys&)> onSaveWasd;
    };

    InputConfigWindow(gui::Resources res, std::filesystem::path gameDir, Callbacks callbacks);

    bool isOpen() const { return open_; }
    /// Opens it on `config`'s bindings, and (noxcpp) the running mod's hotkeys `modRows` and WASD
    /// Movement (`wasd`: on) and its keys.
    void open(const nox::config::Config& config, std::vector<modkeys::Row> modRows = {}, bool wasd = false,
              const wasdmove::Keys& wasdKeys = wasdmove::defaultKeys());
    /// Shuts it; with `save`, the bindings go to onSave first.
    void close(bool save);

    void update(std::uint64_t nowMs);
    void draw(SDL_Renderer* renderer, int width, int height);
    /// Mouse and keys while it's open.
    void handleEvent(const SDL_Event& event, int width, int height);

private:
    struct Row {
        std::string control;
        wasdmove::KeyPair keys; ///< its own (nox.cfg's; a hotkey's: the first)
        // (noxcpp) A mod's hotkey's row (`mod` its index in modRows_), or its section's heading.
        int mod = -1;
        bool heading = false;
        /// (noxcpp) WASD Movement's row (its switch) or the line under it.
        enum class Wasd : std::uint8_t { None, Switch, Note } wasd = Wasd::None;
    };
    /// Whether a row's cell takes a key (not a heading's, nor a hotkey's second: its pad button).
    bool cellTakes(const Row& r, int column) const
    {
        return !r.heading && r.wasd == Row::Wasd::None && (r.mod < 0 || column == 0);
    }
    /// (noxcpp) A game control's row's place in WASD Movement's keys (Cast Spell 1-5, the zoom).
    static std::optional<std::size_t> laid(const Row& r);
    /// (noxcpp) The key a game control's cell shows (wasdmove::shownKey).
    std::optional<std::uint32_t> shownKey(const Row& r, int column) const;

    bool onMessage(int message, gui::Window& from);
    /// The rows from a configuration's bindings.
    void fill(const nox::config::Config& config);
    /// The lists' lines from the rows.
    void showRows();
    /// The cell being set takes `code`, which leaves any other cell.
    void assign(std::uint32_t code);
    void cancelCapture();
    void scroll(int by);
    std::string keyTitle(std::optional<std::uint32_t> code) const;
    /// Reads saved nox.cfg bindings or the game folder's factory default.cfg bindings.
    std::optional<nox::config::Config> readFile(const char* name) const;

    gui::Gui gui_;
    std::filesystem::path gameDir_;
    Callbacks callbacks_;
    bool open_ = false;
    nox::config::Config config_;
    std::vector<Row> rows_;
    std::vector<modkeys::Row> modRows_; ///< (noxcpp: as they were when it opened)
    bool wasd_ = false;       ///< (noxcpp) WASD Movement as the window has it
    bool wasdAtOpen_ = false; ///< (and as it was when it opened)
    wasdmove::Keys wasdKeys_{};       ///< (noxcpp) its keys as the window has them
    wasdmove::Keys wasdKeysAtOpen_{}; ///< (and as they were when it opened)
    gui::Window* window_ = nullptr;
    gui::Window* popup_ = nullptr;
    /// The cell waiting for a key: its column (0 first key, 1 second) and row.
    std::optional<std::pair<int, int>> capture_;
    std::vector<std::function<void()>> deferred_;
};

} // namespace noxsdl

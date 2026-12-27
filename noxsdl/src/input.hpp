// Keys and mouse buttons to the game's controls, through nox.cfg's bindings (noxcore
// config/nox_config.hpp): the keyboard's SDL scan codes become the DirectInput codes the file
// names keys by, the mouse buttons and wheel their 0x1000n codes.
//
// A binding fires its controls when its last key goes down with the others already held (a
// combination "LEFT_CTRL + A" fires on A with Ctrl held). Some controls are read while held
// instead: moving (MoveForward), Action, the map's zoom and InvertSpellTarget; held() says whether
// any of their bindings is fully down.
//
// The game's own input layer fires a binding every frame its keys are down, except a held mouse
// button's whose first control is Action (its press frame only); then it drops the one-shot
// controls (Action, Jump, the spells and the rest) the frame before also had. So moving, the map's
// zoom and InvertSpellTarget act every frame while held, and Action once a press, for a key, a
// mouse button or a pad button alike (HeadlessClient::holdAction), whatever the weapon.
//
// (noxcpp) A game controller's buttons are bound beside nox.cfg's keys (setPadBindings: pad codes,
// pad/pad_bindings.hpp), matched and held the same way, and never written to nox.cfg.
#pragma once

#include "noxcore/config/nox_config.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace noxsdl {

class InputBindings {
public:
    explicit InputBindings(nox::config::Config config) : config_(std::move(config)) { configChanged(); }

    const nox::config::Config& config() const { return config_; }
    void setConfig(nox::config::Config config)
    {
        config_ = std::move(config);
        down_.clear();
        ++releases_;
        configChanged();
    }
    /// (noxcpp) The game controller's bindings (each one pad code, pad::padCode, firing its
    /// controls), beside the config's: kept through setConfig, never in config().
    void setPadBindings(std::vector<nox::config::Binding> bindings)
    {
        padBindings_ = std::move(bindings);
        configChanged();
    }
    const std::vector<nox::config::Binding>& padBindings() const { return padBindings_; }
    /// Changes one setting (not the bindings), keeping what's held.
    void setSetting(std::string_view name, std::string value)
    {
        config_.set(name, std::move(value));
        configChanged();
    }
    /// TranslucentConsole: on unless the setting is there and reads 0 (the console's draw, each frame).
    bool translucentConsole() const { return translucentConsole_; }

    /// The game's code for a keyboard key, or nullopt for keys it has no name for.
    static std::optional<std::uint32_t> keyCode(SDL_Scancode scancode);
    /// The game's code for a mouse button, or nullopt.
    static std::optional<std::uint32_t> mouseCode(Uint8 button);

    /// A key or button went down: the controls whose bindings it completes, in file order.
    std::vector<std::string> press(std::uint32_t code);
    void release(std::uint32_t code);
    /// Forgets what's held (a menu took the keyboard; the window lost focus).
    void releaseAll()
    {
        down_.clear();
        ++releases_;
    }
    /// How many times everything held was forgotten (releaseAll, setConfig): the pad layer lets go
    /// of what it holds when this moves on.
    std::uint32_t releases() const { return releases_; }
    bool isDown(std::uint32_t code) const { return down_.contains(code); }

    /// Whether any binding of `control` is fully held.
    bool held(std::string_view control) const;
    /// A control's place in the game's control table (nox::config::controlNames()), -1 for a name
    /// not in it: for held(int), looked up once by its user.
    static int control(std::string_view name);
    /// held() by the control's place in the table: its bindings found once a config.
    bool held(int control) const;

    /// The mouse button that picks items up (MousePickup), as a code.
    std::uint32_t pickupButton() const;

    /// A key's name as printed on this keyboard (its layout's: the code's position is AZERTY's Q
    /// for nox.cfg's "A"), for a key that types a character; empty for the rest (Ctrl, F1, the
    /// arrows, the keypad), whose names are the game's own.
    static std::string layoutName(std::uint32_t code);
    /// A key's label on the HUD: layoutName, else the game's name for it.
    static std::string keyLabel(std::uint32_t code);
    /// The spell bar's five slots' and the potions' (health, mana, cure poison) labels: each
    /// control's first single-key binding by layoutName, else the game's name for the key; empty
    /// when it has none. Kept, worked out again with the config or the keyboard layout.
    const std::array<std::string, 5>& slotLabels() const { return slotLabels_; }
    const std::array<std::string, 3>& potionLabels() const { return potionLabels_; }
    /// The keyboard layout changed (SDL_EVENT_KEYMAP_CHANGED): the labels again.
    void layoutChanged() { labelsChanged(); }

private:
    /// What's worked out from the config again whenever it changes: each control's bindings (by its
    /// place in the control table), TranslucentConsole and the labels.
    void configChanged();
    void labelsChanged();
    std::string labelFor(std::string_view control) const;

    nox::config::Config config_;
    std::set<std::uint32_t> down_;
    std::vector<std::vector<std::size_t>> bindingsByControl_; ///< indexes in config_.bindings
    std::vector<nox::config::Binding> padBindings_;           ///< (noxcpp) the game controller's
    std::vector<std::vector<std::size_t>> padByControl_;      ///< indexes in padBindings_
    std::uint32_t releases_ = 0;
    bool translucentConsole_ = true;
    std::array<std::string, 5> slotLabels_;
    std::array<std::string, 3> potionLabels_;
};

} // namespace noxsdl

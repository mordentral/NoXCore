// The script modes' UI in noxcore.exe (mode_ui.hpp's ModeUi for modes/script's ScriptUiClient): the
// windows a server's UI script declares, each framed and labelled as the server's, its draws
// clipped inside it. The UI's 640 x 480 units are scaled to fit the game view, centred (an
// anchored window kept to its edge of the whole view: ScriptUiClient::setViewMargins). A click
// inside a window goes to the UI (and never to the game); the rest of the screen is the game's.
// A UI of API 2 also draws the mod's pictures (textures made as they're first drawn, let go when
// the set changes or the game goes) and thing types' pictures from our own art, plays sounds, is
// told of right clicks, and of a fixed set of keys while the mouse is over one of its windows and
// no chat or console line is open.
// A UI of API 3 also draws lines, a tooltip over everything (drawOver), labels over things in the
// world (drawWorld: only over what the scene drew, nudged apart, under the HUD), and windows with
// no frame, click-through ones (the game keeps the mouse there) and HUD pieces (drawUnderWindows:
// under every window, hidden while the game hides its HUD); it's told of drags, buttons let go
// and the wheel over its windows. Its input follows the draw order: framed windows over HUD
// pieces, and never a point the inventory, the summon cage or (over HUD pieces) the book holds; a
// press it took ends at its release whoever has the pointer then (release), or at a focus loss
// (mode_ui_pointer.hpp).
// A UI of API 4 also draws the game's own spell and ability icons (Hud::icon), and a frameless
// window that declares hit areas takes the mouse only inside them. With any script mode, a client
// of level 5 draws the things the server gave a draw scale (App::modeDrawScales, the scene) and
// their bursts (Effects::setBurstScale) at that scale. A client of level 8 draws the server's
// leaps raised over a floor shadow (App::modeLifts) and shows its coloured lines, and keeps the
// mod's abilities on a strip of buttons over the quickbar (their keys App::modAbilityKeys).
// A UI of API 6 also draws any of the game's own pictures, by name or video.bag index (gamePicture:
// the HD pack's where it has them) and things fitted to a box, clips a window's draws to a box of it, and may cover the game's
// HUD pieces with a window (coversHud: gameHudShown hides them).
// A UI of API 7 also has global hotkeys (nox.hotkey: mod_hotkeys.hpp gives each its key and pad
// button, never one the player's or the game's), told to it wherever the mouse is; their keys are in
// Options' Input Config, a section for the mod. With any script mode, a client of level 17 draws its
// particles over the scene with the game's effects (drawEffects: the fx shaders' glows, dots, puffs
// and lines, or a mod picture) and adds its lights to the game's (addLights); not in the 3D view.
#include "app.hpp"
#include "character_play.hpp"
#include "audio.hpp"
#include "chat_entry.hpp"
#include "cinematics.hpp"
#include "console.hpp"
#include "draw_box.hpp"
#include "effects.hpp"
#include "effects_draw.hpp"
#include "mod_hotkeys.hpp"
#include "pad/pad_remap.hpp"
#include "hud.hpp"
#include "input.hpp"
#include "inventory.hpp"
#include "minimap.hpp"
#include "mode_ui.hpp"
#include "mode_ui_pad.hpp"
#include "mode_ui_pointer.hpp"
#include "spellbook.hpp"
#include "sprite_cache.hpp"
#include "summon_window.hpp"
#include "text_fit.hpp"
#include "thing_art.hpp"
#include "trade_screens.hpp"

#include "noxcore/modes/script/script_ui.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <string>

namespace noxsdl {

namespace {

using nox::modes::script::ModAsset;
using nox::modes::script::ModAssets;
using nox::modes::script::ScriptUiClient;
using nox::modes::script::UiDraw;
using nox::modes::script::UiLabel;
using nox::modes::script::UiWindow;

using modeui::kTitleH;
constexpr float kTextLine = 10;

/// The keys an API 2 UI is told of (script_ui.hpp's names); none: not one of them.
const char* keyName(SDL_Keycode k)
{
    static constexpr const char* kDigits[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"};
    static constexpr const char* kF[] = {"f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12"};
    if (k >= SDLK_0 && k <= SDLK_9) {
        return kDigits[k - SDLK_0];
    }
    if (k >= SDLK_KP_1 && k <= SDLK_KP_9) {
        return kDigits[k - SDLK_KP_1 + 1];
    }
    if (k >= SDLK_F1 && k <= SDLK_F12) {
        return kF[k - SDLK_F1];
    }
    switch (k) {
    case SDLK_KP_0: return "0";
    case SDLK_UP: return "up";
    case SDLK_DOWN: return "down";
    case SDLK_LEFT: return "left";
    case SDLK_RIGHT: return "right";
    case SDLK_RETURN:
    case SDLK_KP_ENTER: return "enter";
    case SDLK_ESCAPE: return "escape";
    case SDLK_TAB: return "tab";
    case SDLK_SPACE: return "space";
    default: return nullptr;
    }
}

/// Whether the game hides a mode's HUD now: the GUI off (F11, a cutscene), a shop or a dialog up,
/// the full map (not for a UI kept over it: API 5's nox.overMap), the console, a briefing.
bool gameHudHidden(const App& app, bool overMap)
{
    return !app.renderGui || (app.tradeScreens && app.tradeScreens->hidesHud()) || (!overMap && app.minimap && app.minimap->shown()) ||
           (app.console && app.console->isOpen()) || (app.cinematics && app.cinematics->screenUp());
}

/// (API 3) Whether a game window drawn over a mod window of that kind (`hud`: a HUD piece) holds
/// the screen point (x, y): the open inventory and the summon cage are drawn over every mod window,
/// the book over the HUD pieces. (The shop and dialog windows take the mouse before the mod's.)
bool gameWindowOver(const App& app, float x, float y, bool hud)
{
    const int w = app.camera.viewWidth;
    const int h = app.camera.viewHeight;
    return (app.inventory && app.inventory->isOpen() && app.inventory->contains(x, y, w, h)) ||
           (app.summon && gameHudShown(app) && app.summon->contains(x, y, w, h)) || (hud && app.book && app.book->contains(x, y, w, h));
}

/// (API 6) One of the game's pictures as a sprite: video.bag's image `index` (index >= 0), else
/// thing.bin's named image `name` (its still, or its animation's first frame); null: none.
const Sprite* gamePicture(const App& app, std::string_view name, std::int32_t index)
{
    if (!app.sprites) {
        return nullptr;
    }
    const std::int32_t i = gamePictureIndex(app.things, *app.sprites, name, 0, index);
    return i >= 0 ? app.sprites->get(i) : nullptr;
}

/// A window, the game's own or one it opens, that the mod's tooltip and a release's mouseUp give
/// way to: the in-game menu and what it opens, a briefing.
bool menuUp(const App& app)
{
    return menuWindowUp(app) || (app.cinematics && app.cinematics->screenUp());
}

/// A line from (x1, y1) to (x2, y2), `width` pixels wide, in screen pixels.
void drawLine(SDL_Renderer* renderer, float x1, float y1, float x2, float y2, float width, SDL_Color c)
{
    const float dx = x2 - x1;
    const float dy = y2 - y1;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (width < 1.5f || len < 0.01f) {
        SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a);
        SDL_RenderLine(renderer, x1, y1, x2, y2);
        return;
    }
    // (A quad: the line's two ends pushed half its width either side.)
    const float nx = -dy / len * width / 2;
    const float ny = dx / len * width / 2;
    const SDL_FColor fc{c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f};
    const SDL_Vertex v[4] = {{{x1 + nx, y1 + ny}, fc, {}}, {{x2 + nx, y2 + ny}, fc, {}}, {{x2 - nx, y2 - ny}, fc, {}}, {{x1 - nx, y1 - ny}, fc, {}}};
    static constexpr int kQuad[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(renderer, nullptr, v, 4, kQuad, 6);
}

class ScriptModeUi final : public ModeUi {
public:
    explicit ScriptModeUi(App& app) : app_(app) {}
    // (Its textures go when the game does, unbound; at the program's end, with the renderer.)

    void bind(nox::modes::ClientMode* side) override
    {
        ui_ = dynamic_cast<ScriptUiClient*>(side);
        freeTextures(); // (the last game's pictures: gone with it)
        pointer_.reset();
        pad_.reset(); // (the pad on the last game's windows)
        held_.reset(); // (the last game's strip)
        stripPressed_ = false;
        // (Client level 18) The last game's mod abilities: their bar numbers and the book's tab.
        app_.modBarAbilities.clear();
        app_.modBookEntries.clear();
        app_.modBarVersion = ~0u;
        modBarsFor_.clear();
        modBarsOwn_ = false;
        app_.modeDrawScales.clear();
        app_.modeLifts.clear();
        app_.modeSpins.clear();
        app_.modeAnims.clear();
        heldKeys_.clear(); // (the last game's hotkeys: their releases go nowhere now)
        heldPads_.clear();
        toldRefusals_.clear();
        hotkeyRuns_ = 0;
        if (ui_) {
            // (API 7) Each hotkey's key and pad button: never one the game or the player uses.
            ui_->setHotkeyBinder([this](const nox::modes::script::UiHotkey& h) { return bindHotkey(h); });
        }
        if (app_.effects) {
            // (Client level 5) A burst near a missile the server drew at a scale: drawn so too.
            if (ui_) {
                app_.effects->setBurstScale([this](int x, int y, std::optional<int> size) -> std::optional<float> {
                    return ui_ ? ui_->burstScaleAt(static_cast<float>(x), static_cast<float>(y), size) : std::nullopt;
                });
            } else {
                app_.effects->setBurstScale({});
            }
        }
        if (ui_) {
            ui_->setTextWidth([this](std::string_view text) {
                if (!app_.font || scale_ <= 0) {
                    return static_cast<int>(text.size()) * 6;
                }
                return static_cast<int>(app_.font->measure(text, textSize()) / scale_);
            });
            // (API 6) The game's pictures as our art has them (the HD pack's in their place).
            ui_->setGameImageIndex([this](std::string_view name, int frame) -> std::optional<std::int32_t> {
                const std::int32_t i = app_.sprites ? gamePictureIndex(app_.things, *app_.sprites, name, frame) : -1;
                return i >= 0 ? std::optional<std::int32_t>(i) : std::nullopt;
            });
            ui_->setGameImageSize([this](std::int32_t index) -> std::optional<nox::modes::script::UiGameImageSize> {
                const Sprite* sp = index >= 0 ? gamePicture(app_, {}, index) : nullptr;
                if (!sp) {
                    return std::nullopt;
                }
                return nox::modes::script::UiGameImageSize{static_cast<int>(std::lround(sp->width)), static_cast<int>(std::lround(sp->height)),
                                                           static_cast<int>(std::lround(sp->offsetX)), static_cast<int>(std::lround(sp->offsetY))};
            });
        }
    }

    bool coversHud() const override { return ui_ && ui_->coversHud(); }

    // (noxcpp) The game controller on the windows (mode_ui_pad.hpp).
    bool padWindows(App&, bool free) override
    {
        if (!ui_) {
            pad_.reset();
            return false;
        }
        return pad_.frame(*ui_, free);
    }
    void padWindowsStep(App&, pad::NavDir dir) override
    {
        if (ui_) {
            pad_.step(*ui_, dir);
        }
    }
    void padWindowsWheel(App&, int steps) override
    {
        if (ui_) {
            pad_.wheel(*ui_, steps);
        }
    }
    bool padWindowsPress(App&, modeui::PadPress press) override { return ui_ && pad_.press(*ui_, press); }
    bool padWindowsToggle(App&) override { return ui_ && pad_.toggle(*ui_); }
    void padWindowsLeave(App&) override
    {
        if (ui_ && pad_.on()) {
            pad_.leave(*ui_);
        }
    }
    std::optional<SDL_FRect> padWindowsSpot(const App&) const override
    {
        const auto b = ui_ && pad_.on() ? pad_.selected() : std::nullopt;
        if (!b || scale_ <= 0) {
            return std::nullopt;
        }
        return toScreen(b->x, b->y, b->w, b->h);
    }
    bool padWindowsHolding() const override { return pad_.dragging(); }

    bool release(App& app, const SDL_Event& event) override
    {
        // (API 3) The release of a press the windows took, whoever has the pointer now: the drag's
        // end, then mouseUp over the window there unless a menu is up; it goes no further.
        // (Client level 8) A press on the ability strip: its end the strip's (a held one let go).
        if (event.button.button == SDL_BUTTON_LEFT && std::exchange(stripPressed_, false)) {
            if (held_ && held_->byMouse) {
                letGoHeld(app);
            }
            return true;
        }
        if (!ui_) {
            pointer_.reset();
            return false;
        }
        const int button = event.button.button == SDL_BUTTON_RIGHT ? 2 : event.button.button == SDL_BUTTON_LEFT ? 1 : 0;
        const SDL_FPoint at = toUi(event.button.x, event.button.y);
        const std::optional<modeui::Hit> over = menuUp(app) ? std::nullopt : hit(app, event.button.x, event.button.y, false);
        return pointer_.release(*ui_, button, at.x, at.y, over);
    }

    void inputLost(App& app) override
    {
        pointer_.lost(ui_); // (a drag's end where the mouse last was)
        stripPressed_ = false;
        if (held_) {
            letGoHeld(app); // (its key's or button's release goes elsewhere now)
        }
        letGoHotkeys(); // (API 7: likewise)
    }

    void update(App& app) override
    {
        // (API 3) A drag's latest move, once a frame; then the labels' objects for the scene
        // (liveSprites), by net code: after the drag hook, which may change the labels.
        app.modeLabels.clear();
        releaseHeldIfUp(app); // (client level 8: a held ability's key or button up, its release unseen)
        syncModAbilities(app); // (client level 18: the book's mod tab, the bars' mod slots)
        hotkeysFrame(app);    // (API 7: a new UI's hotkeys, the refused told)
        // (Client level 5) The draw scales the server told, by net code for the scene: whether a
        // UI runs or not (any script mode's things).
        app.modeDrawScales.clear();
        app.modeLifts.clear();
        app.modeSpins.clear();
        app.modeAnims.clear();
        if (ui_) {
            // (Client level 8) The leaps under way: each thing's height, by net code for the scene;
            // and the spins, each thing's turn; (9) the animations, each thing's state and share.
            for (const nox::modes::script::UiLift& l : ui_->lifts()) {
                app.modeLifts.push_back({l.object, l.lift});
            }
            std::ranges::sort(app.modeLifts, {}, &App::ModeLift::object);
            for (const nox::modes::script::UiSpin& s : ui_->spins()) {
                app.modeSpins.push_back({s.object, s.eighths});
            }
            std::ranges::sort(app.modeSpins, {}, &App::ModeSpin::object);
            for (const nox::modes::script::UiAnim& a : ui_->anims()) {
                app.modeAnims.push_back({a.object, a.kind == nox::modes::script::uimsg::AnimKind::Creature, a.state, a.weapon, a.hold, a.share});
            }
            std::ranges::sort(app.modeAnims, {}, &App::ModeAnim::object);
            // (Client level 8) The server's coloured lines, shown as its plain ones are (a line
            // from no one: centred), in their colours.
            for (const nox::modes::script::uimsg::TextLine& t : ui_->takeTextLines()) {
                centredMessage(app, chatLine(app, t.text, false), SDL_Color{t.r, t.g, t.b, 255});
            }
            // (Client level 10) The spells and abilities the server asked put on the bars quietly.
            for (const nox::modes::script::uimsg::ToBars& b : ui_->takeToBars()) {
                putOnBarsQuietly(app, b.id, b.kind == nox::modes::script::uimsg::BarKind::Ability);
            }
            // (Client level 15) The mode's line about our character (nox.characterNote): kept in the
            // labels of the character we joined with, written into its .plr with its next write
            // (character_play.hpp; untrusted, cleaned there).
            if (const auto line = ui_->takeCharacterNote()) {
                characterSummary(app, *line);
            }
            for (const nox::modes::script::UiDrawScale& s : ui_->drawScales()) {
                if (!s.gone) {
                    app.modeDrawScales.push_back({s.object, s.type, s.scale});
                }
            }
            std::ranges::sort(app.modeDrawScales, {}, &App::ModeDrawScale::object);
        }
        if (!ui_ || ui_->api() < 3) {
            pointer_.reset(); // (a UI stopped or replaced mid-press)
            return;
        }
        pointer_.frame(*ui_);
        if (!ui_ || ui_->api() < 3) {
            return;
        }
        const auto& labels = ui_->labels();
        for (std::size_t i = 0; i < labels.size(); ++i) {
            app.modeLabels.emplace_back(labels[i].object, static_cast<std::uint16_t>(i));
        }
        std::ranges::sort(app.modeLabels);
    }

    void drawWorld(App& app, SDL_Renderer* renderer) override
    {
        placed_.clear(); // (none drawn this frame: none to click)
        placedFrame_ = app.frames;
        // (Kept over the full map, nox.overMap: drawn with the world, under the map's half-dark square.)
        if (!ui_ || ui_->api() < 3 || app.modeLabelSpots.empty() || !app.font || gameHudHidden(app, ui_->overMap())) {
            return;
        }
        drawLabels(app, renderer);
    }

    bool clickableAt(const App& app, float x, float y) const override { return labelClickAt(app, x, y).has_value(); }

    /// (Client level 8) A shadow on the floor under each thing in a leap (App::modeLifts): a dark
    /// ellipse at its ground point, smaller and fainter the higher it is.
    static void drawLeapShadows(App& app, SDL_Renderer* renderer)
    {
        if (app.modeLifts.empty()) {
            return;
        }
        const auto& world = app.live->client().world();
        const float zoom = app.camera.zoom;
        constexpr int kSides = 16;
        for (const App::ModeLift& l : app.modeLifts) {
            const auto* d = world.drawable(l.object);
            if (!d || l.lift < 0.5f) {
                continue;
            }
            const auto p = app.interpolator.position(l.object, *d);
            const float s = std::clamp(1.0f - l.lift / 150.0f, 0.5f, 1.0f);
            const float rx = 14.0f * s * zoom, ry = 7.0f * s * zoom;
            const float cx = (p.x - app.camera.left()) * zoom;
            const float cy = (p.y - app.camera.top()) * zoom;
            if (cx + rx < 0 || cy + ry < 0 || cx - rx > app.camera.viewWidth || cy - ry > app.camera.viewHeight) {
                continue;
            }
            const SDL_FColor colour{0, 0, 0, 0.45f * s};
            std::array<SDL_Vertex, kSides + 1> v{};
            v[0] = {{cx, cy}, colour, {0, 0}};
            for (int i = 0; i < kSides; ++i) {
                const float a = 2.0f * 3.14159265f * static_cast<float>(i) / kSides;
                v[static_cast<std::size_t>(i + 1)] = {{cx + rx * std::cos(a), cy + ry * std::sin(a)}, colour, {0, 0}};
            }
            std::array<int, kSides * 3> idx{};
            for (int i = 0; i < kSides; ++i) {
                idx[static_cast<std::size_t>(i * 3)] = 0;
                idx[static_cast<std::size_t>(i * 3 + 1)] = i + 1;
                idx[static_cast<std::size_t>(i * 3 + 2)] = (i + 1) % kSides + 1;
            }
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
            SDL_RenderGeometry(renderer, nullptr, v.data(), static_cast<int>(v.size()), idx.data(), static_cast<int>(idx.size()));
        }
    }

    /// (Client level 7) The server's ground decals: each its mod image flat on the floor, centred
    /// on its point (or on the thing it follows while we have it), `size` world units across at the
    /// camera's zoom, turned by its spin and swung by its pulse as time goes (nothing per frame from
    /// the server); tinted, additive when it glows. Off screen: not drawn.
    void drawFloor(App& app, SDL_Renderer* renderer) override
    {
        if (!app.live) {
            return;
        }
        drawLeapShadows(app, renderer);
        if (!ui_ || ui_->decals().empty()) {
            return;
        }
        const double t = static_cast<double>(SDL_GetTicks()) / 1000.0;
        const auto& world = app.live->client().world();
        const float zoom = app.camera.zoom;
        for (const nox::modes::script::uimsg::Decal& d : ui_->decals()) {
            SDL_Texture* tex = textureOf(renderer, d.asset);
            if (!tex) {
                continue;
            }
            float x = d.x, y = d.y;
            if (d.follow != 0) {
                if (const auto* o = world.drawable(d.follow)) {
                    x = static_cast<float>(o->x);
                    y = static_cast<float>(o->y);
                }
            }
            float size = d.size;
            float alpha = d.a / 255.0f;
            if (d.pulsePeriodMs != 0 && d.pulseAmount != 0) {
                const double wave = std::sin(2 * 3.14159265358979 * t * 1000.0 / d.pulsePeriodMs); // (-1 to 1)
                const float amount = d.pulseAmount / 255.0f;
                if (d.flags & nox::modes::script::uimsg::kDecalPulseScale) {
                    size *= 1.0f + 0.5f * amount * static_cast<float>(wave); // (half its amount either way)
                } else {
                    alpha *= 1.0f - amount * static_cast<float>(0.5 - 0.5 * wave); // (down to 1 - amount)
                }
            }
            const float px = size * zoom;
            const float cx = (x - app.camera.left()) * zoom;
            const float cy = (y - app.camera.top()) * zoom;
            if (cx + px < 0 || cy + px < 0 || cx - px > app.camera.viewWidth || cy - px > app.camera.viewHeight) {
                continue;
            }
            const double angle = std::fmod(static_cast<double>(d.spin) * t, 360.0);
            const SDL_FRect dst{cx - px / 2, cy - px / 2, px, px};
            SDL_SetTextureColorMod(tex, d.r, d.g, d.b);
            SDL_SetTextureAlphaModFloat(tex, std::clamp(alpha, 0.0f, 1.0f));
            SDL_SetTextureBlendMode(tex, (d.flags & nox::modes::script::uimsg::kDecalGlow) ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_BLEND);
            SDL_RenderTextureRotated(renderer, tex, nullptr, &dst, angle, nullptr, SDL_FLIP_NONE);
            // (The texture as the UI's images draw it again.)
            SDL_SetTextureColorMod(tex, 255, 255, 255);
            SDL_SetTextureAlphaModFloat(tex, 1.0f);
            SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        }
    }

    void drawUnderWindows(App& app, SDL_Renderer* renderer, const HudFrame& hud) override
    {
        if (!ui_) {
            return;
        }
        step(app, hud);
        if (!hud.renderGui || !app.font || !ui_->hudShown()) {
            return;
        }
        drawAbilityStrip(app, renderer, hud); // (client level 8: a HUD piece of its own)
        // The HUD pieces, under every window (and the game's own windows drawn after them).
        drawWindows(app, renderer, true);
    }

    void drawHud(App& app, SDL_Renderer* renderer, const HudFrame& hud) override
    {
        if (!ui_) {
            return;
        }
        if (!stepped_) {
            step(app, hud); // (drawUnderWindows not called this frame)
        }
        stepped_ = false;
        if (!hud.renderGui || !app.font || ui_->windows().empty()) {
            return;
        }
        drawWindows(app, renderer, false);
    }

    void drawOver(App& app, SDL_Renderer* renderer, const HudFrame& hud) override
    {
        if (!ui_ || stepFrame_ != app.frames || !app.font || menuUp(app)) {
            return;
        }
        // (API 5) The UI's tooltip for the item the game would name (the inventory's too, a game
        // window over the mod's): in the name's place, after the game's own pause.
        if (const auto* lines = ui_->itemTip(app.tipItem)) {
            if (app.tooltipStill > 9) {
                place(hud);
                drawTooltip(app, renderer, *lines);
            }
            return;
        }
        // (Only in a frame the UI's frame ran, at Stage::InGame: not over a map's load. For API 3,
        // not where a game window drawn over the mod's has the pointer.)
        if (ui_->tooltip().empty() || (ui_->api() >= 3 && gameWindowOver(app, hud.mouse.x, hud.mouse.y, false))) {
            return;
        }
        place(hud);
        drawTooltip(app, renderer, ui_->tooltip());
    }

    bool hidesItemName(const App& app) const override
    {
        return ui_ && (ui_->itemTip(app.tipItem) || ui_->itemTipPending(app.tipItem));
    }

    bool handleEvent(App& app, const SDL_Event& event, int, int, float) override
    {
        if (!ui_ || ui_->api() < 3) {
            pointer_.reset(); // (none of API 3 runs: no press of its)
        }
        if (!ui_) {
            return false;
        }
        if (abilityEvent(app, event)) {
            return true; // (client level 8: the ability strip's key or button)
        }
        if (hotkeyEvent(app, event)) {
            return true; // (API 7: a hotkey's key, wherever the mouse is)
        }
        if (ui_->api() >= 3) {
            // (API 3) Moves and the wheel (releases come through release, first).
            switch (event.type) {
            case SDL_EVENT_MOUSE_MOTION: {
                const SDL_FPoint at = toUi(event.motion.x, event.motion.y);
                pointer_.moved(at.x, at.y);
                return false; // (the mouse is the game's too: told to a drag once a frame, update)
            }
            case SDL_EVENT_MOUSE_WHEEL: return wheel(app, event);
            default: break;
            }
        }
        // (API 5) A left click on a clickable label (none of the windows there): the UI's alone.
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) {
            if (const std::optional<std::uint16_t> object = labelClickAt(app, event.button.x, event.button.y)) {
                ui_->labelClick(*object);
                return true;
            }
        }
        if (ui_->windows().empty()) {
            return false;
        }
        if (event.type == SDL_EVENT_KEY_DOWN) {
            return keyDown(app, event);
        }
        // Left clicks; and right ones for a UI of API 2.
        if (event.type != SDL_EVENT_MOUSE_BUTTON_DOWN ||
            !(event.button.button == SDL_BUTTON_LEFT || (event.button.button == SDL_BUTTON_RIGHT && ui_->api() >= 2))) {
            return false;
        }
        // The window there, framed ones and their frames over the HUD pieces (an API 1 or 2 UI's
        // windows: newest first, frame and title included, as always).
        const std::optional<modeui::Hit> h = hit(app, event.button.x, event.button.y, true);
        if (!h) {
            return false;
        }
        if (h->inside) {
            const SDL_FPoint at = toUi(event.button.x, event.button.y);
            const int button = event.button.button == SDL_BUTTON_RIGHT ? 2 : 1;
            if (ui_->api() >= 3) {
                pointer_.press(*ui_, h->window, button, at.x, at.y, h->x, h->y);
            }
            ui_->click(h->window, at.x - h->x, at.y - h->y, button);
        }
        return true; // (a click on a window is the UI's, taken or not)
    }

private:
    /// The window the screen point (sx, sy) goes to (mode_ui_pointer.hpp's hitWindow): for API 3
    /// never where a game window drawn over it has the point. `frame`: frames and titles count.
    std::optional<modeui::Hit> hit(const App& app, float sx, float sy, bool frame) const
    {
        const SDL_FPoint at = toUi(sx, sy);
        return modeui::hitWindow(*ui_, at.x, at.y, frame, [&](bool hud) { return gameWindowOver(app, sx, sy, hud); });
    }

    /// Once a frame: the UI's place, the mouse, the HUD's state; the UI's frame run; its sounds.
    void step(App& app, const HudFrame& hud)
    {
        stepFrame_ = app.frames;
        mouseScreen_ = hud.mouse;
        place(hud);
        ui_->setViewMargins(originX_ / scale_, originY_ / scale_); // (the anchored windows' edges)
        mouse_ = {(hud.mouse.x - originX_) / scale_, (hud.mouse.y - originY_) / scale_};
        ui_->setMouse(std::pair{mouse_.x, mouse_.y});
        ui_->setHudShown(!gameHudHidden(app, ui_->overMap()));
        ui_->setItemHover(app.tipItem, app.tipWhere); // (API 5: last frame's, for its itemTip hook)
        ui_->frame(hud.nowMs);
        // (The pad on the windows: the spots they marked as they were drawn, a new window noted.)
        pad_.gather(*ui_, app.pads.padInUse());
        if (ui_->assets() != texturesOf_) {
            freeTextures(); // (a new set: its pictures made as they're drawn)
            texturesOf_ = ui_->assets();
        }
        // (API 5) The buffs' row kept out of the UI's reserved box (nox.hudReserve): its bottom on the screen.
        if (app.inventory) {
            const auto box = ui_->hudReserve();
            const SDL_FRect r = box ? toScreen(box->x, box->y, box->w, box->h) : SDL_FRect{};
            app.inventory->setBuffsBelow(box && box->w > 0 && box->h > 0 ? std::max(0.0f, r.y + r.h) : 0.0f);
        }
        playSounds(app);
        stepped_ = true;
    }

    /// The windows that are HUD pieces (`hud`) or the others, bottom to top.
    void drawWindows(App& app, SDL_Renderer* renderer, bool hud)
    {
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_Rect oldClip{};
        const bool clipped = SDL_RenderClipEnabled(renderer);
        if (clipped) {
            SDL_GetRenderClipRect(renderer, &oldClip);
        }
        const int px = textSize();
        for (const UiWindow& w : ui_->windows()) {
            if (w.hud != hud) {
                continue;
            }
            const SDL_FRect inner = toScreen(static_cast<float>(w.x), static_cast<float>(w.y), static_cast<float>(w.w), static_cast<float>(w.h));
            if (w.frame) {
                // The frame and its label: the server's mode, then the window's own title.
                const SDL_FRect outer = toScreen(static_cast<float>(w.x) - 2, static_cast<float>(w.y) - kTitleH - 2, static_cast<float>(w.w) + 4,
                                                 static_cast<float>(w.h) + kTitleH + 4);
                box::fill(renderer, outer, {10, 8, 6, 225});
                box::outline(renderer, outer, {160, 120, 40, 255});
                const std::string label = ui_->modeName() + ": " + w.title;
                app.font->draw(fitted(label, inner.w - 6 * scale_, px), outer.x + 4 * scale_, outer.y + 2 * scale_, px, SDL_Color{240, 180, 42, 255});
            }
            // Its draws, inside it alone (API 6: or inside a box of it, nox.clip).
            const SDL_Rect clip{static_cast<int>(inner.x), static_cast<int>(inner.y), static_cast<int>(inner.w), static_cast<int>(inner.h)};
            SDL_SetRenderClipRect(renderer, &clip);
            bool clippedAway = false; // (a clip box off the window: nothing drawn till the next)
            for (const UiDraw& d : w.draws) {
                const SDL_Color c{d.color.r, d.color.g, d.color.b, d.color.a};
                const SDL_FRect r = toScreen(static_cast<float>(w.x) + d.x, static_cast<float>(w.y) + d.y, d.w, d.h);
                if (d.kind == UiDraw::Kind::Clip) {
                    SDL_Rect box = clip;
                    if (d.w >= 0) {
                        const SDL_Rect want{static_cast<int>(std::floor(r.x)), static_cast<int>(std::floor(r.y)), static_cast<int>(std::ceil(r.x + r.w) - std::floor(r.x)),
                                            static_cast<int>(std::ceil(r.y + r.h) - std::floor(r.y))};
                        if (!SDL_GetRectIntersection(&clip, &want, &box)) {
                            clippedAway = true;
                            continue;
                        }
                    }
                    clippedAway = false;
                    SDL_SetRenderClipRect(renderer, &box);
                    continue;
                }
                if (clippedAway) {
                    continue;
                }
                switch (d.kind) {
                case UiDraw::Kind::Box: box::fill(renderer, r, c); break;
                case UiDraw::Kind::Outline: box::outline(renderer, r, c); break;
                case UiDraw::Kind::Text:
                    app.font->draw(d.text, r.x, r.y, d.size != 1 ? app.font->lineSize(kTextLine * d.size, scale_) : px, c);
                    break;
                case UiDraw::Kind::Image: drawImage(renderer, d, r); break;
                case UiDraw::Kind::Thing: drawThing(app, renderer, d, static_cast<float>(w.x), static_cast<float>(w.y)); break;
                case UiDraw::Kind::SpellIcon: drawSpellIcon(app, renderer, d, static_cast<float>(w.x), static_cast<float>(w.y)); break;
                case UiDraw::Kind::GameImage: drawGameImage(app, renderer, d, static_cast<float>(w.x), static_cast<float>(w.y)); break;
                case UiDraw::Kind::Clip: break; // (above)
                case UiDraw::Kind::Line: {
                    const SDL_FRect to = toScreen(static_cast<float>(w.x) + d.w, static_cast<float>(w.y) + d.h, 0, 0);
                    drawLine(renderer, r.x, r.y, to.x, to.y, d.width * scale_, c);
                    break;
                }
                }
            }
            SDL_SetRenderClipRect(renderer, clipped ? &oldClip : nullptr);
        }
    }

    /// (API 3) A tooltip's lines at the mouse, whole on the screen.
    void drawTooltip(App& app, SDL_Renderer* renderer, const std::vector<nox::modes::script::UiTooltipLine>& lines)
    {
        const int px = textSize();
        const float lineH = app.font->lineHeight(px) / scale_; // (UI units)
        float widest = 0;
        for (const auto& l : lines) {
            widest = std::max(widest, app.font->measure(l.text, px) / scale_);
        }
        const float w = widest + 8;
        const float h = lineH * static_cast<float>(lines.size()) + 6;
        const auto [x, y] = nox::modes::script::placeTooltip(mouse_.x, mouse_.y, w, h, originX_ / scale_, originY_ / scale_);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        const SDL_FRect r = toScreen(x, y, w, h);
        box::fill(renderer, r, {10, 8, 6, 235});
        box::outline(renderer, r, {160, 120, 40, 255});
        float ty = y + 3;
        for (const auto& l : lines) {
            const SDL_FRect at = toScreen(x + 4, ty, 0, 0);
            app.font->draw(l.text, at.x, at.y, px, SDL_Color{l.color.r, l.color.g, l.color.b, l.color.a});
            ty += lineH;
        }
    }

    /// (API 3) The labels over what the scene drew this frame (App::modeLabelSpots): those shown
    /// now (Alt held, our player near), on the screen, stacked upwards where they'd overlap.
    void drawLabels(App& app, SDL_Renderer* renderer)
    {
        const auto& labels = ui_->labels();
        const Camera& cam = app.camera;
        const auto& client = app.live->client();
        const bool alt = (SDL_GetModState() & SDL_KMOD_ALT) != 0;
        std::optional<SDL_FPoint> self;
        if (const auto it = client.world().drawables().find(client.netCode()); it != client.world().drawables().end()) {
            const auto p = app.interpolator.position(it->first, it->second);
            self = SDL_FPoint{p.x, p.y};
        }
        const int px = std::clamp(static_cast<int>(std::lround(10 * cam.zoom)), 9, 48);
        const float lineH = app.font->lineHeight(px);
        placed_.clear();
        for (const App::ModeLabelSpot& spot : app.modeLabelSpots) {
            if (spot.index >= labels.size()) {
                continue;
            }
            const UiLabel& l = labels[spot.index];
            if ((l.show == UiLabel::Show::Alt && !alt) ||
                (l.show == UiLabel::Show::Near && (!self || std::hypot(self->x - spot.x, self->y - spot.y) > l.near))) {
                continue;
            }
            const float w = app.font->measure(l.text, px) + 6;
            const float h = lineH + 2;
            const float cx = (spot.x - cam.left()) * cam.zoom;
            const float bottom = (spot.top - l.offset - cam.top()) * cam.zoom;
            const SDL_FRect r{std::round(cx - w / 2), std::round(bottom - h), w, h};
            if (r.x + r.w < 0 || r.x > static_cast<float>(cam.viewWidth) || r.y + r.h < 0 || r.y > static_cast<float>(cam.viewHeight)) {
                continue; // (off the screen: not laid out)
            }
            placed_.push_back({r, spot.index, l.object});
        }
        // The nearest the bottom first; each later one moved up above any it overlaps (a few
        // passes at most: n is the labels on the screen, at most kUiMaxLabels).
        std::ranges::sort(placed_, [](const LabelBox& a, const LabelBox& b) { return a.r.y + a.r.h > b.r.y + b.r.h; });
        for (std::size_t i = 1; i < placed_.size(); ++i) {
            SDL_FRect& r = placed_[i].r;
            for (int pass = 0; pass < 8; ++pass) {
                bool moved = false;
                for (std::size_t j = 0; j < i; ++j) {
                    const SDL_FRect& o = placed_[j].r;
                    if (r.x < o.x + o.w && o.x < r.x + r.w && r.y < o.y + o.h && o.y < r.y + r.h) {
                        r.y = o.y - r.h - 1;
                        moved = true;
                    }
                }
                if (!moved) {
                    break;
                }
            }
        }
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        // (API 5) The clickable one under the pointer brightened.
        const SDL_FPoint m = mousePos(app);
        const std::optional<std::uint16_t> hovered = labelClickAt(app, m.x, m.y);
        for (const LabelBox& b : placed_) {
            const UiLabel& l = labels[b.index];
            if (hovered && b.object == *hovered) {
                box::fill(renderer, b.r, {60, 46, 16, 210});
                box::outline(renderer, b.r, {240, 180, 42, 255});
            } else {
                box::fill(renderer, b.r, {0, 0, 0, 160});
            }
            app.font->draw(l.text, b.r.x + 3, b.r.y + 1, px, SDL_Color{l.color.r, l.color.g, l.color.b, l.color.a});
        }
    }

    /// (API 5) The object of the clickable label at screen point (x, y) as last drawn: the topmost
    /// label there (drawn last) when it was set with click = true; none where a window (the mod's
    /// or the game's), the HUD or a menu has the point, or while a spell waits for its target.
    std::optional<std::uint16_t> labelClickAt(const App& app, float x, float y) const
    {
        if (!ui_ || ui_->api() < 5 || placed_.empty() || placedFrame_ + 1 < app.frames || app.armed || menuUp(app)) {
            return std::nullopt;
        }
        const LabelBox* top = nullptr;
        for (auto it = placed_.rbegin(); it != placed_.rend(); ++it) {
            const SDL_FRect& r = it->r;
            if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) {
                top = &*it;
                break;
            }
        }
        const auto& labels = ui_->labels();
        if (!top || top->index >= labels.size() || labels[top->index].object != top->object || !labels[top->index].click) {
            return std::nullopt; // (none there, or the topmost isn't clickable: the game's)
        }
        if (gameWindowOver(app, x, y, true) || hit(app, x, y, true) ||
            (app.tradeScreens && app.tradeScreens->contains(x, y, app.camera.viewWidth, app.camera.viewHeight))) {
            return std::nullopt;
        }
        if (app.hud && app.live && gameHudShown(app)) {
            const auto& client = app.live->client();
            if (app.hud->hit(client.world(), client.netCode(), quickbarState(app), x, y, app.camera.viewWidth, app.camera.viewHeight)) {
                return std::nullopt;
            }
        }
        return top->object;
    }

    /// (API 3) The wheel over one of the windows (its frame and title bar too, as a click there):
    /// the UI's, in whole steps.
    bool wheel(const App& app, const SDL_Event& event)
    {
        const std::optional<modeui::Hit> h = hit(app, event.wheel.mouse_x, event.wheel.mouse_y, true);
        if (!h) {
            wheelLeft_ = 0;
            return false;
        }
        wheelLeft_ += event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y : event.wheel.y;
        const int steps = static_cast<int>(std::trunc(wheelLeft_)); // (a fine wheel's parts add up)
        wheelLeft_ -= static_cast<float>(steps);
        if (steps != 0) {
            const SDL_FPoint at = toUi(event.wheel.mouse_x, event.wheel.mouse_y);
            ui_->wheel(h->window, at.x - h->x, at.y - h->y, steps);
        }
        return true;
    }

    /// Whether a line is being typed: the chat's, the console's, or a field of the host's Server
    /// Settings (its keys are text then: no key of a mode's is taken from it).
    static bool lineTyped(const App& app)
    {
        return (app.chat && app.chat->isOpen()) || (app.console && app.console->isOpen()) || (app.serverOptions && app.serverOptions->typing());
    }

    /// (API 2) A key of the fixed set, the mouse over one of its windows, no line being typed:
    /// the UI's when it takes it, else the game's.
    bool keyDown(App& app, const SDL_Event& event)
    {
        if (ui_->api() < 2 || event.key.repeat || lineTyped(app)) {
            return false;
        }
        const char* name = keyName(event.key.key);
        if (!name) {
            return false;
        }
        if (const std::optional<modeui::Hit> h = hit(app, mouseScreen_.x, mouseScreen_.y, false)) {
            return ui_->key(h->window, name);
        }
        return false;
    }

    void playSounds(App& app)
    {
        const auto sounds = ui_->takeSounds();
        if (!app.audio) {
            return;
        }
        const std::shared_ptr<const ModAssets>& set = ui_->assets();
        const nox::modes::script::UiSound* mod = nullptr; // (of a batch, the last: each cuts the one before)
        for (const auto& s : sounds) {
            if (s.game) {
                app.audio->play(s.name, s.volume);
            } else {
                mod = &s;
            }
        }
        if (mod && set && mod->index >= 0 && static_cast<std::size_t>(mod->index) < set->list.size()) {
            const ModAsset& a = set->list[static_cast<std::size_t>(mod->index)];
            if (a.kind == ModAsset::Kind::Sound) {
                app.audio->playClip(set, a.samples, a.rate, a.channels, mod->volume); // (the set held while it plays)
            }
        }
    }

    /// The mod's image `index` as a texture (made at its first use, let go with the set); null: no
    /// such image in the set now (a draw from before a new set came, or a sound).
    SDL_Texture* textureOf(SDL_Renderer* renderer, int index)
    {
        const ModAssets* set = ui_->assets().get();
        if (!set || index < 0 || static_cast<std::size_t>(index) >= set->list.size()) {
            return nullptr;
        }
        const ModAsset& a = set->list[static_cast<std::size_t>(index)];
        if (a.kind != ModAsset::Kind::Image) {
            return nullptr;
        }
        auto it = textures_.find(index);
        if (it == textures_.end()) {
            SDL_Texture* t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, a.width, a.height);
            if (t) {
                SDL_UpdateTexture(t, nullptr, a.rgba.data(), a.width * 4);
                SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
            }
            it = textures_.emplace(index, t).first;
        }
        return it->second;
    }

    void drawImage(SDL_Renderer* renderer, const UiDraw& d, const SDL_FRect& r)
    {
        if (!(d.w > 0) || !(d.h > 0)) {
            return;
        }
        if (SDL_Texture* t = textureOf(renderer, d.index)) {
            SDL_RenderTexture(renderer, t, nullptr, &r);
        }
    }

    void drawThing(App& app, SDL_Renderer* renderer, const UiDraw& d, float wx, float wy)
    {
        if (!app.art || !app.sprites || d.index <= 0 || d.index > 0xFFFF) {
            return;
        }
        const TypeArt* art = app.art->get(static_cast<std::uint16_t>(d.index));
        if (!art || !art->still) {
            return;
        }
        const Sprite* sp = app.sprites->get(*art->still);
        if (!sp) {
            return;
        }
        // (Its picture centred on the point; API 6: fitted into the box asked for, its shape kept.)
        float w = sp->width, h = sp->height;
        if (d.w > 0 && d.h > 0 && w > 0 && h > 0) {
            const float k = std::min(d.w / w, d.h / h);
            w *= k;
            h *= k;
        }
        const SDL_FRect dst = toScreen(wx + d.x - w / 2, wy + d.y - h / 2, w, h);
        sp->scale = SDL_SCALEMODE_LINEAR;
        drawSprite(renderer, *sp, nullptr, dst);
    }

    /// (API 6) One of the game's pictures (by name or video.bag index), as the game's windows draw
    /// it (its own offset), its size or scaled to w x h (the offset with it): the HD pack's where
    /// it has one.
    void drawGameImage(App& app, SDL_Renderer* renderer, const UiDraw& d, float wx, float wy)
    {
        const Sprite* sp = gamePicture(app, d.text, d.index);
        if (!sp || !(sp->width > 0) || !(sp->height > 0)) {
            return;
        }
        const float kx = d.w > 0 ? d.w / sp->width : 1;
        const float ky = d.h > 0 ? d.h / sp->height : 1;
        sp->scale = SDL_SCALEMODE_LINEAR;
        drawSprite(renderer, *sp, nullptr, toScreen(wx + d.x + sp->offsetX * kx, wy + d.y + sp->offsetY * ky, sp->width * kx, sp->height * ky));
    }

    /// (API 4) A spell's or an ability's icon as the book and the bars draw it (Hud::icon: the HD
    /// one when the HD pack has it), its top left at (x, y), its size or w x h.
    void drawSpellIcon(App& app, SDL_Renderer* renderer, const UiDraw& d, float wx, float wy)
    {
        if (!app.hud || !app.sprites || d.index <= 0) {
            return;
        }
        const auto icon = app.hud->icon(static_cast<std::uint32_t>(d.index), false);
        const Sprite* sp = icon ? app.sprites->get(*icon) : nullptr;
        if (!sp) {
            return;
        }
        const float w = d.w > 0 ? d.w : sp->width;
        const float h = d.h > 0 ? d.h : sp->height;
        sp->scale = SDL_SCALEMODE_LINEAR;
        drawSprite(renderer, *sp, nullptr, toScreen(wx + d.x, wy + d.y, w, h));
    }

    void freeTextures()
    {
        for (auto& [index, t] : textures_) {
            if (t) {
                SDL_DestroyTexture(t);
            }
        }
        textures_.clear();
        texturesOf_.reset();
    }

    /// The UI's 640 x 480 fitted to the view, centred.
    void place(const HudFrame& hud)
    {
        scale_ = std::max(0.25f, std::min(static_cast<float>(hud.width) / 640.0f, static_cast<float>(hud.height) / 480.0f));
        originX_ = (static_cast<float>(hud.width) - 640.0f * scale_) / 2;
        originY_ = (static_cast<float>(hud.height) - 480.0f * scale_) / 2;
    }
    SDL_FRect toScreen(float x, float y, float w, float h) const { return {originX_ + x * scale_, originY_ + y * scale_, w * scale_, h * scale_}; }
    SDL_FPoint toUi(float x, float y) const { return {(x - originX_) / scale_, (y - originY_) / scale_}; }
    int textSize() const { return app_.font ? app_.font->lineSize(kTextLine, scale_) : 12; }
    std::string fitted(std::string s, float width, int px) const
    {
        while (s.size() > 1 && app_.font->measure(s, px) > width) {
            popLetter(s);
        }
        return s;
    }

    /// (A label laid out this frame: its box on the screen, its index among the labels and its object.)
    struct LabelBox {
        SDL_FRect r;
        std::size_t index;
        std::uint16_t object;
    };

    App& app_;
    ScriptUiClient* ui_ = nullptr;
    float scale_ = 1;
    float originX_ = 0;
    float originY_ = 0;
    SDL_FPoint mouse_{-1, -1}; ///< (in the UI's units)
    SDL_FPoint mouseScreen_{-100000, -100000}; ///< (the same, on the screen)
    bool stepped_ = false;     ///< (the UI's frame run this frame, in drawUnderWindows)
    long stepFrame_ = -1;      ///< (App::frames when it last ran)
    modeui::Pointer pointer_;  ///< (API 3: a press in a window and its drag)
    modeui::PadWindows pad_;   ///< (the game controller on the windows: nox.padSpot's spots)
    float wheelLeft_ = 0;      ///< (a fine wheel's part of a step)
    std::vector<LabelBox> placed_; ///< (kept: no allocation a frame)
    long placedFrame_ = -1;        ///< (App::frames when placed_ was laid out: stale ones take no click)
    /// The mod's pictures as textures (by asset index), of the set `texturesOf_` (held: never
    /// another set at its address).
    std::map<int, SDL_Texture*> textures_;
    std::shared_ptr<const ModAssets> texturesOf_;

    // ---- (client level 8) the ability strip: a mod's abilities (ScriptUiClient::abilities), a
    // button each over the quickbar (Hud::modAbilitySlot), used by its key (App::modAbilityKeys:
    // noxcore.cfg's ModAbilityKey1-4) or a left click, at the cursor's world point; a "hold" one
    // let go with its key or button (or when the window loses the focus). The server checks every
    // use and starts the cooldown; a press during the cooldown shown here isn't sent.
    struct Held {
        std::uint8_t slot = 0;
        std::string id;
        std::uint32_t key = 0; ///< (its key's code; 0: the mouse's)
        SDL_Scancode scancode = SDL_SCANCODE_UNKNOWN;
        bool byMouse = false;
    };
    std::optional<Held> held_;
    bool stripPressed_ = false; ///< (a left press the strip took: its release is the strip's)

    /// Whether the strip shows now (abilities granted, the GUI drawn and the HUD shown, a caster's
    /// sets folded): only then does it take keys and clicks.
    bool stripShown(const App& app) const
    {
        return ui_ && app.renderGui && !app.barsExpanded && ui_->hudShown() && !ui_->abilities().empty() && gameHudShown(app);
    }

    /// A held ability let go when its key or button is up though its release went elsewhere (the
    /// chat, the in-game menu, a trade or the map vote took it): once a frame.
    void releaseHeldIfUp(App& app)
    {
        if (!held_) {
            return;
        }
        const bool up = held_->byMouse ? (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK) == 0
                                       : !SDL_GetKeyboardState(nullptr)[held_->scancode];
        if (up) {
            letGoHeld(app);
        }
    }

    /// The cursor's world point (as the game's cursor is sent: the camera's left and top plus the
    /// mouse over the zoom), kept to the map.
    static std::pair<std::uint16_t, std::uint16_t> cursorWorld(const App& app)
    {
        const SDL_FPoint m = mousePos(app);
        const float x = app.camera.left() + m.x / app.camera.zoom;
        const float y = app.camera.top() + m.y / app.camera.zoom;
        return {static_cast<std::uint16_t>(std::clamp(x, 0.0f, 5888.0f)), static_cast<std::uint16_t>(std::clamp(y, 0.0f, 5888.0f))};
    }

    /// The ability in `slot` used: a press sent (a "hold" one held); during its cooldown, the
    /// "can't" sound only.
    void pressAbility(App& app, const nox::modes::script::UiAbility& a, std::uint32_t key, SDL_Scancode scancode, bool byMouse)
    {
        if (a.left > 0 || held_) {
            uiSound(app, 0xE7);
            return;
        }
        const auto [x, y] = cursorWorld(app);
        ui_->useAbilityId(a.slot.id, false, x, y); // (by its strip slot to a server before client level 18)
        if (a.slot.target == nox::modes::script::uimsg::AbilityTarget::Hold) {
            held_ = Held{a.slot.slot, a.slot.id, key, scancode, byMouse};
        }
    }

    void letGoHeld(App& app)
    {
        if (held_ && ui_) {
            const auto [x, y] = cursorWorld(app);
            ui_->useAbilityId(held_->id, true, x, y);
        }
        held_.reset();
    }

    // ---- (client level 18) the mod abilities in the book's mod tab and on the quickbar
    // (client::kModAbilityTag slots): App::modBarAbilities copied from the UI's when they change
    // (their frames left each frame), the kept places put in once the mod's id is known (and again
    // if the server says later that the character is the mod's own), the mode's places for new
    // ones after them.
    std::string modBarsFor_;
    bool modBarsOwn_ = false;

    void syncModAbilities(App& app)
    {
        if (!ui_) {
            return;
        }
        if (const std::uint32_t v = ui_->abilitiesVersion(); v != app.modBarVersion) {
            app.modBarVersion = v;
            for (App::ModBarAbility& a : app.modBarAbilities) {
                a.granted = 0xFF;
            }
            app.modBookEntries.clear();
            for (const nox::modes::script::uimsg::AbilitySlot& s : ui_->modAbilities()) {
                const std::uint32_t barId = modBarId(app, s.id);
                if (barId == 0) {
                    continue;
                }
                App::ModBarAbility& a = app.modBarAbilities[nox::client::modAbilityRef(barId)];
                a.title = s.title;
                a.icon = s.icon;
                a.cooldown = s.cooldown;
                a.target = static_cast<std::uint8_t>(s.target);
                a.granted = s.slot;
                app.modBookEntries.push_back(barId);
            }
        }
        for (App::ModBarAbility& a : app.modBarAbilities) {
            a.left = a.granted == 0xFF ? 0 : ui_->abilityLeft(a.granted);
        }
        const std::string_view mod = ui_->abilitiesMod();
        if (!mod.empty() && (mod != modBarsFor_ || app.modBarsMod.empty() || (ui_->modCharacter() && !modBarsOwn_))) {
            modBarsFor_ = std::string(mod);
            modBarsOwn_ = ui_->modCharacter();
            app.modBarsMod.clear();
            loadModBars(app, mod);
        }
        for (const nox::modes::script::UiBarPlace& p : ui_->takeBarPlaces()) {
            placeModAbility(app, p.id, p.set, p.slot);
        }
    }

public:
    bool useModAbility(App& app, std::string_view id, std::optional<SDL_Scancode> key, bool byMouse) override
    {
        if (!ui_) {
            return false;
        }
        for (const nox::modes::script::uimsg::AbilitySlot& s : ui_->modAbilities()) {
            if (s.id == id) {
                const auto code = key ? InputBindings::keyCode(*key) : std::nullopt;
                pressAbility(app, {s, ui_->abilityLeft(s.slot)}, code.value_or(0), key.value_or(SDL_SCANCODE_UNKNOWN), byMouse || !key);
                return true;
            }
        }
        return false;
    }

private:

    /// A key or a left press for the strip: taken (true) when it's one of its buttons' keys, the
    /// release of the held one's, or a click on a button.
    bool abilityEvent(App& app, const SDL_Event& event)
    {
        if (event.type == SDL_EVENT_KEY_UP) {
            const auto code = InputBindings::keyCode(event.key.scancode);
            if (held_ && !held_->byMouse && code && *code == held_->key) {
                letGoHeld(app);
                return true;
            }
            return false;
        }
        if (!stripShown(app)) {
            return false;
        }
        if (event.type == SDL_EVENT_KEY_DOWN) {
            const auto code = InputBindings::keyCode(event.key.scancode);
            if (!code || lineTyped(app)) {
                return false; // (a line typed: its keys are text)
            }
            for (const auto& a : ui_->abilities()) {
                if (app.modAbilityKeys[a.slot.slot] == *code) {
                    if (!event.key.repeat) {
                        pressAbility(app, a, *code, event.key.scancode, false);
                    }
                    return true; // (its key is the strip's while the button's there: no game control)
                }
            }
            return false;
        }
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) {
            for (const auto& a : ui_->abilities()) {
                const SDL_FRect r = Hud::modAbilitySlot(app.camera.viewWidth, app.camera.viewHeight, a.slot.slot);
                const SDL_FPoint p{event.button.x, event.button.y};
                if (SDL_PointInRectFloat(&p, &r)) {
                    stripPressed_ = true;
                    pressAbility(app, a, 0, SDL_SCANCODE_UNKNOWN, true);
                    return true;
                }
            }
        }
        return false;
    }

    /// The strip: each button's frame, its icon (the mod's picture of that name, else the game's
    /// icon of that name, else its title's first letters), the cooldown's dark part from the top as
    /// the quickbar's, its key's name, and its title over it while the mouse is on it.
    void drawAbilityStrip(App& app, SDL_Renderer* renderer, const HudFrame& hud)
    {
        if (!stripShown(app)) {
            return;
        }
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        const int px = app.font->lineSize(10, hud.scale);
        for (const auto& a : ui_->abilities()) {
            const SDL_FRect r = Hud::modAbilitySlot(hud.width, hud.height, a.slot.slot);
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 170);
            SDL_RenderFillRect(renderer, &r);
            bool drawn = false;
            if (const ModAssets* set = ui_->assets().get(); set && !a.slot.icon.empty()) {
                if (SDL_Texture* t = textureOf(renderer, set->find(a.slot.icon, ModAsset::Kind::Image))) {
                    SDL_RenderTexture(renderer, t, nullptr, &r);
                    drawn = true;
                }
            }
            if (!drawn && app.hud && app.sprites) {
                if (const auto id = nox::modes::script::gameIconId(a.slot.icon)) {
                    const auto icon = app.hud->icon(*id, false);
                    if (const Sprite* sp = icon ? app.sprites->get(*icon) : nullptr) {
                        sp->scale = SDL_SCALEMODE_LINEAR;
                        drawSprite(renderer, *sp, nullptr, r);
                        drawn = true;
                    }
                }
            }
            if (!drawn) {
                const std::string initials = fitted(a.slot.title, r.w - 4, px);
                app.font->draw(initials, r.x + 2, r.y + (r.h - app.font->lineHeight(px)) / 2, px, SDL_Color{240, 180, 42, 255});
            }
            if (a.left > 0 && a.slot.cooldown > 0) {
                const float share = std::min(1.0f, static_cast<float>(a.left) / static_cast<float>(a.slot.cooldown));
                const SDL_FRect dark{r.x, r.y, r.w, std::round(r.h * share)};
                SDL_SetRenderDrawColor(renderer, 0, 0, 0, 150);
                SDL_RenderFillRect(renderer, &dark);
            }
            const bool isHeld = held_ && held_->slot == a.slot.slot;
            SDL_SetRenderDrawColor(renderer, isHeld ? 255 : 150, isHeld ? 236 : 128, isHeld ? 170 : 92, 255);
            SDL_RenderRect(renderer, &r);
            const std::string& key = app.modAbilityKeyNames[a.slot.slot];
            app.font->draw(key, r.x + r.w - app.font->measure(key, px) - 2, r.y + r.h - app.font->lineHeight(px), px, SDL_Color{255, 255, 255, 255});
            const SDL_FPoint m = hud.mouse;
            if (SDL_PointInRectFloat(&m, &r) && !a.slot.title.empty()) {
                app.font->draw(a.slot.title, r.x, r.y - app.font->lineHeight(px) - 2, px, SDL_Color{255, 236, 170, 255});
            }
        }
    }

    // ---- (API 7) global hotkeys (nox.hotkey): each given a key and pad button by bindHotkey, told
    // to ui.hotkey on its key's press and release wherever the mouse is (no chat or console line
    // typed), and on its pad button's (a button nothing of the player's has on that layer).
public:
    bool padButton(App& app, pad::PadButton button, bool modifierLayer, bool down) override
    {
        (void)app;
        if (!ui_) {
            return false;
        }
        if (!down) {
            const auto it = std::ranges::find(heldPads_, button, &HeldPad::button);
            if (it == heldPads_.end()) {
                return false;
            }
            const std::string id = it->id;
            heldPads_.erase(it);
            ui_->hotkey(id, false);
            return true;
        }
        for (const auto& h : ui_->hotkeys()) {
            const auto at = h.boundPad.empty() ? std::nullopt : modkeys::padButtonOf(h.boundPad);
            if (at && at->first == button && at->second == modifierLayer) {
                heldPads_.push_back({button, h.id});
                ui_->hotkey(h.id, true);
                return true;
            }
        }
        return false;
    }

    void hotkeyRows(const App& app, std::vector<modkeys::Row>& out) const override
    {
        (void)app;
        if (!ui_) {
            return;
        }
        for (const auto& h : ui_->hotkeys()) {
            modkeys::Row r;
            r.setting = modkeys::settingName(ui_->modeId(), h.id);
            r.section = ui_->modeName();
            r.title = h.title;
            if (const auto* k = h.boundKey.empty() ? nullptr : nox::config::findKey(std::string_view(h.boundKey))) {
                r.key = k->code;
            }
            r.pad = h.boundPad;
            out.push_back(std::move(r));
        }
    }

    void keysChanged(App& app) override
    {
        if (ui_) {
            letGoHotkeys();
            ui_->rebindHotkeys();
            hotkeysFrame(app);
        }
    }

private:
    struct HeldKey {
        std::uint32_t code = 0;
        std::string id;
    };
    struct HeldPad {
        pad::PadButton button = pad::PadButton::South;
        std::string id;
    };
    std::vector<HeldKey> heldKeys_;
    std::vector<HeldPad> heldPads_;
    struct ToldRefusal {
        std::string mode, id, why;
    };
    std::vector<ToldRefusal> toldRefusals_; ///< (each refusal told the player once a game: its mode, hotkey and why)
    std::uint32_t hotkeyRuns_ = 0;          ///< (the UI's run whose hotkeys these are)

    /// What hotkey `h` gets: the player's key for it (Input Config's) or the mod's, refused when the
    /// game's bindings, a chat macro, the ability strip or the client has it, or a hotkey asked
    /// before it took it; its pad button, refused when the player's pad has anything on that layer
    /// of it or a hotkey before it took it. The why is plain words for the mod (its log).
    nox::modes::script::UiHotkeyBinding bindHotkey(const nox::modes::script::UiHotkey& h) const
    {
        nox::modes::script::UiHotkeyBinding b;
        if (!ui_) {
            return b;
        }
        const auto earlier = [&](const auto& has) -> const nox::modes::script::UiHotkey* {
            for (const auto& o : ui_->hotkeys()) {
                if (o.id == h.id) {
                    break;
                }
                if (has(o)) {
                    return &o;
                }
            }
            return nullptr;
        };
        const auto mine = app_.modHotkeys.find(modkeys::settingName(ui_->modeId(), h.id));
        std::string key = mine != app_.modHotkeys.end() ? mine->second : h.key;
        if (key == modkeys::kNoKey) {
            key.clear();
        }
        const auto taken = [&](const std::string& what, const std::string& user) {
            const std::string why = nox::l10n::format(NOX_TR("mode_ui.hotkey_taken", "{key} is already {user}'s"), {{"key", what}, {"user", user}});
            b.refused += (b.refused.empty() ? "" : "; ") + why;
        };
        if (!key.empty()) {
            const nox::config::KeyName* k = nox::config::findKey(std::string_view(key));
            std::string user = k && app_.input ? hotkeyUser(modkeys::keyUser(k->code, app_.input->config(), app_.macros, app_.modAbilityKeys))
                                               : std::string();
            if (user.empty()) {
                if (const auto* o = earlier([&](const auto& x) { return x.boundKey == key; })) {
                    user = nox::l10n::format(NOX_TR("mode_ui.hotkey_other", "the hotkey \"{title}\""), {{"title", o->title}});
                }
            }
            if (!k) {
                b.refused = nox::l10n::format(NOX_TR("mode_ui.hotkey_no_key", "{key} is no key"), {{"key", key}});
            } else if (user.empty()) {
                b.key = key;
            } else {
                taken(key, user);
            }
        }
        if (!h.pad.empty()) {
            const auto at = modkeys::padButtonOf(h.pad);
            if (!at) {
                b.refused += (b.refused.empty() ? "" : "; ") +
                             nox::l10n::format(NOX_TR("mode_ui.hotkey_no_button", "{button} is no button"), {{"button", h.pad}});
                return b;
            }
            const std::string name = modkeys::padName(at->first, at->second, app_.padConfig);
            std::string user = hotkeyUser(modkeys::padUser(at->first, at->second, app_.padConfig));
            if (user.empty()) {
                if (const auto* o = earlier([&](const auto& x) { return x.boundPad == name; })) {
                    user = nox::l10n::format(NOX_TR("mode_ui.hotkey_other", "the hotkey \"{title}\""), {{"title", o->title}});
                }
            }
            if (user.empty()) {
                b.pad = name;
            } else {
                taken(name, user);
            }
        }
        return b;
    }

    /// What holds a key or button (modkeys::keyUser's, padUser's) in the player's words: the game's
    /// control or the pad's action by its title, or what else has it.
    static std::string hotkeyUser(std::string_view user)
    {
        if (user.empty()) {
            return {};
        }
        if (user == modkeys::kUserGame) {
            return NOX_TR("mode_ui.hotkey_user_game", "the game");
        }
        if (user == modkeys::kUserMacro) {
            return NOX_TR("mode_ui.hotkey_user_macro", "a chat macro");
        }
        if (user == modkeys::kUserStrip) {
            return NOX_TR("mode_ui.hotkey_user_strip", "the ability strip");
        }
        if (user == modkeys::kUserModifier) {
            return NOX_TR("mode_ui.hotkey_user_modifier", "the modifier");
        }
        const std::string& title = pad::actionTitle(user);
        return title.empty() ? std::string(user) : title;
    }

    /// Once a frame: a new UI's hotkeys start with nothing held; each refusal told the player once
    /// (the console and a line on the screen).
    void hotkeysFrame(App& app)
    {
        if (!ui_) {
            return;
        }
        if (ui_->runs() != hotkeyRuns_) {
            hotkeyRuns_ = ui_->runs();
            heldKeys_.clear();
            heldPads_.clear();
        }
        for (const auto& h : ui_->hotkeys()) {
            if (h.refused.empty()) {
                continue;
            }
            // (Looked up without making a string: this runs every frame while one is refused.)
            const std::string& mode = ui_->modeId();
            if (std::ranges::any_of(toldRefusals_, [&](const ToldRefusal& t) { return t.why == h.refused && t.id == h.id && t.mode == mode; })) {
                continue;
            }
            toldRefusals_.push_back({mode, h.id, h.refused});
            const std::string line = nox::l10n::format(
                NOX_TR("mode_ui.hotkey_refused", "{mod}: the hotkey \"{title}\" isn't bound: {why}. Give it a key in Options, Input Config."),
                {{"mod", ui_->modeName()}, {"title", h.title}, {"why", h.refused}});
            if (app.console) {
                app.console->print(line, Yellow);
            }
            centredMessage(app, line, SDL_Color{240, 180, 42, 255});
        }
    }

    /// Every held hotkey let go (its release told).
    void letGoHotkeys()
    {
        std::vector<std::string> ids;
        for (const auto& h : heldKeys_) {
            ids.push_back(h.id);
        }
        for (const auto& h : heldPads_) {
            ids.push_back(h.id);
        }
        heldKeys_.clear();
        heldPads_.clear();
        if (ui_) {
            for (const auto& id : ids) {
                ui_->hotkey(id, false);
            }
        }
    }

    /// A key for a hotkey: its press (no chat or console line open), or the release of a held one.
    bool hotkeyEvent(App& app, const SDL_Event& event)
    {
        if (event.type != SDL_EVENT_KEY_DOWN && event.type != SDL_EVENT_KEY_UP) {
            return false;
        }
        if (heldKeys_.empty() && ui_->hotkeys().empty()) {
            return false;
        }
        const auto code = InputBindings::keyCode(event.key.scancode);
        if (!code) {
            return false;
        }
        const auto held = std::ranges::find(heldKeys_, *code, &HeldKey::code);
        if (event.type == SDL_EVENT_KEY_UP) {
            if (held == heldKeys_.end()) {
                return false;
            }
            const std::string id = held->id;
            heldKeys_.erase(held);
            ui_->hotkey(id, false);
            return true;
        }
        if (held != heldKeys_.end()) {
            return true; // (its repeats)
        }
        if (event.key.repeat || lineTyped(app)) {
            return false;
        }
        const nox::config::KeyName* k = nox::config::findKey(*code);
        if (!k) {
            return false;
        }
        for (const auto& h : ui_->hotkeys()) {
            if (!h.boundKey.empty() && h.boundKey == k->name) {
                if (app.input && !modkeys::keyUser(*code, app.input->config(), app.macros, app.modAbilityKeys).empty()) {
                    return false; // (the player's since it was given: a console bind's macro, the strip's key; theirs)
                }
                heldKeys_.push_back({*code, h.id});
                ui_->hotkey(h.id, true);
                return true;
            }
        }
        return false;
    }

    // ---- (client level 17) the script mode's particles and lights (ScriptUiClient::fx), whatever
    // the UI: drawn over the scene with the game's own effects, through the fx shaders.
public:
    void drawEffects(App& app, SDL_Renderer* renderer, bool bloom) override
    {
        if (!ui_ || !app.live) {
            return;
        }
        const nox::modes::script::FxSim& fx = ui_->fx();
        const auto particles = fx.particles();
        if (particles.empty()) {
            return;
        }
        using nox::modes::script::FxSim;
        using Look = nox::modes::script::uimsg::FxLook;
        const Camera& cam = app.camera;
        const bool smooth = fxdraw::smoothOn();
        const bool glows = smooth && fxdraw::smooth().glow;
        const auto& emitters = fx.emitters();
        SDL_BlendMode was = SDL_BLENDMODE_BLEND;
        SDL_GetRenderDrawBlendMode(renderer, &was);
        for (const FxSim::Particle& p : particles) {
            const auto& e = emitters[p.slot].spec;
            const auto c = FxSim::colourAt(e, p);
            if (c[3] == 0) {
                continue;
            }
            const float size = FxSim::sizeAt(e, p);
            const float x = p.x, y = p.y - p.z;
            if (x + size < cam.left() || x - size > cam.right() || y + size < cam.top() || y - size > cam.bottom()) {
                continue;
            }
            const bool additive = (e.flags & nox::modes::script::uimsg::kFxAdditive) != 0;
            SDL_Texture* image = e.look == Look::Image ? textureOf(renderer, e.asset) : nullptr;
            const Look look = e.look == Look::Image && !image ? Look::Glow : e.look; // (a picture it hasn't: a glow)
            if (bloom && look != Look::Glow && look != Look::Line && !additive) {
                continue; // (the bloom: what shines)
            }
            const SDL_Color colour{c[0], c[1], c[2], c[3]};
            const SDL_FPoint at = fxdraw::detail::toScreen(cam, x, y);
            const float r = size / 2 * cam.zoom;
            switch (look) {
            case Look::Glow:
                if (glows) {
                    fxGlows_.add(at, {1, 0}, r, r, colour);
                } else {
                    fxAdded_.push_back({at, r, colour});
                }
                break;
            case Look::Dot:
                if (smooth) {
                    (additive ? fxDotsAdded_ : fxDots_).add(at, {1, 0}, r, r, colour);
                } else {
                    (additive ? fxAdded_ : fxBlended_).push_back({at, r, colour});
                }
                break;
            case Look::Puff:
                if (fxdraw::anyPuffsOn()) {
                    fxdraw::puff(renderer, cam, x, y, size / 2, colour, p.seed);
                } else {
                    (additive ? fxAdded_ : fxBlended_).push_back({at, r, colour});
                }
                break;
            case Look::Line: {
                const SDL_FPoint from{p.px, p.py - p.pz};
                if (fxdraw::glowLinesOn() && app.white) {
                    fxdraw::glowLine(renderer, cam, app.white, from, {x, y}, colour, std::max(1.0f, size / 2), c[3]);
                } else {
                    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_ADD);
                    fxdraw::line(renderer, cam, from, {x, y}, colour);
                }
                break;
            }
            case Look::Image: {
                const SDL_FRect dst{at.x - r, at.y - r, 2 * r, 2 * r};
                SDL_SetTextureColorMod(image, c[0], c[1], c[2]);
                SDL_SetTextureAlphaMod(image, c[3]);
                SDL_SetTextureBlendMode(image, additive ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_BLEND);
                SDL_RenderTexture(renderer, image, nullptr, &dst);
                // (The texture as the UI's images draw it again.)
                SDL_SetTextureColorMod(image, 255, 255, 255);
                SDL_SetTextureAlphaMod(image, 255);
                SDL_SetTextureBlendMode(image, SDL_BLENDMODE_BLEND);
                break;
            }
            }
        }
        if (glows) {
            fxGlows_.draw(renderer, fxdraw::smooth().glow, SDL_BLENDMODE_ADD);
        }
        if (smooth) {
            fxDots_.draw(renderer, fxdraw::smooth().disc, SDL_BLENDMODE_BLEND);
            fxDotsAdded_.draw(renderer, fxdraw::smooth().disc, SDL_BLENDMODE_ADD);
        }
        // (Without the shaders: squares, added or blended.)
        for (auto* list : {&fxBlended_, &fxAdded_}) {
            SDL_SetRenderDrawBlendMode(renderer, list == &fxAdded_ ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_BLEND);
            for (const PlainDot& d : *list) {
                SDL_SetRenderDrawColor(renderer, d.colour.r, d.colour.g, d.colour.b, d.colour.a);
                const SDL_FRect box{d.at.x - d.r, d.at.y - d.r, 2 * d.r, 2 * d.r};
                SDL_RenderFillRect(renderer, &box);
            }
            list->clear();
        }
        SDL_SetRenderDrawBlendMode(renderer, was);
    }

    void addLights(App& app, std::vector<LightSource>& out) override
    {
        if (!ui_ || !app.live) {
            return;
        }
        ui_->fx().litPoints(SDL_GetTicks(), lightWhere_, lit_);
        for (const auto& l : lit_) {
            LightSource s;
            s.x = l.x;
            s.y = l.y;
            s.intensity = l.intensity;
            s.color = {l.r, l.g, l.b};
            s.flicker = l.flicker;
            s.seed = l.seed;
            s.reach = l.reach;
            out.push_back(s);
        }
    }

private:
    struct PlainDot {
        SDL_FPoint at;
        float r = 0;
        SDL_Color colour{};
    };
    fxdraw::detail::QuadBatch fxGlows_, fxDots_, fxDotsAdded_; ///< (kept: no allocation a frame once grown)
    std::vector<PlainDot> fxBlended_, fxAdded_;
    std::vector<nox::modes::script::FxSim::LitPoint> lit_;
    /// Where a light's thing is drawn (its smoothed place), for the lights that follow one.
    nox::modes::script::FxSim::Where lightWhere_ = [this](std::uint16_t code) -> std::optional<std::pair<float, float>> {
        if (!app_.live) {
            return std::nullopt;
        }
        const auto* d = app_.live->client().world().drawable(code);
        if (!d) {
            return std::nullopt;
        }
        const auto p = app_.interpolator.position(code, *d);
        return std::pair{p.x, p.y};
    };
};

} // namespace

void registerScriptModeUi(std::vector<ModeUiEntry>& entries)
{
    ModeUiEntry e;
    e.modeId = "@script-ui"; // (not a registered mode: every script mode's, by its server's UI)
    e.make = [](App& app) { return std::make_unique<ScriptModeUi>(app); };
    e.makeSide = [](nox::client::HeadlessClient& c) { return std::make_unique<ScriptUiClient>(c); };
    entries.push_back(std::move(e));
}

} // namespace noxsdl

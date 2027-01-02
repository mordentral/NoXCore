// The 3D view's place in noxsdl's frame (view3d_app.hpp).
#include "view3d_app.hpp"

#include "app.hpp"
#include "contact_shade.hpp"
#include "dynamic_lighting.hpp"
#include "input.hpp"
#include "pad/pad_play.hpp"
#include "pad/pad_remap.hpp"
#include "minimap.hpp"
#include "noxcore/modes/script/script_ui.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace noxsdl {

namespace {

// The weather the place has, for the sky: a script mode's (WeatherFx's reading of it), or the console's.
View3D::Frame::Air airOf(const App& app)
{
    namespace wx = nox::modes::script::weather;
    static const wx::Told kNone{};
    const wx::Told* from = app.live && app.scriptUi ? &app.scriptUi->weather() : &kNone;
    if (app.weatherHere) {
        from = &*app.weatherHere;
    }
    const wx::Told& told = *from;
    View3D::Frame::Air air;
    air.serial = told.serial;
    if (app.weatherEffects == static_cast<int>(WeatherFx::Level::Off)) {
        return air;
    }
    air.fade = static_cast<float>(told.fade) / 30;
    const float much = static_cast<float>(told.state.strength) / 255;
    sky::Weather& w = air.weather;
    w.rain = told.state.kind == wx::Kind::Rain || told.state.kind == wx::Kind::Storm ? much : 0.0f;
    w.storm = told.state.kind == wx::Kind::Storm ? much : 0.0f;
    w.snow = told.state.kind == wx::Kind::Snow ? much : 0.0f;
    w.fog = told.state.kind == wx::Kind::Fog ? much : 0.0f;
    // (Clockwise from north, as the map lies.)
    const float way = static_cast<float>(told.state.windAngle) / 65536 * 2 * std::numbers::pi_v<float>;
    const float speed = static_cast<float>(told.state.windSpeed) / 255;
    w.windX = std::sin(way) * speed;
    w.windY = -std::cos(way) * speed;
    w.still = app.weatherEffects == static_cast<int>(WeatherFx::Level::Reduced);
    if (app.weather) {
        air.haze = app.weather->air(dynamicLightOn(app));
        air.dust = app.weather->dust();
    }
    if (app.weather && app.lighting) {
        air.fair = app.weather->fair();
        const float falls = app.weather->lightningWay();
        air.flash = sky::Flash{app.weather->lightning(), -std::sin(falls), -std::cos(falls)};
    }
    return air;
}

// What the 2D view's scene goes by, and what's drawn under and over it by others than the 3D view.
void fromAbove(App& app, View3D::Frame& frame, LightMap* light, SightMap* sight)
{
    frame.mask = sight;
    app.view->setFadeObjects(app.fadeObjects);
    std::optional<SDL_FPoint> self;
    if (app.live) {
        if (const auto* own = app.live->client().world().drawable(app.live->client().netCode())) {
            const auto at = app.interpolator.position(app.live->client().netCode(), *own);
            self = SDL_FPoint{at.x, at.y};
        }
    }
    app.view->setSortSelf(self);
    if (app.effects) {
        app.effects->setSceneDraw(sight, app.renderGlow, app.fadeObjects);
        app.effects->setLight(light);
    }
    frame.onFloor = [&app](const Camera& floor) {
        // (They draw by the app's camera: the floor's for the while.)
        const Camera own = std::exchange(app.camera, floor);
        drawHoverRing(app);
        if (app.live) {
            for (auto& [id, ui] : app.modeUis) {
                ui->drawFloor(app, app.renderer);
            }
        }
        app.camera = own;
    };
    frame.over = [&app, sight](bool bloom) {
        if (!app.effects) {
            return;
        }
        app.effects->drawParticles(app.renderer, app.camera, sight, app.renderGlow, !bloom, bloom);
        if (app.live) {
            for (auto& [id, ui] : app.modeUis) {
                ui->drawEffects(app, app.renderer, bloom);
            }
        }
    };
}

} // namespace

Camera sightCamera(App& app)
{
    static constexpr float kSoloReach = 1000; // units each way
    Camera camera = app.camera;
    const bool wide = app.live && !app.replay && app.view3d.active() && app.view3d.above() == 0 && soloGame(app);
    if (wide) {
        const int least = static_cast<int>(2 * kSoloReach * camera.zoom);
        camera.viewWidth = std::max(camera.viewWidth, least);
        camera.viewHeight = std::max(camera.viewHeight, least);
    }
    if (app.host && app.host->soloSightTold != wide) {
        app.host->soloSightTold = wide;
        app.host->post([wide](nox::server::GameHost& g) { g.setSoloSight(wide ? kSoloReach : 0.0f); });
    }
    return camera;
}

void drawWorld3D(App& app, LightMap* light, std::span<const MapView::SceneSprite> extra,
                 const std::set<std::uint32_t>& liveCodes, SightMap* sight)
{
    // The ring under what the crosshair is on, on its floor (only while it aims); from above, the 2D view's.
    // (All the way above they're drawn as the 2D view draws them: fromAbove.)
    const bool firstPerson = app.view3d.active();
    const bool ringed = !app.view3d.flat() && (!firstPerson || app.view3d.looking());
    app.view3d.setRings(ringed ? hoverRing(app) : std::nullopt,
                        ringed && !firstPerson ? padInteractRing(app) : std::nullopt);
    static const int kActionControl = InputBindings::control("Action"); // (its place in the control table)
    // In a game, release builds hold it to the 2D view's sight: nothing it hides (behind
    // sight blockers, past the screen's edge) is drawn in 3D either.
#ifdef NOX_NO_TEST_COMMANDS
    SightMap* const sight3d = sight;
#else
    SightMap* const sight3d = app.view3dSight || !firstPerson || app.view3d.above() > 0 ? sight : nullptr;
#endif
    // The eye where we are, not on the 2D view's whole screen pixels (its camera is rounded so
    // the floor and sprites scroll in step): a first-person eye stepping a pixel at a time
    // jitters. Only in first person, and while the camera is ours (a replay's or a mode's own view keeps its own).
    Camera eye = app.camera;
    bool ours = false;
    if (app.live && !app.replay && firstPerson) {
        if (const auto pos = app.interpolator.camera();
            pos && std::abs(std::round(pos->x * eye.zoom) / eye.zoom - eye.x) < 0.01f &&
            std::abs(std::round(pos->y * eye.zoom) / eye.zoom - eye.y) < 0.01f) {
            eye.x = pos->x;
            eye.y = pos->y;
            ours = true;
        }
    }
    View3D::Frame frame3d{app.renderer, *app.view, *app.sprites, app.live ? eye : app.camera, light, extra,
                          app.live ? &liveCodes : nullptr, app.live ? &app.live->client() : nullptr,
                          app.art.get(), &app.modifiers,
                          app.live ? app.interpolator.gameTime() : static_cast<double>(SDL_GetTicks()) * 30 / 1000,
                          // (A stock server's places for us are even, ours whole.)
                          !ours || app.live->client().exactPlaces() ? 0.0f : app.live->extended() ? 0.5f : 1.0f, app.smoothing == 1 || app.smoothing == 2,
                          app.input && app.input->held(kActionControl), app.effects.get(), sight3d};
    frame3d.bloom = app.bloom.get();
    const Camera seen = sightCamera(app);
    frame3d.seen = &seen;
    if (app.live) {
        // Our own player, for the eye's height: its height, its type, and its animation as
        // they're drawn.
        const auto& client = app.live->client();
        const auto& drawables = client.world().drawables();
        if (const auto it = drawables.find(client.netCode()); it != drawables.end()) {
            View3D::Frame::Self self;
            self.z = app.interpolator.position(it->first, it->second).z;
            self.typeId = it->second.typeId;
            if (const auto track = app.animTracks.find(it->first); track != app.animTracks.end()) {
                self.animState = track->second.state;
                self.animStart = track->second.start;
            }
            frame3d.self = self;
        }
        frame3d.animStart = [&app](std::uint16_t netCode) {
            const auto track = app.animTracks.find(netCode);
            return track != app.animTracks.end() ? track->second.start : 0.0;
        };
    }
    if (light) {
        // (A ride's old place lit as the light map above, over its own area; our own light, a glow,
        // where we were.)
        frame3d.lightAt = [&app, &liveCodes](LightMap& map, const Camera& area) {
            std::vector<LightSource> lights = frameLights(app, liveCodes, nullptr, &area);
            for (auto& l : lights) {
                if (app.live && l.seed == app.live->client().netCode()) {
                    l.x = area.x;
                    l.y = area.y;
                }
            }
            map.build(area, app.ambient.value_or(app.view->ambientAt(area.x, area.y)), lights,
                      app.live ? gameFrame(app) : viewerFrame(app));
        };
    }
    if (light && light3D(app, liveCodes, sight3d)) {
        frame3d.bounce = app.dynamic.bounceLight.get();
        if (app.dynamic.contactShade) {
            frame3d.shade = [&app](const Camera& floor) {
                app.dynamic.contactShade->draw(app.renderer, floor, app.dynamic.occluders.walls(), app.dynamic.occluders.standing(), app.light);
            };
        }
        frame3d.shadows = View3D::Frame::Shadows{lightshadow::deep(app.dynamic.shadowDarkness), app.dynamic.looks.sun, app.dynamic.looks.relief,
                                                 app.ambient.value_or(app.view->ambientAt(app.camera.x, app.camera.y)),
                                                 !app.view3d.flat() ? app.view3d.skyCover() : app.weather ? app.weather->cover() : 0.0f};
    }
    if (app.view3d.above() > 0) {
        fromAbove(app, frame3d, light, sight3d);
    }
    frame3d.air = airOf(app);
    app.view3d.draw(frame3d);
    if (app.view3d.flat()) {
        // The names and what else the 2D scene writes over its things.
        for (const auto& e : extra) {
            if (e.words && app.view3d.shows(e)) {
                e.draw(app.renderer, app.camera);
            }
        }
        if (app.live && app.minimap) {
            // (The map's own obelisks that were drawn go on the minimap, as in the 2D view.)
            for (const std::uint32_t extent : app.view->drawnMarkers()) {
                app.minimap->markDrawn(static_cast<std::uint16_t>(extent | 0x8000u));
            }
        }
        drawAir(app, light, sight, app.weather.get());
    } else if (app.live && labelsShown(app)) {
        // In first and third person: the names and marks over the others, each where its thing's seen. (Not our own name.)
        constexpr float kHead = 53, kOverIt = 3; // (the 2D view's names are as low as a head seen from above lets them be)
        for (const auto& e : extra) {
            if (!e.draw || !(e.words || e.overhead) || !app.view3d.shows(e) || (e.words && e.fadeSelf)) {
                continue;
            }
            if (const auto camera = labelCamera(app, e.lightX, e.lightY, e.sightZ, e.sightArt && !e.words ? e.sightArt->zSizeMax : kHead, e.words ? kOverIt : 0.0f)) {
                const Camera own = std::exchange(app.camera, *camera); // (they draw by the app's)
                e.draw(app.renderer, app.camera);
                app.camera = own;
            }
        }
    }
}

bool labelsShown(const App& app)
{
    return app.view3d.flat() || (app.view3d.active() && app.view3d.above() <= 0);
}

std::optional<Camera> labelCamera(const App& app, float x, float y, float z, float up, float over)
{
    if (app.view3d.flat()) {
        return app.camera;
    }
    const auto at = app.view3d.onScreen(x, y, z + up + over);
    if (!at) {
        return std::nullopt;
    }
    Camera camera = app.camera;
    camera.zoom = std::clamp(app.view3d.pixelsAUnit(x, y), app.camera.zoom * 0.5f, app.camera.zoom);
    const float halfWide = static_cast<float>(camera.viewWidth) / 2, halfHigh = static_cast<float>(camera.viewHeight) / 2;
    camera.x = x + (halfWide - at->x) / camera.zoom;
    camera.y = y - z - up + (halfHigh - at->y) / camera.zoom;
    return camera;
}

bool view3dOwnKey(App& app, std::uint32_t code)
{
    std::string control;
    if (!app.view3d.keyPastWindows(code, control)) {
        return false;
    }
    if (!control.empty()) {
        liveControls(app, {control});
    }
    return true;
}

bool view3dToggleKey(App& app, std::uint32_t code)
{
    if (app.view3d.keys()[static_cast<std::size_t>(view3dkeys::Control::Toggle)][0] != code) {
        return false;
    }
    app.view3d.setEnabled(!app.view3d.enabled());
    app.extrasToWrite = currentExtras(app); // (kept, as Options' Art box keeps it)
    app.extrasChangedMs = SDL_GetTicks();
    return true;
}

void view3dKeyRows(const view3dkeys::Keys& keys, std::vector<modkeys::Row>& rows)
{
    const std::array<const std::string*, view3dkeys::kWalks> walks{
        &NOX_TR("input.view3d_forward", "Walk Forward"), &NOX_TR("input.view3d_back", "Walk Back"),
        &NOX_TR("input.view3d_left", "Walk Left"), &NOX_TR("input.view3d_right", "Walk Right")};
    for (std::size_t i = 0; i < view3dkeys::kCount; ++i) {
        modkeys::Row row;
        row.setting = view3dkeys::settingName({i, 0});
        row.section = NOX_TR("input.view3d_section", "3D View");
        row.key = keys[i][0];
        if (i == static_cast<std::size_t>(view3dkeys::Control::Toggle)) { // (one key, its own everywhere)
            row.title = NOX_TR("input.view3d_toggle", "3D View On/Off");
            rows.push_back(std::move(row));
            continue;
        }
        row.title = i < view3dkeys::kWalks ? *walks[i] : pad::actionTitle(view3dkeys::gameControl(i));
        row.apart = modkeys::Row::Apart{.setting2 = view3dkeys::settingName({i, 1}),
                                        .key2 = keys[i][1],
                                        .usual = view3dkeys::defaults()[i],
                                        .held = i < view3dkeys::kWalks};
        rows.push_back(std::move(row));
    }
}

} // namespace noxsdl

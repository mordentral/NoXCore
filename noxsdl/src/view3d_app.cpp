// The 3D view's place in noxsdl's frame (view3d_app.hpp).
#include "view3d_app.hpp"

#include "app.hpp"
#include "input.hpp"

namespace noxsdl {

void drawWorld3D(App& app, LightMap* light, std::span<const MapView::SceneSprite> extra,
                 const std::set<std::uint32_t>& liveCodes, const SightMap* sight)
{
    // The 3D model pack (models3d.nxm), looked for once: beside noxcore.exe, else in the game folder.
    static bool modelPackLooked = false;
    if (!modelPackLooked) {
        modelPackLooked = true;
        const char* base = SDL_GetBasePath();
        const std::filesystem::path candidates[2] = {
            base ? std::filesystem::path(reinterpret_cast<const char8_t*>(base)) / "models3d.nxm" : std::filesystem::path(),
            app.gameDir / "models3d.nxm"};
        app.view3d.findModelPack(candidates);
    }
    // The ring under what the crosshair is on, on its floor (only while it aims).
    app.view3d.setRing(app.view3d.looking() ? hoverRing(app) : std::nullopt);
    static const int kActionControl = InputBindings::control("Action"); // (its place in the control table)
    // In a game, release builds hold it to the 2D view's sight: nothing it hides (behind
    // sight blockers, past the screen's edge) is drawn in 3D either.
#ifdef NOX_NO_TEST_COMMANDS
    const SightMap* sight3d = sight;
#else
    const SightMap* sight3d = app.view3dSight ? sight : nullptr;
#endif
    // The eye where we are, not on the 2D view's whole screen pixels (its camera is rounded so
    // the floor and sprites scroll in step): a first-person eye stepping a pixel at a time
    // jitters. Only while the camera is ours (a replay's or a mode's own view keeps its own).
    Camera eye = app.camera;
    if (app.live && !app.replay) {
        if (const auto pos = app.interpolator.camera();
            pos && std::abs(std::round(pos->x * eye.zoom) / eye.zoom - eye.x) < 0.01f &&
            std::abs(std::round(pos->y * eye.zoom) / eye.zoom - eye.y) < 0.01f) {
            eye.x = pos->x;
            eye.y = pos->y;
        }
    }
    View3D::Frame frame3d{app.renderer, *app.view, *app.sprites, app.live ? eye : app.camera, light, extra,
                          app.live ? &liveCodes : nullptr, app.live ? &app.live->client() : nullptr,
                          app.art.get(), &app.modifiers,
                          app.live ? app.interpolator.gameTime() : static_cast<double>(SDL_GetTicks()) * 30 / 1000,
                          app.input && app.input->held(kActionControl), app.effects.get(), sight3d};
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
    app.view3d.draw(frame3d);
}

} // namespace noxsdl

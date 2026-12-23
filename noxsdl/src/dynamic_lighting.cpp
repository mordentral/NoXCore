// Dynamic shadows' part of a frame (dynamic_lighting.hpp).
#include "dynamic_lighting.hpp"

#include "air_light.hpp"
#include "app.hpp"
#include "bounce_light.hpp"
#include "contact_shade.hpp"
#include "gpu_shaders.hpp"
#include "ground_mist.hpp"
#include "light_mood.hpp"
#include "light_receivers.hpp"
#include "relief.hpp"
#include "sight.hpp"
#include "sun.hpp"
#include "weather.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

namespace noxsdl {

DynamicLighting::DynamicLighting() = default;
DynamicLighting::~DynamicLighting() = default;

void DynamicLighting::makeLooks(SDL_Renderer* renderer, GpuShaders& shaders, SDL_Texture* white)
{
    airLight = std::make_unique<AirLight>(shaders.haze(), shaders.blur(), white);
    contactShade = std::make_unique<ContactShade>(renderer, shaders, white);
    relief = std::make_unique<Relief>(renderer, shaders);
    bounceLight = std::make_unique<BounceLight>(renderer, shaders);
    groundMist = std::make_unique<GroundMist>(renderer, shaders);
    sun = std::make_unique<Sun>(renderer, shaders);
}

void DynamicLighting::releaseGpu()
{
    airLight.reset();
    contactShade.reset();
    relief.reset();
    bounceLight.reset();
    groundMist.reset();
    sun.reset();
}

void DynamicLighting::clear()
{
    heldLights.clear();
    fireLights.clear();
    manaLights.clear();
    autoAmbient.clear();
}

bool dynamicShadowsOn(const App& app) { return app.lighting && app.light.perPixel() && app.light.shadows() && !app.view3d.active(); }

Rgb dynamicAmbient(App& app, Rgb map)
{
    if (!dynamicShadowsOn(app)) {
        return map;
    }
    DynamicLighting& d = app.dynamic;
    Rgb ambient = map;
    if (d.autoAmbientOn) {
        const Camera& at = app.camera;
        ambient = d.autoAmbient.step(map, app.view->lamplight().at(at.x, at.y), at.x, at.y, app.view->time());
    } else {
        for (auto& c : ambient) {
            c = static_cast<std::uint8_t>((c * d.ambientLight + 50) / 100);
        }
    }
    return d.looks.mood ? mood::cool(ambient) : ambient;
}

void dynamicLights(App& app, std::vector<LightSource>& lights, Rgb mapAmbient, Rgb ambient, const WeatherFx* weather)
{
    DynamicLighting& d = app.dynamic;
    const bool on = dynamicShadowsOn(app);
    const double time = app.view->time();
    if (on) {
        burnEvenly(lights, time);
        d.fireLights.add(lights, time, app.camera, [&app](lightshadow::Point a, lightshadow::Point b) { return wallBetween(*app.view, app.things, a, b); });
        d.manaLights.update(lights, app.view->crystalLights(), time, app.camera);
    } else {
        d.fireLights.clear();
        d.manaLights.clear();
    }
    const bool mood = on && d.looks.mood;
    app.light.setHot(mood ? mood::kHot : 0);
    if (mood) {
        mood::warm(lights, time);
    }
    Sun* const sun = on && d.looks.sun ? d.sun.get() : nullptr;
    if (sun) {
        const auto& sky = app.view->openSky(); // (worked out here if it's not yet, and its number with it)
        sun->begin(mapAmbient, ambient, weather ? weather->cover() : 0, time, sky, app.view->openSkySerial());
    }
    app.light.setSun(sun && sun->shines() ? sun : nullptr);
    app.light.setAir(on && weather ? weather->haze() : 0, on && weather ? weather->flash() : std::nullopt);
}

namespace {

/// This frame's shadows for the lights LightMap::build was given.
void buildShadows(App& app, const std::set<std::uint32_t>& liveCodes, const SightMap* sight, std::vector<MapView::SceneSprite>& extra)
{
    // What's in the lights' way, and in view.
    const Camera& camera = app.camera;
    std::array<float, 4> area{camera.left(), camera.top(), camera.right(), camera.bottom()};
    const auto lit = app.light.pickShadowed();
    if (lit) {
        area = {std::min(area[0], (*lit)[0]), std::min(area[1], (*lit)[1]), std::max(area[2], (*lit)[2]), std::max(area[3], (*lit)[3])};
    }
    const auto fromOutside = [&](float units) {
        area = {std::min(area[0], camera.left() - units), std::min(area[1], camera.top() - units), std::max(area[2], camera.right() + units),
                std::max(area[3], camera.bottom() + units)};
    };
    if (app.light.sky()) {
        fromOutside(SkyLight::kHighest * 1.6f); // (Lightning throws every shadow the same way, from outside the view too.)
    }
    if (app.light.sun()) {
        fromOutside(Sun::kFrom);
    }
    const bool contact = app.dynamic.looks.contact && app.dynamic.contactShade;
    if (contact) {
        fromOutside(ContactShade::kWallReach); // (The walls just outside the view shade the floor in it.)
    }
    LightOccluders& occluders = app.dynamic.occluders;
    ShadowOutlines& outlines = app.dynamic.outlines;
    occluders.gather(app, liveCodes, sight, area);
    app.light.buildShadows(occluders.walls(), occluders.casters(), &outlines, occluders.highWalls());
    outlines.draw(app.renderer, app.light.outlineAtlas());
    // After the floor's own things (rugs, plates), before the walls and what stands (scene::groups);
    // placed at the eye, always in sight.
    MapView::SceneSprite contacts;
    contacts.sortY = -MapView::kBelow * 0.6f;
    contacts.lightX = sight ? static_cast<float>(sight->region().eyeX()) : camera.x;
    contacts.lightY = sight ? static_cast<float>(sight->region().eyeY()) : camera.y;
    contacts.draw = [&app, contact](SDL_Renderer* renderer, const Camera& at) {
        if (contact) {
            app.dynamic.contactShade->draw(renderer, at, app.dynamic.occluders.walls(), app.dynamic.occluders.standing());
        }
        app.dynamic.occluders.drawContacts(renderer, at);
    };
    extra.push_back(std::move(contacts));
}

} // namespace

void beginDynamicLighting(App& app, const std::set<std::uint32_t>& liveCodes, const SightMap* sight, std::vector<MapView::SceneSprite>& extra)
{
    DynamicLighting& d = app.dynamic;
    const bool on = dynamicShadowsOn(app);
    app.view->setWithoutShadows(on);
    if (on) {
        buildShadows(app, liveCodes, sight, extra);
    }
    BounceLight* const bounce = on && d.looks.bounce ? d.bounceLight.get() : nullptr;
    if (bounce) {
        bounce->begin(d.occluders.walls());
    }
    app.light.setBounce(bounce);
    app.view->setBounce(bounce);
    app.view->setRelief(on && d.looks.relief ? d.relief.get() : nullptr);
}

void drawRelief(App& app)
{
    DynamicLighting& d = app.dynamic;
    if (d.relief && d.looks.relief && dynamicShadowsOn(app)) {
        d.relief->draw(app.renderer, app.camera, app.light, d.looks.bounce ? d.bounceLight.get() : nullptr);
    }
}

void drawAir(App& app, LightMap* light, const SightMap* sight, WeatherFx* weather)
{
    DynamicLighting& d = app.dynamic;
    AirLight* const airLight = d.airLight.get();
    const bool on = dynamicShadowsOn(app);
    if (airLight) {
        airLight->begin(sight);
    }
    if (on && d.looks.mist && d.groundMist && airLight) {
        d.groundMist->draw(app.renderer, app.camera, *light, *airLight, app.view->time(), weather ? weather->air(true).thick : 0);
    }
    if (!weather) {
        return;
    }
    const AirLight::Haze haze = weather->air(on);
    const Rgb ambient = light ? light->ambient() : Rgb{255, 255, 255};
    SDL_Texture* softened = nullptr;
    if (airLight) {
        if (light && weather->drawn() && (on || haze.thick > 0)) {
            softened = airLight->soften(app.renderer, app.camera, *light);
        }
        airLight->draw(app.renderer, app.camera, haze, softened, ambient);
    }
    weather->draw(app.renderer, app.camera, light != nullptr, sight, on ? softened : nullptr, ambient);
}

} // namespace noxsdl

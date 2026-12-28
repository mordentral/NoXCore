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
#include <ranges>
#include <utility>

namespace noxsdl {

DynamicLighting::DynamicLighting() = default;
DynamicLighting::~DynamicLighting() = default;

void DynamicLighting::setGpu(SDL_Renderer* renderer, GpuShaders* shaders, SDL_Texture* white)
{
    renderer_ = renderer;
    shaders_ = shaders;
    white_ = white;
}

void DynamicLighting::keepLooks(App& app, bool on)
{
    // (What draws with one is told of it each frame, once this has been called: nothing's left with one that's gone.)
    app.light.setSun(nullptr);
    app.light.setBounce(nullptr);
    if (app.view) {
        app.view->setBounce(nullptr);
        app.view->setRelief(nullptr);
    }
    const auto keep = [&]<class Look>(std::unique_ptr<Look>& look, bool wanted, auto&&... with) {
        if (!wanted || !shaders_) {
            look.reset();
        } else if (!look) {
            look = std::make_unique<Look>(renderer_, *shaders_, with...);
        }
    };
    // (The 3D view has its own relief, and its own sun.)
    const bool flat = !app.view3d.drawsWorld();
    keep(contactShade, on && looks.contact, white_);
    keep(relief, on && flat); // (coloured light and molten rock are part of it)
    if (relief) {
        relief->setShapes(looks.relief);
    }
    keep(bounceLight, on && looks.bounce);
    keep(groundMist, on && (flat || app.view3d.flat()) && looks.mist);
    keep(sun, on && flat && looks.sun);
}

void DynamicLighting::keepAir(bool wanted)
{
    if (!wanted || !shaders_) {
        airLight.reset();
    } else if (!airLight) {
        airLight = std::make_unique<AirLight>(shaders_->haze(), shaders_->blur(), white_);
    }
}

void DynamicLighting::releaseGpu(App& app)
{
    keepLooks(app, false);
    keepAir(false);
}

void DynamicLighting::clear()
{
    heldLights.clear();
    fireLights.clear();
    manaLights.clear();
    autoAmbient.clear();
}

bool dynamicLightOn(const App& app) { return app.lighting && app.light.perPixel() && app.light.shadows(); }

bool dynamicShadowsOn(const App& app) { return dynamicLightOn(app) && !app.view3d.drawsWorld(); }

Rgb dynamicAmbient(App& app, Rgb map)
{
    if (!dynamicLightOn(app)) {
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
    const bool on = dynamicLightOn(app);
    d.keepLooks(app, on);
    const double time = app.view->time();
    if (on) {
        burnEvenly(lights, time);
        if (app.view3d.drawsWorld()) {
            // (Its shadow maps are kept while a flame stays where it is.)
            for (LightSource& l : lights | std::views::filter([](const LightSource& l) { return l.waver.has_value(); })) {
                l.waver->x = l.waver->y = 0;
            }
        }
        d.fireLights.add(lights, time, app.camera, [&app](lightshadow::Point a, lightshadow::Point b) { return wallBetween(*app.view, app.things, a, b); });
        d.manaLights.update(lights, app.view->crystalLights(), time, app.camera);
    } else {
        d.fireLights.clear();
        d.manaLights.clear();
    }
    const bool mood = on && d.looks.mood;
    app.light.setHot(mood ? mood::kHot : 0);
    app.light.setDarkness(d.shadowDarkness);
    if (mood) {
        mood::warm(lights, time);
    }
    Sun* const sun = d.sun.get();
    if (sun) {
        const auto& sky = app.view->openSky(); // (worked out here if it's not yet, and its number with it)
        sun->begin(mapAmbient, ambient, weather ? weather->cover() : 0, time, sky, app.view->openSkySerial(),
                   {app.camera.left() - LightMap::kViewMargin, app.camera.top() - LightMap::kViewMargin, app.camera.right() + LightMap::kViewMargin,
                    app.camera.bottom() + LightMap::kViewMargin});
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
    const bool contact = app.dynamic.contactShade != nullptr;
    if (contact) {
        fromOutside(ContactShade::kWallReach); // (The walls just outside the view shade the floor in it.)
    }
    LightOccluders& occluders = app.dynamic.occluders;
    ShadowOutlines& outlines = app.dynamic.outlines;
    occluders.gather(app, liveCodes, sight, area);
    app.light.buildShadows(occluders.walls(), occluders.casters(), &outlines, occluders.highWalls());
    outlines.draw(app.renderer, app.light.outlineAtlas(), app.light.shadowTableMade());
    if (!contact) {
        return;
    }
    // After the floor's own things (rugs, plates), before the walls and what stands (scene::groups);
    // placed at the eye, always in sight.
    MapView::SceneSprite contacts;
    contacts.sortY = -MapView::kBelow * 0.6f;
    contacts.lightX = sight ? static_cast<float>(sight->region().eyeX()) : camera.x;
    contacts.lightY = sight ? static_cast<float>(sight->region().eyeY()) : camera.y;
    contacts.draw = [&app](SDL_Renderer* renderer, const Camera& at) {
        app.dynamic.contactShade->draw(renderer, at, app.dynamic.occluders.walls(), app.dynamic.occluders.standing(), app.light);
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
    BounceLight* const bounce = on ? d.bounceLight.get() : nullptr;
    if (bounce) {
        bounce->begin(d.occluders.walls());
    }
    app.light.setBounce(bounce);
    app.view->setBounce(bounce);
    // (Only where there's something for it to show: without its shapes most places have none.)
    const bool shows = on && d.relief && (d.looks.relief || app.light.colouredIn(app.camera).w > 0 || app.view->moltenIn(app.camera));
    if (d.relief && !shows) {
        d.relief->begin();
    }
    app.view->setRelief(shows ? d.relief.get() : nullptr);
}

void drawRelief(App& app, const SightMap* sight)
{
    DynamicLighting& d = app.dynamic;
    if (d.relief && dynamicShadowsOn(app)) {
        d.relief->draw(app.renderer, app.camera, app.light, d.bounceLight.get(), sight ? sight->mask() : nullptr, *app.sprites);
    }
}

void drawAir(App& app, LightMap* light, const SightMap* sight, WeatherFx* weather)
{
    DynamicLighting& d = app.dynamic;
    const bool on = dynamicLightOn(app);
    const AirLight::Haze haze = weather ? weather->air(on) : AirLight::Haze{};
    d.keepAir((on && d.groundMist) || (weather && (weather->drawn() || haze.thick > 0)));
    AirLight* const airLight = d.airLight.get();
    if (airLight) {
        airLight->begin(sight);
    }
    if (on && d.groundMist && airLight) {
        d.groundMist->draw(app.renderer, app.camera, *light, *airLight, app.view->time(), weather ? weather->air(true).thick : 0);
    }
    if (!weather) {
        return;
    }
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

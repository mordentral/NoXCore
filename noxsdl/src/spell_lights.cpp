#include "spell_lights.hpp"

#include "app.hpp"
#include "missile_lights.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace noxsdl {

namespace {

/// Whether the server or an enchantment has set the drawable's light (Light, or an invulnerable one's blue).
bool lightSet(const nox::client::Drawable& d)
{
    constexpr std::uint32_t kEnchantLight = 1u << 15;
    constexpr std::uint32_t kEnchantBlueGlow = 1u << 23;
    return (d.buffs & (kEnchantBlueGlow | kEnchantLight)) || d.lightIntensity || d.lightColor;
}

/// How far a drawable's one-time animation has got (0-1), by the clock liveSprites plays it by; 0: not drawn yet.
float animationGone(const App& app, std::uint16_t netCode, const TypeArt& art)
{
    const auto track = app.animTracks.find(netCode);
    if (track == app.animTracks.end() || art.draw.animations.empty() || art.draw.animations.front().frames.empty()) {
        return 0;
    }
    const auto& animation = art.draw.animations.front();
    const double lasts = static_cast<double>(animation.frames.size()) * (animation.frameDelay + 1.0);
    return static_cast<float>(std::clamp((app.interpolator.gameTime() - track->second.start) / lasts, 0.0, 1.0));
}

} // namespace

SpellLights::SpellLights(App& app, const Camera& view, const SightMap* sight)
    : app_(app), view_(view), sight_(sight), on_(dynamicShadowsOn(app)), time_(app.interpolator.gameTime())
{
}

float SpellLights::in(float x, float y) const
{
    return std::min({x - view_.left(), view_.right() - x, y - view_.top(), view_.bottom() - y}) / LightSource::kFromEdge;
}

void SpellLights::fromEdge(std::vector<LightSource>& lights) const
{
    for (LightSource& l : lights) {
        if (l.fromEdge) {
            const float part = std::clamp(in(l.x, l.y), 0.0f, 1.0f);
            for (auto& c : l.color) {
                c = static_cast<std::uint8_t>(static_cast<float>(c) * part);
            }
        }
    }
}

bool SpellLights::seen(std::uint16_t netCode, const nox::client::Drawable& d, const TypeArt& art, float x, float y, float z) const
{
    return !sight_ || sight_->drawableSeenOnScreen(art, SightMap::liveKey(netCode), x, y, z, d.special.value_or(0), d.drawn);
}

void SpellLights::change(LightSource& light, std::uint16_t netCode, const nox::client::Drawable& d, const TypeArt& art, float x, float y, float z)
{
    landing_ = false;
    if (!on_ || light.intensity < 0 || lightSet(d)) {
        return;
    }
    light.unseen = light.fire && light.live && !seen(netCode, d, art, x, y, z);
    // A glowing missile lights more of its way than in the original, but only one that's seen on the screen, or its
    // light would tell of it first: more and more over its first units in from the edge. (`told`: gone out of sight,
    // it only fades out where it was last seen.)
    if ((art.classes & nox::things::ObjectClass::Missile) && !d.fade.told) {
        const float inside = in(x, y);
        const auto more = inside <= 0 ? std::nullopt : missileLight(art.name);
        const float own = std::min(light.intensity, LightSource::kMaxIntensity);
        if (more && more->intensity >= own && seen(netCode, d, art, x, y, z)) {
            const float part = std::min(inside, 1.0f);
            const Rgb to = more->color.value_or(light.color);
            for (std::size_t c = 0; c < to.size(); ++c) {
                light.color[c] = static_cast<std::uint8_t>(std::lerp(static_cast<float>(light.color[c]), static_cast<float>(to[c]), part));
            }
            light.intensity = std::lerp(own, more->intensity, part);
            light.height = art.z;
        }
    }
    if (light.intensity <= 0) {
        return;
    }
    // A meteor lights the ground more as it comes down, and a blast (its own, a powder barrel's) flares and dies away.
    constexpr float kLow = 40; // (a meteor's last two frames or so)
    const bool falling = art.updateFn == UpdateFn::Meteor;
    const float height = falling ? drawnHeight(app_, netCode, d, z) : 0;
    if (const auto now = falling ? std::optional(meteorGlow(height)) : blastLight(art.name, animationGone(app_, netCode, art))) {
        light.intensity = now->intensity;
        light.color = now->color.value_or(light.color);
        light.further = now->further;
        landing_ = falling && height < kLow;
        if (!falling) {
            blasts_.push_back({x, y});
        }
    }
}

bool SpellLights::hold(const LightSource& light, std::uint16_t netCode, const nox::client::Drawable& d, const TypeArt& art)
{
    const bool ball = on_ && art.updateFn == UpdateFn::DeathBall && !d.fade.told && !light.anti;
    if (!landing_ && !ball) {
        return false;
    }
    auto& held = app_.dynamic.heldLights;
    const auto before = std::ranges::find(held, netCode, &HeldLight::netCode);
    const double since = before != held.end() && before->since <= time_ ? before->since : time_;
    std::erase_if(held, [&](const HeldLight& h) { return h.netCode == netCode; });
    held.push_back({netCode, light, since, time_, ball});
    return true;
}

void SpellLights::finish(std::vector<LightSource>& lights)
{
    // The server takes a meteor away a game frame before its blast is there: its light stays till then, or
    // the ground would blink dark as it hits. A ball's comes up and dies away (ballGlow), but one gone out of sight
    // takes it along, as in the game.
    auto& held = app_.dynamic.heldLights;
    std::erase_if(held, [&](const HeldLight& h) {
        constexpr double kHeld = 2;
        constexpr float kNear = 8;
        if (!on_ || time_ < h.at) {
            return true;
        }
        if (h.ball) {
            return !ballGlow(h.at - h.since, time_ - h.at) || (time_ > h.at && app_.live->client().world().drawables().contains(h.netCode));
        }
        return time_ - h.at > kHeld ||
               std::ranges::any_of(blasts_, [&](const SDL_FPoint& b) { return std::hypot(b.x - h.light.x, b.y - h.light.y) < kNear; });
    });
    for (const HeldLight& h : held) {
        LightSource& light = lights.emplace_back(h.light);
        if (h.ball) {
            const BallGlow glow = ballGlow(h.at - h.since, time_ - h.at).value_or(BallGlow{});
            light.intensity = std::min(light.intensity, LightSource::kMaxIntensity) * glow.reach;
            for (auto& c : light.color) {
                c = static_cast<std::uint8_t>(static_cast<float>(c) * glow.brightness);
            }
        }
    }
}

} // namespace noxsdl

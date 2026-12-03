// A script mode's client-side effects as a client runs them (fx_sim.hpp).
#include "noxcore/modes/script/fx_sim.hpp"

#include <algorithm>
#include <cmath>

namespace nox::modes::script {

namespace {

constexpr float kFramesPerSecond = 30;
constexpr float kTurn = 6.28318530718f;
constexpr std::uint64_t kMaxStepMs = 100;

float uniform(std::minstd_rand& rng, float lo, float hi)
{
    if (hi <= lo) {
        return lo;
    }
    return lo + (hi - lo) * static_cast<float>(rng() - std::minstd_rand::min()) /
                    static_cast<float>(std::minstd_rand::max() - std::minstd_rand::min());
}

float framesToSeconds(int frames)
{
    return static_cast<float>(frames) / kFramesPerSecond;
}

std::uint64_t framesToMs(int frames)
{
    return static_cast<std::uint64_t>(frames) * 1000 / 30;
}

/// An emitter's seconds run at `nowMs` (its frames run when told counted in).
float runSeconds(const FxSim::Emitter& e, std::uint64_t nowMs)
{
    return nowMs > e.startMs ? static_cast<float>(nowMs - e.startMs) / 1000.0f : 0.0f;
}

} // namespace

FxSim::FxSim()
{
    emitters_.resize(uimsg::kMaxFxEmitters);
    particles_.reserve(uimsg::kMaxFxParticles);
    lights_.reserve(uimsg::kMaxFxLights);
}

std::size_t FxSim::emitterCount() const noexcept
{
    return static_cast<std::size_t>(std::ranges::count_if(emitters_, [](const Emitter& e) { return e.used; }));
}

const FxSim::Emitter* FxSim::find(std::uint16_t id) const noexcept
{
    const auto it = std::ranges::find_if(emitters_, [&](const Emitter& e) { return e.used && e.spec.id == id; });
    return it != emitters_.end() ? &*it : nullptr;
}

void FxSim::emitter(const uimsg::FxEmitter& in, std::uint64_t nowMs)
{
    const uimsg::FxEmitter spec = uimsg::boundedFx(in);
    if (spec.id == 0) {
        return;
    }
    auto it = std::ranges::find_if(emitters_, [&](const Emitter& e) { return e.used && e.spec.id == spec.id; });
    if (it == emitters_.end()) {
        it = std::ranges::find_if(emitters_, [](const Emitter& e) { return !e.used; });
        if (it == emitters_.end()) {
            return; // (kMaxFxEmitters: let go)
        }
        it->alive = 0;
    }
    Emitter& e = *it;
    const std::uint64_t ranMs = framesToMs(spec.elapsed);
    e.used = true;
    e.spec = spec;
    e.startMs = nowMs > ranMs ? nowMs - ranMs : 0;
    e.stopped = false;
    e.owed = 0;
    e.placed = false;
    e.rng.seed(static_cast<std::uint32_t>(spec.seed) * 2654435761u + spec.id + 1);
    // (Its burst at its start only: a client told it late has missed it.)
    if (spec.elapsed == 0 && spec.count > 0) {
        e.owed = static_cast<float>(spec.count);
    }
    if (!stepped_) {
        lastMs_ = nowMs;
    }
}

void FxSim::stop(std::uint16_t id, bool now)
{
    for (std::size_t i = 0; i < emitters_.size(); ++i) {
        Emitter& e = emitters_[i];
        if (!e.used || (id != 0 && e.spec.id != id)) {
            continue;
        }
        e.stopped = true;
        e.owed = 0;
        if (now) {
            std::erase_if(particles_, [&](const Particle& p) { return p.slot == i; });
            e.alive = 0;
        }
        if (e.alive == 0) {
            e.used = false;
        }
    }
}

void FxSim::light(const uimsg::FxLightSpec& in, std::uint64_t nowMs)
{
    const uimsg::FxLightSpec spec = uimsg::boundedFx(in);
    if (spec.id == 0) {
        return;
    }
    const std::uint64_t ranMs = framesToMs(spec.elapsed);
    const Light l{spec, nowMs > ranMs ? nowMs - ranMs : 0};
    if (const auto it = std::ranges::find(lights_, spec.id, [](const Light& x) { return x.spec.id; }); it != lights_.end()) {
        *it = l;
    } else if (lights_.size() < uimsg::kMaxFxLights) {
        lights_.push_back(l);
    }
}

void FxSim::lightOff(std::uint16_t id)
{
    if (id == 0) {
        lights_.clear();
        return;
    }
    std::erase_if(lights_, [&](const Light& l) { return l.spec.id == id; });
}

void FxSim::clear()
{
    for (Emitter& e : emitters_) {
        e = Emitter{};
    }
    particles_.clear();
    lights_.clear();
}

void FxSim::make(Emitter& e, int n)
{
    const uimsg::FxEmitter& s = e.spec;
    const auto slot = static_cast<std::uint8_t>(&e - emitters_.data());
    const float dir = static_cast<float>(s.direction) / 65536.0f * kTurn;
    const float arc = s.arc == uimsg::kFxAllRound ? kTurn : static_cast<float>(s.arc) / 65536.0f * kTurn;
    for (int i = 0; i < n && particles_.size() < uimsg::kMaxFxParticles; ++i) {
        Particle p;
        p.slot = slot;
        p.seed = static_cast<std::uint16_t>(e.rng());
        float x = e.x, y = e.y;
        float heading = dir + uniform(e.rng, -arc / 2, arc / 2);
        switch (s.shape) {
        case uimsg::FxShape::Ring: {
            // On the ring, flying out from it (its arc round the direction, as every shape's).
            const float a = s.arc == uimsg::kFxAllRound ? uniform(e.rng, 0, kTurn) : heading;
            x += std::cos(a) * s.radius;
            y += std::sin(a) * s.radius;
            heading = a;
            break;
        }
        case uimsg::FxShape::Line: {
            // Along the line from the point, its direction's way.
            const float t = uniform(e.rng, 0, 1) * s.length;
            x += std::cos(dir) * t;
            y += std::sin(dir) * t;
            if (s.radius > 0) {
                const float a = uniform(e.rng, 0, kTurn), d = std::sqrt(uniform(e.rng, 0, 1)) * s.radius;
                x += std::cos(a) * d;
                y += std::sin(a) * d;
            }
            break;
        }
        case uimsg::FxShape::Point:
        case uimsg::FxShape::Cone:
        default:
            if (s.radius > 0) {
                const float a = uniform(e.rng, 0, kTurn), d = std::sqrt(uniform(e.rng, 0, 1)) * s.radius;
                x += std::cos(a) * d;
                y += std::sin(a) * d;
            }
            break;
        }
        const float speed = uniform(e.rng, s.speedMin, s.speedMax);
        p.x = p.px = x;
        p.y = p.py = y;
        p.z = p.pz = s.z;
        p.vx = std::cos(heading) * speed;
        p.vy = std::sin(heading) * speed;
        p.vz = s.rise;
        p.life = std::max(1.0f / kFramesPerSecond, uniform(e.rng, framesToSeconds(s.lifeMin), framesToSeconds(s.lifeMax)));
        particles_.push_back(p);
        ++e.alive;
    }
}

void FxSim::step(std::uint64_t nowMs, const Where& where)
{
    if (!stepped_) {
        lastMs_ = nowMs;
        stepped_ = true;
    }
    const std::uint64_t dtMs = std::min(nowMs > lastMs_ ? nowMs - lastMs_ : 0, kMaxStepMs);
    lastMs_ = nowMs;
    const float dt = static_cast<float>(dtMs) / 1000.0f;
    // The particles moved and aged; the dead let go (swapped out: their order is no one's).
    for (std::size_t i = 0; i < particles_.size();) {
        Particle& p = particles_[i];
        p.age += dt;
        if (p.age >= p.life) {
            Emitter& e = emitters_[p.slot];
            e.alive = std::max(0, e.alive - 1);
            p = particles_.back();
            particles_.pop_back();
            continue;
        }
        const uimsg::FxEmitter& s = emitters_[p.slot].spec;
        p.px = p.x;
        p.py = p.y;
        p.pz = p.z;
        p.vz -= static_cast<float>(s.gravity) * dt;
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        p.z += p.vz * dt;
        if (p.z < 0) {
            p.z = 0; // (on the ground: it rests there)
            p.vz = 0;
        }
        ++i;
    }
    // The emitters: where each is, what it owes, its end.
    for (Emitter& e : emitters_) {
        if (!e.used) {
            continue;
        }
        const uimsg::FxEmitter& s = e.spec;
        const bool ending = !e.stopped && s.duration != 0 && runSeconds(e, nowMs) >= framesToSeconds(s.duration);
        if (!e.stopped && s.rate == 0 && e.owed <= 0) {
            e.stopped = true; // (a burst alone: done once made)
        }
        e.placed = true;
        if (s.follow != 0) {
            const auto at = where ? where(s.follow) : std::nullopt;
            e.placed = at.has_value();
            if (at) {
                e.x = at->first;
                e.y = at->second;
            }
        } else {
            e.x = s.x;
            e.y = s.y;
        }
        if (!e.stopped && s.rate > 0) {
            // (Owed for the part of this step it ran: from its start, to its end when it has one.)
            const std::uint64_t from = std::max(nowMs - dtMs, e.startMs);
            const std::uint64_t to = s.duration != 0 ? std::min(nowMs, e.startMs + framesToMs(s.duration)) : nowMs;
            if (to > from) {
                e.owed += static_cast<float>(s.rate) * static_cast<float>(to - from) / 1000.0f;
            }
        }
        if (ending) {
            e.stopped = true; // (after what its last part of a step owed)
        }
        if (e.owed >= 1) {
            const int n = static_cast<int>(e.owed);
            e.owed -= static_cast<float>(n);
            if (e.placed) {
                make(e, n); // (a thing the client hasn't: none made, none owed)
            }
            if (s.rate == 0) {
                e.owed = 0;
            }
        }
        if (e.stopped && e.alive == 0) {
            e.used = false;
        }
    }
    // The spent lights.
    std::erase_if(lights_, [&](const Light& l) { return l.spec.duration != 0 && nowMs >= l.startMs + framesToMs(l.spec.duration); });
}

void FxSim::litPoints(std::uint64_t nowMs, const Where& where, std::vector<LitPoint>& out) const
{
    out.clear();
    for (const Light& l : lights_) {
        const uimsg::FxLightSpec& s = l.spec;
        float x = s.x, y = s.y;
        if (s.follow != 0) {
            const auto at = where ? where(s.follow) : std::nullopt;
            if (!at) {
                continue;
            }
            x = at->first;
            y = at->second;
        }
        float intensity = s.intensity;
        if (s.duration != 0) {
            const std::uint64_t endMs = l.startMs + framesToMs(s.duration);
            if (nowMs >= endMs) {
                continue;
            }
            if ((s.flags & uimsg::kFxFade) != 0 && endMs - nowMs < 1000) {
                intensity *= static_cast<float>(endMs - nowMs) / 1000.0f;
            }
        }
        out.push_back({x, y, intensity, static_cast<float>(s.reach), s.r, s.g, s.b, (s.flags & uimsg::kFxFlicker) != 0, s.id});
    }
    for (const Emitter& e : emitters_) {
        if (e.used && !e.stopped && e.placed && (e.spec.flags & uimsg::kFxLit) != 0 && e.spec.lintensity > 0) {
            const uimsg::FxEmitter& s = e.spec;
            out.push_back({e.x, e.y, static_cast<float>(s.lintensity), static_cast<float>(s.lreach), s.lr, s.lg, s.lb, false,
                           static_cast<std::uint16_t>(s.id + 0x8000)});
        }
    }
}

std::array<std::uint8_t, 4> FxSim::colourAt(const uimsg::FxEmitter& e, const Particle& p)
{
    const float t = std::clamp(p.age / p.life, 0.0f, 1.0f);
    const auto mix = [t](std::uint8_t a, std::uint8_t b) {
        return static_cast<std::uint8_t>(std::lround(static_cast<float>(a) + (static_cast<float>(b) - static_cast<float>(a)) * t));
    };
    return {mix(e.r0, e.r1), mix(e.g0, e.g1), mix(e.b0, e.b1), mix(e.a0, e.a1)};
}

float FxSim::sizeAt(const uimsg::FxEmitter& e, const Particle& p)
{
    const float t = std::clamp(p.age / p.life, 0.0f, 1.0f);
    return static_cast<float>(e.size0) + (static_cast<float>(e.size1) - static_cast<float>(e.size0)) * t;
}

} // namespace nox::modes::script

#include "view3d_farlight.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

namespace {

constexpr float kCell = 23;

std::size_t place(int a, int b)
{
    return static_cast<std::size_t>(b) * FarLight::kSide + static_cast<std::size_t>(a);
}

bool inside(int a, int b)
{
    return a >= 0 && b >= 0 && a < FarLight::kSide && b < FarLight::kSide;
}

// A lamp's falloff as the light map has it (lighting.hpp): how much of its colour gets `d2` (squared) away; and how far
// it gets.
constexpr float kFalloff = 0.96789f;
constexpr float kThreshold = 4;

float amountAt(float intensity, float d2)
{
    const float whole = std::floor(intensity);
    return (((std::min(intensity, 31.0f) + 4) / (1 + kFalloff * d2 / (whole * whole))) - kThreshold) / 32;
}

float reachOf(float intensity)
{
    return intensity > 1 ? std::floor(intensity) * std::sqrt(((std::min(intensity, 31.0f) + 4) / kThreshold - 1) / kFalloff) : 0.0f;
}

} // namespace

void FarLight::clearWalls()
{
    across_.reset();
    down_.reset();
}

void FarLight::wall(int x, int y, std::uint8_t arms)
{
    // (The cell's middle and its corners all lie where four diamonds meet.)
    const int u = x - y - kLeft, v = x + y + 1;
    const auto set = [](auto& walls, int a, int b) {
        if (inside(a, b)) {
            walls.set(place(a, b));
        }
    };
    if (arms & 1) {
        set(down_, u, v);
    }
    if (arms & 8) {
        set(down_, u - 1, v);
    }
    if (arms & 4) {
        set(across_, u, v);
    }
    if (arms & 2) {
        set(across_, u, v - 1);
    }
}

// Whether nothing stands between the place (u, v), in diamonds, and the middle of the diamond (a, b).
bool FarLight::open(float u, float v, int a, int b) const
{
    int i = static_cast<int>(std::floor(u)), j = static_cast<int>(std::floor(v));
    const float du = static_cast<float>(a) + 0.5f - u, dv = static_cast<float>(b) + 0.5f - v;
    const int si = du > 0 ? 1 : -1, sj = dv > 0 ? 1 : -1;
    const float stepU = std::abs(du) > 1e-6f ? 1 / std::abs(du) : 1e9f, stepV = std::abs(dv) > 1e-6f ? 1 / std::abs(dv) : 1e9f;
    float nextU = (si > 0 ? static_cast<float>(i + 1) - u : u - static_cast<float>(i)) * stepU;
    float nextV = (sj > 0 ? static_cast<float>(j + 1) - v : v - static_cast<float>(j)) * stepV;
    while (i != a || j != b) {
        if (nextU < nextV) {
            if (i == a) {
                break;
            }
            const int line = si > 0 ? i + 1 : i;
            if (inside(line, j) && across_.test(place(line, j))) {
                return false;
            }
            i += si;
            nextU += stepU;
        } else {
            if (j == b) {
                break;
            }
            const int line = sj > 0 ? j + 1 : j;
            if (inside(i, line) && down_.test(place(i, line))) {
                return false;
            }
            j += sj;
            nextV += stepV;
        }
    }
    return true;
}

void FarLight::build(std::span<const Lamp> lamps, bool stopped)
{
    ++version_;
    sum_.resize(std::size_t{kSide} * kSide);
    for (const std::uint32_t i : lit_) {
        sum_[i] = {};
    }
    lit_.clear();
    for (const Lamp& l : lamps) {
        const float reach = reachOf(l.intensity);
        if (reach <= 0) {
            continue;
        }
        const float u = (l.x - l.y) / kCell - kLeft, v = (l.x + l.y) / kCell;
        const float span = reach * std::sqrt(2.0f) / kCell;
        const int a0 = std::max(static_cast<int>(std::floor(u - span)), 0), a1 = std::min(static_cast<int>(u + span), kSide - 1);
        const int b0 = std::max(static_cast<int>(std::floor(v - span)), 0), b1 = std::min(static_cast<int>(v + span), kSide - 1);
        for (int b = b0; b <= b1; ++b) {
            for (int a = a0; a <= a1; ++a) {
                const float du = static_cast<float>(a) + 0.5f - u, dv = static_cast<float>(b) + 0.5f - v;
                const float amount = amountAt(l.intensity, (du * du + dv * dv) * kCell * kCell / 2);
                if (amount <= 0 || (stopped && !open(u, v, a, b))) {
                    continue;
                }
                const std::size_t at = place(a, b);
                auto& sum = sum_[at];
                if (sum == std::array<std::int16_t, 3>{}) {
                    lit_.push_back(static_cast<std::uint32_t>(at));
                }
                for (std::size_t c = 0; c < 3; ++c) {
                    const float more = static_cast<float>(l.colour[c]) * amount * (l.anti ? -1.0f : 1.0f);
                    sum[c] = static_cast<std::int16_t>(std::clamp(static_cast<float>(sum[c]) + more, -4096.0f, 4096.0f));
                }
            }
        }
    }
}

std::array<std::uint8_t, 3> FarLight::at(std::size_t diamond, const std::array<std::uint8_t, 3>& ambient) const
{
    if (diamond >= sum_.size()) {
        return ambient;
    }
    std::array<std::uint8_t, 3> out{};
    for (std::size_t c = 0; c < 3; ++c) {
        out[c] = static_cast<std::uint8_t>(std::clamp(ambient[c] + sum_[diamond][c], 0, 255));
    }
    return out;
}

void FarLight::fill(const std::array<std::uint8_t, 3>& ambient, std::uint8_t* rgba) const
{
    const auto put = [&](std::size_t i, const std::array<std::uint8_t, 3>& c) {
        rgba[i * 4] = c[0];
        rgba[i * 4 + 1] = c[1];
        rgba[i * 4 + 2] = c[2];
        rgba[i * 4 + 3] = 255;
    };
    for (std::size_t i = 0; i < std::size_t{kSide} * kSide; ++i) {
        put(i, ambient);
    }
    for (const std::uint32_t i : lit_) {
        put(i, at(i, ambient));
    }
}

} // namespace noxsdl

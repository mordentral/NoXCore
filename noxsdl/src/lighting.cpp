// The light map (lighting.hpp gives the game's formula): the grid built each frame, its bilinear
// sample and floor overlay, and the per-pixel path's light target.
#include "lighting.hpp"

#include "bounce_light.hpp"
#include "flat_distance.hpp"
#include "render_target.hpp"
#include "shadow_outlines.hpp"
#include "sun.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <ranges>
#include <utility>

namespace noxsdl {

namespace {

constexpr float kStep = 23;
constexpr float kOffset = -11;          // lattice point (i, j) is at world (23i - 11, 23j - 11)
constexpr float kIntensityCap = 31;     // the exe's 31.0
constexpr float kThreshold = 4;         // the exe's 4.0
constexpr float kFalloff = 961.0f * 66.0f / 65536.0f; // the exe's 961, times 66, over 16.16
constexpr float kMargin = LightMap::kViewMargin; // lights this far outside the view still count
// The light buckets (sampleExact): square cells this wide at the least, no more than kBucketsMax a
// side over the view and kBucketMargin round it; a light goes in every cell its circle's (or
// kite's) box, grown by kBucketPad, reaches into.
constexpr float kBucketCell = 64;
constexpr int kBucketsMax = 64;
constexpr float kBucketMargin = 2 * kMargin;
constexpr float kBucketPad = 4;
// Dynamic shadows: a light carries further, this much brighter where it's weakest and no brighter where it's
// full (one twice as wide as the least that throws shadows, or more; a smaller one less so). The walls and
// things in its way take more light than the maps were made for, and against a floor it hardly lights its
// shadows hardly show.
constexpr float kLift = 2.5f;
// Dynamic shadows' lights add up without an end, and what's over this much of the way from the map's ambient light
// to the art's own brightness is eased towards that, and no patch is burnt out flat with a rim round it. It's eased as
// it would be without the things' shadows, and each takes its part of the outcome: where several lights overlap one's
// shadows would be lost in the others' light. (fx_light_shadow's kEased.)
constexpr float kEased = 0.7f;
// colourGlows: how much of the colour of the light round it an item's own white light takes, and how much of it goes where
// that's bright.
constexpr float kItemColoured = 0.85f;
constexpr float kItemFades = 0.65f;
// And the least an item gets of any colour, of all there can be: where there's little light, and where there's much.
constexpr float kItemDim = 0.75f;
constexpr float kItemBright = 0.3f;
// A light reaching less far than this throws none (sparks, glows); and the least
// height a light counts as having (one on the floor would throw everything's shadow out of sight).
constexpr float kShadowRadius = 40;
constexpr float kLeastHeight = 12;
// How much of the map's ambient light what stands on the floor keeps off it, at the default darkness.
constexpr float kShade = 0.6f;
// How soft that is, in world units.
constexpr float kShadeSoft = 1.5f;
// With more outlines in a light than its row has room for, the furthest of them fade out over so many units.
constexpr float kCrowdFades = 30;
constexpr float kRadians = 2 * SDL_PI_F / 65536; // of a cone's 16-bit angles
// The fx_light_shadow shader's settings: how much softer an edge gets behind an object, how much of a
// light an object takes (chosen by eye: a little left keeps the shape of what's behind it), and how much
// of a shadow's length its far end fades over.
constexpr lightshadow::Look kLook{.softness = 2, .objectStrength = 0.8f, .tip = 0.5f};

// The lattice index at or before a world coordinate (left of it, or above it).
int latticeFloor(float world)
{
    return static_cast<int>(std::floor((world - kOffset) / kStep));
}

} // namespace

float lightRadius(float intensity)
{
    // lightRadiusFromIntensity with its constants: min 1.0, 0.001, 961, 4, 1.0, cap 31.
    if (intensity <= 1) {
        return 0;
    }
    const float capped = std::min(intensity, kIntensityCap);
    return std::sqrt(((4 + capped) / (4 + 1.0f) + 1.0f) * (intensity * intensity / (961.0f * 0.001f)));
}

LightMap::~LightMap()
{
    releaseGpu();
    if (texture_) {
        SDL_DestroyTexture(texture_);
    }
    if (target_) {
        SDL_DestroyTexture(target_);
    }
}

// The grid point at lattice (i, j); nullptr outside this frame's grid.
const LightMap::Accum* LightMap::at(int i, int j) const
{
    const int x = i - originI_;
    const int y = j - originJ_;
    if (x < 0 || y < 0 || x >= width_ || y >= height_) {
        return nullptr;
    }
    return &grid_[static_cast<std::size_t>(y) * width_ + x];
}

void LightMap::build(const Camera& camera, Rgb ambient, std::span<const LightSource> lights, std::uint32_t frame)
{
    ambient_ = ambient;
    // The grid: from the game's first point (an even lattice point one or two before the view: the
    // client's grid build) to two past its far edge, so every sample in view has its four points.
    // (Where it starts moves no all-round light's points; a cone's filler clips at the grid's top
    // and left as the game's does.)
    view_ = {camera.left(), camera.top(), camera.right(), camera.bottom()};
    originI_ = lightcone::gridOriginIndex(camera.left());
    originJ_ = lightcone::gridOriginIndex(camera.top());
    width_ = latticeFloor(camera.right()) + 2 - originI_ + 1;
    height_ = latticeFloor(camera.bottom()) + 2 - originJ_ + 1;
    grid_.assign(static_cast<std::size_t>(width_) * height_, Accum{float(ambient[0]), float(ambient[1]), float(ambient[2])});
    gridUp_ = false;

    // Lights within kMargin of the view count; each is kept resolved (resolved_) for sampleExact and
    // the per-pixel path.
    const float left = camera.left() - kMargin;
    const float right = camera.right() + kMargin;
    const float top = camera.top() - kMargin;
    const float bottom = camera.bottom() + kMargin;
    resolved_.clear();
    shadowRows_ = 0;
    shadowsBuilt_ = false;
    for (const auto& light : lights) {
        // (noxcpp) A light with a reach of its own past the margin (a script mode's) counts while it
        // reaches the view.
        const float over = light.cone ? 0.0f : std::max(0.0f, light.reach - kMargin);
        if (light.x < left - over || light.x > right + over || light.y < top - over || light.y > bottom + over) {
            continue;
        }
        float intensity = std::min(light.intensity, LightSource::kMaxIntensity);
        const LightSource::Waver waver = light.waver.value_or(LightSource::Waver{});
        if (light.waver) {
            intensity += waver.flare * intensity / 4;
        } else if (light.flicker) {
            // Math_RandIntVisual(0, I / 4) whole steps, a new pick every game frame.
            // A hash of the frame and the light's seed stands in for the exe's random pick.
            const std::uint32_t h = (frame * 2654435761u) ^ (light.seed * 40503u + 0x9E3779B9u);
            const int steps = static_cast<int>(intensity / 4);
            intensity += static_cast<float>(steps > 0 ? static_cast<int>(h % static_cast<std::uint32_t>(steps + 1)) : 0);
        }
        if (intensity <= 1) {
            continue;
        }
        // The formula's parts: the radius it reaches, floor(I) for the falloff, and min(I, 31) + 4 over it.
        float radius = lightRadius(intensity);
        // (floor(I) would take a smooth waver in steps.)
        float whole = light.waver ? intensity : std::floor(intensity);
        const float numerator = std::min(intensity, kIntensityCap) + kThreshold;
        if (light.reach > 0 && !light.cone) {
            // (noxcpp) A reach of its own: floor(I) in the falloff stood in for by the width at which
            // the formula reaches the threshold at `reach` (numerator / (1 + falloff r^2 / w^2) = 4).
            radius = light.reach;
            whole = radius * std::sqrt(kFalloff / (numerator / kThreshold - 1));
        }
        Resolved& resolved = resolved_.emplace_back(Resolved{light.x, light.y, radius, whole, numerator, light.color, light.anti});
        if (light.waver) {
            for (auto& c : resolved.color) {
                c = static_cast<std::uint8_t>(std::lround(static_cast<float>(c) * waver.bright));
            }
            resolved.swayX = light.cone ? 0.0f : waver.x;
            resolved.swayY = light.cone ? 0.0f : waver.y;
            resolved.flame = resolved.swayX != 0 || resolved.swayY != 0;
        }
        resolved.height = light.height;
        resolved.owner = light.owner;
        resolved.live = light.live;
        resolved.carried = light.carried;
        resolved.glow = light.glow;
        resolved.item = light.item;
        resolved.shadowless = light.shadowless;
        resolved.chained = light.chained;
        resolved.further = light.further;
        // A cone's kite reaches the drawable's whole radius (LightRadius: truncated).
        const int coneRadius = light.cone ? lightcone::radiusOf(intensity) : 0;
        if (light.cone) {
            // A cone never darkens (cliLight16's cone path passes "not anti").
            resolved.anti = false;
            resolved.coned = true;
            if (perPixel()) {
                resolved.soft = lightcone::SoftKite(lightcone::kite(light.x, light.y, static_cast<float>(coneRadius), *light.cone));
            }
            resolved.cone = *light.cone;
        }
        if (perPixel()) {
            continue; // worked out per pixel and per sprite instead of on the grid
        }
        if (light.cone) {
            // The grid points inside its kite, filled as the game's scanlines fill them, each lit by the
            // formula with no radius test. (The light's own whole position and radius, as the game's.)
            // The filler clips to the game's grid, 57 x 45 from its first point (its last row and
            // the spans' last column never lit), or past our grid's far edges when the view is
            // bigger than any the game draws (so no cone stops short inside the view).
            lightcone::gridPoints(light.x, light.y, coneRadius, *light.cone, originI_, originJ_, width_, height_, conePoints_);
            for (const auto& [gx, gy] : conePoints_) {
                const float dx = light.x - (kStep * static_cast<float>(originI_ + gx) + kOffset);
                const float dy = light.y - (kStep * static_cast<float>(originJ_ + gy) + kOffset);
                add(grid_[static_cast<std::size_t>(gy) * width_ + gx], resolved, amountAt(resolved, dx * dx + dy * dy));
            }
            continue;
        }
        // Every lattice point in the light's bounding square on the grid; those outside its circle are skipped.
        const int j0 = std::max(latticeFloor(light.y - radius), originJ_);
        const int j1 = std::min(latticeFloor(light.y + radius) + 1, originJ_ + height_ - 1);
        const int i0 = std::max(latticeFloor(light.x - radius), originI_);
        const int i1 = std::min(latticeFloor(light.x + radius) + 1, originI_ + width_ - 1);
        for (int j = j0; j <= j1; ++j) {
            for (int i = i0; i <= i1; ++i) {
                const int gx = i - originI_;
                const int gy = j - originJ_;
                if (gx < 0 || gy < 0 || gx >= width_ || gy >= height_) {
                    continue;
                }
                const float dx = light.x - (kStep * i + kOffset);
                const float dy = light.y - (kStep * j + kOffset);
                const float d2 = dx * dx + dy * dy;
                if (d2 > radius * radius) {
                    continue;
                }
                add(grid_[static_cast<std::size_t>(gy) * width_ + gx], resolved, amountAt(resolved, d2));
            }
        }
    }
    bucketLights(camera);
}

void LightMap::bucketLights(const Camera& camera)
{
    // The cells: over the view and kBucketMargin round it, kBucketCell wide or as wide as keeps
    // them to kBucketsMax a side.
    const float width = camera.right() - camera.left() + 2 * kBucketMargin;
    const float height = camera.bottom() - camera.top() + 2 * kBucketMargin;
    bucketsW_ = 0;
    bucketsH_ = 0;
    bucketStart_.clear();
    bucketLights_.clear();
    if (!perPixel() || !(width > 0 && height > 0 && width < 1e7f && height < 1e7f)) {
        return; // (no buckets: every light looked at)
    }
    bucketCell_ = std::max(kBucketCell, std::ceil(std::max(width, height) / static_cast<float>(kBucketsMax)));
    bucketLeft_ = camera.left() - kBucketMargin;
    bucketTop_ = camera.top() - kBucketMargin;
    bucketsW_ = std::clamp(static_cast<int>(std::ceil(width / bucketCell_)), 1, kBucketsMax);
    bucketsH_ = std::clamp(static_cast<int>(std::ceil(height / bucketCell_)), 1, kBucketsMax);
    // Each light's cells: those its box (the circle's square, or a cone's own), grown a little,
    // touches; all of them for a light whose box isn't a number.
    const auto cellX = [&](float x) {
        return static_cast<int>(std::clamp(std::floor((x - bucketLeft_) / bucketCell_), -1.0f, static_cast<float>(bucketsW_)));
    };
    const auto cellY = [&](float y) {
        return static_cast<int>(std::clamp(std::floor((y - bucketTop_) / bucketCell_), -1.0f, static_cast<float>(bucketsH_)));
    };
    bucketSpan_.resize(resolved_.size());
    bucketStart_.assign(static_cast<std::size_t>(bucketsW_) * static_cast<std::size_t>(bucketsH_) + 1, 0);
    for (std::size_t n = 0; n < resolved_.size(); ++n) {
        const Resolved& l = resolved_[n];
        float x0 = l.x - l.radius;
        float x1 = l.x + l.radius;
        float y0 = l.y - l.radius;
        float y1 = l.y + l.radius;
        if (l.coned) {
            const auto& box = l.soft.box();
            x0 = l.x + box[0];
            y0 = l.y + box[1];
            x1 = l.x + box[2];
            y1 = l.y + box[3];
        }
        std::array<int, 4> span{0, 0, bucketsW_ - 1, bucketsH_ - 1};
        if (std::isfinite(x0) && std::isfinite(x1) && std::isfinite(y0) && std::isfinite(y1) &&
            std::isfinite(l.radius) && std::isfinite(l.x) && std::isfinite(l.y)) {
            // (And as far as buildShadows may yet move it.)
            const float pad = kBucketPad + (shadows() ? lightshadow::kHangsMost : 0.0f);
            const float padX = pad + std::abs(l.swayX);
            const float padY = pad + std::abs(l.swayY);
            span = {std::max(cellX(x0 - padX), 0), std::max(cellY(y0 - padY), 0),
                    std::min(cellX(x1 + padX), bucketsW_ - 1), std::min(cellY(y1 + padY), bucketsH_ - 1)};
        }
        bucketSpan_[n] = span;
        for (int cy = span[1]; cy <= span[3]; ++cy) {
            for (int cx = span[0]; cx <= span[2]; ++cx) {
                ++bucketStart_[static_cast<std::size_t>(cy) * static_cast<std::size_t>(bucketsW_) + static_cast<std::size_t>(cx) + 1];
            }
        }
    }
    for (std::size_t c = 1; c < bucketStart_.size(); ++c) {
        bucketStart_[c] += bucketStart_[c - 1];
    }
    // Filled in resolved_'s order, so each cell lists its lights in the order they're added.
    bucketLights_.resize(bucketStart_.back());
    bucketFill_.assign(bucketStart_.begin(), bucketStart_.end() - 1);
    for (std::size_t n = 0; n < resolved_.size(); ++n) {
        const auto& span = bucketSpan_[n];
        for (int cy = span[1]; cy <= span[3]; ++cy) {
            for (int cx = span[0]; cx <= span[2]; ++cx) {
                bucketLights_[bucketFill_[static_cast<std::size_t>(cy) * static_cast<std::size_t>(bucketsW_) + static_cast<std::size_t>(cx)]++] =
                    static_cast<std::uint32_t>(n);
            }
        }
    }
}

std::span<const std::uint32_t> LightMap::bucketAt(float x, float y, bool& inside) const
{
    inside = false;
    if (bucketsW_ <= 0 || bucketsH_ <= 0) {
        return {};
    }
    const float fx = std::floor((x - bucketLeft_) / bucketCell_);
    const float fy = std::floor((y - bucketTop_) / bucketCell_);
    if (!(fx >= 0 && fy >= 0 && fx < static_cast<float>(bucketsW_) && fy < static_cast<float>(bucketsH_))) {
        return {};
    }
    inside = true;
    const std::size_t c = static_cast<std::size_t>(fy) * static_cast<std::size_t>(bucketsW_) + static_cast<std::size_t>(fx);
    return std::span<const std::uint32_t>(bucketLights_).subspan(bucketStart_[c], bucketStart_[c + 1] - bucketStart_[c]);
}

float LightMap::amountAt(const Resolved& l, float d2, bool summed)
{
    // The exe's falloff; only what's over the threshold counts, a 32nd of it times the colour.
    const float v = l.numerator / (1 + kFalloff * d2 / (l.whole * l.whole));
    if (v <= kThreshold) {
        return 0;
    }
    const float amount = (v - kThreshold) / 32;
    if (!summed || l.row == 0) {
        return amount;
    }
    // (lifted as the fx_light_shadow shader does)
    const float weak = 1 - amount;
    return amount * (1 + l.lift * weak * weak * weak) * (l.fade > 0 ? std::exp(-l.fade * std::sqrt(d2)) : 1.0f);
}

void LightMap::add(Accum& p, const Resolved& l, float amount, bool summed)
{
    if (l.anti) {
        amount = -amount;
    }
    if (amount == 0) {
        return;
    }
    const float most = summed ? std::numeric_limits<float>::max() : 255.0f;
    p.r = std::clamp(p.r + l.color[0] * amount, 0.0f, most);
    p.g = std::clamp(p.g + l.color[1] * amount, 0.0f, most);
    p.b = std::clamp(p.b + l.color[2] * amount, 0.0f, most);
}

float LightMap::eased(float sum, float ambient, float hot)
{
    // (fx_light_shadow's, for the sprites: change both)
    const float room = 255 - ambient;
    float shown = sum;
    if (room <= 0) {
        shown = std::min(sum, 255.0f);
    } else if (sum - ambient > room * kEased) {
        const float x = (sum - ambient) / room;
        const float left = (1 - kEased) * room + hot * 255;
        shown = hot > 0 ? ambient + room * kEased + left * (1 - std::exp((kEased - x) * room / left))
                        : ambient + room * (1 - (1 - kEased) * std::exp((kEased - x) / (1 - kEased)));
    }
    return shown;
}

template <class Shares, class Sky, class FromSun>
LightMap::There LightMap::lightsAt(float x, float y, bool everyLight, bool glows, Shares&& shares, Sky&& sky, FromSun&& sun) const
{
    // The grid's sum at one point: ambient, then each light added and clamped in turn. Only the
    // lights whose bucket holds the point can reach it (the rest are skipped below anyway), in
    // the same order; outside the buckets, every light.
    Accum p{float(ambient_[0]), float(ambient_[1]), float(ambient_[2])};
    const auto bright = [](const auto& c) { return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]; };
    float left = bright(ambient_); // (how bright it is with the things' shadows; `p` is without them)
    const auto light = [&](const Resolved& l) {
        if (l.glow && !glows) {
            return;
        }
        const float dx = l.x - x;
        const float dy = l.y - y;
        const float d2 = dx * dx + dy * dy;
        // A cone: what its kite has of it there (no radius test); all round: within the radius.
        const float part = l.coned ? l.soft.at(-dx, -dy) : d2 > l.radius * l.radius ? 0.0f : 1.0f;
        if (part <= 0) {
            return;
        }
        const float amount = amountAt(l, d2, shadowsBuilt_) * part;
        const lightshadow::Shares got = shadowsBuilt_ && l.row != 0 && amount > 0 ? shares(l) : lightshadow::Shares{1, 1};
        add(p, l, amount * got.walls, shadowsBuilt_);
        left = std::max(left + bright(l.color) * amount * (l.anti ? -1.0f : got.both()), 0.0f);
    };
    bool inside = false;
    const auto near = bucketAt(x, y, inside);
    if (inside && !everyLight) {
        for (const std::uint32_t n : near) {
            light(resolved_[n]);
        }
    } else {
        for (const Resolved& l : resolved_) {
            light(l);
        }
    }
    if (shadowsBuilt_) {
        if (skySource_) {
            if (const float part = sky(); part > 0) {
                p = {p.r + skySource_->color[0] * 255 * part, p.g + skySource_->color[1] * 255 * part, p.b + skySource_->color[2] * 255 * part};
                left += bright(skySource_->color) * 255 * part;
            }
        }
        if (sun_) {
            const std::array<float, 4> more = sun();
            p = {p.r + more[0], p.g + more[1], p.b + more[2]};
            left = std::max(left + more[3], 0.0f);
        }
        return {p, std::pow(std::clamp(left / std::max(bright(std::array{p.r, p.g, p.b}), 1e-2f), 1e-4f, 1.0f), look_.deep)};
    }
    return {p, 1};
}

template <class Shares, class Sky, class FromSun>
Rgb LightMap::sumAt(float x, float y, bool everyLight, Shares&& shares, Sky&& sky, FromSun&& sun) const
{
    const There there = lightsAt(x, y, everyLight, true, shares, sky, sun);
    Accum p = there.light;
    if (shadowsBuilt_) {
        // (Magic's blue and green go hardly past the art's brightness, as in fx_light_shadow.)
        const float other = std::max({p.g - ambient_[1], p.b - ambient_[2], 0.0255f});
        const float warm = std::clamp(((p.r - ambient_[0]) / other - 0.25f) * 2, 0.0f, 1.0f);
        const float hot = hot_ * (0.15f + 0.85f * warm);
        const auto shown = [&](float sum, float ambient) { return std::min(eased(sum, ambient, hot) * there.share, 255.0f); };
        p = {shown(p.r, ambient_[0]), shown(p.g, ambient_[1]), shown(p.b, ambient_[2])};
    }
    return {static_cast<std::uint8_t>(p.r), static_cast<std::uint8_t>(p.g), static_cast<std::uint8_t>(p.b)};
}

lightshadow::ConstRow LightMap::rowOf(const Resolved& l) const
{
    return lightshadow::ConstRow(rays_.data() + static_cast<std::size_t>(l.row) * lightshadow::kRays, lightshadow::kRays);
}

lightshadow::Light LightMap::shadowLight(const Resolved& l)
{
    return {l.x, l.y, std::max(l.height, kLeastHeight), l.radius, l.whole, l.owner};
}

lightshadow::Shares LightMap::floorShares(const Resolved& l, float x, float y) const
{
    const float qx = (x - l.x) / l.whole;
    const float qy = (y - l.y) / l.whole;
    const float walls = lightshadow::wallShare(rowOf(l), qx, qy);
    return {walls, walls > 0 ? lightshadow::objectShare(rowOf(l), qx, qy, look_) : 1.0f};
}

void LightMap::colourGlows()
{
    if (!shadowsBuilt_) {
        return;
    }
    const auto step = [](float low, float high, float v) {
        const float t = std::clamp((v - low) / (high - low), 0.0f, 1.0f);
        return t * t * (3 - 2 * t);
    };
    for (Resolved& own : resolved_) {
        // (One with a colour of its own, a potion's, keeps it.)
        if (!own.item || own.anti || std::ranges::min(own.color) < 200) {
            continue;
        }
        const auto [sum, share] = lightsAt(own.x, own.y, false, false, [&](const Resolved& l) { return floorShares(l, own.x, own.y); },
                                           [&] { return sky_.share(own.x, own.y, 0, 0); }, [&] { return sun_->at(own.x, own.y, 0, 0); });
        const float most = std::max({sum.r, sum.g, sum.b, 1.0f});
        const std::array<float, 3> of{sum.r / most, sum.g / most, sum.b / most};
        const float much = most * share / 255;
        float coloured = kItemColoured * step(0.03f, 0.25f, much);
        float keeps = 1 - kItemFades * step(0.35f, 0.9f, much);
        // Not so much of either that it's hard to see: what it gets least of, red under a blue light, is to come to `least`.
        const float weakest = std::ranges::min(of);
        const float least = std::lerp(kItemDim, kItemBright, step(0.3f, 0.9f, much));
        if (const float whole = amountAt(own, 0, true); whole > 0) {
            const float lacks = (least - weakest * much) / whole;
            keeps = std::clamp(lacks / (1 - coloured * (1 - weakest)), keeps, 1.0f);
            if (weakest < 1) {
                coloured = std::min(coloured, std::max(1 - lacks / keeps, 0.0f) / (1 - weakest));
            }
        }
        for (std::size_t i = 0; i < 3; ++i) {
            own.color[i] = static_cast<std::uint8_t>(std::lround(static_cast<float>(own.color[i]) * (1 - coloured + coloured * of[i]) * keeps));
        }
    }
}

Rgb LightMap::sampleExact(float x, float y) const
{
    return sumAt(x, y, false, [&](const Resolved& l) { return floorShares(l, x, y); }, [&] { return sky_.share(x, y, 0, 0); },
                 [&] { return sun_->at(x, y, 0, 0); });
}

Rgb LightMap::sampleEveryLight(float x, float y) const
{
    return sumAt(x, y, true, [&](const Resolved& l) { return floorShares(l, x, y); }, [&] { return sky_.share(x, y, 0, 0); },
                 [&] { return sun_->at(x, y, 0, 0); });
}

Rgb LightMap::sample(const lightshadow::Receiver& to) const
{
    if (!shadowsBuilt_) {
        return sample(to.x, to.y);
    }
    return sumAt(to.x, to.y, false, [&](const Resolved& l) { return lightshadow::shares(rowOf(l), shadowLight(l), to, look_); },
                 [&] { return sky_.share(to.wallX, to.wallY, to.low, to.high); }, [&] { return sun_->at(to.wallX, to.wallY, to.low, to.high); });
}

std::size_t LightMap::pointLights(float left, float top, float right, float bottom, std::span<PointLight> out) const
{
    std::size_t n = 0;
    for (const Resolved& l : resolved_) {
        if (l.anti || l.coned || l.radius <= 0 || l.x + l.radius < left || l.x - l.radius > right || l.y + l.radius < top ||
            l.y - l.radius > bottom) {
            continue;
        }
        // Kept widest first: in at its place, the narrowest falling off the end when full.
        std::size_t at = n;
        while (at > 0 && out[at - 1].radius < l.radius) {
            --at;
        }
        if (at >= out.size()) {
            continue;
        }
        const std::size_t last = std::min(n, out.size() - 1);
        for (std::size_t i = last; i > at; --i) {
            out[i] = out[i - 1];
        }
        out[at] = PointLight{l.x, l.y, l.radius, l.color};
        n = std::min(n + 1, out.size());
    }
    return n;
}

void LightMap::setShadows(SDL_Renderer* renderer, SDL_GPUShader* shader)
{
    if (renderer && shader && shadowState_ && shader == shadowShader_ && SDL_GetGPURendererDevice(renderer) == shadowDevice_) {
        return; // (on already)
    }
    if (shadowState_) {
        SDL_DestroyGPURenderState(shadowState_);
        shadowState_ = nullptr;
    }
    for (SDL_GPUSampler** sampler : {&shadowSampler_, &outlineSampler_}) {
        if (*sampler) {
            SDL_ReleaseGPUSampler(shadowDevice_, *sampler);
            *sampler = nullptr;
        }
    }
    if (rowBuffer_) {
        SDL_ReleaseGPUTransferBuffer(shadowDevice_, rowBuffer_);
        rowBuffer_ = nullptr;
        rowBufferRows_ = 0;
    }
    for (SDL_Texture** texture : {&shadowTable_, &outlineAtlas_, &sum_}) {
        if (*texture) {
            SDL_DestroyTexture(*texture);
            *texture = nullptr;
        }
    }
    sky_.release();
    ambientShade_.release();
    skySource_.reset();
    drawnSummed_ = false;
    rays_ = {};
    halves_ = {};
    tails_ = {};
    kept_ = {};
    keptRows_.clear();
    shadowRows_ = 0;
    shadowsBuilt_ = false;
    shadowRenderer_ = renderer;
    shadowDevice_ = renderer ? SDL_GetGPURendererDevice(renderer) : nullptr;
    shadowShader_ = shader;
    if (!shader || !shadowDevice_) {
        return;
    }
    shadowTable_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA64_FLOAT, SDL_TEXTUREACCESS_STATIC, lightshadow::kRowTexels, kShadowRows);
    ++shadowTableMade_;
    auto* table = gpuTexture(shadowTable_);
    if (table) {
        // (Row 0, an unshadowed light's: the shader takes no light's share from it, but a GPU may read it.)
        std::vector<lightshadow::Ray> empty(lightshadow::kRays);
        std::vector<std::uint16_t> halves(lightshadow::kRowTexels * 4);
        lightshadow::pack(lightshadow::Row(empty.data(), lightshadow::kRays), std::span<std::uint16_t, lightshadow::kRays * 4>(halves.data(), lightshadow::kRays * 4));
        const SDL_Rect first{0, 0, lightshadow::kRowTexels, 1};
        SDL_UpdateTexture(shadowTable_, &first, halves.data(), lightshadow::kRowTexels * 4 * static_cast<int>(sizeof(std::uint16_t)));
    }
    outlineAtlas_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, ShadowOutlines::kWidth, ShadowOutlines::kHeight);
    auto* atlas = gpuTexture(outlineAtlas_);
    // (The shader loads the table's texels as they are: its sampler is only what the binding takes. The
    // masks are filtered.)
    SDL_GPUSamplerCreateInfo sampler{};
    sampler.min_filter = SDL_GPU_FILTER_NEAREST;
    sampler.mag_filter = SDL_GPU_FILTER_NEAREST;
    sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    sampler.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    shadowSampler_ = table && atlas ? SDL_CreateGPUSampler(shadowDevice_, &sampler) : nullptr;
    sampler.min_filter = SDL_GPU_FILTER_LINEAR;
    sampler.mag_filter = SDL_GPU_FILTER_LINEAR;
    outlineSampler_ = shadowSampler_ ? SDL_CreateGPUSampler(shadowDevice_, &sampler) : nullptr;
    if (outlineSampler_) {
        const SDL_GPUTextureSamplerBinding bindings[2] = {{table, shadowSampler_}, {atlas, outlineSampler_}};
        SDL_GPURenderStateCreateInfo create{};
        create.fragment_shader = shader;
        create.num_sampler_bindings = 2;
        create.sampler_bindings = bindings;
        shadowState_ = SDL_CreateGPURenderState(renderer, &create);
    }
    if (!shadowState_) {
        SDL_Log("dynamic shadows: %s", SDL_GetError());
        setShadows(nullptr, nullptr);
        return;
    }
    look_ = kLook;
    look_.deep = lightshadow::deep(darkness_);
    setLook();
}

void LightMap::setLook()
{
    const float look[8] = {look_.softness, look_.objectStrength, look_.tip, look_.haze, hot_, look_.deep}; // (fx_light_shadow's cbuffer)
    if (!SDL_SetGPURenderStateFragmentUniforms(shadowState_, 0, look, sizeof(look))) {
        SDL_Log("dynamic shadows: %s", SDL_GetError());
        setShadows(nullptr, nullptr);
    }
}

void LightMap::setHot(float hot)
{
    if (shadows() && hot_ != hot) {
        hot_ = hot;
        setLook();
    }
}

void LightMap::setDarkness(int darkness)
{
    if (shadows() && darkness_ != darkness) {
        darkness_ = darkness;
        look_.deep = lightshadow::deep(darkness);
        setLook();
    }
}

void LightMap::setAir(float haze, std::optional<SkyLight::Source> sky)
{
    skySource_ = shadows() ? sky : std::nullopt;
    haze = std::clamp(haze, 0.0f, 1.0f);
    if (shadows() && look_.haze != haze) {
        look_.haze = haze;
        setLook();
    }
}

std::optional<std::array<float, 4>> LightMap::pickShadowed()
{
    shadowRows_ = 0;
    shadowsBuilt_ = false;
    if (!shadows() || !perPixel()) {
        return std::nullopt;
    }
    // The live lights' rows first, so a map with more lights in view than there are rows leaves some
    // of its own unshadowed rather than a spell's or a torch bearer's. Their order in resolved_, which
    // the drawing keeps, stays as it is.
    std::array<float, 4> area{};
    std::size_t rows = 1;
    for (const bool live : {true, false}) {
        for (Resolved& l : resolved_) {
            if (l.live != live) {
                continue;
            }
            l.row = 0;
            // (A black one, as of a fire off the screen, adds nothing.)
            if (l.anti || l.color == Rgb{} || !(l.radius >= kShadowRadius) || !(l.whole > 0) ||
                !std::isfinite(l.x + l.y + l.radius + l.whole) || rows >= static_cast<std::size_t>(kShadowRows)) {
                continue;
            }
            l.row = static_cast<std::uint16_t>(rows);
            l.lift = l.carried || l.chained ? 0.0f : kLift * l.further * std::min(l.radius / kShadowRadius - 1, 1.0f);
            l.fade = lightshadow::kHazeFade * look_.haze / l.whole;
            const float w = l.radius + std::abs(l.swayX);
            const float h = l.radius + std::abs(l.swayY);
            const std::array<float, 4> box{l.x - w, l.y - h, l.x + w, l.y + h};
            area = rows == 1 ? box
                             : std::array<float, 4>{std::min(area[0], box[0]), std::min(area[1], box[1]), std::max(area[2], box[2]),
                                                    std::max(area[3], box[3])};
            ++rows;
        }
    }
    shadowRows_ = rows;
    return rows > 1 ? std::optional(area) : std::nullopt;
}

void LightMap::giveRows()
{
    // A light whose row would come out as the last frame's keeps that row, the others get those left over: first the ones
    // that stand still, so that the rows that change each frame lie together in the table (as few uploads as may be).
    kept_.resize(kShadowRows);
    std::ranges::for_each(kept_, [](KeptRow& row) { row.taken = false; });
    kept_[0].taken = true;
    std::size_t again = 0;
    for (Resolved& l : resolved_) {
        l.sameRow = false;
        if (l.row == 0 || l.flame) {
            continue;
        }
        l.key = shadowBuilder_.keyOf(shadowLight(l)) ^ (l.shadowless ? 1u : 0u) ^
                (l.coned ? std::uint64_t{0x100} | static_cast<std::uint64_t>(l.cone.direction) << 16 | static_cast<std::uint64_t>(l.cone.width) << 40 : 0u);
        if (const auto it = keptRows_.find(l.key); it != keptRows_.end() && !kept_[it->second].taken) {
            l.row = it->second;
            l.sameRow = true;
            kept_[l.row].taken = true;
            ++again;
        }
    }
    if (again != keptRows_.size()) {
        std::erase_if(keptRows_, [&](const auto& kept) { return !kept_[kept.second].taken; });
    }
    std::uint16_t next = 1;
    for (const bool flames : {false, true}) {
        for (Resolved& l : resolved_) {
            if (l.row == 0 || l.sameRow || l.flame != flames) {
                continue;
            }
            while (kept_[next].taken) {
                ++next;
            }
            l.row = next;
            kept_[next].taken = true;
            if (!flames) {
                keptRows_.try_emplace(l.key, l.row);
            }
        }
    }
    shadowRows_ = kShadowRows;
    while (!kept_[shadowRows_ - 1].taken) {
        --shadowRows_;
    }
}

bool LightMap::uploadRows()
{
    using lightshadow::kRowTexels;
    constexpr std::size_t kFrom = lightshadow::kRays * 4, kTail = kRowTexels * 4 - kFrom;
    // (Row 0 stays as setShadows made it.)
    for (std::size_t r = 1; r < shadowRows_; ++r) {
        const std::span now(tails_.data() + r * kTail, kTail);
        const std::span was(halves_.data() + r * kRowTexels * 4 + kFrom, kTail);
        if (kept_[r].taken && !std::ranges::equal(now, was)) {
            std::ranges::copy(now, was.begin());
            kept_[r].changed = true;
        }
    }
    // (All from the first changed to the last in one go: another upload costs more than the rows in between.)
    std::size_t first = shadowRows_;
    std::size_t last = 0;
    for (std::size_t r = 1; r < shadowRows_; ++r) {
        if (std::exchange(kept_[r].changed, false)) {
            first = std::min(first, r);
            last = r;
        }
    }
    const SDL_Rect rows{0, static_cast<int>(first), kRowTexels, static_cast<int>(last - first) + 1};
    const bool done = last == 0 || copyRows(first, last - first + 1) ||
                      SDL_UpdateTexture(shadowTable_, &rows, halves_.data() + first * kRowTexels * 4,
                                        kRowTexels * 4 * static_cast<int>(sizeof(std::uint16_t)));
    if (!done) {
        keptRows_.clear();
    }
    return done;
}

bool LightMap::copyRows(std::size_t first, std::size_t rows)
{
    // (Where the renderer keeps the command buffer its draws go into: cmake/patches/sdl3_gpu_command_buffer.cmake. An SDL
    // without it, a system's own, has no such place.)
    auto** const commands = static_cast<SDL_GPUCommandBuffer**>(
        SDL_GetPointerProperty(SDL_GetRendererProperties(shadowRenderer_), "nox.renderer.gpu.command_buffer", nullptr));
    SDL_GPUTexture* const table = gpuTexture(shadowTable_);
    if (!commands || !*commands || !table) {
        return false;
    }
    constexpr std::size_t kRow = lightshadow::kRowTexels * 4 * sizeof(std::uint16_t);
    if (rowBufferRows_ < rows) {
        if (rowBuffer_) {
            SDL_ReleaseGPUTransferBuffer(shadowDevice_, rowBuffer_);
        }
        rowBufferRows_ = std::bit_ceil(std::max<std::size_t>(rows, 32));
        const SDL_GPUTransferBufferCreateInfo create{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, static_cast<Uint32>(rowBufferRows_ * kRow), 0};
        rowBuffer_ = SDL_CreateGPUTransferBuffer(shadowDevice_, &create);
        if (!rowBuffer_) {
            rowBufferRows_ = 0;
            return false;
        }
    }
    // (Another of its copies while the GPU still reads the last frame's.)
    void* const to = SDL_MapGPUTransferBuffer(shadowDevice_, rowBuffer_, true);
    if (!to) {
        return false;
    }
    std::memcpy(to, halves_.data() + first * lightshadow::kRowTexels * 4, rows * kRow);
    SDL_UnmapGPUTransferBuffer(shadowDevice_, rowBuffer_);
    SDL_GPUCopyPass* const pass = SDL_BeginGPUCopyPass(*commands);
    if (!pass) {
        return false;
    }
    const SDL_GPUTextureTransferInfo from{rowBuffer_, 0, lightshadow::kRowTexels, static_cast<Uint32>(rows)};
    SDL_GPUTextureRegion into{};
    into.texture = table;
    into.y = static_cast<Uint32>(first);
    into.w = lightshadow::kRowTexels;
    into.h = static_cast<Uint32>(rows);
    into.d = 1;
    SDL_UploadToGPUTexture(pass, &from, &into, false);
    SDL_EndGPUCopyPass(pass);
    return true;
}

void LightMap::buildShadows(std::span<const lightshadow::Segment> walls, std::span<const lightshadow::Caster> casters,
                            ShadowOutlines* outlines, std::span<const lightshadow::Segment> sunWalls, bool feetOnly)
{
    using lightshadow::kRays;
    using lightshadow::kRowTexels;
    constexpr std::size_t kTexels = lightshadow::kOutlineTexels * 4;
    constexpr std::size_t kTail = static_cast<std::size_t>(kRowTexels - kRays) * 4; // what a row has after its rays
    if (skySource_) {
        sky_.gather(*skySource_, walls, casters, outlines);
    }
    if (sun_) {
        sun_->gather(sunWalls.empty() ? walls : sunWalls, casters, outlines);
    }
    ambientShaded_ = darkness_ > 0 && !casters.empty() && std::ranges::max(ambient_) > 0;
    const auto shadeFeet = [&] { // (with the lights' rows built)
        colourGlows();
        if (ambientShaded_) {
            ambientShade_.gatherFeet(casters, kShade, view_, *this, outlines);
        }
    };
    if (shadowRows_ <= 1) {
        shadowsBuilt_ = shadowRows_ == 1; // (No light has a row, but they add up as in the frames where one has.)
        shadeFeet();
        return;
    }
    shadowBuilder_.setPieces(walls, feetOnly ? std::span<const lightshadow::Caster>{} : casters);
    for (Resolved& l : resolved_) {
        if (l.row == 0) {
            continue;
        }
        // (A light that hangs on a wall lights the side it's on.)
        const float way = static_cast<float>(l.cone.direction) * kRadians;
        const lightshadow::Point shines{std::cos(way), std::sin(way)};
        const lightshadow::Point at = shadowBuilder_.offWalls(shadowLight(l), l.coned ? &shines : nullptr);
        l.x = l.stillX = at.x;
        l.y = l.stillY = at.y;
        if (l.swayX != 0 || l.swayY != 0) {
            const float room = shadowBuilder_.room(shadowLight(l));
            l.x += l.swayX * room;
            l.y += l.swayY * room;
        }
    }
    giveRows();
    if (halves_.size() < shadowRows_ * kRowTexels * 4) {
        rays_.resize(shadowRows_ * kRays);
        halves_.resize(shadowRows_ * kRowTexels * 4);
    }
    tails_.assign(shadowRows_ * kTail, 0);
    cuts_.clear();
    glowing_.clear();
    for (const Resolved& l : resolved_) {
        if (l.item && l.owner != 0) {
            glowing_.push_back(l.owner);
        }
    }
    std::ranges::sort(glowing_);
    const auto brightestOf = [](const Resolved& l) { return static_cast<float>(std::ranges::max(l.color)) / 255; };
    // `thrown` in the world, into the row of `l`.
    const auto packOutline = [](const Resolved& l, const lightshadow::Thrown& thrown, lightshadow::OutlineTexels outline, std::uint16_t*& out) {
        const float way = l.whole / thrown.distance;
        outline.x = (thrown.x - l.x) / l.whole;
        outline.y = (thrown.y - l.y) / l.whole;
        outline.dirX = thrown.dirX * way;
        outline.dirY = thrown.dirY * way;
        lightshadow::pack(outline, std::span<std::uint16_t, kTexels>(out, kTexels));
        out += kTexels;
    };
    const auto tailOf = [&](const Resolved& l) { return tails_.data() + static_cast<std::size_t>(l.row) * kTail; };
    constexpr std::size_t kFirst = static_cast<std::size_t>(lightshadow::kFirstOutline - kRays) * 4; // (the outlines' place in it)
    const auto buildRow = [&](Resolved& l) {
        const lightshadow::Row row(rays_.data() + static_cast<std::size_t>(l.row) * kRays, kRays);
        const lightshadow::Light light = shadowLight(l);
        KeptRow& kept = kept_[l.row];
        const auto buildWalls = [&] {
            shadowBuilder_.walls(light, row);
            if (l.coned) {
                lightshadow::fadeSides(row, static_cast<float>(l.cone.direction) * kRadians, static_cast<float>(l.cone.width) * kRadians);
            }
        };
        if (!l.sameRow) {
            buildWalls();
        }
        outlined_.clear();
        std::size_t thrown = 0;
        std::size_t firm = 0; // (of those, the ones the CPU's rays have)
        if (outlines && !l.shadowless) {
            // The outlines it throws; those there's no mask for (or no room) stay circles.
            // In a crowd the furthest throw none, and those next to them only some of one: a shadow never changes its kind.
            shadowBuilder_.outlined(light, row, outlined_);
            const std::size_t most = static_cast<std::size_t>(lightshadow::kOutlines - (l.carried ? lightshadow::kCuts : 0));
            const auto away = [&](std::uint32_t i) { return flatDistance(casters[i].x - l.x, casters[i].y - l.y); };
            float slightOver = std::numeric_limits<float>::max();
            if (outlined_.size() > most) {
                // (Crops and what lies about give way to the rest.)
                const auto slight = [&](std::uint32_t i) { return casters[i].slight; };
                const auto rest = static_cast<std::size_t>(std::ranges::count_if(outlined_, std::not_fn(slight)));
                std::size_t left = most > rest ? most - rest : 0;
                std::erase_if(outlined_, [&](std::uint32_t i) {
                    if (!slight(i)) {
                        return false;
                    }
                    if (left > 0) {
                        --left;
                        return false;
                    }
                    slightOver = std::min(slightOver, away(i));
                    return true;
                });
            }
            const float over = outlined_.size() > most ? away(outlined_[most]) : std::numeric_limits<float>::max();
            std::uint16_t* out = tailOf(l) + kFirst;
            std::erase_if(outlined_, [&](std::uint32_t i) {
                const lightshadow::Caster& c = casters[i];
                const float distance = away(i);
                if (distance >= over || thrown == most) {
                    return false;
                }
                auto seen = outlines->seenAlong(c.outline, c.x - l.x, c.y - l.y);
                if (!seen) {
                    return true;
                }
                lightshadow::Thrown t = lightshadow::throwOutline(light, c.x, c.y + (c.based ? seen->toBase() : 0.0f), c.top);
                t.x += l.x;
                t.y += l.y;
                if (c.lies > 0) {
                    t = {l.x, l.y, t.dirX, t.dirY, std::max(distance, 1.0f), -c.lies, 0};
                }
                // (Less of it with the light right beside the thing, where it would turn all the way round at once,
                // and there's none with the light inside it.)
                const float near = std::clamp(distance / c.radius - 1, 0.0f, 1.0f);
                const float room = std::min(((c.slight ? std::min(over, slightOver) : over) - distance) / kCrowdFades, 1.0f);
                const lightshadow::OutlineTexels outline{0, 0, 0, 0, t.distance, t.height, seen->below, seen->top, seen->left, seen->right,
                                                         seen->strength * near * room, seen->blend, seen->feet[0].x, seen->feet[0].y, seen->feet[1].x, seen->feet[1].y};
                packOutline(l, t, outline, out);
                ++thrown;
                firm += !c.slight;
                // (A beam's many would take all the room there is; right behind a cone's light it lights nothing.)
                // (Of what's walked through or picked up, only what glows itself.)
                if ((!c.slight || std::ranges::binary_search(glowing_, c.key)) && !l.glow && !l.chained && (!l.coned || l.soft.at(c.x - l.x, c.y - l.y) > 0)) {
                    float reached = 0;
                    for (const float across : {-0.7f, 0.0f, 0.7f}) {
                        reached += lightshadow::wallShare(row, (c.x - l.x - t.dirY * across * c.radius) / l.whole, (c.y - l.y + t.dirX * across * c.radius) / l.whole) / 3;
                    }
                    const float dark = 1 - std::min(amountAt(l, distance * distance, true) * brightestOf(l), 1.0f);
                    if (const float strength = outline.strength * (1 - dark * dark * dark) * reached; strength > 0.02f) {
                        cuts_.push_back({c.key, &l, t, outline, strength});
                    }
                }
                return false;
            });
        }
        l.outlines = static_cast<std::uint8_t>(thrown);
        const std::uint64_t key = shadowBuilder_.keyOf(outlined_) ^ firm << 32;
        if (l.sameRow && kept.outlined == key) {
            return;
        }
        if (l.sameRow) {
            buildWalls(); // (others throw outlines now: the rest again, with those)
        }
        kept.outlined = key;
        kept.changed = true;
        if (!l.shadowless) {
            shadowBuilder_.objects(light, row, outlined_);
        }
        lightshadow::pack(row, std::span<std::uint16_t, kRays * 4>(halves_.data() + static_cast<std::size_t>(l.row) * kRowTexels * 4, kRays * 4));
        // What stands behind them is lit as behind circles: the CPU's rays alone have these in.
        shadowBuilder_.add(light, row, std::span(outlined_).first(thrown));
    };
    // The lights carried about are at their brightest right where the others throw their carriers' outlines, and leave
    // those out: the darkest there. How much of one is up to the light that throws it, from place to place (the shader's).
    const auto leaveOut = [&](const Resolved& l) {
        const auto others = std::ranges::partition(cuts_, [&](const Cut& c) {
            if (!l.glow && c.owner != l.owner) {
                return false;
            }
            // (How near the middle of its shadow comes; it's wider the further it falls.)
            const lightshadow::Thrown& t = c.thrown;
            const float x = t.x + t.dirX * t.distance - l.x;
            const float y = t.y + t.dirY * t.distance - l.y;
            const float along = std::clamp(-(x * t.dirX + y * t.dirY), 0.0f, t.length);
            const float wider = 1 + (lightshadow::kWidest - 1) * along / std::max(t.length, 1.0f);
            return flatDistance(x + t.dirX * along, y + t.dirY * along) < l.radius + std::max(c.outline.left, c.outline.right) * wider;
        });
        const std::span<Cut> here(cuts_.begin(), others.begin());
        const std::size_t most = std::min<std::size_t>(here.size(), lightshadow::kCuts);
        // (An item's glow: its own shadows before the others'.)
        std::ranges::partial_sort(here, here.begin() + static_cast<std::ptrdiff_t>(most), std::greater{},
                                  [&](const Cut& c) { return c.strength + (l.item && c.owner == l.owner ? 1.0f : 0.0f); });
        std::uint16_t* cut = tailOf(l) + lightshadow::kLightTexels * 4;
        std::uint16_t* out = tailOf(l) + kFirst + l.outlines * kTexels;
        for (const Cut& c : here.first(most)) {
            const Resolved& from = *c.light;
            lightshadow::pack(lightshadow::CutTexels{(from.x - l.x) / l.whole, (from.y - l.y) / l.whole, l.whole / from.whole, static_cast<float>(from.row)},
                              std::span<std::uint16_t, 4>(cut, 4));
            cut += 4;
            packOutline(l, c.thrown, c.outline, out);
        }
        return most;
    };
    const auto withRow = [](const Resolved& l) { return l.row != 0; };
    for (Resolved& l : resolved_ | std::views::filter(withRow)) {
        buildRow(l);
    }
    for (const Resolved& l : resolved_ | std::views::filter(withRow)) {
        const lightshadow::RowTexels texels{l.lift, static_cast<float>(l.outlines), l.carried ? static_cast<float>(leaveOut(l)) : 0.0f, l.numerator, brightestOf(l),
                                            std::max(l.height, kLeastHeight) / l.whole};
        lightshadow::pack(texels, std::span<std::uint16_t, lightshadow::kLightTexels * 4>(tailOf(l), lightshadow::kLightTexels * 4));
    }
    shadowsBuilt_ = uploadRows();
    shadeFeet();
}

SDL_FRect LightMap::colouredIn(const Camera& view) const
{
    if (sun_) { // (as the map's light is coloured, and everywhere)
        return {view.left(), view.top(), view.right() - view.left(), view.bottom() - view.top()};
    }
    float left = view.right(), top = view.bottom(), right = view.left(), bottom = view.top();
    for (const Resolved& l : resolved_) {
        const int r = l.color[0], g = l.color[1], b = l.color[2];
        // (Lamps and fire have no more green than red, nor blue than green, and neither has any sum of them.)
        if (l.anti || !(l.whole > 0) || std::max(b - g, g - r) * 25 <= std::max({r, g, b})) {
            continue;
        }
        const float r1 = l.radius + 1;
        const std::array<float, 4> box = l.coned ? std::array<float, 4>{l.soft.box()[0], l.soft.box()[1], l.soft.box()[2], l.soft.box()[3]}
                                                 : std::array<float, 4>{-r1, -r1, r1, r1};
        const float x0 = std::max(l.x + box[0], view.left()), x1 = std::min(l.x + box[2], view.right());
        const float y0 = std::max(l.y + box[1], view.top()), y1 = std::min(l.y + box[3], view.bottom());
        if (x0 < x1 && y0 < y1) {
            left = std::min(left, x0);
            top = std::min(top, y0);
            right = std::max(right, x1);
            bottom = std::max(bottom, y1);
        }
    }
    return left < right ? SDL_FRect{left, top, right - left, bottom - top} : SDL_FRect{};
}

FootShade LightMap::footShade(const lightshadow::Caster& c) const
{
    // The deepest shadow a light throws of it takes so much of the light at its foot: under the first none of the round
    // shade goes, over the second all.
    constexpr float kFrom = 0.1f;
    constexpr float kTo = 0.45f;
    FootShade shade{sun_ ? 1 - sun_->open(c.x, c.y) : 1.0f};
    const bool sunny = c.slight && shade.round < 1;
    bool inside = false;
    const auto near = bucketAt(c.x, c.y, inside);
    if ((!(shade.round > 0) && !sunny) || !shadowsBuilt_ || !inside) {
        return shade;
    }
    const auto bright = [](const Rgb& of) { return (0.3f * static_cast<float>(of[0]) + 0.59f * static_cast<float>(of[1]) + 0.11f * static_cast<float>(of[2])) / 255; };
    float thrown = 0, deepest = 0, glows = 0, items = 0;
    for (const std::uint32_t n : near) {
        const Resolved& l = resolved_[n];
        const float dx = c.x - l.x;
        const float dy = c.y - l.y;
        const float d2 = dx * dx + dy * dy;
        const float part = l.coned ? l.soft.at(dx, dy) : d2 > l.radius * l.radius ? 0.0f : 1.0f;
        if (!(part > 0) || l.anti) {
            continue;
        }
        const float amount = bright(l.color) * amountAt(l, d2, true) * part;
        if (l.glow) {
            (l.item ? items : glows) += amount;
        } else if (l.row != 0 && !l.shadowless && !(l.owner != 0 && l.owner == c.key) && d2 > c.radius * c.radius) {
            // (Its own light, or one that stands on it, throws none of it.)
            const float got = amount * lightshadow::wallShare(rowOf(l), dx / l.whole, dy / l.whole);
            const float far = std::max(std::sqrt(d2), 1.0f);
            shade.wayX += got * dx / far;
            shade.wayY += got * dy / far;
            thrown += got;
            deepest = std::max(deepest, got);
        }
    }
    const float ambient = bright(ambient_);
    if (deepest > 0) {
        shade.wayX /= thrown + ambient;
        shade.wayY /= thrown + ambient;
        const float along = std::clamp((deepest / (thrown + ambient) - kFrom) / (kTo - kFrom), 0.0f, 1.0f);
        shade.round *= 1 - along * along * (3 - 2 * along);
    }
    if (sunny) {
        shade.sun = sun_->overGlow(c.x, c.y, ambient, glows + items);
    } else if (!c.slight && items > 0) {
        // (The shade is drawn over the items' glows too: in the dark a creature's own would show up as it came near one.)
        shade.round *= (ambient + glows) / (ambient + glows + items);
    }
    return shade;
}

void LightMap::addQuad(const Resolved& l, const Camera& camera, float row) const
{
    // Alpha carries the formula's numerator over 64 to the shader, and with dynamic shadows the light's row of the
    // table in its whole part.
    const float cx = (l.x - camera.left()) * camera.zoom;
    const float cy = (l.y - camera.top()) * camera.zoom;
    const float r = l.radius * camera.zoom;
    const float k = 0.5f * l.radius / l.whole; // uv * 2 - 1 = offset / floor(I)
    const SDL_FColor c{l.color[0] / 255.0f, l.color[1] / 255.0f, l.color[2] / 255.0f, row + l.numerator / 64.0f};
    const int at = static_cast<int>(vertices_.size());
    if (l.coned) {
        // A cone: a mesh over what it lights, each corner's colour as much of the light's as its soft kite
        // has there, the texture coordinates mapped as the quad's (uv * 2 - 1 = offset / floor(I)).
        constexpr float kMesh = lightcone::SoftKite::kFades / 2;
        const auto& box = l.soft.box();
        const float x0 = std::max(box[0], camera.left() - l.x), y0 = std::max(box[1], camera.top() - l.y);
        const float x1 = std::min(box[2], camera.right() - l.x), y1 = std::min(box[3], camera.bottom() - l.y);
        if (x1 <= x0 || y1 <= y0) {
            return; // (out of the view, or it lights nothing)
        }
        // (The mesh starts at the box's corner, never the view's: a scroll moves nothing in it.)
        const int i0 = static_cast<int>((x0 - box[0]) / kMesh), i1 = static_cast<int>(std::ceil((x1 - box[0]) / kMesh));
        const int j0 = static_cast<int>((y0 - box[1]) / kMesh), j1 = static_cast<int>(std::ceil((y1 - box[1]) / kMesh));
        const int across = i1 - i0 + 1;
        for (int j = j0; j <= j1; ++j) {
            for (int i = i0; i <= i1; ++i) {
                const float dx = box[0] + kMesh * static_cast<float>(i), dy = box[1] + kMesh * static_cast<float>(j);
                const float part = l.soft.at(dx, dy);
                vertices_.push_back({{cx + dx * camera.zoom, cy + dy * camera.zoom}, {c.r * part, c.g * part, c.b * part, c.a},
                                     {0.5f + 0.5f * dx / l.whole, 0.5f + 0.5f * dy / l.whole}});
                if (i == i0 || j == j0) {
                    continue;
                }
                const int v = static_cast<int>(vertices_.size()) - 1;
                const auto dark = [&](int n) { return vertices_[static_cast<std::size_t>(n)].color.r + vertices_[static_cast<std::size_t>(n)].color.g + vertices_[static_cast<std::size_t>(n)].color.b <= 0; };
                if (!dark(v) || !dark(v - 1) || !dark(v - across) || !dark(v - across - 1)) {
                    indices_.insert(indices_.end(), {v - across - 1, v - across, v, v - across - 1, v, v - 1});
                }
            }
        }
        return;
    }
    if (cx + r <= 0 || cy + r <= 0 || cx - r >= static_cast<float>(camera.viewWidth) || cy - r >= static_cast<float>(camera.viewHeight)) {
        return; // (out of the view)
    }
    vertices_.insert(vertices_.end(), {{{cx - r, cy - r}, c, {0.5f - k, 0.5f - k}},
                                       {{cx + r, cy - r}, c, {0.5f + k, 0.5f - k}},
                                       {{cx + r, cy + r}, c, {0.5f + k, 0.5f + k}},
                                       {{cx - r, cy + r}, c, {0.5f - k, 0.5f + k}}});
    indices_.insert(indices_.end(), {at, at + 1, at + 2, at, at + 2, at + 3});
}

void LightMap::drawQuads(SDL_Renderer* renderer, SDL_BlendMode blend) const
{
    if (!indices_.empty()) {
        SDL_SetTextureBlendMode(white_, blend);
        SDL_RenderGeometry(renderer, white_, vertices_.data(), static_cast<int>(vertices_.size()), indices_.data(), static_cast<int>(indices_.size()));
    }
    vertices_.clear();
    indices_.clear();
}

void LightMap::drawSunWay(SDL_Renderer* renderer, const Camera& camera, int which) const
{
    if (sun_) {
        sun_->addWay(renderer, camera, which);
    }
}

void LightMap::drawWays(SDL_Renderer* renderer, const Camera& camera, SDL_GPURenderState* state, bool glows) const
{
    for (const Resolved& l : resolved_) {
        if (l.whole > 0 && !l.anti && l.glow == glows) {
            addQuad(l, camera, static_cast<float>(l.row));
        }
    }
    SDL_SetGPURenderState(renderer, state);
    drawQuads(renderer, addedWhole());
    SDL_SetGPURenderState(renderer, nullptr);
}

void LightMap::drawPerPixel(SDL_Renderer* renderer, const Camera& camera)
{
    const int w = camera.viewWidth;
    const int h = camera.viewHeight;
    if (!perPixel() || w <= 0 || h <= 0) {
        return;
    }
    // Dynamic shadows: a float target, for the sum; eased() keeps it under the art's brightness. (No memory for it: the
    // other one, cut off at full light.)
    const bool summed = shadowsBuilt_ && renderTarget(renderer, sum_, w, h, true);
    if (target_ && (summed || target_->w != w || target_->h != h)) {
        SDL_DestroyTexture(target_);
        target_ = nullptr;
    }
    if (!summed && !target_) {
        // 8-bit unsigned normalised, as the game's light values are: each light's blend clamps to
        // 0-1 as the grid clamps each light's sum to 0-255, so a light never brightens the floor
        // past its own colours. (Not a float target, which doesn't clamp: overlapping lights, a
        // cleansing flame's ring, lit the floor brighter than its art. SDL's GPU renderer has no
        // 16-bit unorm format, and gives half floats for RGBA64.)
        target_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, h);
        if (!target_) {
            return;
        }
        SDL_SetTextureBlendMode(target_, SDL_BLENDMODE_MUL);
    }
    drawnSummed_ = summed;
    SDL_Texture* skyLit = summed && skySource_ ? sky_.draw(renderer, camera, outlineAtlas_, skyBlur_) : nullptr;
    SDL_Texture* shadeLit = summed && ambientShaded_ ? ambientShade_.draw(renderer, camera, outlineAtlas_, skyBlur_, kShadeSoft) : nullptr;
    // Each light's quad adds its colour into the target (or takes it away for an anti-light); alpha is left alone,
    // but for the float target's: how bright it is with the things' shadows, which the colour is without.
    // (The float target doesn't clamp at 0 either: nothing over an anti-light, whichever is more.)
    static const SDL_BlendMode atLeast = SDL_ComposeCustomBlendMode(
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_MAXIMUM, SDL_BLENDFACTOR_ONE,
        SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_MAXIMUM);

    constexpr int kQuad[6] = {0, 1, 2, 0, 2, 3};
    SDL_Texture* previous = SDL_GetRenderTarget(renderer);
    SDL_SetRenderTarget(renderer, summed ? sum_ : target_);
    SDL_SetRenderDrawColorFloat(renderer, ambient_[0] / 255.0f, ambient_[1] / 255.0f, ambient_[2] / 255.0f,
                                summed ? (0.3f * ambient_[0] + 0.59f * ambient_[1] + 0.11f * ambient_[2]) / 255 : 1.0f);
    SDL_RenderClear(renderer);
    SDL_GPURenderState* const state = shadowsBuilt_ ? shadowState_ : perPixel_;
    SDL_SetGPURenderState(renderer, state);
    const SDL_BlendMode adding = summed ? addedWhole() : added();
    // A sky light and its shadows over the view, by the same shader, which tells them by the alpha.
    const auto overView = [&](SDL_Texture* texture, SDL_BlendMode mode, float r, float g, float b) {
        const SDL_FColor c{r, g, b, -4};
        const float right = static_cast<float>(w), bottom = static_cast<float>(h);
        const SDL_Vertex v[4] = {{{0, 0}, c, {0, 0}}, {{right, 0}, c, {1, 0}}, {{right, bottom}, c, {1, 1}}, {{0, bottom}, c, {0, 1}}};
        SDL_SetTextureBlendMode(texture, mode);
        SDL_RenderGeometry(renderer, texture, v, 4, kQuad, 6);
    };
    // The ambient light's shadows. The faint glows of creatures and items are brightest right at their feet, where theirs
    // start: they're darkened with it. (Not with an anti-light about, which takes from the lights before it.)
    const bool glowsFirst = shadeLit && std::ranges::none_of(resolved_, &Resolved::anti);
    if (glowsFirst) {
        for (const Resolved& l : resolved_) {
            if (l.whole > 0 && l.glow) {
                addQuad(l, camera, static_cast<float>(l.row));
            }
        }
        drawQuads(renderer, adding);
    }
    if (shadeLit) {
        overView(shadeLit, alphaMultiplied(), 1, 1, 1);
    }
    for (const Resolved& l : resolved_) {
        if (l.whole <= 0 || (glowsFirst && l.glow)) {
            continue;
        }
        // (An anti-light takes from what's there so far: those before it first.)
        if (l.anti) {
            drawQuads(renderer, adding);
        }
        addQuad(l, camera, shadowsBuilt_ ? static_cast<float>(l.row) : 0.0f);
        if (l.anti) {
            drawQuads(renderer, summed ? takenAwayWhole() : takenAway());
            if (summed) {
                addQuad(l, camera, 0);
                for (SDL_Vertex& corner : vertices_) {
                    corner.color = {0, 0, 0, 0};
                }
                drawQuads(renderer, atLeast);
            }
        }
    }
    drawQuads(renderer, adding);
    if (sun_ && summed) {
        SDL_SetGPURenderState(renderer, nullptr);
        sun_->add(renderer, camera, outlineAtlas_, skyBlur_);
        SDL_SetGPURenderState(renderer, shadowState_);
    }
    if (skyLit) {
        overView(skyLit, addedWhole(), skySource_->color[0], skySource_->color[1], skySource_->color[2]);
    }
    if (bounce_ && summed) {
        SDL_SetGPURenderState(renderer, nullptr);
        bounce_->add(renderer, camera, sum_, shadowState_, ambient_);
        SDL_SetGPURenderState(renderer, shadowState_);
    }
    SDL_SetRenderTarget(renderer, previous);
    const float right = static_cast<float>(w);
    const float bottom = static_cast<float>(h);
    if (summed) {
        // Eased by the same shader, which tells it by the alpha; the colour is the ambient light.
        // (Hot, it goes past 1: the shader gives half of it, and this doubles what it's multiplied with.)
        const SDL_FColor c{ambient_[0] / 255.0f, ambient_[1] / 255.0f, ambient_[2] / 255.0f, hot_ > 0 ? -2.0f : -1.0f};
        const SDL_Vertex v[4] = {{{0, 0}, c, {0, 0}}, {{right, 0}, c, {1, 0}}, {{right, bottom}, c, {1, 1}}, {{0, bottom}, c, {0, 1}}};
        SDL_SetTextureBlendMode(sum_, hot_ > 0 ? twiceMultiplied() : SDL_BLENDMODE_MUL);
        SDL_RenderGeometry(renderer, sum_, v, 4, kQuad, 6);
        SDL_SetGPURenderState(renderer, nullptr);
        return;
    }
    SDL_SetGPURenderState(renderer, nullptr);
    const SDL_FRect whole{0, 0, right, bottom};
    SDL_RenderTexture(renderer, target_, &whole, &whole);
}

bool LightMap::drawAsIs(SDL_Renderer* renderer, int w, int h, SDL_Texture* seen)
{
    SDL_Texture* from = drawnSummed_ ? sum_ : target_;
    if (!perPixel() || !from || w <= 0 || h <= 0) {
        return false;
    }
    SDL_BlendMode was = SDL_BLENDMODE_NONE;
    SDL_GetTextureBlendMode(from, &was);
    SDL_SetTextureBlendMode(from, SDL_BLENDMODE_NONE);
    if (drawnSummed_) {
        // (eased as over the floor)
        constexpr int kQuad[6] = {0, 1, 2, 0, 2, 3};
        const SDL_FColor c{ambient_[0] / 255.0f, ambient_[1] / 255.0f, ambient_[2] / 255.0f, -1.0f};
        const auto right = static_cast<float>(w);
        const auto bottom = static_cast<float>(h);
        const float u0 = shown_.x, v0 = shown_.y, u1 = shown_.x + shown_.w, v1 = shown_.y + shown_.h;
        const SDL_Vertex v[4] = {{{0, 0}, c, {u0, v0}}, {{right, 0}, c, {u1, v0}}, {{right, bottom}, c, {u1, v1}}, {{0, bottom}, c, {u0, v1}}};
        SDL_SetGPURenderState(renderer, shadowState_);
        SDL_RenderGeometry(renderer, from, v, 4, kQuad, 6);
        SDL_SetGPURenderState(renderer, nullptr);
    } else {
        SDL_RenderTexture(renderer, from, nullptr, nullptr);
    }
    SDL_SetTextureBlendMode(from, was);
    if (seen) {
        // What the lights add to the ambient light (or take: it goes below 0 here), by the mask.
        const auto fill = [&](SDL_BlendMode mode) {
            SDL_SetRenderDrawBlendMode(renderer, mode);
            SDL_RenderFillRect(renderer, nullptr);
        };
        SDL_BlendMode drawWas = SDL_BLENDMODE_NONE;
        SDL_GetRenderDrawBlendMode(renderer, &drawWas);
        SDL_SetRenderDrawColor(renderer, ambient_[0], ambient_[1], ambient_[2], 255);
        fill(takenAway());
        drawOver(renderer, seen, SDL_BLENDMODE_MUL);
        fill(added());
        SDL_SetRenderDrawBlendMode(renderer, drawWas);
    }
    return true;
}

Rgb LightMap::sample(float x, float y) const
{
    if (perPixel()) {
        return sampleExact(x, y);
    }
    // Lattice coordinates, then bilinear between the four points around them.
    const float fx = (x - kOffset) / kStep;
    const float fy = (y - kOffset) / kStep;
    const int i = static_cast<int>(std::floor(fx));
    const int j = static_cast<int>(std::floor(fy));
    const Accum* p00 = at(i, j);
    const Accum* p10 = at(i + 1, j);
    const Accum* p01 = at(i, j + 1);
    const Accum* p11 = at(i + 1, j + 1);
    if (!p00 || !p10 || !p01 || !p11) {
        return ambient_;
    }
    const float tx = fx - static_cast<float>(i);
    const float ty = fy - static_cast<float>(j);
    const auto mix = [&](float a, float b, float c, float d) {
        const float top = a + (b - a) * tx;
        const float bottom = c + (d - c) * tx;
        return static_cast<std::uint8_t>(std::clamp(top + (bottom - top) * ty, 0.0f, 255.0f));
    };
    return {mix(p00->r, p10->r, p01->r, p11->r), mix(p00->g, p10->g, p01->g, p11->g),
            mix(p00->b, p10->b, p01->b, p11->b)};
}

void LightMap::drawOverlay(SDL_Renderer* renderer, const Camera& camera)
{
    if (width_ <= 0 || height_ <= 0) {
        return;
    }
    if (!texture_ || textureWidth_ < width_ || textureHeight_ < height_) {
        if (texture_) {
            SDL_DestroyTexture(texture_);
        }
        textureWidth_ = std::max(width_, 64);
        textureHeight_ = std::max(height_, 64);
        gridUp_ = false;
        texture_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, textureWidth_,
                                     textureHeight_);
        if (!texture_) {
            return;
        }
        SDL_SetTextureBlendMode(texture_, SDL_BLENDMODE_MUL);
        SDL_SetTextureScaleMode(texture_, SDL_SCALEMODE_LINEAR);
    }
    if (!gridUp_) {
        void* pixels = nullptr;
        int pitch = 0;
        if (!SDL_LockTexture(texture_, nullptr, &pixels, &pitch)) {
            return;
        }
        // One texel per lattice point; the MUL blend multiplies the floor by it.
        for (int y = 0; y < height_; ++y) {
            auto* row = static_cast<std::uint8_t*>(pixels) + static_cast<std::size_t>(y) * pitch;
            for (int x = 0; x < width_; ++x) {
                const auto& p = grid_[static_cast<std::size_t>(y) * width_ + x];
                row[x * 4 + 0] = static_cast<std::uint8_t>(p.r);
                row[x * 4 + 1] = static_cast<std::uint8_t>(p.g);
                row[x * 4 + 2] = static_cast<std::uint8_t>(p.b);
                row[x * 4 + 3] = 255;
            }
        }
        SDL_UnlockTexture(texture_);
        gridUp_ = true;
    }

    // Texel (x, y)'s centre is lattice point (originI + x, originJ + y); linear filtering then
    // interpolates between points exactly as the game's bilinear sample. The outer half texel
    // is clamped, which only touches the margin beyond the view.
    const SDL_FRect src{0, 0, static_cast<float>(width_), static_cast<float>(height_)};
    const float x0 = kStep * static_cast<float>(originI_) + kOffset - kStep / 2;
    const float y0 = kStep * static_cast<float>(originJ_) + kOffset - kStep / 2;
    const SDL_FRect dst{(x0 - camera.left()) * camera.zoom, (y0 - camera.top()) * camera.zoom,
                        kStep * static_cast<float>(width_) * camera.zoom, kStep * static_cast<float>(height_) * camera.zoom};
    SDL_RenderTexture(renderer, texture_, &src, &dst);
}

} // namespace noxsdl

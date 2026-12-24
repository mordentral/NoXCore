// Dynamic shadows' tables (light_shadow.hpp): a light's walls, then its objects, ray by ray; and the
// light that gets past them.
#include "light_shadow.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

namespace noxsdl::lightshadow {

namespace {

constexpr float kTurn = 2 * std::numbers::pi_v<float>;
constexpr float kRaysPerRadian = static_cast<float>(kRays) / kTurn;

struct Direction {
    float x = 0, y = 0;
};

const std::array<Direction, kRays>& directions()
{
    static const std::array<Direction, kRays> table = [] {
        std::array<Direction, kRays> t{};
        for (int k = 0; k < kRays; ++k) {
            const double a = (k + 0.5) * 2 * std::numbers::pi / kRays;
            t[static_cast<std::size_t>(k)] = {static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a))};
        }
        return t;
    }();
    return table;
}

/// The place of an offset from the light among the rays: ray k's own is k (they start half a ray in).
float rayAt(float dx, float dy)
{
    return std::atan2(dy, dx) * kRaysPerRadian - 0.5f;
}

/// Each ray from place `from` to `to` (from <= to, under a turn apart), those exactly at either end too:
/// two pieces that share a corner leave no ray between them.
template <class Fn>
void eachRay(float from, float to, Fn&& fn)
{
    const int first = static_cast<int>(std::ceil(from));
    const int last = std::min(static_cast<int>(std::floor(to)), first + kRays - 1);
    for (int k = first; k <= last; ++k) {
        fn(static_cast<std::size_t>(k & (kRays - 1)));
    }
}

float squaredToSegment(float x, float y, const Segment& s)
{
    const float ex = s.x1 - s.x0;
    const float ey = s.y1 - s.y0;
    const float length2 = ex * ex + ey * ey;
    const float t = length2 > 0 ? std::clamp(((x - s.x0) * ex + (y - s.y0) * ey) / length2, 0.0f, 1.0f) : 0.0f;
    const float dx = s.x0 + ex * t - x;
    const float dy = s.y0 + ey * t - y;
    return dx * dx + dy * dy;
}

/// Whether the light stands in the object (on its edge counts).
bool holds(const Caster& c, float x, float y)
{
    const float dx = x - c.x;
    const float dy = y - c.y;
    if (!c.box) {
        return dx * dx + dy * dy <= c.radius * c.radius;
    }
    bool left = false;
    bool right = false;
    for (std::size_t i = 0; i < 4; ++i) {
        const std::size_t j = (i + 1) % 4;
        const float cross = (c.corners[j * 2] - c.corners[i * 2]) * (dy - c.corners[i * 2 + 1]) -
                            (c.corners[j * 2 + 1] - c.corners[i * 2 + 1]) * (dx - c.corners[i * 2]);
        left = left || cross < 0;
        right = right || cross > 0;
    }
    return !(left && right);
}

/// Whether the object can throw a shadow in this light: not the light's own, nor one the light is in, and
/// there's some of it over the floor.
bool shades(const Light& light, const Caster& c)
{
    return !(light.owner != 0 && c.key == light.owner) && !holds(c, light.x, light.y) && c.radius > 0 && (c.endless || c.top > 0);
}

} // namespace

namespace {

/// Numbers mixed into one, for telling whether anything has changed (two that differ give the same once in 2^64).
class Key {
public:
    Key& with(std::uint64_t v)
    {
        key_ = (key_ ^ v) * 0x9E3779B97F4A7C15u;
        key_ ^= key_ >> 32;
        return *this;
    }
    Key& with(float a, float b) { return with(std::uint64_t{std::bit_cast<std::uint32_t>(a)} << 32 | std::bit_cast<std::uint32_t>(b)); }
    std::uint64_t get() const { return key_; }

private:
    std::uint64_t key_ = 0x2545F4914F6CDD1Du;
};

} // namespace

void index(Cells& cells, std::span<const Segment> segments)
{
    float half = 0;
    for (const Segment& s : segments) {
        half = std::max({half, std::abs(s.x1 - s.x0), std::abs(s.y1 - s.y0)});
    }
    cells.build(segments.size(), half / 2, [&](std::size_t i) {
        return std::pair{(segments[i].x0 + segments[i].x1) / 2, (segments[i].y0 + segments[i].y1) / 2};
    });
}

void index(Cells& cells, std::span<const Caster> casters)
{
    float widest = 0;
    for (const Caster& c : casters) {
        widest = std::max(widest, c.radius);
    }
    cells.build(casters.size(), widest, [&](std::size_t i) { return std::pair{casters[i].x, casters[i].y}; });
}

void Builder::setPieces(std::span<const Segment> segments, std::span<const Caster> casters)
{
    segments_ = segments;
    casters_ = casters;
    index(segmentCells_, segments);
    index(casterCells_, casters);
    segmentKeys_.clear();
    for (const Segment& s : segments) {
        segmentKeys_.push_back(Key{}.with(s.x0, s.y0).with(s.x1, s.y1).get());
    }
    casterKeys_.clear();
    for (const Caster& c : casters) {
        Key key;
        key.with(c.x, c.y).with(c.radius, c.top).with(std::uint64_t{c.key} << 3 | (c.box ? 4u : 0u) | (c.endless ? 2u : 0u) | (c.outline < 0 ? 0u : 1u));
        for (std::size_t i = 0; c.box && i < c.corners.size(); i += 2) {
            key.with(c.corners[i], c.corners[i + 1]);
        }
        casterKeys_.push_back(c.slight ? 0 : key.get()); // (which no ray has)
    }
}

std::uint64_t Builder::keyOf(const Light& light) const
{
    // (By where their middles are, not by the cells they're in, which go by all there is this frame.)
    const auto near = [&](float x, float y, float reach) {
        const float r = light.radius + reach;
        return (x - light.x) * (x - light.x) + (y - light.y) * (y - light.y) < r * r;
    };
    std::uint64_t pieces = 0; // (added up: their order is no matter)
    segmentCells_.around(light.x, light.y, light.radius, [&](std::uint32_t i) {
        const Segment& s = segments_[i];
        const float half = (std::abs(s.x1 - s.x0) + std::abs(s.y1 - s.y0)) / 2;
        if (near((s.x0 + s.x1) / 2, (s.y0 + s.y1) / 2, half)) {
            pieces += segmentKeys_[i];
        }
    });
    casterCells_.around(light.x, light.y, light.radius, [&](std::uint32_t i) {
        if (near(casters_[i].x, casters_[i].y, casters_[i].radius)) {
            pieces += casterKeys_[i];
        }
    });
    return Key{}.with(light.x, light.y).with(light.height, light.radius).with(light.whole, 0).with(light.owner).with(pieces).get();
}

std::uint64_t Builder::keyOf(std::span<const std::uint32_t> casters) const
{
    std::uint64_t all = 0;
    for (const std::uint32_t i : casters) {
        all += casterKeys_[i] + !casters_[i].slight;
    }
    return all;
}

Thrown throwOutline(const Light& light, float x, float y, float top)
{
    Thrown t;
    const float dx = x - light.x;
    const float dy = y - light.y;
    const float distance = std::sqrt(dx * dx + dy * dy);
    if (distance > 0) {
        t.dirX = dx / distance;
        t.dirY = dy / distance;
    }
    top = std::max(top, 1.0f);
    t.height = std::max(light.height, top * kWidest / (kWidest - 1));
    const float stretch = top / (t.height - top); // its top's shadow past the feet, over the light's distance
    t.length = std::min(distance * stretch, top * kLongest);
    t.distance = t.length / stretch;
    t.x = dx - t.dirX * t.distance;
    t.y = dy - t.dirY * t.distance;
    return t;
}

Point Builder::offWalls(const Light& light, const Point* shines) const
{
    // Which side of a wall's line something is on: over 0 below it on the screen (a line straight up: right of it).
    const auto normalOf = [](const Segment& s) {
        const float ex = s.x1 - s.x0;
        const float ey = s.y1 - s.y0;
        const float length = std::sqrt(ex * ex + ey * ey);
        if (!(length > 0)) {
            return Point{};
        }
        return ex > 0 || (ex == 0 && ey < 0) ? Point{-ey / length, ex / length} : Point{ey / length, -ex / length};
    };
    constexpr float kRightOn = 1; // (this far behind the wall counts as on it)
    Point at{light.x, light.y};
    // (Out from one wall may be nearer another: walls meet at right angles, so twice does.)
    for (int i = 0; i < 2; ++i) {
        segmentCells_.around(at.x, at.y, kHangs, [&](std::uint32_t n) {
            const Segment& s = segments_[n];
            if (squaredToSegment(at.x, at.y, s) >= kHangs * kHangs) {
                return;
            }
            const Point normal = normalOf(s);
            const auto off = [&](float x, float y) { return (x - s.x0) * normal.x + (y - s.y0) * normal.y; };
            const float shone = shines ? shines->x * normal.x + shines->y * normal.y : 0;
            const float side = shone != 0 ? shone : off(light.x, light.y) + kRightOn;
            const float more = kHangs - (side < 0 ? -off(at.x, at.y) : off(at.x, at.y));
            if (more > 0) {
                at.x += (side < 0 ? -normal.x : normal.x) * more;
                at.y += (side < 0 ? -normal.y : normal.y) * more;
            }
        });
    }
    return at;
}

float Builder::room(const Light& light) const
{
    float near = kRoomy;
    segmentCells_.around(light.x, light.y, kRoomy, [&](std::uint32_t i) { near = std::min(near, std::sqrt(squaredToSegment(light.x, light.y, segments_[i]))); });
    casterCells_.around(light.x, light.y, kRoomy, [&](std::uint32_t i) {
        const Caster& c = casters_[i];
        if (!c.slight && !(light.owner != 0 && c.key == light.owner) && c.radius > 0 && (c.endless || c.top > 0)) {
            near = std::min(near, std::hypot(c.x - light.x, c.y - light.y) - c.radius);
        }
    });
    return std::clamp((near - kOnWall) / (kRoomy - kOnWall), 0.0f, 1.0f);
}

void Builder::walls(const Light& light, Row row) const
{
    std::ranges::fill(row, Ray{});
    if (light.whole > 0 && light.radius > 0) {
        segmentCells_.around(light.x, light.y, light.radius, [&](std::uint32_t i) { addSegment(light, segments_[i], row); });
    }
}

void Builder::outlined(const Light& light, ConstRow row, std::vector<std::uint32_t>& out) const
{
    out.clear();
    if (!(light.whole > 0 && light.radius > 0)) {
        return;
    }
    const auto away = [&](std::uint32_t i) { return std::hypot(casters_[i].x - light.x, casters_[i].y - light.y); };
    casterCells_.around(light.x, light.y, light.radius, [&](std::uint32_t i) {
        const Caster& c = casters_[i];
        const float distance = away(i);
        if (c.outline < 0 || !shades(light, c) || !(distance < light.radius)) {
            return;
        }
        // (Behind a wall all across, it throws none.)
        const float half = std::asin(std::min(c.radius / distance, 1.0f)) * kRaysPerRadian;
        const float middle = rayAt(c.x - light.x, c.y - light.y);
        bool reached = false;
        eachRay(middle - half, middle + half, [&](std::size_t k) { reached = reached || row[k].wall * light.whole > distance - c.radius; });
        if (reached) {
            out.push_back(i);
        }
    });
    std::ranges::sort(out, {}, away);
}

void Builder::objects(const Light& light, Row row, std::span<const std::uint32_t> without) const
{
    if (light.whole > 0 && light.radius > 0) {
        casterCells_.around(light.x, light.y, light.radius, [&](std::uint32_t i) {
            if (std::ranges::find(without, i) == without.end()) {
                addCaster(light, casters_[i], row);
            }
        });
    }
}

void Builder::add(const Light& light, Row row, std::span<const std::uint32_t> casters) const
{
    for (const std::uint32_t i : casters) {
        addCaster(light, casters_[i], row);
    }
}

void Builder::addSegment(const Light& light, const Segment& s, Row row) const
{
    const float distance2 = squaredToSegment(light.x, light.y, s);
    if (distance2 < kOnWall * kOnWall || !(distance2 < light.radius * light.radius)) {
        return;
    }
    const float ax = s.x0 - light.x;
    const float ay = s.y0 - light.y;
    const float bx = s.x1 - light.x;
    const float by = s.y1 - light.y;
    float from = rayAt(ax, ay);
    float to = rayAt(bx, by);
    if (from > to) {
        std::swap(from, to);
    }
    if (to - from > kRays / 2) { // (over the turn's end: the short way round)
        from += kRays;
        std::swap(from, to);
    }
    // The ray's distance to the piece's line, kept between its nearest point and its furthest end
    // (seen all but end on, the line's own is anything).
    const float ex = bx - ax;
    const float ey = by - ay;
    const float cross = ax * ey - ay * ex;
    const float least = std::sqrt(distance2);
    const float most = std::sqrt(std::max(ax * ax + ay * ay, bx * bx + by * by));
    const float endOn = 1e-5f * std::sqrt(ex * ex + ey * ey); // (seen end on: only rounding is left of the line's)
    const float scale = 1 / light.whole;
    const auto& dir = directions();
    eachRay(from, to, [&](std::size_t k) {
        const float along = dir[k].x * ey - dir[k].y * ex;
        const float d = std::abs(along) > endOn ? std::clamp(cross / along, least, most) : least;
        row[k].wall = std::min(row[k].wall, d * scale);
    });
}

void Builder::addCaster(const Light& light, const Caster& c, Row row) const
{
    const float dx = c.x - light.x;
    const float dy = c.y - light.y;
    const float distance2 = dx * dx + dy * dy;
    const float reach = light.radius + c.radius;
    if (c.slight || !(distance2 < reach * reach) || !shades(light, c)) {
        return;
    }
    const float scale = 1 / light.whole;
    // Its shadow's length over its far side's distance; none: it has no end.
    const bool ends = !c.endless && c.top < light.height;
    const float stretch = ends ? light.height / (light.height - c.top) : 0;
    const float length = c.outline < 0 ? 0 : throwOutline(light, c.x, c.y, c.top).length; // (its outline's: that far at most)
    const auto shade = [&](std::size_t k, float first, float last) {
        Ray& ray = row[k];
        const float limit = std::min(light.radius * scale, ray.wall);
        const float start = first * scale;
        const float end = ends ? std::min(last * scale * stretch, kFarEnd) : kNoEnd;
        const float until = c.outline < 0 ? end : std::min(end, (last + length) * scale);
        if (start >= limit) {
            return; // (behind the wall: joined to a shadow before it, it would only make that one's end wrong)
        }
        if (ray.end <= 0) {
            ray.start = start;
            ray.end = end;
            ray.until = until;
        } else if (start <= std::min(ray.end, ray.until) && ray.start <= std::min(end, until)) {
            ray.start = std::min(ray.start, start);
            ray.end = std::max(ray.end, end);
            ray.until = std::max(ray.until, until);
        } else {
            const auto seen = [&](float a, float b) { return std::min(b, limit) - std::min(a, limit); };
            if (seen(start, std::min(end, until)) > seen(ray.start, std::min(ray.end, ray.until))) {
                ray.start = start;
                ray.end = end;
                ray.until = until;
            }
        }
    };
    const auto& dir = directions();
    if (!c.box) {
        // The rays within the angle its circle takes, each between the two places it crosses it.
        const float distance = std::sqrt(distance2);
        const float half = std::asin(std::min(c.radius / distance, 1.0f)) * kRaysPerRadian;
        const float middle = rayAt(dx, dy);
        eachRay(middle - half, middle + half, [&](std::size_t k) {
            const float along = dir[k].x * dx + dir[k].y * dy;
            const float chord = std::sqrt(std::max(c.radius * c.radius - (distance2 - along * along), 0.0f));
            shade(k, along - chord, along + chord);
        });
        return;
    }
    // A box: the rays between its outermost corners, each cut by the box's four edges.
    std::array<float, 8> p{};
    for (std::size_t i = 0; i < 4; ++i) {
        p[i * 2] = c.corners[i * 2] + dx;
        p[i * 2 + 1] = c.corners[i * 2 + 1] + dy;
    }
    const float middle = rayAt(dx, dy);
    float from = 0;
    float to = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        // (From its middle's ray the short way: the light is outside it, so all of it is within half a turn.)
        const float off = std::remainder(rayAt(p[i * 2], p[i * 2 + 1]) - middle, static_cast<float>(kRays));
        from = std::min(from, off);
        to = std::max(to, off);
    }
    eachRay(middle + from, middle + to, [&](std::size_t k) {
        float first = kNoEnd * light.whole;
        float last = 0;
        for (std::size_t i = 0; i < 4; ++i) {
            const std::size_t j = (i + 1) % 4;
            const float ex = p[j * 2] - p[i * 2];
            const float ey = p[j * 2 + 1] - p[i * 2 + 1];
            const float along = dir[k].x * ey - dir[k].y * ex;
            if (along == 0) {
                continue;
            }
            const float d = (p[i * 2] * ey - p[i * 2 + 1] * ex) / along;
            const float t = (p[i * 2] * dir[k].y - p[i * 2 + 1] * dir[k].x) / along; // where on the edge
            if (d >= 0 && t >= -1e-5f && t <= 1.00001f) { // (a hair over: a ray in by a corner misses neither edge)
                first = std::min(first, d);
                last = std::max(last, d);
            }
        }
        if (last > 0) {
            shade(k, first, last);
        }
    });
}

void fadeSides(Row row, float towards, float half)
{
    constexpr float kFades = 0.4f; // of the half width, from its side in
    for (int k = 0; k < kRays; ++k) {
        const float off = std::abs(std::remainder((static_cast<float>(k) + 0.5f) / kRaysPerRadian - towards, kTurn));
        const float in = half > 0 ? std::clamp((half - off) / (half * kFades), 0.0f, 1.0f) : 0.0f;
        row[static_cast<std::size_t>(k)].side = in * in * (3 - 2 * in);
    }
}

void pack(Row row, std::span<std::uint16_t, kRays * 4> out)
{
    // A half's bits are a float's with 13 fewer of fraction and the exponent's zero moved: the
    // distances are all between 0 and 100, so only what's next to nothing needs another way (0).
    constexpr std::uint32_t kExponent = (127u - 15u) << 23;
    constexpr float kLeast = 1.0f / 16384;
    const auto half = [](float& v) {
        const std::uint32_t bits = v < kLeast ? kExponent : (std::bit_cast<std::uint32_t>(v) + 0x1000u) & ~0x1FFFu;
        v = bits == kExponent ? 0.0f : std::bit_cast<float>(bits);
        return static_cast<std::uint16_t>((bits - kExponent) >> 13);
    };
    for (std::size_t k = 0; k < kRays; ++k) {
        out[k * 4] = half(row[k].wall);
        out[k * 4 + 1] = half(row[k].start);
        out[k * 4 + 2] = half(row[k].end);
        out[k * 4 + 3] = half(row[k].side);
    }
}

std::uint16_t toHalf(float v)
{
    constexpr std::uint32_t kExponent = (127u - 15u) << 23;
    const std::uint32_t bits = std::bit_cast<std::uint32_t>(std::min(std::abs(v), 65504.0f));
    const auto sign = static_cast<std::uint16_t>(v < 0 ? 0x8000u : 0u);
    // (Written so that what's no number is 0 too.)
    return !(std::abs(v) >= 1.0f / 16384) ? std::uint16_t{0} : static_cast<std::uint16_t>(sign | ((bits + 0x1000u - kExponent) >> 13));
}

void pack(const OutlineTexels& outline, std::span<std::uint16_t, kOutlineTexels * 4> out)
{
    std::ranges::transform(std::bit_cast<std::array<float, kOutlineTexels * 4>>(outline), out.begin(), toHalf);
}

void pack(const RowTexels& texels, std::span<std::uint16_t, kLightTexels * 4> out)
{
    std::ranges::transform(std::bit_cast<std::array<float, kLightTexels * 4>>(texels), out.begin(), toHalf);
}

void pack(const CutTexels& cut, std::span<std::uint16_t, 4> out)
{
    std::ranges::transform(std::bit_cast<std::array<float, 4>>(cut), out.begin(), toHalf);
}

namespace {

/// The rays round an offset from the light, as the shader takes them: `middle` the nearest, `ray` the
/// offset's own place among them.
struct Window {
    float distance, ray;
    int middle;
    Window(float x, float y) : distance(std::sqrt(x * x + y * y)), ray(distance > 1e-5f ? rayAt(x, y) : -0.5f)
    {
        middle = static_cast<int>(std::floor(ray + 0.5f));
    }
    const Ray& at(ConstRow row, int i) const { return row[static_cast<std::size_t>((middle + i + kRays) & (kRays - 1))]; }
    float off(int i) const { return std::abs(static_cast<float>(middle + i) - ray); }
};

} // namespace

float taken(float part, int darkness)
{
    if (darkness <= 0 || darkness >= 100) {
        return darkness <= 0 ? 0.0f : 1.0f;
    }
    return std::pow(part, std::log(static_cast<float>(darkness) / 100) / std::log(static_cast<float>(kUsualDarkness) / 100));
}

float wallShare(ConstRow row, float x, float y, float from)
{
    const Window w(x, y);
    float open = 0;
    float all = 0;
    for (int i = -1; i <= 1; ++i) { // (further out weighs nothing)
        const float weight = std::max(0.0f, 1.5f - w.off(i));
        const Ray& ray = w.at(row, i);
        // (Its side only from a little way out: what stands at a cone's light, a window it's in, is lit whole.)
        const float side = 1 + (ray.side - 1) * std::clamp(std::min(w.distance, from) * 4 - 0.5f, 0.0f, 1.0f);
        open += w.distance < ray.wall ? weight * side : 0.0f;
        all += weight;
    }
    return open / all;
}

float objectShare(ConstRow row, float x, float y, const Look& look, float low, float high)
{
    const Window w(x, y);
    const float d = w.distance;
    // How much of the height from low to high a ray's shadow takes in: at d it's (1 - d / end) of the
    // light's height deep; one with no end is there at any height.
    const auto shaded = [&](const Ray& ray) {
        const float last = std::min(ray.end, ray.until);
        if (!(d > ray.start && d < last)) {
            return 0.0f;
        }
        if (last >= kNoEnd) {
            return 1.0f;
        }
        // (Its far end as soft as on the floor: what's tall is lit from its top down sooner than that.)
        const float tip = std::clamp((last - d) / std::max((last - ray.start) * look.tip, 1e-5f), 0.0f, 1.0f);
        const float top = ray.end >= kNoEnd ? kNoEnd : 1 - d / ray.end;
        return high > low ? std::min(std::clamp((top - low) / (high - low), 0.0f, 1.0f), tip) : low <= 0 || top > low ? tip : 0.0f;
    };
    std::array<float, 7> cover{};
    float behind = 0;
    for (int i = -3; i <= 3; ++i) {
        const Ray& ray = w.at(row, i);
        float& c = cover[static_cast<std::size_t>(i + 3)];
        c = d < ray.wall ? shaded(ray) : 0.0f;
        if (c > 0) {
            behind = std::max(behind, d - ray.start);
        }
    }
    if (behind <= 0) {
        return 1;
    }
    const float half = std::clamp(1 + behind * look.softness + look.haze, 1.0f, 3.0f);
    float open = 0;
    float all = 0;
    for (int i = -3; i <= 3; ++i) {
        const float weight = d < w.at(row, i).wall ? std::max(0.0f, half + 0.5f - w.off(i)) : 0.0f;
        open += weight * (1 - look.objectStrength * cover[static_cast<std::size_t>(i + 3)]);
        all += weight;
    }
    return all > 0 ? 1 - (1 - open / all) * (1 - kHazeFill * look.haze) : 1.0f;
}

namespace {

/// How far the light, at (dx, dy) from the thing's middle, is from its edge (0 or less: in it).
float toEdge(const Receiver& r, float dx, float dy)
{
    const float distance = std::sqrt(dx * dx + dy * dy);
    const float a = std::sqrt(r.a[0] * r.a[0] + r.a[1] * r.a[1]);
    const float b = std::sqrt(r.b[0] * r.b[0] + r.b[1] * r.b[1]);
    if (!(a > 0 && b > 0)) {
        return distance - r.radius - a - b;
    }
    const float u = std::max(std::abs(dx * r.a[0] + dy * r.a[1]) / a - a, 0.0f);
    const float v = std::max(std::abs(dx * r.b[0] + dy * r.b[1]) / b - b, 0.0f);
    return std::sqrt(u * u + v * v);
}

} // namespace

Point besideWall(std::uint8_t arms, float x, float y, Point from)
{
    // Arm i lies at 90i - 45 degrees (y down): NE, SE, SW, NW, in wallArms' bits 1, 4, 8 and 2.
    constexpr std::uint8_t kBit[4] = {1, 4, 8, 2};
    if ((arms & 15) == 0) {
        return {x, y};
    }
    const auto arm = [&](int i) { return (arms & kBit[static_cast<std::size_t>(i & 3)]) != 0; };
    const float dx = from.x - x;
    const float dy = from.y - y;
    const int quarter = std::abs(dx) > std::abs(dy) ? (dx > 0 ? 0 : 2) : (dy > 0 ? 1 : 3); // between arms i and i + 1
    int first = quarter;
    int last = quarter + 1;
    while (!arm(first) && last - first < 4) {
        --first;
    }
    while (!arm(last) && last - first < 4) {
        ++last;
    }
    // (Round an outside corner too: the walls that go on from its arms are nearer than its middle.)
    const float middle = (45.0f * static_cast<float>(first + last) - 45.0f) * std::numbers::pi_v<float> / 180;
    const float half = 45.0f * static_cast<float>(last - first) * std::numbers::pi_v<float> / 180;
    const float out = last - first < 4 ? kOffWall / std::sin(half) : kOffWall;
    return {x + std::cos(middle) * out, y + std::sin(middle) * out};
}

bool meet(const Segment& a, const Segment& b)
{
    // Which side of the line `s` is on (x, y) is, by its sign.
    const auto side = [](const Segment& s, float x, float y) { return (s.x1 - s.x0) * (y - s.y0) - (s.y1 - s.y0) * (x - s.x0); };
    const auto overlap = [](float a0, float a1, float b0, float b1) { return std::max(a0, a1) >= std::min(b0, b1) && std::max(b0, b1) >= std::min(a0, a1); };
    return overlap(a.x0, a.x1, b.x0, b.x1) && overlap(a.y0, a.y1, b.y0, b.y1) && side(a, b.x0, b.y0) * side(a, b.x1, b.y1) <= 0 &&
           side(b, a.x0, a.y0) * side(b, a.x1, a.y1) <= 0;
}

Point besideLeaf(float x, float y, Point leaf, Point from)
{
    const float mx = x + leaf.x / 2;
    const float my = y + leaf.y / 2;
    const float length = std::sqrt(leaf.x * leaf.x + leaf.y * leaf.y);
    if (!(length > 0)) {
        return {mx, my};
    }
    const float out = (leaf.x * (from.y - my) - leaf.y * (from.x - mx) < 0 ? -kOffWall : kOffWall) / length;
    return {mx - leaf.y * out, my + leaf.x * out};
}

Shares shares(ConstRow row, const Light& light, const Receiver& to, const Look& look)
{
    const float scale = 1 / light.whole;
    const float walls = wallShare(row, (to.wallX - light.x) * scale, (to.wallY - light.y) * scale,
                                  std::hypot(to.x - light.x, to.y - light.y) * scale);
    if (walls <= 0) {
        return {};
    }
    float dx = to.objectX - light.x;
    float dy = to.objectY - light.y;
    if (to.reaches) {
        // Nearer the light than any of the thing itself, whichever ray that's on: the rays beside the
        // one to its middle count too, and may meet a box's corner sooner.
        const float distance = std::sqrt(dx * dx + dy * dy);
        if (distance > 0) {
            const float left = std::clamp(toEdge(to, dx, dy) - kOffEdge, 0.0f, distance) / distance;
            dx *= left;
            dy *= left;
        }
    }
    const float up = 1 / light.height;
    return {walls, objectShare(row, dx * scale, dy * scale, look, std::max(to.low, 0.0f) * up, std::max(to.high, 0.0f) * up)};
}

} // namespace noxsdl::lightshadow

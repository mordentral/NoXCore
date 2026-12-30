// What a character wears, one layer over another (view3d_worn.hpp).
#include "view3d_worn.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>

namespace noxsdl {

namespace worn {

namespace {

using Point = std::array<float, 3>;

Point minus(const Point& a, const Point& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
float dot(const Point& a, const Point& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Point cross(const Point& a, const Point& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
Point along(const Point& a, const Point& way, float t) { return {a[0] + way[0] * t, a[1] + way[1] * t, a[2] + way[2] * t}; }
Point unit(const Point& a)
{
    const float n = std::sqrt(std::max(dot(a, a), 1e-18f));
    return {a[0] / n, a[1] / n, a[2] / n};
}

constexpr float kInside = 5;    // an inner place comes out this far through at most,
constexpr float kOutside = 4;   // and lies this far under
constexpr float kFaces = 0.2f;  // the outer one's outside is what counts: it faces away from the bone
constexpr float kMostPoses = 0.75f;
constexpr float kRimIn = 1.5f;  // nothing is left out nearer than this to what isn't covered,
constexpr float kRimOut = 0.3f; // what comes through sooner
constexpr float kNeckIn = 3;    // (round the neck of a breastplate)
constexpr float kHemUp = 2.5f;  // above a breastplate's lower edge the shirt ends (the legwear goes up higher)
constexpr float kArm = 0.25f;   // what hangs by more than this on the arms is a sleeve
constexpr float kSpot = 2;      // a bare place with this much round it covered to
constexpr float kSpotShare = 0.7f; // this share is covered too
constexpr float kLoose = 1;     // what's under something cut steeper than this shows further down inside it (a boot's wide top)
constexpr float kHole = 6;      // a hole smaller than this isn't left out,
constexpr float kShard = 2;     // and a shard smaller than this goes with what's left out round it

/// Things in boxes of one size, by where they are.
class Boxes {
public:
    using Box = std::array<int, 3>;
    explicit Boxes(float size) : size_(size) {}
    int at(float v) const { return static_cast<int>(std::floor(v / size_)); }
    Box at(const Point& p) const { return {at(p[0]), at(p[1]), at(p[2])}; }
    void put(const Box& box, std::uint32_t what) { all_.push_back({box, what}); }
    void done()
    {
        Box high{};
        for (std::size_t k = 0; k < 3; ++k) {
            const auto of = [&](const auto& e) { return e.first[k]; };
            low_[k] = all_.empty() ? 0 : of(*std::ranges::min_element(all_, {}, of));
            high[k] = all_.empty() ? 0 : of(*std::ranges::max_element(all_, {}, of));
            many_[k] = std::min(high[k] - low_[k] + 1, kMost); // (one flung far out isn't looked for)
        }
        starts_.assign(static_cast<std::size_t>(many_[0]) * static_cast<std::size_t>(many_[1]) * static_cast<std::size_t>(many_[2]) + 1, 0);
        for (const auto& [box, what] : all_) {
            if (const std::ptrdiff_t n = number(box); n >= 0) {
                ++starts_[static_cast<std::size_t>(n) + 1];
            }
        }
        std::partial_sum(starts_.begin(), starts_.end(), starts_.begin());
        std::vector<std::uint32_t> next(starts_.begin(), starts_.end() - 1);
        sorted_.resize(starts_.back());
        for (const auto& [box, what] : all_) {
            if (const std::ptrdiff_t n = number(box); n >= 0) {
                sorted_[next[static_cast<std::size_t>(n)]++] = what;
            }
        }
        all_.clear();
    }
    template <typename Fn>
    void each(const Box& box, Fn&& fn) const
    {
        if (const std::ptrdiff_t n = number(box); n >= 0) {
            for (std::uint32_t i = starts_[static_cast<std::size_t>(n)]; i < starts_[static_cast<std::size_t>(n) + 1]; ++i) {
                fn(sorted_[i]);
            }
        }
    }
    /// All in the boxes `reach` touches round p.
    template <typename Fn>
    void around(const Point& p, float reach, Fn&& fn) const
    {
        for (int x = at(p[0] - reach); x <= at(p[0] + reach); ++x) {
            for (int y = at(p[1] - reach); y <= at(p[1] + reach); ++y) {
                for (int z = at(p[2] - reach); z <= at(p[2] + reach); ++z) {
                    each({x, y, z}, fn);
                }
            }
        }
    }

private:
    static constexpr int kMost = 128;
    std::ptrdiff_t number(const Box& box) const
    {
        const int x = box[0] - low_[0], y = box[1] - low_[1], z = box[2] - low_[2];
        return x < 0 || y < 0 || z < 0 || x >= many_[0] || y >= many_[1] || z >= many_[2] ? -1 : (static_cast<std::ptrdiff_t>(x) * many_[1] + y) * many_[2] + z;
    }
    float size_;
    Box low_{}, many_{};
    std::vector<std::pair<Box, std::uint32_t>> all_;
    std::vector<std::uint32_t> starts_, sorted_;
};

/// The way each joint's bone goes: to the first that hangs on it (the last one's: as the one before).
std::vector<Point> bonesOf(std::span<const Point> rest, std::span<const int> parents)
{
    std::vector<Point> out(rest.size(), Point{0, 1, 0});
    for (std::size_t j = 0; j < rest.size(); ++j) {
        const auto child = std::ranges::find(parents, static_cast<int>(j));
        const Point way = child != parents.end() ? minus(rest[static_cast<std::size_t>(child - parents.begin())], rest[j]) : Point{};
        if (dot(way, way) > 1e-6f) {
            out[j] = unit(way);
        } else if (parents[j] >= 0) {
            out[j] = out[static_cast<std::size_t>(parents[j])];
        }
    }
    return out;
}

/// The way out from the bones each place hangs on.
std::vector<Point> outwards(const Skin& s, std::span<const Point> rest, std::span<const int> parents)
{
    const std::vector<Point> bones = bonesOf(rest, parents);
    std::vector<Point> out(s.at.size());
    for (std::size_t i = 0; i < s.at.size(); ++i) {
        Point sum{};
        for (std::size_t k = 0; k < 4; ++k) {
            const std::size_t j = s.joints[i][k];
            if (s.weights[i][k] <= 0 || j >= rest.size()) {
                continue;
            }
            const Point from = minus(s.at[i], rest[j]);
            sum = along(sum, along(from, bones[j], -dot(from, bones[j])), s.weights[i][k]);
        }
        out[i] = unit(sum);
    }
    return out;
}

Matrix blended(const Skin& s, std::size_t i, const std::vector<Matrix>& pose)
{
    Matrix m{};
    for (std::size_t k = 0; k < 4; ++k) {
        if (s.weights[i][k] > 0 && s.joints[i][k] < pose.size()) {
            for (std::size_t c = 0; c < 12; ++c) {
                m[c] += pose[s.joints[i][k]][c] * s.weights[i][k];
            }
        }
    }
    return m;
}
Point placed(const Matrix& m, const Point& p, float w)
{
    return {m[0] * p[0] + m[1] * p[1] + m[2] * p[2] + m[3] * w, m[4] * p[0] + m[5] * p[1] + m[6] * p[2] + m[7] * w,
            m[8] * p[0] + m[9] * p[1] + m[10] * p[2] + m[11] * w};
}

/// The outer layer in a pose, to look for from the inner one's places.
class Shell {
public:
    Shell(const Skin& s, const std::vector<Matrix>& pose) : boxes_(kBox)
    {
        std::vector<Point> at(s.at.size()), facing(s.at.size());
        for (std::size_t i = 0; i < s.at.size(); ++i) {
            const Matrix m = blended(s, i, pose);
            at[i] = placed(m, s.at[i], 1);
            facing[i] = placed(m, s.facing[i], 0);
        }
        sides_.reserve(s.triangles.size() / 3);
        for (std::size_t t = 0; t + 2 < s.triangles.size(); t += 3) {
            const Point &a = at[s.triangles[t]], &b = at[s.triangles[t + 1]], &c = at[s.triangles[t + 2]];
            const Point &na = facing[s.triangles[t]], &nb = facing[s.triangles[t + 1]], &nc = facing[s.triangles[t + 2]];
            sides_.push_back({a, minus(b, a), minus(c, a), unit({na[0] + nb[0] + nc[0], na[1] + nb[1] + nc[1], na[2] + nb[2] + nc[2]}), 0});
            int lo[3], hi[3];
            for (std::size_t k = 0; k < 3; ++k) {
                const auto [least, most] = std::minmax({a[k], b[k], c[k]});
                lo[k] = boxes_.at(least);
                hi[k] = boxes_.at(most);
            }
            for (int x = lo[0]; x <= hi[0]; ++x) {
                for (int y = lo[1]; y <= hi[1]; ++y) {
                    for (int z = lo[2]; z <= hi[2]; ++z) {
                        boxes_.put({x, y, z}, static_cast<std::uint32_t>(sides_.size() - 1));
                    }
                }
            }
        }
        boxes_.done();
    }
    /// The furthest of its outside along `way` from p (under 0: behind p), or none: -infinity.
    float furthest(const Point& p, const Point& way)
    {
        ++asked_;
        float most = -std::numeric_limits<float>::infinity();
        Boxes::Box last{std::numeric_limits<int>::min(), 0, 0};
        for (float t = -kInside; t <= kOutside + 0.01f; t += kBox / 2) { // (a corner of a box may be missed: the next pose finds it)
            const Point here = along(p, way, t);
            const Boxes::Box box = boxes_.at(here);
            if (box == last) {
                continue;
            }
            last = box;
            boxes_.each(box, [&](std::uint32_t n) {
                Side& s = sides_[n];
                if (s.asked == asked_) {
                    return;
                }
                s.asked = asked_;
                if (dot(s.facing, way) <= kFaces) {
                    return;
                }
                const Point h = cross(way, s.ac);
                const float det = dot(s.ab, h);
                if (std::fabs(det) < 1e-9f) {
                    return;
                }
                const Point from = minus(p, s.a);
                const float u = dot(from, h) / det;
                const Point q = cross(from, s.ab);
                const float v = dot(way, q) / det;
                const float at = dot(s.ac, q) / det;
                if (u >= -0.05f && v >= -0.05f && u + v <= 1.05f && at >= -kInside && at <= kOutside) {
                    most = std::max(most, at);
                }
            });
        }
        return most;
    }

private:
    static constexpr float kBox = 1;
    struct Side {
        Point a, ab, ac, facing;
        std::uint32_t asked = 0;
    };
    std::vector<Side> sides_;
    Boxes boxes_;
    std::uint32_t asked_ = 0;
};

/// What's left out of a layer (1 a triangle) without its small holes and shards.
void evenOut(const Skin& skin, std::vector<std::uint8_t>& out)
{
    // One place has several points where the picture has a seam.
    std::vector<std::uint32_t> order(skin.at.size()), place(skin.at.size());
    std::iota(order.begin(), order.end(), 0u);
    std::ranges::sort(order, {}, [&](std::uint32_t i) { return skin.at[i]; });
    for (std::size_t i = 0; i < order.size(); ++i) {
        place[order[i]] = i > 0 && skin.at[order[i]] == skin.at[order[i - 1]] ? place[order[i - 1]] : order[i];
    }
    for (const auto& [what, least] : {std::pair<std::uint8_t, float>{std::uint8_t{1}, kHole}, std::pair<std::uint8_t, float>{std::uint8_t{0}, kShard}}) {
        std::vector<std::uint32_t> to(place.size());
        std::iota(to.begin(), to.end(), 0u);
        const auto root = [&](std::uint32_t i) {
            while (to[i] != i) {
                i = to[i] = to[to[i]];
            }
            return i;
        };
        std::vector<std::uint8_t> beside(place.size()); // (a small piece by itself, a button, is no shard)
        for (std::size_t t = 0; t < out.size(); ++t) {
            const std::uint32_t a = place[skin.triangles[t * 3]], b = place[skin.triangles[t * 3 + 1]], c = place[skin.triangles[t * 3 + 2]];
            if (out[t] == what) {
                to[root(b)] = root(a);
                to[root(c)] = root(a);
            } else {
                beside[a] = beside[b] = beside[c] = 1;
            }
        }
        std::vector<float> size(place.size());
        std::vector<std::uint8_t> edged(place.size());
        for (std::size_t t = 0; t < out.size(); ++t) {
            if (out[t] == what) {
                const std::uint32_t a = skin.triangles[t * 3], b = skin.triangles[t * 3 + 1], c = skin.triangles[t * 3 + 2], r = root(place[a]);
                const Point n = cross(minus(skin.at[b], skin.at[a]), minus(skin.at[c], skin.at[a]));
                size[r] += std::sqrt(dot(n, n)) / 2;
                edged[r] |= beside[place[a]] | beside[place[b]] | beside[place[c]];
            }
        }
        for (std::size_t t = 0; t < out.size(); ++t) {
            const std::uint32_t r = root(place[skin.triangles[t * 3]]);
            if (out[t] == what && edged[r] && size[r] < least) {
                out[t] = what ? 0 : 1;
            }
        }
    }
}

} // namespace

Kind kindOf(std::string_view n)
{
    if (n == "NAKED") {
        return Kind::Body;
    }
    if (n.ends_with("_PANTS")) {
        return Kind::Trousers;
    }
    if (n == "CHAIN_LEGGINGS") {
        return Kind::LongLeggings;
    }
    if (n == "PLATE_LEGGINGS") {
        return Kind::PlateLeggings;
    }
    if (n.ends_with("_LEGGINGS")) {
        return Kind::Leggings;
    }
    if (n.ends_with("_BOOTS")) {
        return Kind::Boots;
    }
    if (n == "STREET_SHIRT") {
        return Kind::StreetShirt;
    }
    if (n.ends_with("_SHIRT")) {
        return Kind::Shirt;
    }
    if (n == "LEATHER_ARMBANDS") {
        return Kind::Armbands;
    }
    if (n == "PLATE_ARMS") {
        return Kind::PlateArms;
    }
    if (n.ends_with("_TUNIC")) {
        return Kind::Tunic;
    }
    if (n == "PLATE_BREAST") {
        return Kind::Breastplate;
    }
    if (n.ends_with("_ROBE")) {
        return Kind::Robe;
    }
    if (n.ends_with("_HELM") || n.ends_with("_COIF")) {
        return Kind::Helm;
    }
    if (n.ends_with("_CLOAK")) {
        return Kind::Cloak;
    }
    return n == "QUIVER" ? Kind::Quiver : Kind::Other;
}

float dress(std::span<Item> items)
{
    constexpr float kLeggingsPull = 1.5f, kTrousersPush = -5, kOver = 1.2f;
    // A shirt's folds stand out further than the tunic or the armour over them: those are this much nearer than it. And a boot's top than plate leggings.
    constexpr float kBodyOver = 2.4f, kArmsOver = 1.6f, kBootsUnder = 0;
    // In a robe all but the boots and the bare legs comes this much nearer, which else come through its skirt; less with a cloak, nearer still, over it.
    constexpr float kOverBoots = 2.5f, kOverBootsCloak = 1.5f;
    // From the front the cloak goes this much further back than it is, or its hood comes through the clothes at the shoulders.
    constexpr float kCloakBack = 1.5f;
    const auto any = [&](auto... kinds) { return std::ranges::any_of(items, [&](const Item& i) { return ((i.kind == kinds) || ...); }); };
    const auto leave = [&](Kind kind) {
        for (Item& i : items) {
            i.drawn = i.drawn && i.kind != kind;
        }
    };
    const bool leggings = any(Kind::Leggings, Kind::LongLeggings, Kind::PlateLeggings), body = any(Kind::Tunic, Kind::Breastplate, Kind::Robe);
    if (leggings && any(Kind::Boots, Kind::LongLeggings)) {
        leave(Kind::Trousers); // (the shins covered too: nothing of them is seen but what comes through)
    }
    // Shirts the same: the street shirt under any other body clothes, every shirt under the robe.
    if (body || any(Kind::Shirt)) {
        leave(Kind::StreetShirt);
    }
    if (any(Kind::Robe)) {
        leave(Kind::Shirt);
        if (leggings) {
            leave(Kind::Trousers);
        }
    }
    if (any(Kind::Cloak)) {
        leave(Kind::Quiver); // (it hangs on the back, and the cloak over it)
    }

    // The legs, then the shirt over their waist, then the arms over its sleeves; the clothes over those have the most as it is.
    float legs = 0, shirt = 0, clothes = 0, skin = 0;
    bool shirted = false, collar = false;
    for (Item& i : items) {
        if (i.kind == Kind::Leggings || i.kind == Kind::LongLeggings || i.kind == Kind::PlateLeggings) {
            i.pull = i.pull == 0 ? kLeggingsPull : i.pull;
            legs = std::max(legs, i.pull);
        } else if (i.kind == Kind::Trousers && leggings) {
            // (Seen over bare shins or shoes they're wider than the leggings: the leggings' insides cover them too, as in the pictures.)
            i.pull = kTrousersPush;
        } else if (i.kind == Kind::Body) {
            skin = i.pull;
        }
    }
    for (Item& i : items) {
        if (i.drawn && (i.kind == Kind::Shirt || i.kind == Kind::StreetShirt)) {
            i.pull = leggings && !body ? std::max(i.pull, legs + kOver) : i.pull;
            shirt = shirted ? std::max(shirt, i.pull) : i.pull;
            shirted = true;
        }
    }
    for (Item& i : items) {
        if (shirted && (i.kind == Kind::Tunic || i.kind == Kind::Breastplate)) {
            i.pull = std::max(i.pull, shirt + kBodyOver);
        }
        if (i.drawn && (i.kind == Kind::Shirt || i.kind == Kind::StreetShirt || i.kind == Kind::Tunic || i.kind == Kind::Breastplate || i.kind == Kind::Robe)) {
            clothes = collar ? std::max(clothes, i.pull) : i.pull;
            collar = true;
        }
    }
    // Boots over trousers and over leather and chain leggings, as the game has them; the plate ones go over the boots.
    if (any(Kind::Leggings, Kind::LongLeggings) && !any(Kind::Robe)) {
        for (Item& i : items) {
            i.pull = i.kind == Kind::Boots ? std::max(i.pull, legs + kOver) : i.pull;
        }
    } else if (!any(Kind::Robe)) {
        const bool plate = any(Kind::PlateLeggings);
        for (Item& i : items) {
            i.pull = i.kind != Kind::Boots ? i.pull : plate ? kBootsUnder : std::max(i.pull, kOver);
        }
    }
    const float head = collar ? std::max(clothes - skin, 0.0f) : 0;
    const bool forward = collar && clothes >= kLeggingsPull; // (a shirt by itself isn't: the hood lies on it)
    const bool cloaked = any(Kind::Cloak), robed = any(Kind::Robe);
    const float overBoots = !robed ? 0.0f : cloaked ? kOverBootsCloak : kOverBoots;
    for (Item& i : items) {
        if ((i.kind == Kind::Armbands || i.kind == Kind::PlateArms) && shirted) {
            i.pull = std::max(i.pull, shirt + kArmsOver);
        } else if (i.kind == Kind::Helm) {
            i.pull += head;
        } else if (i.kind == Kind::Cloak) {
            i.back = forward ? kCloakBack : 0;
            i.pull -= i.back;
        }
        i.pull = robed && onLegs(i.kind) ? kTrousersPush : i.pull + (i.kind == Kind::Boots || i.kind == Kind::Body ? 0 : overBoots); // (behind its skirt: seen where that doesn't reach)
    }
    return collar ? head + overBoots : 0;
}

bool onLegs(Kind kind) { return kind == Kind::Trousers || kind == Kind::Leggings || kind == Kind::LongLeggings || kind == Kind::PlateLeggings; }

bool baresShins(std::string_view clip)
{
    static constexpr std::string_view kMoves[] = {"RUN", "JUMP", "SNEAK", "DIE", "DEAD"};
    return std::ranges::find(kMoves, clip) != std::end(kMoves);
}

float cloakShare(const Point& back, const Point& eye)
{
    return std::clamp(0.5f + dot(unit(back), unit(eye)), 0.0f, 1.0f);
}

float cloakPull(float share, float back)
{
    return share * kCloakPull + std::min(share * 2, 1.0f) * back; // (someone leaning forward, seen from above: his back too)
}

float limbShare(std::string_view joint, bool breastplate)
{
    if (joint.starts_with("arm")) {
        return breastplate ? 0.3f : 1.0f;
    }
    for (const std::string_view of : {"forearm", "hand", "grip", "curl", "item"}) {
        if (joint.starts_with(of)) {
            return 1;
        }
    }
    return 0;
}

float cutUnder(Kind inner, Kind outer)
{
    constexpr float kHem = 0.8f, kSleeve = 0.4f, kCuff = 3;
    const bool shirt = outer == Kind::StreetShirt || outer == Kind::Shirt;
    if (outer == Kind::Robe && onLegs(inner)) {
        return kHem;
    }
    switch (inner) {
    case Kind::Trousers: return outer == Kind::Boots || shirt || outer == Kind::Tunic ? kHem : -1;
    // (Not under the breastplate: its lower edge stands off, and the leggings' skirt shows under it. Nor further back: the lining under that edge would show in their place.)
    case Kind::Leggings:
    case Kind::LongLeggings: return outer == Kind::Boots ? kCuff : shirt || outer == Kind::Tunic ? kHem : -1;
    case Kind::PlateLeggings: return shirt || outer == Kind::Tunic ? kHem : -1; // (over the boots)
    // (Nor under armbands: a wide sleeve hangs over them.)
    // (The street shirt isn't drawn under other clothes.)
    case Kind::StreetShirt: return outer == Kind::PlateArms ? kSleeve : -1;
    case Kind::Shirt: return outer == Kind::PlateArms || outer == Kind::Tunic || outer == Kind::Breastplate ? kSleeve : -1;
    default: return -1;
    }
}

std::vector<std::uint8_t> above(const Skin& inner, float height)
{
    std::vector<std::uint8_t> out(inner.triangles.size() / 3);
    const auto up = [&](std::size_t i) { return inner.at[inner.triangles[i]][1] > height; };
    for (std::size_t t = 0; t < out.size(); ++t) {
        out[t] = up(t * 3) && up(t * 3 + 1) && up(t * 3 + 2) ? 1 : 0;
    }
    return out;
}

std::vector<std::uint8_t> covered(const Skin& inner, const Skin& outer, std::span<const std::vector<Matrix>> poses, std::span<const Point> rest,
                                  std::span<const int> parents, float slope, const Plated* plated)
{
    const std::size_t count = inner.at.size();
    std::vector<std::uint8_t> out(inner.triangles.size() / 3);
    const std::vector<Point> ways = outwards(inner, rest, parents);
    const int need = std::max(static_cast<int>(std::ceil(static_cast<float>(poses.size()) * kMostPoses)), 1);
    std::vector<int> under(count), through(count);
    std::vector<float> off(count);
    std::vector<std::uint8_t> sleeve(count), hem(count);
    if (plated && !outer.at.empty()) {
        const float edge = std::ranges::min(outer.at, {}, [](const Point& p) { return p[1]; })[1] + kHemUp;
        for (std::size_t i = 0; i < count; ++i) {
            float arm = 0;
            for (std::size_t k = 0; k < 4; ++k) {
                const std::size_t j = inner.joints[i][k];
                arm += j < plated->arms.size() && plated->arms[j] ? inner.weights[i][k] : 0;
            }
            sleeve[i] = arm > kArm ? 1 : 0;
            hem[i] = !sleeve[i] && inner.at[i][1] < edge ? 1 : 0;
        }
    }
    for (std::size_t n = 0; n < poses.size(); ++n) {
        Shell shell(outer, poses[n]);
        const int least = need - static_cast<int>(poses.size() - n); // (fewer than that by now: it won't be)
        for (std::size_t i = 0; i < count; ++i) {
            if (under[i] < least) {
                continue;
            }
            const Matrix m = blended(inner, i, poses[n]);
            const float t = shell.furthest(placed(m, inner.at[i], 1), unit(placed(m, ways[i], 0)));
            if (t >= -kInside) {
                ++under[i];
                through[i] += t < 0 ? 1 : 0;
                off[i] = std::max(off[i], t);
            }
        }
    }
    std::vector<std::uint8_t> is(count);
    bool any = false;
    for (std::size_t i = 0; i < count; ++i) {
        is[i] = (under[i] >= need || hem[i]) && !sleeve[i] ? 1 : 0;
        any = any || is[i];
    }
    if (!any) {
        return out;
    }
    // A bare spot with covered places all round it is covered.
    Boxes places(kSpot);
    for (std::uint32_t i = 0; i < count; ++i) {
        places.put(places.at(inner.at[i]), i);
    }
    places.done();
    std::vector<std::uint32_t> spots;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (is[i] || sleeve[i]) {
            continue;
        }
        int all = 0, good = 0;
        places.around(inner.at[i], kSpot, [&](std::uint32_t k) {
            const Point d = minus(inner.at[k], inner.at[i]);
            if (dot(d, d) <= kSpot * kSpot) {
                ++all;
                good += is[k];
            }
        });
        if (static_cast<float>(good) >= kSpotShare * static_cast<float>(all)) {
            spots.push_back(i);
        }
    }
    for (const std::uint32_t i : spots) {
        is[i] = 1;
        through[i] = 1;
        under[i] = 1;
    }
    // Left out from a little inside the edge on.
    std::vector<std::uint8_t> gone(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (!is[i]) {
            continue;
        }
        if (hem[i]) {
            gone[i] = 1;
            continue;
        }
        const float rim = plated ? kNeckIn : slope <= kLoose && through[i] * 2 > under[i] ? kRimOut : std::max(kRimIn, off[i] * slope);
        bool bare = false;
        places.around(inner.at[i], rim, [&](std::uint32_t k) {
            const Point d = minus(inner.at[k], inner.at[i]);
            bare = bare || (!is[k] && dot(d, d) <= rim * rim);
        });
        gone[i] = bare ? 0 : 1;
    }
    for (std::size_t t = 0; t < out.size(); ++t) {
        out[t] = gone[inner.triangles[t * 3]] & gone[inner.triangles[t * 3 + 1]] & gone[inner.triangles[t * 3 + 2]];
    }
    evenOut(inner, out);
    return out;
}

} // namespace worn

std::unique_ptr<WornCuts> WornCuts::create(AssetPack& pack)
{
    const int who = pack.figure("Player");
    if (who < 0) {
        return nullptr;
    }
    std::unique_ptr<WornCuts> out(new WornCuts(pack));
    const AssetPack::Figure& g = pack.figures()[static_cast<std::size_t>(who)];
    out->figure_ = &g;
    out->layers_.resize(g.layers.size());
    bool any = false;
    const bool given = std::ranges::any_of(g.layers, [](const auto& l) { return !l.cuts.empty(); });
    for (std::size_t i = 0; i < g.layers.size(); ++i) {
        Layer& layer = out->layers_[i];
        layer.geometry = pack.meshes()[g.layers[i].mesh].geometry;
        if (given) {
            for (const auto& cut : g.layers[i].cuts) {
                if (layer.outer.size() < 32) {
                    layer.outer.push_back(cut.under);
                    layer.blobs.push_back(cut.blob);
                }
            }
            continue;
        }
        for (std::size_t o = 0; o < g.layers.size() && layer.outer.size() < 32; ++o) {
            const float slope = worn::cutUnder(worn::kindOf(g.layers[i].name), worn::kindOf(g.layers[o].name));
            if (slope >= 0) {
                layer.outer.push_back(static_cast<std::uint16_t>(o));
                layer.slopes.push_back(slope);
                any = true;
            }
        }
    }
    if (given) {
        return out;
    }
    if (!any) {
        return nullptr;
    }
    const std::size_t joints = g.joints.size();
    float knee = 0, foot = 0;
    for (const auto& j : g.joints) {
        // (The inverse of a turn and a place: where the joint is at rest.)
        const auto& m = j.inverse;
        out->rest_.push_back({-(m[0] * m[3] + m[4] * m[7] + m[8] * m[11]), -(m[1] * m[3] + m[5] * m[7] + m[9] * m[11]), -(m[2] * m[3] + m[6] * m[7] + m[10] * m[11])});
        out->parents_.push_back(j.parent);
        out->arms_.push_back(worn::limbShare(j.name, false) > 0 ? 1 : 0);
        if (j.name == "shin.L") {
            knee = out->rest_.back()[1];
        } else if (j.name == "foot.L") {
            foot = out->rest_.back()[1];
        }
    }
    out->shins_ = knee + 0.1f * (knee - foot);
    // Poses unlike each other: what's covered in most of them stays covered.
    static constexpr std::pair<std::string_view, int> kPoses[] = {{"IDLE", 0}, {"WALK", 0}, {"WALK", 6}, {"JUMP", 4},
                                                                 {"SWORD_STRIKE", 3}, {"CAST_SPELL", 4}, {"BERSERKER_CHARGE", 4}, {"PUNCH_RIGHT_HOOK", 3}};
    const auto after = [](const worn::Matrix& a, const worn::Matrix& b) {
        worn::Matrix m{};
        for (std::size_t r = 0; r < 3; ++r) {
            for (std::size_t c = 0; c < 4; ++c) {
                m[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c] + (c == 3 ? a[r * 4 + 3] : 0.0f);
            }
        }
        return m;
    };
    for (const auto& [name, key] : kPoses) {
        const int c = g.clip(name);
        if (c < 0 || g.clips[static_cast<std::size_t>(c)].samples == 0) {
            continue;
        }
        const auto& clip = g.clips[static_cast<std::size_t>(c)];
        const std::size_t sample = std::min<std::size_t>(static_cast<std::size_t>(key) * clip.perKey, clip.samples - std::size_t{1});
        std::vector<worn::Matrix> now(joints), &pose = out->poses_.emplace_back(joints);
        for (std::size_t j = 0; j < joints; ++j) {
            const auto& [x, y, z, w, px, py, pz] = g.samples[clip.track + sample * joints + j];
            const worn::Matrix own{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), px, 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), py,
                                   2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y), pz};
            now[j] = g.joints[j].parent >= 0 ? after(now[static_cast<std::size_t>(g.joints[j].parent)], own) : own;
            pose[j] = after(now[j], g.joints[j].inverse);
        }
    }
    return out->poses_.empty() ? nullptr : std::move(out);
}

const WornCuts::Layer* WornCuts::layerOf(std::uint32_t geometry) const
{
    const auto it = std::ranges::find_if(layers_, [&](const Layer& l) { return l.geometry == geometry && !l.outer.empty(); });
    return it != layers_.end() ? &*it : nullptr;
}

std::uint32_t WornCuts::bitOf(std::size_t inner, std::size_t outer) const
{
    const auto& all = layers_[inner].outer;
    const auto it = std::ranges::find(all, outer);
    return it != all.end() ? 1u << (it - all.begin()) : 0;
}

std::span<const WornCuts::Run> WornCuts::runs(std::uint32_t geometry) const
{
    const Layer* const l = layerOf(geometry);
    return l ? std::span<const Run>(l->runs) : std::span<const Run>{};
}

worn::Skin WornCuts::skinOf(std::uint32_t geometry, std::span<const std::uint8_t> vertices, std::span<const std::uint8_t> indices) const
{
    const AssetPack::Geometry& g = pack_.geometries()[geometry];
    worn::Skin out;
    out.at.resize(g.vertices);
    out.facing.resize(g.vertices);
    out.joints.resize(g.vertices);
    out.weights.resize(g.vertices);
    for (std::size_t i = 0; i < g.vertices; ++i) {
        const std::uint8_t* const from = vertices.data() + i * g.stride();
        AssetPack::Vertex v;
        std::memcpy(&v, from, sizeof(v));
        out.at[i] = {v.x, v.y, v.z};
        out.facing[i] = {static_cast<float>(v.normal[0]) / 127, static_cast<float>(v.normal[1]) / 127, static_cast<float>(v.normal[2]) / 127};
        for (std::size_t k = 0; k < 4; ++k) {
            out.joints[i][k] = from[sizeof(v) + k];
            out.weights[i][k] = static_cast<float>(from[sizeof(v) + 4 + k]) / 255;
        }
    }
    out.triangles.resize(g.indices);
    for (std::size_t i = 0; i < g.indices; ++i) {
        std::uint32_t n = 0;
        std::memcpy(&n, indices.data() + i * g.indexBytes, g.indexBytes);
        out.triangles[i] = std::min(n, g.vertices - 1);
    }
    return out;
}

void WornCuts::sort(std::uint32_t geometry, std::span<const std::uint8_t> vertices, std::vector<std::uint8_t>& indices)
{
    const auto found = std::ranges::find_if(layers_, [&](const Layer& l) { return l.geometry == geometry && !l.outer.empty(); });
    const AssetPack::Geometry& g = pack_.geometries()[geometry];
    if (found == layers_.end() || g.skinBlob == AssetPack::kNone || g.vertices == 0 || vertices.size() < std::size_t{g.vertices} * g.stride() ||
        indices.size() < std::size_t{g.indices} * g.indexBytes) {
        return;
    }
    Layer& layer = *found;
    const std::size_t triangles = g.indices / 3;
    if (layer.order.empty()) {
        std::vector<std::uint32_t> under(triangles);
        std::vector<std::uint8_t> outerVertices, outerIndices;
        for (std::size_t o = 0; o < layer.blobs.size(); ++o) {
            if (pack_.read(layer.blobs[o], outerIndices) && outerIndices.size() * 8 >= triangles) {
                for (std::size_t t = 0; t < triangles; ++t) {
                    under[t] |= static_cast<std::uint32_t>(outerIndices[t / 8] >> (t % 8) & 1) << o;
                }
            }
        }
        const worn::Skin inner = layer.blobs.empty() ? skinOf(geometry, vertices, indices) : worn::Skin{};
        for (std::size_t o = 0; layer.blobs.empty() && o < layer.outer.size(); ++o) {
            const std::uint32_t other = layers_[layer.outer[o]].geometry;
            const AssetPack::Geometry& h = pack_.geometries()[other];
            if (h.skinBlob == AssetPack::kNone || !pack_.read(h.vertexBlob, outerVertices) || !pack_.read(h.indexBlob, outerIndices)) {
                continue;
            }
            // (A robe's skirt is over the legs down to the knees, however they stand; under that they're seen in a jump.)
            const worn::Kind over = worn::kindOf(figure_->layers[layer.outer[o]].name);
            const bool robed = over == worn::Kind::Robe;
            const worn::Plated plated{arms_};
            const auto cut = robed ? worn::above(inner, shins_) : worn::covered(inner, skinOf(other, outerVertices, outerIndices), poses_, rest_, parents_, layer.slopes[o],
                                                                                      over == worn::Kind::Breastplate ? &plated : nullptr);
            for (std::size_t t = 0; t < triangles; ++t) {
                under[t] |= cut[t] ? 1u << o : 0;
            }
        }
        layer.order.resize(triangles);
        std::iota(layer.order.begin(), layer.order.end(), 0u);
        // (Within each submesh: the body's are its parts, drawn or not by themselves.)
        std::vector<std::uint8_t> part(triangles);
        const auto& submeshes = pack_.meshes()[figure_->layers[static_cast<std::size_t>(found - layers_.begin())].mesh].submeshes;
        for (std::size_t s = 1; s < submeshes.size() && s < 256; ++s) {
            for (std::size_t t = submeshes[s].first / 3; t < std::min<std::size_t>((submeshes[s].first + submeshes[s].count) / 3, triangles); ++t) {
                part[t] = static_cast<std::uint8_t>(s);
            }
        }
        std::ranges::stable_sort(layer.order, {}, [&](std::uint32_t t) { return std::pair(part[t], under[t]); });
        for (std::size_t i = 0; i < triangles; ++i) {
            const std::uint32_t bits = under[layer.order[i]];
            const std::uint8_t in = part[layer.order[i]];
            if (layer.runs.empty() || layer.runs.back().under != bits || layer.runs.back().part != in) {
                layer.runs.push_back({static_cast<std::uint32_t>(i * 3), 0, bits, in});
            }
            layer.runs.back().count += 3;
        }
    }
    const std::size_t each = std::size_t{3} * g.indexBytes;
    std::vector<std::uint8_t> sorted(indices);
    for (std::size_t i = 0; i < triangles; ++i) {
        std::memcpy(sorted.data() + i * each, indices.data() + layer.order[i] * each, each);
    }
    indices = std::move(sorted);
}

} // namespace noxsdl

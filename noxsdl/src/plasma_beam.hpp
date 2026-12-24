// The Oblivion Orb's plasma (PlasmaDraw), kept apart from SDL's renderer so the tests can run it:
// three strands that wind between the caster and what they've hit, leaving the caster the way it
// aims and bending round to the target.
//
// Each strand is a row of nodes that wander outward along one curve from the caster; between two
// nodes it bulges by how strongly, and at what angle, each of them pulls, and those swing about at
// random. The game steps all of it once a drawn frame, 30 a second, and so do we (step); between
// steps the strands are laid between the ends' current places, so they stay on what moves.
#pragma once

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <utility>
#include <vector>

namespace noxsdl {

class PlasmaBeam {
public:
    static constexpr std::size_t kStrands = 3;
    static constexpr int kNodes = 30;
    /// Lines a strand's piece between two nodes is drawn as.
    static constexpr int kSteps = 8;
    using Path = std::vector<std::pair<SDL_FPoint, SDL_FPoint>>;

    /// One node: how strongly it pulls the strand and which way (256 a turn, 0 east, 64 south).
    struct Node {
        int pull = 0;
        int angle = 0;
        int swing = 0;
        int swingBy = 0;
        int timer = 0;
    };

    /// A game frame passes: `a` the caster's end, `b` the target's, `facing` where the caster aims
    /// (256 a turn). `random(lo, hi)` is inclusive. Each frame of the four in eight the game sparks
    /// in, `spark(point)` is called for about half the nodes.
    template <class Random, class Spark>
    void step(SDL_FPoint a, SDL_FPoint b, std::uint8_t facing, std::uint32_t frame, Random&& random, Spark&& spark)
    {
        facing_ = facing;
        pieces_ = static_cast<int>(length(a, b)) / 40 + 1;
        if (pieces_ + 1 >= kNodes) {
            pieces_ = kNodes - 2;
        }
        for (std::size_t s = 0; s < kStrands; ++s) {
            Strand& strand = strands_[s];
            strand.phase += s == 0 ? 0.2f : 0.25f;
            if (strand.phase >= 1) {
                // (Each node a place further out, a new one at the caster.)
                for (int k = pieces_ + 1; k > 0; --k) {
                    strand.nodes[index(k)] = strand.nodes[index(k - 1)];
                }
                strand.phase = 0;
                strand.nodes[0].timer = 0;
            }
            for (int i = 1; (frame & 4) != 0 && i <= pieces_; ++i) {
                if (random(0, 10) > 5) {
                    spark(place(strand, i, a, b));
                }
            }
        }
        for (std::size_t s = 0; s < kStrands; ++s) {
            const int fastest = s == 1 ? 10 : 25;
            for (int i = 0; i <= pieces_; ++i) {
                Node& n = strands_[s].nodes[index(i)];
                n.angle += n.swing;
                if (n.angle >= 0x100) {
                    n.angle -= 0x100;
                } else if (n.angle < 0) {
                    n.angle += 0xFF;
                }
                if (i == 0) {
                    n.angle = facing;
                }
                n.swing = std::clamp(n.swing + n.swingBy, -fastest, fastest);
                if (--n.timer >= 1) {
                    continue;
                }
                n.timer = random(10, 90);
                n.swingBy = random(4, 8);
                if (random(0, 1) != 0) {
                    n.swingBy = -n.swingBy;
                }
                if (s == 1) {
                    n.pull = random(40, 50);
                    continue;
                }
                n.pull = random(80, 110);
                if (i < 4 && random(0, 100) > 90) {
                    n.pull = random(150, 200);
                    n.timer *= 2;
                }
            }
        }
    }

    /// The strand's lines between its ends as they are now, added to `out`.
    void lay(std::size_t strand, SDL_FPoint a, SDL_FPoint b, Path& out) const
    {
        const Strand& s = strands_[strand];
        SDL_FPoint from = place(s, 0, a, b);
        for (int i = 0; i < pieces_; ++i) {
            const SDL_FPoint to = place(s, i + 1, a, b);
            // (Both ends pull as strongly as the nearer one: the game's.)
            const Node& n = s.nodes[index(i)];
            const SDL_FPoint t1 = pulled(n.pull, n.angle);
            const SDL_FPoint t2 = pulled(n.pull, s.nodes[index(i + 1)].angle);
            SDL_FPoint p = from;
            for (int k = 1; k <= kSteps; ++k) {
                const SDL_FPoint q = curve(from, to, t1, t2, static_cast<float>(k) / kSteps);
                out.emplace_back(p, q);
                p = q;
            }
            from = to;
        }
    }

    int pieces() const { return pieces_; }
    const Node& node(std::size_t strand, int i) const { return strands_[strand].nodes[index(i)]; }

private:
    struct Strand {
        std::array<Node, kNodes> nodes{};
        float phase = 0; ///< how far its nodes have wandered toward the next one's place
    };

    static std::size_t index(int i) { return static_cast<std::size_t>(i); }
    static float length(SDL_FPoint a, SDL_FPoint b) { return std::hypot(b.x - a.x, b.y - a.y); }
    static SDL_FPoint pulled(int pull, int angle)
    {
        const float turn = static_cast<float>(angle) * (std::numbers::pi_v<float> / 128);
        return {std::trunc(static_cast<float>(pull) * std::cos(turn)), std::trunc(static_cast<float>(pull) * std::sin(turn))};
    }
    /// The curve (Hermite's) from `a`, leaving along `ta`, to `b`, coming in along `tb`.
    static SDL_FPoint curve(SDL_FPoint a, SDL_FPoint b, SDL_FPoint ta, SDL_FPoint tb, float t)
    {
        const float t2 = t * t;
        const float t3 = t2 * t;
        const float fa = 2 * t3 - 3 * t2 + 1;
        const float fb = 3 * t2 - 2 * t3;
        const float ga = t3 - 2 * t2 + t;
        const float gb = t3 - t2;
        return {fa * a.x + fb * b.x + ga * ta.x + gb * tb.x, fa * a.y + fb * b.y + ga * ta.y + gb * tb.y};
    }
    /// Where a strand's node `i` is: the more the caster aims away from the target, the wider the
    /// curve it's on sets out his way.
    SDL_FPoint place(const Strand& s, int i, SDL_FPoint a, SDL_FPoint b) const
    {
        if (i == 0) {
            return a;
        }
        const float len = length(a, b);
        const float turn = static_cast<float>(facing_) * (std::numbers::pi_v<float> / 128);
        const SDL_FPoint way{std::cos(turn), std::sin(turn)};
        float along = ((b.x - a.x) * way.x + (b.y - a.y) * way.y) / (len + 0.01f);
        if (along < 0) {
            along *= 0.2f;
        }
        const float out = (1 - along) * std::trunc(len) * 2.3f;
        const float t = std::min(1.0f, (static_cast<float>(i) + s.phase) / static_cast<float>(pieces_));
        return curve(a, b, {std::trunc(way.x * out), std::trunc(way.y * out)}, {b.x - a.x, b.y - a.y}, t);
    }

    std::array<Strand, kStrands> strands_{};
    int pieces_ = 0;
    std::uint8_t facing_ = 0;
};

} // namespace noxsdl

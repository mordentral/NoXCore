// What the walls hide from the eye in the 3D view: for each way round it, how high the walls there stand up over the
// horizon, and how far off they are. What lies wholly behind them and doesn't rise over them needn't be drawn.
#pragma once

#include <array>
#include <vector>

namespace noxsdl {

class Skyline {
public:
    /// Nothing in the way of an eye at (x, y), `z` up.
    void begin(float x, float y, float z);
    /// A wall from a to b, closed from the floor to `top`.
    void wall(float ax, float ay, float bx, float by, float top);
    /// Something shut from a to b that isn't as high: nothing of the ground behind it is seen.
    void door(float ax, float ay, float bx, float by);
    /// Whether all within `reach` of (x, y) on the map, up to `top`, is behind them.
    bool hides(float x, float y, float reach, float top) const;

    static constexpr int kWays = 2048;
    /// From how far off the ground's hidden, one of kWays ways; 0: it isn't. And where that one begins, the way it is.
    float ground(int i) const { return seen_.empty() ? 0.0f : seen_[static_cast<std::size_t>(i)].ground; }
    static std::array<float, 2> edge(int i) { return direction(static_cast<float>(i)); }

private:
    static std::array<float, 2> direction(float way);
    template <class Fn>
    void each(float ax, float ay, float bx, float by, Fn&& fn);
    /// Which way (dx, dy) is, 0 to kWays, going round.
    static float way(float dx, float dy);
    static const std::array<std::array<float, 2>, kWays>& ways();
    struct Way {
        float rise = 0;     ///< the walls' top over the eye, for each unit away
        float distance = 0; ///< from here on it hides
        float ground = 0;
    };
    std::vector<Way> seen_;
    float x_ = 0, y_ = 0, z_ = 0;
};

} // namespace noxsdl

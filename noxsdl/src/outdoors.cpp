#include "outdoors.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace noxsdl::outdoors {

namespace {

constexpr int kReach = 16;    // cells from anything green
constexpr int kWhole = 6;     // of them before it fades
constexpr int kSmallest = 60; // cells: a potted garden isn't outdoors
constexpr int kMuch = 200;    // cells of Ground::Wide

template <std::size_t N>
bool any(std::string_view name, const std::array<std::string_view, N>& parts)
{
    return std::ranges::any_of(parts, [&](std::string_view p) { return name.find(p) != std::string_view::npos; });
}

} // namespace

Ground groundOf(std::string_view floor)
{
    constexpr std::array<std::string_view, 3> kGreen = {"Grass", "Weeds", "SwampGrass"};
    constexpr std::array<std::string_view, 11> kEither = {"Dirt", "Cobble", "Weedy", "IceFloor", "Snow", "Sand", "AncientRuin", "Mud",
                                                          "IxBrick", "Stone", "GreenBrick"};
    constexpr std::array<std::string_view, 3> kNot = {"ManaMine", "DungeonStone", "Marble"};
    if (any(floor, kNot)) {
        return Ground::Indoors;
    }
    if (any(floor, kGreen)) {
        return Ground::Green;
    }
    if (floor.starts_with("Water") || floor.ends_with("Facade")) {
        return Ground::Wide;
    }
    return any(floor, kEither) ? Ground::Either : Ground::Indoors;
}

bool growing(std::string_view wall)
{
    constexpr std::array<std::string_view, 7> kNames = {"Decidious", "Coni-", "Aspen", "Shrub", "Hedge", "Thorn", "Root"};
    return any(wall, kNames);
}

bool seenOver(std::string_view wall)
{
    constexpr std::array<std::string_view, 5> kNames = {"Fence", "Short", "Invisible", "Cage", "Magic"};
    return any(wall, kNames);
}

bool tree(std::string_view thing)
{
    constexpr std::array<std::string_view, 5> kNames = {"Tree", "Bush", "Conifer", "Aspen", "Decidious"};
    return std::ranges::any_of(kNames, [&](std::string_view p) { return thing.starts_with(p); });
}

std::vector<std::uint8_t> find(std::span<const Tile> tiles, std::span<const Wall> walls, std::span<const std::uint16_t> doors, std::span<const Tree> trees)
{
    constexpr std::size_t kAll = static_cast<std::size_t>(kCells) * kCells;
    const auto at = [](int x, int y) { return static_cast<std::size_t>(y) * kCells + static_cast<std::size_t>(x); };
    const auto on = [](int x, int y) { return x >= 0 && y >= 0 && x < kCells && y < kCells; };
    constexpr std::array<std::array<int, 2>, 4> kBeside = {{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};

    // A tile lies on the cell in its middle and half on each of the four beside that; those are between four tiles.
    std::vector<Ground> ground(kAll, Ground::None);
    for (const Tile& t : tiles) {
        const int x = static_cast<int>(std::floor(t.x / kCell));
        const int y = static_cast<int>(std::floor(t.y / kCell));
        if (on(x, y)) {
            ground[at(x, y)] = t.ground;
        }
    }
    const std::vector<Ground> own = ground;
    for (int y = 0; y < kCells; ++y) {
        for (int x = 0; x < kCells; ++x) {
            if (own[at(x, y)] != Ground::None) {
                continue;
            }
            std::array<int, 5> of{};
            for (const auto& [dx, dy] : kBeside) {
                if (on(x + dx, y + dy)) {
                    ++of[static_cast<std::size_t>(own[at(x + dx, y + dy)])];
                }
            }
            of[0] = 0;
            const auto most = std::ranges::max_element(of);
            ground[at(x, y)] = *most > 0 ? static_cast<Ground>(most - of.begin()) : Ground::None;
        }
    }

    // Little of what's wide is like the rest.
    std::vector<std::uint8_t> seen(kAll, 0);
    std::vector<std::uint32_t> queue;
    const auto gather = [&](std::size_t first, auto&& with) {
        queue.assign(1, static_cast<std::uint32_t>(first));
        seen[first] = 1;
        for (std::size_t i = 0; i < queue.size(); ++i) {
            const int x = static_cast<int>(queue[i] % kCells);
            const int y = static_cast<int>(queue[i] / kCells);
            for (const auto& [dx, dy] : kBeside) {
                if (on(x + dx, y + dy) && !seen[at(x + dx, y + dy)] && with(at(x + dx, y + dy))) {
                    seen[at(x + dx, y + dy)] = 1;
                    queue.push_back(static_cast<std::uint32_t>(at(x + dx, y + dy)));
                }
            }
        }
    };
    for (std::size_t first = 0; first < kAll; ++first) {
        if (ground[first] == Ground::Wide && !seen[first]) {
            gather(first, [&](std::size_t n) { return ground[n] == Ground::Wide; });
            if (queue.size() < static_cast<std::size_t>(kMuch)) {
                for (const std::uint32_t n : queue) {
                    ground[n] = Ground::Either;
                }
            }
        }
    }
    queue.clear();

    enum : std::uint8_t { Open, Shut, Grown };
    std::vector<std::uint8_t> wall(kAll, Open);
    for (const Wall& w : walls) {
        if (on(w.x, w.y)) {
            wall[at(w.x, w.y)] = w.growing ? Grown : w.seenOver ? Open : Shut;
        }
    }
    for (const std::uint16_t d : doors) {
        wall[at(d & 0xFF, d >> 8)] = Shut;
    }

    // How far each cell is from something green, by the ways that are open.
    std::vector<std::uint8_t> far(kAll, 255);
    const auto outside = [](Ground g) { return g == Ground::Green || g == Ground::Either || g == Ground::Wide; };
    const auto start = [&](int x, int y) {
        if (on(x, y) && wall[at(x, y)] != Shut && far[at(x, y)] != 0 && outside(ground[at(x, y)])) {
            far[at(x, y)] = 0;
            queue.push_back(static_cast<std::uint32_t>(at(x, y)));
        }
    };
    for (int y = 0; y < kCells; ++y) {
        for (int x = 0; x < kCells; ++x) {
            if (ground[at(x, y)] == Ground::Green) {
                start(x, y);
            }
            if (wall[at(x, y)] == Grown) {
                start(x, y);
                for (const auto& [dx, dy] : kBeside) {
                    start(x + dx, y + dy);
                }
            }
        }
    }
    for (const Tree& t : trees) {
        start(static_cast<int>(std::floor(t.x / kCell)), static_cast<int>(std::floor(t.y / kCell)));
    }
    for (std::size_t i = 0; i < queue.size(); ++i) {
        const int x = static_cast<int>(queue[i] % kCells);
        const int y = static_cast<int>(queue[i] / kCells);
        for (const auto& [dx, dy] : kBeside) {
            if (!on(x + dx, y + dy)) {
                continue;
            }
            const std::size_t n = at(x + dx, y + dy);
            const int more = far[queue[i]] + 1;
            const auto next = static_cast<std::uint8_t>(ground[n] == Ground::Wide ? std::min(more, kWhole) : more);
            if (more >= kReach || far[n] <= next || wall[n] == Shut || !outside(ground[n])) { // (at kReach there's no light left)
                continue;
            }
            far[n] = next;
            queue.push_back(static_cast<std::uint32_t>(n));
        }
    }

    // The larger places of it.
    std::vector<std::uint8_t> open(kAll, 0);
    std::ranges::fill(seen, std::uint8_t{0});
    for (std::size_t first = 0; first < kAll; ++first) {
        if (far[first] == 255 || seen[first]) {
            continue;
        }
        gather(first, [&](std::size_t n) { return far[n] != 255; });
        if (queue.size() >= static_cast<std::size_t>(kSmallest)) {
            for (const std::uint32_t n : queue) {
                open[n] = static_cast<std::uint8_t>(255 * std::clamp(kReach - far[n], 0, kReach - kWhole) / (kReach - kWhole));
            }
        }
    }
    // The ground's edge, where only the woods round it are drawn, goes with it.
    std::vector<std::uint8_t> out = open;
    for (int y = 0; y < kCells; ++y) {
        for (int x = 0; x < kCells; ++x) {
            if (!open[at(x, y)] && ground[at(x, y)] == Ground::None && wall[at(x, y)] != Shut) {
                for (const auto& [dx, dy] : kBeside) {
                    if (on(x + dx, y + dy) && open[at(x + dx, y + dy)]) {
                        out[at(x, y)] = std::max(out[at(x, y)], open[at(x + dx, y + dy)]);
                    }
                }
            }
        }
    }
    return out;
}

bool anyOpen(std::span<const std::uint8_t> cells, const std::array<float, 4>& area)
{
    if (cells.size() != static_cast<std::size_t>(kCells) * kCells) {
        return false;
    }
    const auto cell = [](float v) { return static_cast<std::ptrdiff_t>(std::clamp(std::floor(v / kCell), 0.0f, kCells - 1.0f)); };
    const std::ptrdiff_t left = cell(area[0]);
    const std::ptrdiff_t right = cell(area[2]);
    for (std::ptrdiff_t y = cell(area[1]); y <= cell(area[3]); ++y) {
        const auto row = cells.begin() + y * kCells;
        if (std::any_of(row + left, row + right + 1, [](std::uint8_t open) { return open != 0; })) {
            return true;
        }
    }
    return false;
}

} // namespace noxsdl::outdoors

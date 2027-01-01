// WalkMap (walk_map.hpp).
#include "noxcore/server/walk_map.hpp"

#include "noxcore/server/pathfind.hpp"
#include "noxcore/server/wall_shapes.hpp"
#include "noxcore/things/object_class.hpp"

#include <cmath>

namespace nox::server {

namespace {
constexpr float kCell = 23.0f;

int cellOf(float v)
{
    return static_cast<int>(std::floor(v / kCell));
}

const ServerObject* find(const World& w, std::uint32_t extent)
{
    const auto it = w.objects().find(extent);
    return it != w.objects().end() ? &it->second : nullptr;
}
} // namespace

WalkMap::WalkMap(const World& w, Doors doors)
    : arms_(static_cast<std::size_t>(kGrid) * kGrid, 0)
    , label_(static_cast<std::size_t>(kGrid) * kGrid * 4, 0)
{
    using namespace wall_shapes;
    for (const auto& [at, c] : w.walls()) {
        if (at.first < 0 || at.first >= kGrid || at.second < 0 || at.second >= kGrid || c.broken) {
            continue;
        }
        int shape = c.direction;
        if (c.door != 0) {
            // (a door opens: walked through; a locked one stands shut, swung open just now or not)
            const ServerObject* door = doors == Doors::LockedStand ? find(w, c.door) : nullptr;
            if (!door || door->lock != 5) {
                continue;
            }
            shape = doorShape(*door);
        } else if (c.secret && c.secretOpen >= 12) {
            continue; // (a secret wall half open or more: wallShape's none)
        }
        if (shape < 0 || shape > 10) {
            continue;
        }
        const auto& [back, slash] = kShapes[shape];
        std::uint8_t a = 0;
        if (back.present && back.from < 11.5f) a |= kTopLeft;
        if (back.present && back.to > 11.5f) a |= kBottomRight;
        if (slash.present && slash.from < 11.5f) a |= kBottomLeft;
        if (slash.present && slash.to > 11.5f) a |= kTopRight;
        arms_[static_cast<std::size_t>(at.second) * kGrid + static_cast<std::size_t>(at.first)] = a;
    }
}

void WalkMap::addTransits(const World& w, bool all)
{
    namespace oc = things::ObjectClass;
    for (const auto& [extent, o] : w.objects()) {
        if (!(o.classes & (oc::Transporter | oc::Elevator | oc::ElevatorShaft | oc::Hole)) || o.gone() || (!all && !(o.flags & ObjFlag::Enabled))) {
            continue;
        }
        const int from = triangleAt(o.x, o.y);
        int to = -1;
        if (o.classes & oc::Hole) {
            to = o.pit ? triangleAt(o.pit->fallX, o.pit->fallY) : -1;
        } else {
            const std::uint32_t link = (o.classes & oc::Transporter) ? (o.transport ? std::uint32_t{o.transport->link} : 0u) : std::uint32_t{o.elevatorLink};
            const ServerObject* other = link ? find(w, link) : nullptr;
            to = other && !other->gone() ? triangleAt(other->x, other->y) : -1;
            if (from >= 0 && to >= 0 && !(o.classes & oc::Transporter)) {
                transits_.emplace_back(to, from); // (a lift goes both ways, whichever end names the other)
            }
        }
        if (from >= 0 && to >= 0) {
            transits_.emplace_back(from, to);
        }
    }
}

int WalkMap::triangleAt(float x, float y)
{
    const int cx = cellOf(x);
    const int cy = cellOf(y);
    if (cx < 0 || cy < 0 || cx >= kGrid || cy >= kGrid) {
        return -1;
    }
    const float lx = x - static_cast<float>(cx) * kCell;
    const float ly = y - static_cast<float>(cy) * kCell;
    const bool ne = ly < lx;         // (above the \ diagonal)
    const bool nw = ly < kCell - lx; // (above the / one)
    const int k = ne ? (nw ? 0 : 1) : (nw ? 3 : 2);
    return (cy * kGrid + cx) * 4 + k;
}

void WalkMap::floodOn(int start, std::uint8_t label)
{
    flood(start, label);
    for (bool more = true; more;) {
        more = false;
        for (const auto& [from, to] : transits_) {
            if (this->label(from) == label && this->label(to) == 0) {
                flood(to, label);
                more = true;
            }
        }
    }
}

void WalkMap::flood(int start, std::uint8_t label)
{
    if (start < 0 || label_[static_cast<std::size_t>(start)] != 0) {
        return;
    }
    std::vector<int> todo{start};
    label_[static_cast<std::size_t>(start)] = label;
    while (!todo.empty()) {
        const int t = todo.back();
        todo.pop_back();
        const int cell = t / 4;
        const int k = t % 4;
        const int cx = cell % kGrid;
        const int cy = cell / kGrid;
        const std::uint8_t a = arms_[static_cast<std::size_t>(cell)];
        const auto visit = [&](int n) {
            if (label_[static_cast<std::size_t>(n)] == 0) {
                label_[static_cast<std::size_t>(n)] = label;
                todo.push_back(n);
            }
        };
        // Within the cell: across the half diagonals that aren't there.
        const int base = cell * 4;
        switch (k) {
        case 0:
            if (!(a & kTopRight)) visit(base + 1);
            if (!(a & kTopLeft)) visit(base + 3);
            if (cy > 0) visit(((cy - 1) * kGrid + cx) * 4 + 2);
            break;
        case 1:
            if (!(a & kTopRight)) visit(base + 0);
            if (!(a & kBottomRight)) visit(base + 2);
            if (cx + 1 < kGrid) visit((cy * kGrid + cx + 1) * 4 + 3);
            break;
        case 2:
            if (!(a & kBottomRight)) visit(base + 1);
            if (!(a & kBottomLeft)) visit(base + 3);
            if (cy + 1 < kGrid) visit(((cy + 1) * kGrid + cx) * 4 + 0);
            break;
        default:
            if (!(a & kBottomLeft)) visit(base + 2);
            if (!(a & kTopLeft)) visit(base + 0);
            if (cx > 0) visit((cy * kGrid + cx - 1) * 4 + 1);
            break;
        }
    }
}

} // namespace nox::server

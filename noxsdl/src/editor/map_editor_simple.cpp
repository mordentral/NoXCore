// The map editor's simple view (Layers, "View: simple"): the map as flat shapes in place of its art,
// like the old editor's preview. Floors are diamonds in their art's average colour, their edges strips
// of the floor that laps on, walls lines along the way they run, coloured by kind, and objects circles
// with their type's name.
#include "editor/map_editor.hpp"

#include "camera.hpp"
#include "editor/object_tools.hpp"
#include "noxcore/map/wall_pieces.hpp"
#include "noxcore/mapedit/paint.hpp"
#include "noxcore/mapedit/walls.hpp"
#include "sprite_cache.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>

namespace noxsdl {

namespace me = nox::mapedit;

namespace {

/// Flat quads and triangles gathered, then drawn in one go.
struct Shapes {
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;

    void add(std::initializer_list<SDL_FPoint> points, SDL_FColor c)
    {
        const int first = static_cast<int>(vertices.size());
        for (const SDL_FPoint p : points) vertices.push_back({p, c, {0, 0}});
        for (int i = 2; i < static_cast<int>(points.size()); ++i) {
            indices.insert(indices.end(), {first, first + i - 1, first + i});
        }
    }
    void line(SDL_FPoint a, SDL_FPoint b, float width, SDL_FColor c)
    {
        const float len = std::hypot(b.x - a.x, b.y - a.y);
        if (len <= 0) return;
        const float nx = -(b.y - a.y) / len * width / 2, ny = (b.x - a.x) / len * width / 2;
        add({{a.x + nx, a.y + ny}, {b.x + nx, b.y + ny}, {b.x - nx, b.y - ny}, {a.x - nx, a.y - ny}}, c);
    }
    void draw(SDL_Renderer* r)
    {
        if (!indices.empty()) {
            SDL_RenderGeometry(r, nullptr, vertices.data(), static_cast<int>(vertices.size()), indices.data(), static_cast<int>(indices.size()));
        }
        vertices.clear();
        indices.clear();
    }
};

SDL_FPoint between(SDL_FPoint a, SDL_FPoint b, float t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }

} // namespace

SDL_FColor MapEditor::floorColour(int floor)
{
    if (const auto it = floorColours_.find(floor); it != floorColours_.end()) return it->second;
    SDL_FColor c{0.35f, 0.35f, 0.38f, 1}; // (a floor without art)
    if (floor >= 0 && static_cast<std::size_t>(floor) < things_.floors.size() && !things_.floors[static_cast<std::size_t>(floor)].images.empty()) {
        const auto* d = ctx_.sprites->decoded(ctx_.sprites->indexOf(things_.floors[static_cast<std::size_t>(floor)].images[0]));
        std::array<std::uint64_t, 3> sum{};
        std::uint64_t n = 0;
        for (std::size_t i = 0; d && i + 3 < d->rgba.size(); i += 4) {
            if (d->rgba[i + 3] == 0) continue;
            for (std::size_t k = 0; k < 3; ++k) sum[k] += d->rgba[i + k];
            ++n;
        }
        if (n) {
            const auto part = [&](std::size_t k) { return static_cast<float>(sum[k]) / static_cast<float>(n) / 255.0f; };
            c = {part(0), part(1), part(2), 1};
        }
    }
    return floorColours_.emplace(floor, c).first->second;
}

void MapEditor::drawSimpleMap(const std::vector<MapView::SceneSprite>& ghosts)
{
    const editor::Layers& L = settings_.layers;
    const float z = camera_.zoom, left = camera_.left(), top = camera_.top();
    const float right = left + static_cast<float>(targetW_) / z, bottom = top + static_cast<float>(targetH_) / z;
    const auto S = [&](float x, float y) { return SDL_FPoint{(x - left) * z, (y - top) * z}; };
    SDL_SetRenderDrawBlendMode(ctx_.renderer, SDL_BLENDMODE_BLEND);
    Shapes shapes;

    if (L.floor) {
        // (A tile's centre is at (23 gx + 12, 23 gy + 35), its corners 23 away.)
        const int gx0 = std::max(0, static_cast<int>((left - 35) / 23)), gx1 = std::min(255, static_cast<int>((right + 35) / 23) + 1);
        const int gy0 = std::max(0, static_cast<int>((top - 58) / 23)), gy1 = std::min(255, static_cast<int>((bottom + 12) / 23) + 1);
        for (int gy = gy0; gy <= gy1; ++gy) {
            for (int gx = gx0; gx <= gx1; ++gx) {
                if ((gx + gy) & 1) continue;
                const auto* tile = doc_.floor.tile(static_cast<std::int16_t>(gx), static_cast<std::int16_t>(gy));
                if (!tile) continue;
                const me::WorldPoint p = me::tileCentre({static_cast<std::int16_t>(gx), static_cast<std::int16_t>(gy)});
                const SDL_FPoint n = S(p.x, p.y - 23), e = S(p.x + 23, p.y), s = S(p.x, p.y + 23), w = S(p.x - 23, p.y), mid = S(p.x, p.y);
                const SDL_FColor own = floorColour(tile->image);
                shapes.add({n, e, s, w}, own);
                if (!L.edges) continue;
                for (const auto& edge : tile->edges) {
                    if (edge.edge >= things_.edges.size()) continue;
                    // (An edge in the tile's own floor is a trim: shown as a darker strip.)
                    SDL_FColor c = floorColour(edge.floor);
                    if (edge.floor == tile->image) c = {own.r * 0.6f, own.g * 0.6f, own.b * 0.6f, 1};
                    const auto side = [&](SDL_FPoint a, SDL_FPoint b) { shapes.add({a, b, between(b, mid, 0.35f), between(a, mid, 0.35f)}, c); };
                    const auto point = [&](SDL_FPoint at, SDL_FPoint a, SDL_FPoint b) { shapes.add({at, between(at, a, 0.3f), between(at, b, 0.3f)}, c); };
                    const auto& set = things_.edges[edge.edge];
                    switch (me::edgeShapeOf(set.rows, set.cols, edge.direction)) {
                    case me::kEdgeN: point(n, w, e); break;
                    case me::kEdgeE: point(e, n, s); break;
                    case me::kEdgeS: point(s, e, w); break;
                    case me::kEdgeW: point(w, s, n); break;
                    case me::kEdgeNE: side(n, e); break;
                    case me::kEdgeSE: side(e, s); break;
                    case me::kEdgeSW: side(s, w); break;
                    case me::kEdgeNW: side(w, n); break;
                    case me::kEdgeSESW: side(e, s), side(s, w); break;
                    case me::kEdgeSWNW: side(s, w), side(w, n); break;
                    case me::kEdgeNENW: side(n, e), side(w, n); break;
                    case me::kEdgeNESE: side(n, e), side(e, s); break;
                    default: break;
                    }
                }
            }
        }
    }

    if (L.walls) {
        // Each wall's arms from its cell's middle to the corners it joins, over a dark outline.
        constexpr float kCell = me::kWallCellSize, kHalf = kCell / 2;
        const float width = std::max(1.5f, 4 * z), outline = width + std::max(1.0f, 2 * z);
        Shapes lines;
        for (const auto& [cell, wall] : doc_.walls) {
            const float x = static_cast<float>(cell.x) * kCell + kHalf, y = static_cast<float>(cell.y) * kCell + kHalf;
            if (x < left - kCell || x > right + kCell || y < top - kCell || y > bottom + kCell) continue;
            const auto state = me::wallState(doc_, cell);
            const SDL_FColor c = state && state->secret        ? SDL_FColor{0.35f, 0.6f, 1, 1}
                                 : state && state->destructible ? SDL_FColor{1, 0.4f, 0.3f, 1}
                                 : state && state->window       ? SDL_FColor{0.35f, 0.9f, 0.9f, 1}
                                                                : SDL_FColor{0.95f, 0.95f, 0.95f, 1};
            constexpr SDL_FColor kDark{0.05f, 0.05f, 0.06f, 1};
            const SDL_FPoint mid = S(x, y);
            const std::uint8_t arms = nox::map::armsOfFacing(wall.direction & 0x7F);
            const std::array<std::pair<std::uint8_t, SDL_FPoint>, 4> ends = {{{nox::map::kArmNW, S(x - kHalf, y - kHalf)},
                                                                             {nox::map::kArmNE, S(x + kHalf, y - kHalf)},
                                                                             {nox::map::kArmSW, S(x - kHalf, y + kHalf)},
                                                                             {nox::map::kArmSE, S(x + kHalf, y + kHalf)}}};
            for (const auto& [arm, end] : ends) {
                if (!(arms & arm)) continue;
                shapes.line(mid, end, outline, kDark);
                lines.line(mid, end, width, c);
            }
            if (!arms) { // (a facing past the game's 13 pieces: a square)
                const float r = 5 * z;
                lines.add({{mid.x - r, mid.y - r}, {mid.x + r, mid.y - r}, {mid.x + r, mid.y + r}, {mid.x - r, mid.y + r}}, c);
            }
        }
        shapes.draw(ctx_.renderer);
        lines.draw(ctx_.renderer);
    }
    shapes.draw(ctx_.renderer);

    // What the object tool would place, and a session's players and creatures, keep their art.
    for (const auto& g : ghosts) {
        if (g.draw) {
            g.draw(ctx_.renderer, camera_);
        } else if (g.sprite) {
            const Sprite& s = *g.sprite;
            const SDL_FRect dst = camera_.frameToScreen(g.x, g.y, s.offsetX, s.offsetY, s.width, s.height);
            const SDL_FRect src{0, 0, s.imageWidth(), s.rect.h};
            s.scale = s.hd ? SDL_SCALEMODE_LINEAR : camera_.artScaleMode();
            SDL_SetTextureColorMod(s.texture, 255, 255, 255);
            SDL_SetTextureAlphaMod(s.texture, g.alpha);
            ctx_.sprites->render(s, &src, dst);
            SDL_SetTextureAlphaMod(s.texture, 255);
        }
    }
}

void MapEditor::drawSimpleObjects(ImDrawList* dl, const ImVec2& origin, const ImVec2& size)
{
    const editor::Layers& L = settings_.layers;
    if (!L.objects) return;
    const float z = camera_.zoom, left = camera_.left(), top = camera_.top();
    const float r = std::max(2.5f, 8 * z);
    // (Names from the zoom the other labels show at; not twice with Labels: Type Names on.)
    const bool names = z >= 0.5f && !L.labelTypes;
    for (const auto& [id, o] : doc_.objects) {
        if (o.parent != 0) continue;
        const ImVec2 p(origin.x + (o.header.x - left) * z, origin.y + (o.header.y - top) * z);
        if (p.x < origin.x - 120 || p.y < origin.y - 40 || p.x > origin.x + size.x + 120 || p.y > origin.y + size.y + 40) continue;
        dl->AddCircle(p, r, IM_COL32(0, 0, 0, 200), 0, 3.5f);
        dl->AddCircle(p, r, IM_COL32(90, 150, 255, 255), 0, 1.8f);
        if (names) {
            const ImVec2 text = ImGui::CalcTextSize(o.type.c_str());
            const ImVec2 at(p.x - text.x / 2, p.y - std::max(r, objects_->markRadius(o)) - text.y - 1);
            dl->AddText(ImVec2(at.x + 1, at.y + 1), IM_COL32(0, 0, 0, 220), o.type.c_str());
            dl->AddText(at, IM_COL32(120, 230, 120, 255), o.type.c_str());
        }
    }
}

} // namespace noxsdl

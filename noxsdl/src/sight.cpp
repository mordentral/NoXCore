// SightMap (sight.hpp): the game's visible region for the camera's view, and the mask that blacks
// out the rest of the floor.
#include "sight.hpp"

#include "render_target.hpp"

#include "noxcore/things/object_class.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <utility>

namespace noxsdl {

namespace {

constexpr float kOnEdge = 2; // a point this much nearer the eye than the region's edge still counts as seen

} // namespace

SightMap::~SightMap()
{
    if (mask_) {
        SDL_DestroyTexture(mask_);
    }
}

namespace {
// The game's view: the world rectangle on screen in whole units (its viewport's World and
// Size), the eye at its centre.
nox::client::SightRegion::View viewOf(const Camera& camera)
{
    nox::client::SightRegion::View view;
    view.left = static_cast<int>(std::floor(camera.left()));
    view.top = static_cast<int>(std::floor(camera.top()));
    view.width = static_cast<int>(std::ceil(camera.right())) - view.left;
    view.height = static_cast<int>(std::ceil(camera.bottom())) - view.top;
    return view;
}
} // namespace

std::array<float, 4> SightMap::blockerArea(const Camera& camera)
{
    // (The drawables' region looks over the widest view, the walls' and the floor's inside it.)
    const auto grown = nox::client::SightRegion::drawableView(viewOf(camera));
    return {static_cast<float>(grown.left), static_cast<float>(grown.top), static_cast<float>(grown.left + grown.width),
            static_cast<float>(grown.top + grown.height)};
}

void SightMap::build(const Camera& camera, std::span<const nox::map::Wall> walls, const WallGrid* grid,
                     const std::set<std::uint16_t>& windows, const DoorWalls& doorWalls, const nox::things::ThingDb& things,
                     std::span<const Blocker> blockers, int eyeShiftY)
{
    // The game's view: the world rectangle on screen in whole units (its viewport's World and
    // Size), the eye at its centre (shifted by the shake's swing).
    nox::client::SightRegion::View view = viewOf(camera);
    view.eyeShiftY = eyeShiftY;

    auto& cells = cells_;
    cells.clear();
    // The cells the drawables' region takes (the widest: the view grown by kDrawableMargin, past
    // the walls' reach), and a cell more for the divisions' rounding: each region keeps only
    // those in its own cells.
    const nox::client::SightRegion::View widest = nox::client::SightRegion::drawableView(view);
    const int cx0 = widest.left / 23 - 1;
    const int cy0 = widest.top / 23 - 1;
    const int cx1 = (widest.left + widest.width) / 23 + 1;
    const int cy1 = (widest.top + widest.height) / 23 + 1;
    const auto add = [&](const nox::map::Wall& w) {
        nox::client::SightRegion::Wall c;
        c.x = w.x;
        c.y = w.y;
        c.direction = static_cast<std::uint8_t>(w.direction & 0x7F);
        c.blocksSight = w.material < things.walls.size() && (things.walls[w.material].flags & 1);
        c.window = windows.contains(static_cast<std::uint16_t>((w.x << 8) | w.y));
        c.door = doorWalls.test(static_cast<std::size_t>((w.x << 8) | w.y));
        cells.push_back(c);
    };
    if (grid && grid->size() == walls.size()) {
        // Those in the cells, in the list's order, from the walls near them alone.
        grid->find(cx0, cy0, cx1, cy1, found_);
        for (const std::uint32_t i : found_) {
            add(walls[i]);
        }
    } else {
        for (const auto& w : walls) {
            if (w.x < cx0 || w.x > cx1 || w.y < cy0 || w.y > cy1) {
                continue;
            }
            add(w);
        }
    }
    auto& objects = objects_;
    objects.clear();
    keys_.clear();
    for (const auto& b : blockers) {
        // (The client's positions are whole units.)
        nox::client::SightRegion::Blocker o{static_cast<int>(b.x0), static_cast<int>(b.y0), static_cast<int>(b.x1),
                                            static_cast<int>(b.y1), b.radius};
        if (b.radius <= 0 && b.boxWidth > 0) {
            o.box = true;
            o.corners = nox::client::SightRegion::boxCorners(b.boxWidth, b.boxHeight);
        }
        o.id = b.id;
        if (b.key != 0) {
            keys_.emplace_back(b.key, static_cast<std::uint32_t>(objects.size()));
        }
        objects.push_back(o);
    }
    std::sort(keys_.begin(), keys_.end());
    // The regions are made of these alone, all in whole units: while we and what's in the way stand still, they are as
    // the last frame's work left them.
    if (built_ && view == builtView_ && classicWalls_ == builtClassic_ && cells == builtCells_ && objects == builtObjects_) {
        return;
    }
    built_ = true;
    builtView_ = view;
    builtClassic_ = classicWalls_;
    builtCells_ = cells;
    builtObjects_ = objects;
    region_.build(view, cells, objects);
    if (!classicWalls_) {
        // The improved wall culling (a deliberate deviation): the same sight over the grown view,
        // for the walls alone; the floor, the drawables and the blockers go by region_.
        wallRegion_.setImprovedWalls(true);
        wallRegion_.build(nox::client::SightRegion::wallView(view), cells, objects);
    }
    // (noxcpp) The drawable sight test's: the same sight over the view grown on every side, so
    // what stands at or past the screen's edge is tested against what's really in the way there
    // (what's strictly inside the screen still goes by region_, the game's answer).
    drawRegion_.buildForDrawables(view, cells, objects);

    polygon_.clear();
    for (const auto& p : region_.polygon()) {
        polygon_.push_back({static_cast<float>(p.x), static_cast<float>(p.y)});
    }
}

std::optional<bool> SightMap::reached(std::uint32_t key) const
{
    // The last of the key's entries: its latest index in the build.
    const auto it = std::upper_bound(keys_.begin(), keys_.end(), std::pair{key, std::numeric_limits<std::uint32_t>::max()});
    if (it == keys_.begin() || std::prev(it)->first != key) {
        return std::nullopt;
    }
    return drawRegion_.blockerSeen(std::prev(it)->second, &region_);
}

nox::client::SightRegion::Target SightMap::target(const TypeArt& art, float x, float y, float z, std::uint8_t doorAngle,
                                                  const nox::client::DrawnImage& image, bool gate)
{
    // (The client's positions are whole units.)
    nox::client::SightRegion::Target t;
    t.x = static_cast<int>(std::floor(x));
    t.y = static_cast<int>(std::floor(y));
    if (gate) {
        const SDL_Point leaf = doorLeaf(doorAngle);
        t.x += leaf.x / 2;
        t.y += leaf.y / 2;
    }
    t.z = static_cast<int>(z);
    t.circle = !art.extentBox && art.extentRadius > 0;
    t.radius = t.circle ? art.extentRadius : 0;
    if (art.extentBox) {
        t.corners = nox::client::SightRegion::boxCorners(art.extentWidth, art.extentHeight);
    }
    t.zSizeMin = art.zSizeMin;
    t.zSizeMax = art.zSizeMax;
    t.image = image;
    return t;
}

bool SightMap::drawableSeen(const TypeArt& art, std::uint32_t key, float x, float y, float z, std::uint8_t doorAngle,
                            const nox::client::DrawnImage& image) const
{
    const bool door = (art.classes & nox::things::ObjectClass::Door) != 0;
    const bool gate = door && (art.subclasses & nox::things::ObjectSubclass::DoorGate);
    if (art.shadow || (door && !gate)) {
        // Its mark from the sweep, cleared every frame for every sight blocker and set when its
        // interval made it in: one left out (invisible, shapeless, outside the view) isn't seen.
        // (noxcpp) One standing on the screen's edge rows or past them by the drawables' sweep,
        // over the grown view: seen when the sight reaches it there, its image reaching onto the
        // screen. One strictly inside by the screen's own sweep, the game's.
        return reached(key).value_or(false);
    }
    return drawRegion_.drawableSeen(target(art, x, y, z, doorAngle, image, gate), &region_);
}

bool SightMap::drawableSeenOnScreen(const TypeArt& art, std::uint32_t key, float x, float y, float z,
                                    std::uint8_t doorAngle, const nox::client::DrawnImage& image) const
{
    if (!drawableSeen(art, key, x, y, z, doorAngle, image)) {
        return false;
    }
    // Its box (the drawable sight test's) on the screen at all: the game's test never sees one
    // wholly off it. (A gate's box at its position, as it's drawn.)
    const auto& screen = drawRegion_.screen();
    const auto t = target(art, x, y, z, doorAngle, image, false);
    const auto b = nox::client::SightRegion::screenBox(t, t.x - screen.left, t.y - screen.top);
    return b.x1 >= 0 && b.x0 < screen.width && b.y1 >= 0 && b.y0 < screen.height;
}

bool SightMap::visible(float x, float y) const
{
    const auto& v = region_.view();
    if (v.width <= 0 || v.height <= 0) {
        return true;
    }
    const auto ex = static_cast<float>(region_.eyeX());
    const auto ey = static_cast<float>(region_.eyeY());
    // Off the view: the place its line from the eye leaves the view.
    const auto x0 = static_cast<float>(v.left);
    const auto y0 = static_cast<float>(v.top);
    const auto x1 = static_cast<float>(v.left + v.width - 1);
    const auto y1 = static_cast<float>(v.top + v.height - 1);
    float px = x;
    float py = y;
    if (px < x0 || px > x1 || py < y0 || py > y1) {
        const float dx = px - ex;
        const float dy = py - ey;
        float t = 1;
        if (px < x0) {
            t = std::min(t, (x0 - ex) / dx);
        } else if (px > x1) {
            t = std::min(t, (x1 - ex) / dx);
        }
        if (py < y0) {
            t = std::min(t, (y0 - ey) / dy);
        } else if (py > y1) {
            t = std::min(t, (y1 - ey) / dy);
        }
        px = ex + dx * t;
        py = ey + dy * t;
    }
    const auto inside = [&](float qx, float qy) {
        return region_.spanContains(static_cast<int>(std::floor(qx)), static_cast<int>(std::floor(qy)));
    };
    if (inside(px, py)) {
        return true;
    }
    // On the region's edge (a pillar's centre, a thing against a wall): a little nearer the eye.
    const float dx = ex - px;
    const float dy = ey - py;
    const float d = std::sqrt(dx * dx + dy * dy);
    if (d < 1) {
        return true;
    }
    return inside(px + dx / d * kOnEdge, py + dy / d * kOnEdge);
}

std::optional<std::pair<float, float>> SightMap::visibleRange(float x0, float y0, float x1, float y1) const
{
    constexpr int kSamples = 8;
    std::optional<std::pair<float, float>> range;
    // Nine samples; the first and last seen bound the range (a hidden gap between them counts as seen).
    for (int i = 0; i <= kSamples; ++i) {
        const float t = static_cast<float>(i) / kSamples;
        if (visible(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t)) {
            if (!range) {
                range = std::pair{t, t};
            }
            range->second = t;
        }
    }
    return range;
}

void SightMap::drawMask(SDL_Renderer* renderer, const Camera& camera)
{
    if (polygon_.size() < 3) {
        return;
    }
    SDL_Texture* target = SDL_GetRenderTarget(renderer);
    int w = 0;
    int h = 0;
    if (target) {
        float fw = 0;
        float fh = 0;
        SDL_GetTextureSize(target, &fw, &fh);
        w = static_cast<int>(fw);
        h = static_cast<int>(fh);
    } else {
        SDL_GetCurrentRenderOutputSize(renderer, &w, &h);
    }
    // Drawn at twice the target's resolution and scaled down with linear filtering: each target
    // pixel averages 2 x 2 samples, so the edge is anti-aliased (the region itself is the game's).
    // With no memory for that, at the target's own; none at all is asked for again each second.
    const std::uint64_t now = SDL_GetTicks();
    if (maskW_ != w || maskH_ != h || (!mask_ && now - maskTried_ >= 1000)) {
        maskTried_ = now;
        if (mask_) {
            SDL_DestroyTexture(mask_);
            mask_ = nullptr;
        }
        maskW_ = w;
        maskH_ = h;
        for (maskScale_ = 2; maskScale_ > 0 && !mask_; --maskScale_) {
            mask_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w * maskScale_, h * maskScale_);
            if (mask_) {
                break;
            }
            SDL_Log("sight: no %d x %d mask: %s", w * maskScale_, h * maskScale_, SDL_GetError());
        }
        maskDrawn_ = false;
        maskKept_ = keepsTargets(renderer);
        if (mask_) {
            SDL_SetTextureBlendMode(mask_, SDL_BLENDMODE_MUL);  // multiplied in: black hides, white leaves what's there
            SDL_SetTextureScaleMode(mask_, SDL_SCALEMODE_LINEAR);
        }
    }
    if (!mask_) {
        return;
    }

    // The polygon filled as the game's spans fill it, by the even-odd rule: a fan of triangles from
    // the eye, each turning what it covers from black to white or back (1 - what's there). The
    // polygon isn't always star-shaped round the eye: where a point made whole lands a little past
    // the next occluder's ray, the edge between them turns back, and a plain white fan would cover
    // the sliver past that shadow edge, leaving it lit between the soft edge and the black.
    std::vector<SDL_Vertex>& verts = maskVerts_;
    verts.clear();
    const SDL_FColor white{1, 1, 1, 1};
    const float scale = camera.zoom * static_cast<float>(maskScale_);
    const auto screen = [&](float x, float y) {
        return SDL_FPoint{(x - camera.left()) * scale, (y - camera.top()) * scale};
    };
    const SDL_FPoint eye = screen(static_cast<float>(region_.eyeX()), static_cast<float>(region_.eyeY()));
    for (std::size_t i = 0; i < polygon_.size(); ++i) {
        const SDL_FPoint a = screen(polygon_[i].x, polygon_[i].y);
        const SDL_FPoint b = screen(polygon_[(i + 1) % polygon_.size()].x, polygon_[(i + 1) % polygon_.size()].y);
        verts.push_back({eye, white, {0, 0}});
        verts.push_back({a, white, {0, 0}});
        verts.push_back({b, white, {0, 0}});
    }
    const std::size_t fan = verts.size();
    if (softEdges_) {
        // Soft Shadow Edge: along each shadow edge, ten one-unit black lines, each a unit further
        // into the seen side and fainter (alpha 0xD0 down by 0x14), blended over what's there.
        for (const auto& e : region_.softEdges()) {
            const auto sx = static_cast<float>(e.stepX);
            const auto sy = static_cast<float>(e.stepY);
            for (std::size_t k = 0; k < nox::client::SightRegion::kSoftEdgeAlpha.size(); ++k) {
                const SDL_FColor black{0, 0, 0, nox::client::SightRegion::kSoftEdgeAlpha[k] / 255.0f};
                const auto near = static_cast<float>(k);
                const float far = near + 1;
                const SDL_FPoint a0 = screen(static_cast<float>(e.x0) + sx * near, static_cast<float>(e.y0) + sy * near);
                const SDL_FPoint b0 = screen(static_cast<float>(e.x1) + sx * near, static_cast<float>(e.y1) + sy * near);
                const SDL_FPoint a1 = screen(static_cast<float>(e.x0) + sx * far, static_cast<float>(e.y0) + sy * far);
                const SDL_FPoint b1 = screen(static_cast<float>(e.x1) + sx * far, static_cast<float>(e.y1) + sy * far);
                verts.push_back({a0, black, {0, 0}});
                verts.push_back({b0, black, {0, 0}});
                verts.push_back({b1, black, {0, 0}});
                verts.push_back({a0, black, {0, 0}});
                verts.push_back({b1, black, {0, 0}});
                verts.push_back({a1, black, {0, 0}});
            }
        }
    }
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    // (Drawn again only when it comes out another: not while we stand still.)
    const bool same = maskKept_ && maskDrawn_ && fan == drawnFan_ && verts.size() == drawnVerts_.size() &&
                      std::memcmp(verts.data(), drawnVerts_.data(), verts.size() * sizeof(SDL_Vertex)) == 0;
    if (!same) {
        SDL_SetRenderTarget(renderer, mask_);
        SDL_RenderClear(renderer);
        SDL_BlendMode previousMode = SDL_BLENDMODE_NONE;
        SDL_GetRenderDrawBlendMode(renderer, &previousMode);
        static const SDL_BlendMode kToggle =
            SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE_MINUS_DST_COLOR, SDL_BLENDFACTOR_ZERO, SDL_BLENDOPERATION_ADD,
                                       SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
        if (!SDL_SetRenderDrawBlendMode(renderer, kToggle)) {
            // (A renderer without custom blending: the plain fan, right wherever the polygon is
            // star-shaped round the eye.)
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
        }
        SDL_RenderGeometry(renderer, nullptr, verts.data(), static_cast<int>(fan), nullptr, 0);
        if (verts.size() > fan) {
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
            SDL_RenderGeometry(renderer, nullptr, verts.data() + fan, static_cast<int>(verts.size() - fan), nullptr, 0);
        }
        SDL_SetRenderDrawBlendMode(renderer, previousMode);
        SDL_SetRenderTarget(renderer, target);
        std::swap(verts, drawnVerts_);
        drawnFan_ = fan;
        maskDrawn_ = true;
    }
    SDL_RenderTexture(renderer, mask_, nullptr, nullptr);
}

} // namespace noxsdl

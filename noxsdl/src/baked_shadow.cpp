// The shadow painted into a thing's picture: found for the 3D view, taken out for dynamic shadows (baked_shadow.hpp).
#include "baked_shadow.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace noxsdl {

BakedShadow findBakedShadow(std::span<const std::uint8_t> rgba, int w, int h)
{
    BakedShadow out;
    out.width = w;
    out.height = h;
    out.mask.assign(static_cast<std::size_t>(w) * h, 0);
    const auto px = [&](int x, int y) { return &rgba[(static_cast<std::size_t>(y) * w + x) * 4]; };
    const auto clear = [&](int x, int y) { return x < 0 || y < 0 || x >= w || y >= h || px(x, y)[3] <= 16; };
    // The art paints a thing's shadow on the ground as a patch of one flat dark grey (r = g = b, 48
    // or under, solid). Each such patch of one colour, 4-connected, counts as shadow when it's big
    // (40 pixels or more: dark grey details inside a body are small) and lies on the picture's edge
    // (a tenth of its pixels, at least 6, beside clear ones: a patch inside a body has none).
    const auto shadowGrey = [&](int x, int y) {
        const std::uint8_t* p = px(x, y);
        return p[3] == 255 && p[0] == p[1] && p[1] == p[2] && p[0] <= 48;
    };
    std::vector<std::uint8_t> seen(static_cast<std::size_t>(w) * h, 0);
    std::vector<int> patch;
    std::vector<int> stack;
    for (int y0 = 0; y0 < h; ++y0) {
        for (int x0 = 0; x0 < w; ++x0) {
            const std::size_t i0 = static_cast<std::size_t>(y0) * w + x0;
            if (seen[i0] || !shadowGrey(x0, y0)) {
                continue;
            }
            const std::uint8_t grey = px(x0, y0)[0];
            patch.clear();
            stack.assign(1, static_cast<int>(i0));
            seen[i0] = 1;
            int edge = 0;
            while (!stack.empty()) {
                const int i = stack.back();
                stack.pop_back();
                patch.push_back(i);
                const int x = i % w;
                const int y = i / w;
                bool onEdge = false;
                for (const auto& [dx, dy] : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}}) {
                    const int nx = x + dx;
                    const int ny = y + dy;
                    if (clear(nx, ny)) {
                        onEdge = true;
                        continue;
                    }
                    const std::size_t n = static_cast<std::size_t>(ny) * w + nx;
                    if (!seen[n] && shadowGrey(nx, ny) && px(nx, ny)[0] == grey) {
                        seen[n] = 1;
                        stack.push_back(static_cast<int>(n));
                    }
                }
                edge += onEdge ? 1 : 0;
            }
            const int size = static_cast<int>(patch.size());
            if (size >= 40 && edge >= std::max(6, size / 10)) {
                for (const int i : patch) {
                    out.mask[static_cast<std::size_t>(i)] = 1;
                }
                out.any = true;
            }
        }
    }
    // The shadow's soft edge: the pixels beside it that are dark and grey, or see-through, taken
    // in too (twice: two pixels deep).
    if (out.any) {
        for (int pass = 0; pass < 2; ++pass) {
            std::vector<std::uint8_t> grown = out.mask;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const std::size_t i = static_cast<std::size_t>(y) * w + x;
                    if (out.mask[i] || clear(x, y)) {
                        continue;
                    }
                    bool beside = false;
                    for (const auto& [dx, dy] : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}}) {
                        const int nx = x + dx;
                        const int ny = y + dy;
                        beside = beside || (nx >= 0 && ny >= 0 && nx < w && ny < h && out.mask[static_cast<std::size_t>(ny) * w + nx]);
                    }
                    if (!beside) {
                        continue;
                    }
                    const std::uint8_t* q = px(x, y);
                    const int hi = std::max({q[0], q[1], q[2]});
                    const int lo = std::min({q[0], q[1], q[2]});
                    if ((hi <= 72 && hi - lo <= 16) || q[3] < 255) {
                        grown[i] = 1;
                    }
                }
            }
            out.mask = std::move(grown);
        }
    }
    // The body: the solid pixels but the shadow's.
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (!clear(x, y) && !out.mask[static_cast<std::size_t>(y) * w + x]) {
                x0 = std::min(x0, x);
                y0 = std::min(y0, y);
                x1 = std::max(x1, x);
                y1 = std::max(y1, y);
            }
        }
    }
    out.body = x1 >= x0 ? SDL_Rect{x0, y0, x1 - x0 + 1, y1 - y0 + 1} : SDL_Rect{0, 0, w, h};
    return out;
}

std::vector<std::uint8_t> erasePaintedShadow(std::vector<std::uint8_t>& rgba, std::span<const std::uint8_t> material, int w, int h,
                        const nox::video::ShadowMask& shadow, const PictureCrop& crop)
{
    auto painted = nox::shadows::paintedShadowIn(rgba, material, w, h, shadow, crop);
    for (std::size_t i = 0; i < painted.size() && i * 4 + 3 < rgba.size(); ++i) {
        if (painted[i] != 0) {
            std::fill_n(rgba.begin() + static_cast<std::ptrdiff_t>(i * 4), 4, std::uint8_t{0});
        }
    }
    return painted;
}

} // namespace noxsdl

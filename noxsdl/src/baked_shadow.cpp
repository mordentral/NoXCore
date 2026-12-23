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

void erasePaintedShadow(std::vector<std::uint8_t>& rgba, std::span<const std::uint8_t> material, int w, int h,
                        const nox::video::ShadowMask& shadow, const PictureCrop& crop)
{
    const int maskWidth = shadow.width;
    const int maskHeight = shadow.height;
    const auto pixels = static_cast<std::size_t>(std::max(w, 0)) * static_cast<std::size_t>(std::max(h, 0));
    if (pixels == 0 || maskWidth <= 0 || maskHeight <= 0 || rgba.size() < pixels * 4 ||
        shadow.pixels.size() < static_cast<std::size_t>(maskWidth) * static_cast<std::size_t>(maskHeight)) {
        return;
    }
    const auto index = [&](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x); };
    const auto maskAt = [&](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(maskWidth) + static_cast<std::size_t>(x); };
    const PictureCrop from = crop.width > 0 && crop.height > 0 ? crop : PictureCrop{0, 0, maskWidth, maskHeight};
    if (w == from.width && h == from.height) {
        for (int y = std::max(0, -from.y); y < std::min(h, maskHeight - from.y); ++y) {
            for (int x = std::max(0, -from.x); x < std::min(w, maskWidth - from.x); ++x) {
                if (shadow.pixels[maskAt(x + from.x, y + from.y)] != 0) {
                    std::fill_n(rgba.begin() + static_cast<std::ptrdiff_t>(index(x, y) * 4), 4, std::uint8_t{0});
                }
            }
        }
        return;
    }
    // An upscaled one: its outlines are smooth where the mask has steps. So the mask is enlarged smoothly too
    // (blurred by less than a pixel of its own, then between its pixels; past its edges as at them), and of
    // what it covers only what's as dark as a shadow goes.
    constexpr std::array<float, 7> kBlur{0.0001F, 0.0096F, 0.2054F, 0.5698F, 0.2054F, 0.0096F, 0.0001F}; // (sigma 0.7)
    std::vector<float> blurred(shadow.pixels.begin(), shadow.pixels.end());
    for (const bool across : {true, false}) {
        const std::vector<float> was = blurred;
        for (int y = 0; y < maskHeight; ++y) {
            for (int x = 0; x < maskWidth; ++x) {
                float sum = 0;
                for (int k = -3; k <= 3; ++k) {
                    sum += kBlur[static_cast<std::size_t>(k + 3)] * was[across ? maskAt(std::clamp(x + k, 0, maskWidth - 1), y)
                                                                               : maskAt(x, std::clamp(y + k, 0, maskHeight - 1))];
                }
                blurred[maskAt(x, y)] = sum;
            }
        }
    }
    struct Between {
        int at = 0, next = 0;
        float part = 0;
    };
    const auto between = [](int size, int first, int shown, int most) {
        std::vector<Between> out(static_cast<std::size_t>(size));
        for (int i = 0; i < size; ++i) {
            const float at = std::clamp(static_cast<float>(first) + (static_cast<float>(i) + 0.5F) * static_cast<float>(shown) / static_cast<float>(size) - 0.5F,
                                        0.0F, static_cast<float>(most - 1));
            const int low = static_cast<int>(at);
            out[static_cast<std::size_t>(i)] = {low, std::min(low + 1, most - 1), at - static_cast<float>(low)};
        }
        return out;
    };
    const auto columns = between(w, from.x, from.width, maskWidth);
    const auto rows = between(h, from.y, from.height, maskHeight);
    const auto covered = [&](int x, int y) {
        const Between& c = columns[static_cast<std::size_t>(x)];
        const Between& r = rows[static_cast<std::size_t>(y)];
        const float above = blurred[maskAt(c.at, r.at)] * (1 - c.part) + blurred[maskAt(c.next, r.at)] * c.part;
        const float below = blurred[maskAt(c.at, r.next)] * (1 - c.part) + blurred[maskAt(c.next, r.next)] * c.part;
        return above * (1 - r.part) + below * r.part;
    };
    const auto brightest = [&](std::size_t i) { return std::max({rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2]}); };
    // (Material pixels, cloth and leather in the player's colours, are never the shadow's.)
    const auto coloured = [&](std::size_t i) { return i < material.size() && material[i] != 0; };
    // How far each pixel is from the outside (a see-through pixel, or past the picture's edge), in steps.
    std::vector<int> depth(pixels, 0);
    for (const bool back : {false, true}) {
        for (std::size_t n = 0; n < pixels; ++n) {
            const std::size_t i = back ? pixels - 1 - n : n;
            const int x = static_cast<int>(i % static_cast<std::size_t>(w));
            const int y = static_cast<int>(i / static_cast<std::size_t>(w));
            if (rgba[i * 4 + 3] == 0) {
                continue;
            }
            const int beside = back ? (x + 1 < w ? depth[i + 1] : 0) : (x > 0 ? depth[i - 1] : 0);
            const int over = back ? (y + 1 < h ? depth[i + static_cast<std::size_t>(w)] : 0) : (y > 0 ? depth[i - static_cast<std::size_t>(w)] : 0);
            const int least = std::min(beside, over) + 1;
            depth[i] = back ? std::min(depth[i], least) : least;
        }
    }
    // What the mask covers more than half of goes; and from there on what it touches, if it's nearly black
    // and near the outside: the shadow's own soft rim, not a dark line of the body's.
    const float scale = static_cast<float>(w) / static_cast<float>(from.width);
    const int rim = static_cast<int>(3 * scale);
    enum : std::uint8_t { Kept, Rim, Cut };
    std::vector<std::uint8_t> fate(pixels, Kept);
    std::vector<std::size_t> queue;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::size_t i = index(x, y);
            if (rgba[i * 4 + 3] == 0 || coloured(i) || brightest(i) > 44) {
                continue;
            }
            const float part = covered(x, y);
            if (part > 0.5F) {
                fate[i] = Cut;
                queue.push_back(i);
            } else if (part > 0.12F && brightest(i) <= 28 && depth[i] <= rim) {
                fate[i] = Rim;
            }
        }
    }
    const auto around = [&](std::size_t i, auto&& at) {
        const int x = static_cast<int>(i % static_cast<std::size_t>(w));
        const int y = static_cast<int>(i / static_cast<std::size_t>(w));
        for (int ny = std::max(y - 1, 0); ny <= std::min(y + 1, h - 1); ++ny) {
            for (int nx = std::max(x - 1, 0); nx <= std::min(x + 1, w - 1); ++nx) {
                at(index(nx, ny));
            }
        }
    };
    for (std::size_t n = 0; n < queue.size(); ++n) {
        around(queue[n], [&](std::size_t i) {
            if (fate[i] == Rim) {
                fate[i] = Cut;
                queue.push_back(i);
            }
        });
    }
    // And the dark crumbs left beside it or under the mask's own specks, no bigger than a few of its pixels,
    // that hang on nothing else.
    const auto crumb = static_cast<std::size_t>(6 * scale * scale);
    std::vector<std::uint8_t> seen(pixels, 0);
    std::vector<std::size_t> piece;
    const auto dropCrumb = [&](std::size_t first) {
        if (seen[first] != 0 || fate[first] == Cut || rgba[first * 4 + 3] == 0) {
            return;
        }
        bool dark = true;
        piece.assign(1, first);
        seen[first] = 1;
        for (std::size_t k = 0; k < piece.size(); ++k) {
            dark = dark && brightest(piece[k]) <= 72 && !coloured(piece[k]);
            around(piece[k], [&](std::size_t i) {
                if (seen[i] == 0 && fate[i] != Cut && rgba[i * 4 + 3] != 0) {
                    seen[i] = 1;
                    piece.push_back(i);
                }
            });
        }
        if (dark && piece.size() <= crumb) {
            queue.insert(queue.end(), piece.begin(), piece.end());
        }
    };
    for (std::size_t n = 0, cut = queue.size(); n < cut; ++n) {
        around(queue[n], dropCrumb);
    }
    for (std::size_t i = 0; i < pixels; ++i) {
        if (fate[i] == Rim) {
            dropCrumb(i);
        }
    }
    for (const std::size_t i : queue) {
        std::fill_n(rgba.begin() + static_cast<std::ptrdiff_t>(i * 4), 4, std::uint8_t{0});
    }
}

} // namespace noxsdl

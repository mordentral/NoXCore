// A shadow mask laid over a picture with more pixels than it (painted_shadow.hpp).
#include "noxcore/video/shadows/painted_shadow.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

namespace nox::shadows {

std::vector<std::uint8_t> paintedShadowIn(std::span<const std::uint8_t> rgba, std::span<const std::uint8_t> material, int w, int h,
                                          const video::ShadowMask& shadow, const PictureCrop& crop)
{
    const int maskWidth = shadow.width;
    const int maskHeight = shadow.height;
    const auto pixels = static_cast<std::size_t>(std::max(w, 0)) * static_cast<std::size_t>(std::max(h, 0));
    std::vector<std::uint8_t> found(pixels, 0);
    if (pixels == 0 || maskWidth <= 0 || maskHeight <= 0 || rgba.size() < pixels * 4 ||
        shadow.pixels.size() < static_cast<std::size_t>(maskWidth) * static_cast<std::size_t>(maskHeight)) {
        return found;
    }
    const auto index = [&](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x); };
    const auto maskAt = [&](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(maskWidth) + static_cast<std::size_t>(x); };
    const PictureCrop from = crop.width > 0 && crop.height > 0 ? crop : PictureCrop{0, 0, maskWidth, maskHeight};
    if (w == from.width && h == from.height) {
        for (int y = std::max(0, -from.y); y < std::min(h, maskHeight - from.y); ++y) {
            for (int x = std::max(0, -from.x); x < std::min(w, maskWidth - from.x); ++x) {
                if (shadow.pixels[maskAt(x + from.x, y + from.y)] != 0) {
                    found[index(x, y)] = 1;
                }
            }
        }
        return found;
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
        found[i] = 1;
    }
    return found;
}

} // namespace nox::shadows

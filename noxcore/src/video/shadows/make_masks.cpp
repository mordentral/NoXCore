// The shadow masks of all of the game's art (make_masks.hpp).
#include "noxcore/video/shadows/make_masks.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/things/thing_db.hpp"
#include "noxcore/video/catalog.hpp"
#include "noxcore/video/image_pack.hpp"
#include "noxcore/video/image_source.hpp"
#include "noxcore/video/shadows/painted_shadow.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <deque>
#include <cstdlib>
#include <exception>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

namespace nox::shadows {

namespace {

/// An animation whose shadows are looked for.
struct Animation {
    const std::string* thing = nullptr;
    std::string path;
    Tables::Way way;
    Tables::Way otherWay;                        ///< with way.like: the other thing's
    const std::vector<Touch>* touches = nullptr; ///< its own, as boxes in `first`
    std::int32_t first = -1;                     ///< its first image
    bool outlined = false; ///< (shadow_tables.hpp's)
    bool newArt = false; ///< the HD pack has it redrawn, not enlarged: some frame there has a crop of its own
};

/// An image to find the shadow of.
struct Job {
    std::int32_t image = -1;       ///< -1: nothing to do
    const Animation* of = nullptr; ///< null: only by hand
    std::int32_t body = -1;        ///< a player's layer: the bare body's image of the same frame
    std::int32_t other = -1;       ///< with way.like: the other thing's image of the same frame
};

/// A bare body, which each layer over it is held against.
struct Body {
    std::int32_t image = 0;
    std::int32_t offsetX = 0, offsetY = 0;
    Bits seen;
};

const catalog::Sequence* sequenceOf(const catalog::Entry& entry, const std::string& path)
{
    const auto it = std::ranges::find(entry.sequences, path, &catalog::Sequence::path);
    return it == entry.sequences.end() ? nullptr : &*it;
}

std::int32_t frameOf(const catalog::Sequence* s, std::size_t track, std::size_t frame)
{
    return s && track < s->tracks.size() && frame < s->tracks[track].frames.size() ? s->tracks[track].frames[frame] : -1;
}

/// The colour of the ground shadow a new HD picture casts itself, whatever its original's is.
constexpr Colour kNewShadow{8, 8, 8};

/// Whether the pack holds the image in high definition (as noxsdl's SpriteCache::hdEntry: no floor tile or edge).
bool inHd(const video::ImagePackReader& pack, std::int32_t image)
{
    if (image < 0 || static_cast<std::uint32_t>(image) >= pack.size()) {
        return false;
    }
    const auto& e = pack.entry(static_cast<std::size_t>(image));
    return e.present() && static_cast<std::int32_t>(e.pixelWidth) > e.width && e.width > 0 && e.height > 0 && e.type != 0 && e.type != 1;
}

/// A picture as the finder looks at it: at the original's scale, whichever art it's from.
struct Seen {
    video::DecodedImage image;
    Colour key{};                        ///< its shadow's colour
    std::optional<video::PackImage> hd; ///< the HD picture it's a reduction of
};

/// An HD picture at the original's scale, for the finder, which goes by one exact colour with a hard edge: a pixel
/// is `key` where at least half of what it stands for is (nearly: BC7 and an upscaler's edges aren't exact), else the
/// rest's average, and never quite `key`. `newArt`: it's of a redrawn animation (Animation::newArt).
Seen reduced(video::PackImage hd, const Colour& originalKey, bool newArt)
{
    const auto w = static_cast<std::size_t>(hd.width), h = static_cast<std::size_t>(hd.height);
    const auto across = static_cast<std::size_t>(hd.pixelWidth), down = static_cast<std::size_t>(hd.pixelHeight);
    const auto differs = [&](std::size_t i, const Colour& c) {
        return std::max({std::abs(hd.rgba[i * 4] - c[0]), std::abs(hd.rgba[i * 4 + 1] - c[1]), std::abs(hd.rgba[i * 4 + 2] - c[2])});
    };
    const auto coloured = [&](std::size_t i) { return !hd.material.empty() && hd.material[i] != 0; };
    Seen out;
    out.key = originalKey;
    if (newArt && originalKey != kNewShadow) {
        std::size_t theirs = 0, news = 0;
        for (std::size_t i = 0; i < across * down; ++i) {
            if (hd.rgba[i * 4 + 3] >= 128 && !coloured(i)) {
                theirs += differs(i, originalKey) <= 1 ? 1 : 0;
                news += differs(i, kNewShadow) <= 1 ? 1 : 0;
            }
        }
        if (news > theirs) {
            out.key = kNewShadow;
        }
    }
    constexpr int kNearly = 3; // (new art keeps its own darks at 12 and over)
    video::DecodedImage& small = out.image;
    small.type = hd.type;
    small.width = hd.width;
    small.height = hd.height;
    small.offsetX = hd.offsetX;
    small.offsetY = hd.offsetY;
    small.rgba.assign(w * h * 4, 0);
    if (!hd.material.empty()) {
        small.material.assign(w * h, 0);
    }
    for (std::size_t y = 0; y < h; ++y) {
        for (std::size_t x = 0; x < w; ++x) {
            const std::size_t x0 = x * across / w, x1 = std::max(x0 + 1, (x + 1) * across / w);
            const std::size_t y0 = y * down / h, y1 = std::max(y0 + 1, (y + 1) * down / h);
            std::size_t shadow = 0, body = 0;
            std::array<std::size_t, 3> sum{};
            for (std::size_t v = y0; v < y1; ++v) {
                for (std::size_t u = x0; u < x1; ++u) {
                    const std::size_t i = v * across + u;
                    if (hd.rgba[i * 4 + 3] < 128) {
                        continue;
                    }
                    if (!coloured(i) && differs(i, out.key) <= kNearly) {
                        ++shadow;
                        continue;
                    }
                    ++body;
                    for (std::size_t c = 0; c < 3; ++c) {
                        sum[c] += hd.rgba[i * 4 + c];
                    }
                }
            }
            const std::size_t all = (x1 - x0) * (y1 - y0);
            if ((shadow + body) * 2 < all) {
                continue; // (clear)
            }
            std::uint8_t* to = &small.rgba[(y * w + x) * 4];
            to[3] = 255;
            if (shadow * 2 >= all || body == 0) {
                std::ranges::copy(out.key, to);
                continue;
            }
            for (std::size_t c = 0; c < 3; ++c) {
                to[c] = static_cast<std::uint8_t>(sum[c] / body);
            }
            if (Colour{to[0], to[1], to[2]} == out.key) {
                ++to[0];
            }
            if (!small.material.empty()) {
                small.material[y * w + x] = hd.material[(y0 + y1) / 2 * across + (x0 + x1) / 2];
            }
        }
    }
    out.hd = std::move(hd);
    return out;
}

/// The pictures masks are made of: video.bag's, or with an HD pack that one's where it has them. A thread's own.
class Pictures {
public:
    Pictures(const GameArt& game, const std::filesystem::path& hdPack) : bag_(game.bag, game.idx)
    {
        if (!hdPack.empty()) {
            pack_.emplace(hdPack);
        }
    }

    /// `key`: the original's shadow's colour; `own`: video.bag's picture, whatever the pack has; `newArt`: what the
    /// pack has is of a redrawn animation (it is too if it has a crop of its own).
    Seen look(std::int32_t image, const Colour& key, bool own, bool newArt)
    {
        if (!own && pack_ && inHd(*pack_, image)) {
            if (auto hd = pack_->read(static_cast<std::size_t>(image))) {
                const bool redrawn = newArt || hd->original.has_value();
                return reduced(std::move(*hd), key, redrawn);
            }
        }
        return {bag_.decode(image), key, std::nullopt};
    }

    video::ImageSource& bag() { return bag_; }

private:
    video::ImageSource bag_;
    std::optional<video::ImagePackReader> pack_;
};

Picture pictureOf(const video::DecodedImage& d) { return {d.width, d.height, d.rgba, d.material}; }

/// The shadow of a thing that's a picture of its own (no layer), but for its crumbs.
Bits shadowOf(const Picture& picture, const Tables::Way& way)
{
    Bits mask = shadowMask(picture, way.key, nullptr, way.solid);
    if (way.speckled) {
        mask = keepSpeckles(seenPixels(picture), mask);
    }
    if (way.whole) {
        mask = takeWhole(picture, way.key, mask);
    }
    return mask;
}

Bits find(const Job& job, const Seen& seenAs, Pictures& source, const std::vector<Body>& bodies, bool own)
{
    const video::DecodedImage& image = seenAs.image;
    if (!job.of) {
        return Bits(image.width, image.height);
    }
    Tables::Way way = job.of->way;
    way.key = seenAs.key;
    const Picture picture = pictureOf(image);
    if (job.other >= 0) {
        Tables::Way theirs = job.of->otherWay;
        const Seen otherAs = source.look(job.other, theirs.key, own, job.of->newArt);
        const video::DecodedImage& other = otherAs.image;
        theirs.key = otherAs.key;
        const Bits seen = seenPixels(picture);
        Bits mask = moved(shadowOf(pictureOf(other), theirs), image.width, image.height, image.offsetX - other.offsetX,
                          image.offsetY - other.offsetY) &
                    (seen - recolourable(picture));
        if (!theirs.solid) {
            mask = keepThin(seen, keepOutline(seen, mask)); // (its own, where the two aren't quite the same shape)
        }
        return dropCrumbs(picture, theirs.key, mask);
    }
    if (job.body >= 0) {
        // (A layer's crumbs stay: what they hang on may be another layer's.)
        const Body& naked = *std::ranges::lower_bound(bodies, job.body, {}, &Body::image);
        const Bits body = moved(naked.seen, image.width, image.height, image.offsetX - naked.offsetX, image.offsetY - naked.offsetY);
        return shadowMask(picture, way.key, &body, false);
    }
    return dropCrumbs(picture, way.key, shadowOf(picture, way));
}

/// `dx`, `dy`: from the boxes' picture to this one.
void touchUp(Bits& mask, const video::DecodedImage& image, const std::vector<Touch>& touches, int dx, int dy)
{
    for (const Touch& t : touches) {
        for (int y = std::max(t.y + dy, 0); y < std::min(t.y + dy + t.h, mask.h); ++y) {
            for (int x = std::max(t.x + dx, 0); x < std::min(t.x + dx + t.w, mask.w); ++x) {
                const std::uint8_t* p = &image.rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(mask.w) + static_cast<std::size_t>(x)) * 4];
                if (p[3] != 0 && std::max({p[0], p[1], p[2]}) <= t.dark && (!t.colour || Colour{p[0], p[1], p[2]} == *t.colour)) {
                    mask.set(x, y, !t.keep);
                }
            }
        }
    }
}

/// Whether an HD picture is its original with more pixels, shadow and all, so that the original's mask holds for it:
/// the same outline (but for soft edges and glows), and the same colours where the shadow is. (The original's is the surer one then: an upscaler's colours
/// aren't exact, and the corrections made by eye are of the original's pixels.) `byHand`: no shadow was found there, only
/// corrections made, which may be of any colour: the outline alone.
bool sameAs(const video::DecodedImage& original, const Bits& mask, const Seen& hd, bool byHand)
{
    const video::DecodedImage& small = hd.image;
    if (hd.hd->original || small.width != original.width || small.height != original.height) {
        return false;
    }
    int both = 0, either = 0, shadow = 0, dark = 0;
    for (int y = 0; y < original.height; ++y) {
        for (int x = 0; x < original.width; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(original.width) + static_cast<std::size_t>(x)) * 4;
            const bool a = original.rgba[i + 3] != 0, b = small.rgba[i + 3] != 0;
            both += a && b ? 1 : 0;
            either += a || b ? 1 : 0;
            if (mask.get(x, y)) {
                ++shadow;
                const auto off = [&](std::size_t c) { return std::abs(small.rgba[i + c] - original.rgba[i + c]); };
                dark += b && std::max({off(0), off(1), off(2)}) <= 36 ? 1 : 0;
            }
        }
    }
    return both * 100 >= either * 75 && (byHand || dark * 100 >= shadow * 90);
}

/// The shadow of new art (a redrawn animation's, or an in-between), in its own pixels: all that's of its one flat colour,
/// which the art's makers keep out of the figure itself, as they do anything darker. A few pixels alone inside the figure
/// aren't it, though: that's BC7's doing. `outlined`: the figure has black of its own (shadow_tables.hpp).
Bits newShadow(const video::PackImage& hd, const Colour& key, bool outlined)
{
    constexpr int kNearly = 3, kFew = 6;
    Bits out(hd.pixelWidth, hd.pixelHeight);
    const auto index = [&](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(out.w) + static_cast<std::size_t>(x); };
    const auto isKey = [&](int x, int y) {
        const std::size_t i = index(x, y);
        return hd.rgba[i * 4 + 3] >= 128 && (hd.material.empty() || hd.material[i] == 0) && hd.rgba[i * 4] <= key[0] + kNearly &&
               hd.rgba[i * 4 + 1] <= key[1] + kNearly && hd.rgba[i * 4 + 2] <= key[2] + kNearly;
    };
    Bits seen(out.w, out.h);
    std::vector<std::pair<int, int>> patch;
    for (int y0 = 0; y0 < out.h; ++y0) {
        for (int x0 = 0; x0 < out.w; ++x0) {
            if (seen.get(x0, y0) || !isKey(x0, y0)) {
                continue;
            }
            patch.assign(1, {x0, y0});
            seen.set(x0, y0);
            bool byFigure = false, outside = false;
            for (std::size_t n = 0; n < patch.size(); ++n) {
                const auto [px, py] = patch[n];
                for (int y = py - 1; y <= py + 1; ++y) {
                    for (int x = px - 1; x <= px + 1; ++x) {
                        if (!out.inside(x, y) || hd.rgba[index(x, y) * 4 + 3] < 128) {
                            outside = true;
                        } else if (isKey(x, y)) {
                            if (!seen.get(x, y)) {
                                seen.set(x, y);
                                patch.emplace_back(x, y);
                            }
                        } else {
                            byFigure = true;
                        }
                    }
                }
            }
            if (!byFigure || outside || patch.size() >= static_cast<std::size_t>(kFew)) {
                for (const auto& [x, y] : patch) {
                    out.set(x, y);
                }
            }
        }
    }
    // Then where BC7 has mixed it with what's beside it, under a sole above all. A picture with material bytes says by
    // them which pixels are the figure's, so there every dark one that hangs on the shadow goes; a creature may be as
    // dark itself, and only gives up the shadow's rim.
    const bool told = !hd.material.empty();
    const int dark = key[0] + (told ? 16 : 6);
    const auto brightest = [&](std::size_t i) { return std::max({hd.rgba[i * 4], hd.rgba[i * 4 + 1], hd.rgba[i * 4 + 2]}); };
    std::vector<std::pair<int, int>> edge;
    for (int y = 0; y < out.h; ++y) {
        for (int x = 0; x < out.w; ++x) {
            if (out.get(x, y)) {
                edge.emplace_back(x, y);
            }
        }
    }
    for (std::size_t n = 0, core = edge.size(); n < (told ? edge.size() : core); ++n) {
        const auto [px, py] = edge[n];
        for (int y = std::max(py - 1, 0); y <= std::min(py + 1, out.h - 1); ++y) {
            for (int x = std::max(px - 1, 0); x <= std::min(px + 1, out.w - 1); ++x) {
                const std::size_t i = index(x, y);
                if ((told || x == px || y == py) && !out.get(x, y) && hd.rgba[i * 4 + 3] >= 128 && (!told || hd.material[i] == 0) &&
                    brightest(i) <= dark) {
                    out.set(x, y);
                    edge.emplace_back(x, y);
                }
            }
        }
    }
    // And its see-through edge.
    for (const auto& [px, py] : edge) {
        for (const auto& [x, y] : {std::pair{px - 1, py}, std::pair{px + 1, py}, std::pair{px, py - 1}, std::pair{px, py + 1}}) {
            if (out.inside(x, y) && hd.rgba[index(x, y) * 4 + 3] > 0 && hd.rgba[index(x, y) * 4 + 3] < 128 && brightest(index(x, y)) <= key[0] + 16) {
                out.set(x, y);
            }
        }
    }
    // Black of the figure's own, which BC7 leaves no different from the shadow's: what's this close to a bright pixel.
    if (outlined) {
        constexpr int kClose = 4;
        const Bits all = out;
        for (int py = 0; py < out.h; ++py) {
            for (int px = 0; px < out.w; ++px) {
                if (hd.rgba[index(px, py) * 4 + 3] < 128 || brightest(index(px, py)) <= key[0] + 16) {
                    continue;
                }
                for (int y = std::max(py - kClose, 0); y <= std::min(py + kClose, out.h - 1); ++y) {
                    for (int x = std::max(px - kClose, 0); x <= std::min(px + kClose, out.w - 1); ++x) {
                        if ((x - px) * (x - px) + (y - py) * (y - py) <= kClose * kClose && all.get(x, y)) {
                            out.set(x, y, false);
                        }
                    }
                }
            }
        }
    }
    return out;
}

/// A mask found at the original's scale, at the HD picture's.
Bits enlarged(const Bits& mask, const video::PackImage& hd)
{
    video::ShadowMask small{0, 0, mask.w, mask.h, {}};
    small.pixels.reserve(static_cast<std::size_t>(mask.w) * static_cast<std::size_t>(mask.h));
    for (int y = 0; y < mask.h; ++y) {
        for (int x = 0; x < mask.w; ++x) {
            small.pixels.push_back(mask.get(x, y) ? 1 : 0);
        }
    }
    const auto covered = paintedShadowIn(hd.rgba, hd.material, hd.pixelWidth, hd.pixelHeight, small);
    Bits out(hd.pixelWidth, hd.pixelHeight);
    for (int y = 0; y < out.h; ++y) {
        for (int x = 0; x < out.w; ++x) {
            if (covered[static_cast<std::size_t>(y) * static_cast<std::size_t>(out.w) + static_cast<std::size_t>(x)] != 0) {
                out.set(x, y);
            }
        }
    }
    return out;
}

/// A mask cut to its box, as the pack has it.
video::ShadowBits packed(const Bits& mask, std::int32_t image, std::uint32_t guard)
{
    const auto u16 = [](int v) { return static_cast<std::uint16_t>(v); };
    video::ShadowBits out{static_cast<std::uint32_t>(image), guard, u16(mask.w), u16(mask.h), 0, 0, 0, 0, {}};
    int top = mask.h, bottom = -1;
    int left = mask.w, right = -1;
    for (int y = 0; y < mask.h; ++y) {
        const std::uint64_t* row = mask.row(y);
        for (int i = 0; i < mask.across; ++i) {
            if (row[i] != 0) {
                top = std::min(top, y);
                bottom = y;
                left = std::min(left, i * 64 + std::countr_zero(row[i]));
                right = std::max(right, i * 64 + 63 - std::countl_zero(row[i]));
            }
        }
    }
    if (bottom < 0) {
        return out;
    }
    out.x = u16(left);
    out.y = u16(top);
    out.boxWidth = u16(right - left + 1);
    out.boxHeight = u16(bottom - top + 1);
    out.bits.reserve(static_cast<std::size_t>((out.boxWidth + 7) / 8) * out.boxHeight);
    for (int y = top; y <= bottom; ++y) {
        for (int x = left; x <= right; x += 64) {
            const std::uint64_t word = movedWord(mask.row(y), mask.across, 0, x);
            for (int b = 0; b < 64 && x + b <= right; b += 8) {
                out.bits.push_back(static_cast<std::uint8_t>(word >> b));
            }
        }
    }
    return out;
}

/// Threads that each keep the game's pictures open.
class Workers {
public:
    Workers(const GameArt& game, const std::filesystem::path& hdPack, int threads, Progress& progress)
        : game_(game), hdPack_(hdPack), progress_(progress), sources_(static_cast<std::size_t>(std::max(threads, 1)))
    {
    }

    /// fn(source, i) for each i up to `count`, where imageAt(i) is the image it reads, going up: a segment of
    /// video.bag's at a time, so that no two threads unpack the same one (of an HD pack's own, each by itself).
    /// A picture whose fn throws is left out; throws what one did if that's more than one in a hundred.
    template <class ImageAt, class Fn>
    void each(const video::VideoBag& bag, std::size_t count, ImageAt&& imageAt, Fn&& fn)
    {
        std::vector<std::size_t> starts;
        const auto segment = [&](std::size_t i) -> std::uint64_t {
            const auto image = static_cast<std::size_t>(imageAt(i));
            return image < bag.images().size() ? bag.images()[image].segment : (std::uint64_t{1} << 32) + image;
        };
        for (std::size_t i = 0; i < count; ++i) {
            if (i == 0 || segment(i) != segment(i - 1)) {
                starts.push_back(i);
            }
        }
        starts.push_back(count);
        std::atomic<std::size_t> next{0};
        std::mutex mutex;
        std::exception_ptr failed, why;
        const auto work = [&](std::unique_ptr<Pictures>& source) {
            try {
                if (progress_.cancel) {
                    return;
                }
                if (!source) {
                    source = std::make_unique<Pictures>(game_, hdPack_);
                }
                for (std::size_t run = 0; !progress_.cancel && (run = next.fetch_add(1)) + 1 < starts.size();) {
                    for (std::size_t i = starts[run]; i < starts[run + 1]; ++i) {
                        try {
                            fn(*source, i);
                        } catch (const std::exception& ex) {
                            const std::lock_guard lock(mutex);
                            unread_.push_back("image " + std::to_string(imageAt(i)) + " can't be read: " + ex.what());
                            why = std::current_exception();
                        }
                    }
                    progress_.done += starts[run + 1] - starts[run];
                }
            } catch (...) {
                const std::lock_guard lock(mutex);
                failed = std::current_exception();
                next = starts.size();
            }
        };
        {
            std::vector<std::jthread> threads;
            for (auto& source : sources_) {
                threads.emplace_back([&work, &source] { work(source); });
            }
        }
        if (failed) {
            std::rethrow_exception(failed);
        }
        if (unread_.size() * 100 > count) {
            std::rethrow_exception(why); // (not a picture or two: the files can't be read)
        }
    }

    const std::vector<std::string>& unread() const { return unread_; }

private:
    const GameArt& game_;
    const std::filesystem::path& hdPack_;
    std::vector<std::string> unread_; // (the pictures that couldn't be, and why)
    Progress& progress_;
    std::vector<std::unique_ptr<Pictures>> sources_; // (a thread's own, opened on it)
};

} // namespace

namespace {

/// The jobs of an HD pack's pictures: those of video.bag's it has in HD, and the in-betweens it shows between two
/// of them, which go by the first one's animation.
std::vector<Job> hdJobs(const std::vector<Job>& jobs, const video::ImagePackReader& pack)
{
    const auto of = [&](std::uint32_t image) -> const Job* {
        const auto it = std::ranges::lower_bound(jobs, static_cast<std::int32_t>(image), {}, &Job::image);
        return it != jobs.end() && it->image == static_cast<std::int32_t>(image) ? &*it : nullptr;
    };
    std::vector<Job> out;
    std::ranges::copy_if(jobs, std::back_inserter(out), [&](const Job& j) { return inHd(pack, j.image); });
    for (const auto& between : pack.inBetweens()) {
        const Job* from = of(between.from);
        const Job* to = of(between.to);
        if (!from || !from->of || !inHd(pack, static_cast<std::int32_t>(between.slot))) {
            continue;
        }
        Job job = *from;
        job.image = static_cast<std::int32_t>(between.slot);
        // (What it's held against, at the same moment; the frame before it where there's none.)
        const auto then = [&](std::int32_t a, std::int32_t b) {
            if (a >= 0 && b >= 0) {
                for (const auto& other : pack.inBetweens(static_cast<std::uint32_t>(a), static_cast<std::uint32_t>(b))) {
                    if (other.at == between.at && other.slot != video::kNoImage) {
                        return static_cast<std::int32_t>(other.slot);
                    }
                }
            }
            return a;
        };
        job.body = then(from->body, to ? to->body : -1);
        job.other = then(from->other, to ? to->other : -1);
        out.push_back(job);
    }
    std::ranges::sort(out, {}, &Job::image);
    out.erase(std::ranges::unique(out, {}, &Job::image).begin(), out.end());
    return out;
}

} // namespace

Made makeMasks(const GameArt& game, const Tables& tables, int threads, bool lines, Progress* progress, const std::filesystem::path& hdPack)
{
    Progress nobodys;
    Progress& told = progress ? *progress : nobodys;
    Made made;
    made.sourceIdxCrc = video::packCrc(readFileBytes(game.idx));
    const auto thingDb = things::loadThingDb(game.thingBin);
    const video::VideoBag bag(game.bag, game.idx);
    const auto pictures = catalog::buildCatalog(thingDb, bag);
    made.imageCount = static_cast<std::uint32_t>(bag.images().size());

    // Every image once, by the first of its animations that says how: the corrections' before the table's.
    std::vector<Job> jobs(bag.images().size()); // (by image, till those with nothing to do are dropped)
    std::deque<Animation> animations;           // (pointed at by the jobs)
    std::map<std::int32_t, std::string> left;   // (by a correction)
    std::map<std::string, const catalog::Entry*> entries;
    for (const auto& category : pictures.categories) {
        for (const auto& entry : category.entries) {
            entries.emplace(entry.name, &entry);
        }
    }
    for (const bool fixed : {true, false}) {
        for (const auto& category : pictures.categories) {
            for (const auto& entry : category.entries) {
                for (const auto& sequence : entry.sequences) {
                    const std::string path = sequence.path();
                    const bool skip = tables.skipped(entry.name, path);
                    const auto way = tables.way(entry.name, path);
                    if (skip ? !fixed : !way || way->fixed != fixed) {
                        continue;
                    }
                    const catalog::Sequence* naked =
                        !sequence.group.empty() && sequence.name != "NAKED" ? sequenceOf(entry, sequence.group + "/NAKED") : nullptr;
                    const catalog::Sequence* other = nullptr;
                    std::optional<Tables::Way> otherWay;
                    if (way && !way->like.empty()) {
                        const auto it = entries.find(way->like);
                        other = it != entries.end() ? sequenceOf(*it->second, path) : nullptr;
                        otherWay = tables.way(way->like, path);
                        if (!other || !otherWay) {
                            made.warnings.push_back(entry.name + " " + path + ": " + way->like + " has no shadow there to borrow");
                            continue;
                        }
                    }
                    const Animation* of = nullptr;
                    if (!skip) {
                        const auto touches = tables.everyFrame.find({entry.name, path});
                        of = &animations.emplace_back(Animation{&entry.name, path, *way, otherWay.value_or(Tables::Way{}),
                                                                touches != tables.everyFrame.end() ? &touches->second : nullptr,
                                                                frameOf(&sequence, 0, 0), tables.outlined.contains({entry.name, path})});
                    }
                    for (std::size_t t = 0; t < sequence.tracks.size(); ++t) {
                        for (std::size_t f = 0; f < sequence.tracks[t].frames.size(); ++f) {
                            const std::int32_t image = sequence.tracks[t].frames[f];
                            if (image < 0 || static_cast<std::size_t>(image) >= jobs.size()) {
                                continue; // (none, or one video.bag hasn't)
                            }
                            if (skip) {
                                left.emplace(image, entry.name + " " + path);
                                continue;
                            }
                            const Job job{image, of, frameOf(naked, t, f), frameOf(other, t, f)};
                            if (other && job.other < 0) {
                                made.warnings.push_back(entry.name + " " + path + ": " + way->like + " has fewer frames");
                                continue;
                            }
                            if (Job& to = jobs[static_cast<std::size_t>(image)]; to.image < 0) {
                                to = job;
                            }
                        }
                    }
                }
            }
        }
    }
    for (const auto& [image, what] : left) {
        if (Job& job = jobs[static_cast<std::size_t>(image)]; job.image >= 0) {
            if (job.of->way.fixed) {
                made.warnings.push_back("image " + std::to_string(image) + " is " + what + "'s, left alone, and " + *job.of->thing + " " +
                                        job.of->path + "'s, which isn't");
            } else {
                job.image = -1;
            }
        }
    }
    for (const auto& [first, last] : tables.alone) {
        for (std::int32_t i = std::max(first, 0); i <= last && static_cast<std::size_t>(i) < jobs.size(); ++i) {
            jobs[static_cast<std::size_t>(i)].image = -1;
        }
    }
    // (An image that's only corrected by hand: nothing found, then that.)
    std::set<std::int32_t> byHand;
    for (const auto& [image, touches] : tables.touches) {
        byHand.insert(image);
    }
    for (const auto& [image, shape] : tables.shapes) {
        byHand.insert(image);
    }
    for (const std::int32_t image : byHand) {
        if (image < 0 || static_cast<std::size_t>(image) >= jobs.size()) {
            made.warnings.push_back("there's no image " + std::to_string(image) + " to touch up");
        } else if (Job& job = jobs[static_cast<std::size_t>(image)]; job.image < 0) {
            job.image = image;
            job.of = nullptr;
            job.body = job.other = -1;
        }
    }
    std::erase_if(jobs, [](const Job& job) { return job.image < 0; });
    std::optional<video::ImagePackReader> pack;
    if (!hdPack.empty()) {
        pack.emplace(hdPack);
        made.imagePack = video::imagePackId(hdPack);
        made.imageCount = pack->size();
        jobs = hdJobs(jobs, *pack);
        std::set<const Animation*> redrawn;
        for (const Job& job : jobs) {
            if (job.of && pack->entry(static_cast<std::size_t>(job.image)).sourceBox) {
                redrawn.insert(job.of);
            }
        }
        for (Animation& a : animations) {
            a.newArt = redrawn.contains(&a);
        }
    }

    Workers workers(game, hdPack, threads, told);
    // The bare bodies first, each once: some thirty layers go over one.
    // (With an HD pack, both its own and the originals'.)
    std::vector<Body> bodies, hdBodies;
    for (const Job& job : jobs) {
        if (job.body >= 0 && job.other < 0) {
            bodies.push_back({job.body, 0, 0, {}});
        }
    }
    std::ranges::sort(bodies, {}, &Body::image);
    bodies.erase(std::ranges::unique(bodies, {}, &Body::image).begin(), bodies.end());
    if (pack) {
        hdBodies = bodies;
        std::erase_if(bodies, [&](const Body& b) { return static_cast<std::size_t>(b.image) >= bag.images().size(); });
    }
    told.total = bodies.size() + hdBodies.size() + jobs.size();
    for (auto* these : {&bodies, &hdBodies}) {
        workers.each(
            bag, these->size(), [&](std::size_t i) { return (*these)[i].image; },
            [&](Pictures& source, std::size_t i) {
                Body& body = (*these)[i];
                const auto naked = source.look(body.image, kNewShadow, these == &bodies, false).image;
                body = {body.image, naked.offsetX, naked.offsetY, seenPixels(pictureOf(naked))};
            });
    }

    made.looked = jobs.size();
    made.lines.resize(lines ? jobs.size() : 0);
    std::vector<video::ShadowBits> masks(jobs.size());
    workers.each(
        bag, jobs.size(), [&](std::size_t i) { return jobs[i].image; },
        [&](Pictures& source, std::size_t i) {
            const Job& job = jobs[i];
            const Colour key = !job.of ? kNewShadow : job.of->way.key;
            // video.bag's own picture and its shadow; none for one only the HD pack has (an in-between).
            Seen seenAs;
            Bits mask;
            std::uint32_t guard = 0;
            if (static_cast<std::size_t>(job.image) < bag.images().size()) {
                const auto bytes = source.bag().imageBytes(job.image);
                seenAs = {video::decodeImage(bytes, bag.images()[static_cast<std::size_t>(job.image)].type), key, std::nullopt};
                guard = video::packCrc(bytes);
                const video::DecodedImage& image = seenAs.image;
                if (image.rgba.empty()) {
                    return;
                }
                mask = find(job, seenAs, source, bodies, true);
                if (job.of && job.of->touches && job.of->first >= 0) {
                    const auto first = source.bag().decode(job.of->first);
                    touchUp(mask, image, *job.of->touches, first.offsetX - image.offsetX, first.offsetY - image.offsetY);
                }
                if (const auto it = tables.touches.find(job.image); it != tables.touches.end()) {
                    touchUp(mask, image, it->second, 0, 0);
                }
            }
            bool redrawn = false; // (its shadow found in the HD picture alone)
            Bits traced;          // (at its own size)
            if (pack) {
                const bool newArt = job.of && job.of->newArt;
                Seen hd = source.look(job.image, key, false, newArt);
                if (!hd.hd) {
                    return;
                }
                redrawn = mask.w == 0 || newArt || !sameAs(seenAs.image, mask, hd, !job.of);
                if (redrawn && hd.key == kNewShadow && (newArt || hd.hd->original || mask.w == 0)) {
                    traced = newShadow(*hd.hd, hd.key, job.of && job.of->outlined);
                } else if (redrawn) {
                    mask = find(job, hd, source, hdBodies, false);
                }
                seenAs = std::move(hd);
                guard = pack->entry(static_cast<std::size_t>(job.image)).crc;
            }
            if (lines) {
                const std::string how = redrawn ? "its own" : !job.of ? "by hand" : job.other >= 0 ? "like " + job.of->way.like : job.of->way.fixed ? "corrected" : "table";
                made.lines[i] = {job.image, job.of ? *job.of->thing : "(by hand)", job.of ? job.of->path : "", how,
                                 seenPixels(pictureOf(seenAs.image)).count(), traced.w != 0 ? traced.count() : mask.count()};
            }
            if (traced.w == 0 && mask.any()) {
                traced = seenAs.hd ? enlarged(mask, *seenAs.hd) : std::move(mask);
            }
            if (const auto it = tables.shapes.find(job.image); it != tables.shapes.end() && !redrawn) {
                const Picture whole = seenAs.hd ? Picture{seenAs.hd->pixelWidth, seenAs.hd->pixelHeight, seenAs.hd->rgba, {}} : pictureOf(seenAs.image);
                const float scale = static_cast<float>(whole.w) / static_cast<float>(seenAs.image.width);
                if (traced.w == 0) {
                    traced = Bits(whole.w, whole.h);
                }
                for (const Trim& cut : it->second.trims) {
                    trim(traced, cut, scale);
                }
                if (it->second.foot) {
                    thinFoot(traced, whole, *it->second.foot, scale);
                }
            }
            if (traced.any()) {
                masks[i] = packed(traced, job.image, guard);
            }
        });
    made.warnings.insert(made.warnings.end(), workers.unread().begin(), workers.unread().end());
    std::erase_if(masks, [](const video::ShadowBits& m) { return m.bits.empty(); });
    std::erase_if(made.lines, [](const Made::Line& l) { return l.thing.empty(); });
    made.masks = std::move(masks);
    return made;
}

} // namespace nox::shadows

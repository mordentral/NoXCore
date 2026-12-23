// The shadow masks of all of the game's art (make_masks.hpp).
#include "noxcore/video/shadows/make_masks.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/things/thing_db.hpp"
#include "noxcore/video/catalog.hpp"
#include "noxcore/video/image_pack.hpp"
#include "noxcore/video/image_source.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <deque>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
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

Bits find(const Job& job, const video::DecodedImage& image, video::ImageSource& source, const std::vector<Body>& bodies)
{
    if (!job.of) {
        return Bits(image.width, image.height);
    }
    const Tables::Way& way = job.of->way;
    const Picture picture = pictureOf(image);
    if (job.other >= 0) {
        const Tables::Way& theirs = job.of->otherWay;
        const auto other = source.decode(job.other);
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
    Workers(const GameArt& game, int threads, Progress& progress)
        : game_(game), progress_(progress), sources_(static_cast<std::size_t>(std::max(threads, 1)))
    {
    }

    /// fn(source, i) for each i up to `count`, where imageAt(i) is the image it reads, going up: a segment of
    /// video.bag's at a time, so that no two threads unpack the same one. Throws what any fn did.
    template <class ImageAt, class Fn>
    void each(const video::VideoBag& bag, std::size_t count, ImageAt&& imageAt, Fn&& fn)
    {
        std::vector<std::size_t> starts;
        const auto segment = [&](std::size_t i) { return bag.images().at(static_cast<std::size_t>(imageAt(i))).segment; };
        for (std::size_t i = 0; i < count; ++i) {
            if (i == 0 || segment(i) != segment(i - 1)) {
                starts.push_back(i);
            }
        }
        starts.push_back(count);
        std::atomic<std::size_t> next{0};
        std::mutex mutex;
        std::exception_ptr failed;
        const auto work = [&](std::unique_ptr<video::ImageSource>& source) {
            try {
                if (progress_.cancel) {
                    return;
                }
                if (!source) {
                    source = std::make_unique<video::ImageSource>(game_.bag, game_.idx);
                }
                for (std::size_t run = 0; !progress_.cancel && (run = next.fetch_add(1)) + 1 < starts.size();) {
                    for (std::size_t i = starts[run]; i < starts[run + 1]; ++i) {
                        fn(*source, i);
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
    }

private:
    const GameArt& game_;
    Progress& progress_;
    std::vector<std::unique_ptr<video::ImageSource>> sources_; // (a thread's own, opened on it)
};

} // namespace

Made makeMasks(const GameArt& game, const Tables& tables, int threads, bool lines, Progress* progress)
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
                                                                frameOf(&sequence, 0, 0)});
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
    // (An image that only has touches: nothing found, then those.)
    for (const auto& [image, touches] : tables.touches) {
        if (image < 0 || static_cast<std::size_t>(image) >= jobs.size()) {
            made.warnings.push_back("there's no image " + std::to_string(image) + " to touch up");
        } else if (Job& job = jobs[static_cast<std::size_t>(image)]; job.image < 0) {
            job.image = image;
            job.of = nullptr;
            job.body = job.other = -1;
        }
    }
    std::erase_if(jobs, [](const Job& job) { return job.image < 0; });

    Workers workers(game, threads, told);
    // The bare bodies first, each once: some thirty layers go over one.
    std::vector<Body> bodies;
    for (const Job& job : jobs) {
        if (job.body >= 0 && job.other < 0) {
            bodies.push_back({job.body, 0, 0, {}});
        }
    }
    std::ranges::sort(bodies, {}, &Body::image);
    bodies.erase(std::ranges::unique(bodies, {}, &Body::image).begin(), bodies.end());
    told.total = bodies.size() + jobs.size();
    workers.each(
        bag, bodies.size(), [&](std::size_t i) { return bodies[i].image; },
        [&](video::ImageSource& source, std::size_t i) {
            Body& body = bodies[i];
            const auto naked = source.decode(body.image);
            body = {body.image, naked.offsetX, naked.offsetY, seenPixels(pictureOf(naked))};
        });

    made.looked = jobs.size();
    made.lines.resize(lines ? jobs.size() : 0);
    std::vector<video::ShadowBits> masks(jobs.size());
    workers.each(
        bag, jobs.size(), [&](std::size_t i) { return jobs[i].image; },
        [&](video::ImageSource& source, std::size_t i) {
            const Job& job = jobs[i];
            const auto bytes = source.imageBytes(job.image);
            const auto image = video::decodeImage(bytes, bag.images()[static_cast<std::size_t>(job.image)].type);
            if (image.rgba.empty()) {
                return;
            }
            Bits mask = find(job, image, source, bodies);
            if (job.of && job.of->touches && job.of->first >= 0) {
                const auto first = source.decode(job.of->first);
                touchUp(mask, image, *job.of->touches, first.offsetX - image.offsetX, first.offsetY - image.offsetY);
            }
            if (const auto it = tables.touches.find(job.image); it != tables.touches.end()) {
                touchUp(mask, image, it->second, 0, 0);
            }
            if (lines) {
                const std::string how = !job.of ? "by hand" : job.other >= 0 ? "like " + job.of->way.like : job.of->way.fixed ? "corrected" : "table";
                made.lines[i] = {job.image, job.of ? *job.of->thing : "(by hand)", job.of ? job.of->path : "", how,
                                 seenPixels(pictureOf(image)).count(), mask.count()};
            }
            if (mask.any()) {
                masks[i] = packed(mask, job.image, video::packCrc(bytes));
            }
        });
    std::erase_if(masks, [](const video::ShadowBits& m) { return m.bits.empty(); });
    std::erase_if(made.lines, [](const Made::Line& l) { return l.thing.empty(); });
    made.masks = std::move(masks);
    return made;
}

} // namespace nox::shadows

#pragma once
// Options' Art box: which pictures the game is drawn with, as one choice of those the installed packs
// allow. noxcore.cfg keeps a switch for each pack (HDImages, HDAnimations, Models3D), and the box's row is
// worked out from them: a pack that isn't there takes its row away, not the switch. No SDL (tested on its own).

#include <algorithm>
#include <array>
#include <cstdint>

namespace noxsdl::artchoice {

enum class Art : std::uint8_t {
    Original,       ///< video.bag's
    Images,         ///< the HD images
    Everything,     ///< the HD images and the HD animations
    Models,         ///< the 3D models, and the best pictures there are for the rest
    FirstPerson,    ///< the same, seen from our own eyes
    ThirdPerson,    ///< and from over our shoulder
    AnimationsOnly, ///< the HD animations over video.bag's images: from the two switches there were, not offered
};

/// The switches, or the packs there are for them.
struct Packs {
    bool images = false;
    bool animations = false;
    bool models = false;
    bool operator==(const Packs&) const = default;
};

/// Where the 3D world is seen from.
enum class From : std::uint8_t { Above, Eyes, Shoulder };

/// The rows there are packs for, the plainest first.
struct Rows {
    std::array<Art, 6> art{};
    int count = 0;
    void add(Art a) { art[static_cast<std::size_t>(count++)] = a; }
    /// Its row, -1 where it has none.
    int of(Art a) const
    {
        const auto end = art.begin() + count;
        const auto at = std::find(art.begin(), end, a);
        return at != end ? static_cast<int>(at - art.begin()) : -1;
    }
};
inline Rows rows(const Packs& there)
{
    Rows r;
    r.add(Art::Original);
    if (there.images) {
        r.add(Art::Images);
    }
    if (there.animations) {
        r.add(Art::Everything);
    }
    if (there.models) {
        r.add(Art::Models);
        r.add(Art::FirstPerson);
        r.add(Art::ThirdPerson);
    }
    return r;
}

/// What the switches come to with the packs there are.
inline Art shown(const Packs& on, const Packs& there, From from = From::Above)
{
    if (there.models && from != From::Above) {
        return from == From::Eyes ? Art::FirstPerson : Art::ThirdPerson; // (the models are in it whatever's above)
    }
    if (on.models && there.models) {
        return Art::Models;
    }
    const bool images = on.images && there.images;
    if (on.animations && there.animations) {
        return images || !there.images ? Art::Everything : Art::AnimationsOnly;
    }
    return images ? Art::Images : Art::Original;
}

/// The switches a row stands for. (A pack that isn't there is wished for all the same: it's used once it is.)
inline Packs switches(Art row)
{
    switch (row) {
    case Art::Original:
        return {};
    case Art::Images:
        return {.images = true};
    case Art::Everything:
        return {.images = true, .animations = true};
    case Art::Models:
    case Art::FirstPerson:
    case Art::ThirdPerson:
        return {.images = true, .animations = true, .models = true};
    case Art::AnimationsOnly:
        return {.animations = true};
    }
    return {};
}

/// And where from.
inline From from(Art row) { return row == Art::FirstPerson ? From::Eyes : row == Art::ThirdPerson ? From::Shoulder : From::Above; }

} // namespace noxsdl::artchoice

// What the mask maker (make_masks.hpp) is told about the art: the table of every animation's shadow colour, and the corrections made
// by eye.
//
// shadow_keys.csv is the measured table by NoX Core's author: a row an animation, named as the content editor's
// catalog names it (category, thing, animation), with the shadow's colour, how sure it is and whether the thing
// is solid. Its rows marked safe or likely are used as they are; the others only if shadow_fixes.txt says so.
//
// shadow_fixes.txt: a line a correction, # to the line's end a comment. ANIMATION is the table's name; for use,
// colour, skip and speckled also * for all of the thing's.
//   use THING ANIMATION              its row is right, whatever the table's verdict
//   colour THING ANIMATION R G B     use it with this colour
//   skip THING ANIMATION             leave its pictures alone
//   speckled THING ANIMATION         use it, but the thing's own cloth or stone has the colour all through it
//   whole THING ANIMATION            besides the line that uses it: every patch of its colour is the shadow's, not
//                                    only what falls to the left (a chair, a rack: seen through below)
//   outlined THING ANIMATION         in new art: the figure has black round it, or of its own, as dark as the shadow;
//                                    what's close to the rest of the figure stays
//   skip FIRST LAST                  leave these images alone, whatever they're of
//   like THING OTHER                 the shadows of OTHER's same frames: a recolour whose own body has the
//                                    shadow's colour
//   keep IMAGE X Y W H               these pixels (the image's number in video.idx, a box in it) are the thing's
//   cut IMAGE X Y W H                these are the shadow's
//   keep/cut THING ANIMATION X Y W H   the same in every frame: a box in the first one, moved as they're drawn
// The last two may end in a colour, R G B, or in dark N (no channel over N): only the box's pixels like that.
//   trim IMAGE left|right|top AT:STAYS AT:STAYS ...   its side is cut along a smooth line (reshape.hpp)
//   foot IMAGE DEPTH DARK            the dark ground between the grass at its lower edge goes (reshape.hpp)
#pragma once

#include "noxcore/video/shadows/reshape.hpp"
#include "noxcore/video/shadows/shadow_mask.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace nox::shadows {

struct Row {
    std::optional<Colour> key;
    std::string verdict;
    bool solid = false;
};

struct Touch {
    bool keep = false; ///< else cut
    int x = 0, y = 0, w = 0, h = 0;
    std::optional<Colour> colour;
    int dark = 255; ///< the brightest a channel may be
};

/// What reshape.hpp does to a picture.
struct Shape {
    std::vector<Trim> trims;
    std::optional<Foot> foot;
};

struct Tables {
    /// By thing and animation.
    std::map<std::pair<std::string, std::string>, Row> rows;
    std::map<std::int32_t, std::vector<Touch>> touches; ///< by image
    std::map<std::int32_t, Shape> shapes;                 ///< by image
    std::set<std::pair<std::string, std::string>> wholes;     ///< by thing and animation
    std::set<std::pair<std::string, std::string>> outlined;   ///< by thing and animation
    std::vector<std::pair<std::int32_t, std::int32_t>> alone; ///< first and last of runs of images left alone
    std::map<std::pair<std::string, std::string>, std::vector<Touch>> everyFrame; ///< by thing and animation

    /// How an animation's shadow is found; none: it's left alone.
    struct Way {
        Colour key{};
        bool solid = false;
        std::string like; ///< another thing's masks instead
        bool speckled = false;
        bool whole = false;
        bool fixed = false; ///< shadow_fixes.txt's, which come before the table's where animations share an image
    };
    std::optional<Way> way(const std::string& thing, const std::string& animation) const;
    /// Whether shadow_fixes.txt leaves it alone.
    bool skipped(const std::string& thing, const std::string& animation) const;
    /// The corrections that name nothing in the table (a typing mistake).
    std::vector<std::string> strays() const;

private:
    struct Fix {
        enum class What { Use, Keyed, Skip, Like, Speckled } what = What::Use;
        Colour colour{};
        std::string other;
    };
    const Fix* fix(const std::string& thing, const std::string& animation) const;
    std::map<std::pair<std::string, std::string>, Fix> fixes_;
    friend Tables readTables(std::string_view keys, std::string_view fixes);
};

/// shadow_keys.csv's and shadow_fixes.txt's text. Throws std::runtime_error on a line that can't be read.
Tables readTables(std::string_view keys, std::string_view fixes);
/// The same of a folder's files.
Tables readTables(const std::filesystem::path& folder);
/// Those of noxcore/src/video/shadows, compiled in.
Tables builtInTables();

} // namespace nox::shadows

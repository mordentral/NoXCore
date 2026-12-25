// The shadows' colours and the corrections (shadow_tables.hpp).
#include "noxcore/video/shadows/shadow_tables.hpp"

#include "noxcore/io/file.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <sstream>
#include <stdexcept>

extern const unsigned char kShadowKeysText[];
extern const std::size_t kShadowKeysTextSize;
extern const unsigned char kShadowFixesText[];
extern const std::size_t kShadowFixesTextSize;

namespace nox::shadows {

namespace {

/// The next character there is, past any blanks (std::char_traits<char>::eof(): none).
int nextIn(std::istream& in) { return (in >> std::ws).peek(); }

/// "8 8 8" (none in an empty text).
std::optional<Colour> readColour(std::istream& in)
{
    if (nextIn(in) == std::char_traits<char>::eof()) {
        return std::nullopt;
    }
    int r = 0, g = 0, b = 0;
    if (!(in >> r >> g >> b) || std::min({r, g, b}) < 0 || std::max({r, g, b}) > 255) {
        throw std::runtime_error("a colour is three numbers from 0 to 255");
    }
    return Colour{static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g), static_cast<std::uint8_t>(b)};
}

/// Throws if there's more on the line than its correction takes (a typing mistake).
void expectEnd(std::istream& in)
{
    if (std::string more; in >> more) {
        throw std::runtime_error("\"" + more + "\" is one word too many");
    }
}

/// Each line of a file's text, a \r at its end taken off; what goes wrong with one says which it is.
template <class Fn>
void eachLine(const char* file, std::string_view text, Fn&& fn)
{
    std::istringstream in{std::string(text)};
    std::string line;
    for (int number = 1; std::getline(in, line); ++number) {
        if (line.ends_with('\r')) {
            line.pop_back();
        }
        try {
            fn(line);
        } catch (const std::exception& ex) {
            throw std::runtime_error(std::string(file) + ", line " + std::to_string(number) + ": " + ex.what());
        }
    }
}

} // namespace

const Tables::Fix* Tables::fix(const std::string& thing, const std::string& animation) const
{
    for (const std::string& name : {animation, std::string("*")}) {
        if (const auto it = fixes_.find({thing, name}); it != fixes_.end()) {
            return &it->second;
        }
    }
    return nullptr;
}

std::optional<Tables::Way> Tables::way(const std::string& thing, const std::string& animation) const
{
    const auto row = rows.find({thing, animation});
    if (row == rows.end()) {
        return std::nullopt;
    }
    Way way{row->second.key.value_or(Colour{}), row->second.solid, {}, false, wholes.contains({thing, animation}), false};
    if (const Fix* f = fix(thing, animation)) {
        way.fixed = true;
        switch (f->what) {
        case Fix::What::Skip: return std::nullopt;
        case Fix::What::Like: way.like = f->other; return way;
        case Fix::What::Keyed: way.key = f->colour; return way;
        case Fix::What::Speckled: way.speckled = true; [[fallthrough]];
        case Fix::What::Use: return row->second.key ? std::optional(way) : std::nullopt;
        }
    }
    return row->second.key && (row->second.verdict == "safe" || row->second.verdict == "likely") ? std::optional(way) : std::nullopt;
}

bool Tables::skipped(const std::string& thing, const std::string& animation) const
{
    const Fix* f = fix(thing, animation);
    return f && f->what == Fix::What::Skip;
}

std::vector<std::string> Tables::strays() const
{
    std::vector<std::string> out;
    for (const auto& [name, f] : fixes_) {
        const auto known = [&](const std::string& thing) {
            const auto it = rows.lower_bound({thing, name.second == "*" ? std::string() : name.second});
            return it != rows.end() && it->first.first == thing && (name.second == "*" || it->first.second == name.second);
        };
        if (!known(name.first) || (f.what == Fix::What::Like && !known(f.other))) {
            out.push_back(name.first + " " + name.second);
        }
    }
    for (const auto* names : {&wholes, &outlined}) {
        for (const auto& name : *names) {
            if (!rows.contains(name)) {
                out.push_back(name.first + " " + name.second);
            }
        }
    }
    for (const auto& [name, boxes] : everyFrame) {
        if (!rows.contains(name)) {
            out.push_back(name.first + " " + name.second);
        }
    }
    return out;
}

Tables readTables(std::string_view keys, std::string_view fixes)
{
    Tables t;
    std::vector<std::string> head;
    eachLine("shadow_keys.csv", keys, [&](const std::string& line) {
        std::vector<std::string> cells(1);
        for (const char c : line) {
            if (c == ',') {
                cells.emplace_back();
            } else {
                cells.back() += c;
            }
        }
        if (head.empty()) {
            head = cells;
            return;
        }
        const auto cell = [&](const char* name) {
            const auto it = std::ranges::find(head, name);
            if (it == head.end() || cells.size() != head.size()) {
                throw std::runtime_error(std::string("no ") + name);
            }
            return cells[static_cast<std::size_t>(it - head.begin())];
        };
        std::istringstream colour(cell("shadow_rgb"));
        t.rows[{cell("thing"), cell("animation")}] = Row{readColour(colour), cell("verdict"), cell("solid") == "1"};
    });
    eachLine("shadow_fixes.txt", fixes, [&](const std::string& line) {
        std::istringstream in(line.substr(0, line.find('#')));
        std::string what, thing, animation;
        if (!(in >> what)) {
            return;
        }
        if (what == "keep" || what == "cut") {
            Touch touch;
            touch.keep = what == "keep";
            const bool image = in >> thing && std::ranges::all_of(thing, [](unsigned char c) { return std::isdigit(c) != 0; });
            if ((!image && !(in >> animation)) || !(in >> touch.x >> touch.y >> touch.w >> touch.h) || touch.w <= 0 || touch.h <= 0) {
                throw std::runtime_error(what + " takes an image, or a thing and an animation, then x, y, width and height");
            }
            if (std::string word; nextIn(in) == 'd') {
                if (!(in >> word >> touch.dark) || word != "dark" || touch.dark < 0 || touch.dark > 255) {
                    throw std::runtime_error("dark takes a number from 0 to 255");
                }
            } else {
                touch.colour = readColour(in);
            }
            expectEnd(in);
            (image ? t.touches[std::stoi(thing)] : t.everyFrame[{thing, animation}]).push_back(touch);
            return;
        }
        if (what == "trim" || what == "foot") {
            std::int32_t image = -1;
            if (!(in >> image) || image < 0) {
                throw std::runtime_error(what + " takes an image");
            }
            Shape& shape = t.shapes[image];
            if (what == "foot") {
                Foot foot;
                if (!(in >> foot.depth >> foot.dark) || foot.depth <= 0 || foot.dark < 0 || foot.dark > 255 || shape.foot) {
                    throw std::runtime_error("foot takes an image, a depth and a number from 0 to 255, once an image");
                }
                shape.foot = foot;
                expectEnd(in);
                return;
            }
            Trim cut;
            std::string side;
            in >> side;
            cut.side = side == "right" ? Trim::Side::Right : side == "top" ? Trim::Side::Top : Trim::Side::Left;
            char colon = 0;
            for (float at = 0, stays = 0; nextIn(in) > 0;) {
                if (!(in >> at >> colon >> stays) || colon != ':' || (!cut.line.empty() && at <= cut.line.back().first)) {
                    cut.line.clear();
                    break;
                }
                cut.line.emplace_back(at, stays);
            }
            if ((side != "left" && side != "right" && side != "top") || cut.line.size() < 2) {
                throw std::runtime_error("trim takes an image, left, right or top, and two or more AT:STAYS, each AT over the last");
            }
            shape.trims.push_back(std::move(cut));
            return;
        }
        if (what == "whole" || what == "outlined") {
            if (!(in >> thing >> animation)) {
                throw std::runtime_error(what + " takes a thing and an animation");
            }
            expectEnd(in);
            (what == "whole" ? t.wholes : t.outlined).emplace(thing, animation);
            return;
        }
        if (std::int32_t first = 0, last = 0; what == "skip" && std::isdigit(nextIn(in)) != 0) {
            if (!(in >> first >> last) || last < first) {
                throw std::runtime_error("skip takes a first and a last image");
            }
            expectEnd(in);
            t.alone.emplace_back(first, last);
            return;
        }
        Tables::Fix fix;
        if (what == "like") {
            if (!(in >> thing >> fix.other)) {
                throw std::runtime_error("like takes two things");
            }
            fix.what = Tables::Fix::What::Like;
            animation = "*";
        } else if (what == "use" || what == "skip" || what == "colour" || what == "speckled") {
            if (!(in >> thing >> animation)) {
                throw std::runtime_error(what + " takes a thing and an animation");
            }
            fix.what = what == "use"        ? Tables::Fix::What::Use
                       : what == "skip"     ? Tables::Fix::What::Skip
                       : what == "speckled" ? Tables::Fix::What::Speckled
                                            : Tables::Fix::What::Keyed;
            if (fix.what == Tables::Fix::What::Keyed) {
                const auto colour = readColour(in);
                if (!colour) {
                    throw std::runtime_error("no colour");
                }
                fix.colour = *colour;
            }
        } else {
            throw std::runtime_error("\"" + what + "\" isn't a correction");
        }
        expectEnd(in);
        if (!t.fixes_.emplace(std::pair{thing, animation}, fix).second) {
            throw std::runtime_error(thing + " " + animation + " has one already");
        }
    });
    return t;
}

Tables readTables(const std::filesystem::path& folder)
{
    const auto keys = readFileBytes(folder / "shadow_keys.csv");
    const auto fixes = readFileBytes(folder / "shadow_fixes.txt");
    return readTables(std::string_view(reinterpret_cast<const char*>(keys.data()), keys.size()),
                      std::string_view(reinterpret_cast<const char*>(fixes.data()), fixes.size()));
}

Tables builtInTables()
{
    return readTables(std::string_view(reinterpret_cast<const char*>(kShadowKeysText), kShadowKeysTextSize),
                      std::string_view(reinterpret_cast<const char*>(kShadowFixesText), kShadowFixesTextSize));
}

} // namespace nox::shadows

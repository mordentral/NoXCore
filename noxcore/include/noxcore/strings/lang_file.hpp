// (noxcpp) The language files' format: lang/*.txt beside the program, NoX Core's own text
// (<code>.txt, l10n.hpp) and the game's text in NoX Core's translation (csf_<code>.txt,
// csf_fallback.hpp). UTF-8, a BOM allowed; read once at start. noxsdl/l10n/langfile.py reads and
// writes the same format (CONTRIBUTING.md describes it for translators).
//
//   # a comment (the header)
//   [section]
//   name = text
//   name[part] = text @tag
//
// An entry's key is its section, a separator ('.' for NoX Core's keys, ':' for csf labels) and its
// name: under [hud.quickbar], "spell_set = ..." is hud.quickbar.spell_set; under [modifier.db],
// "ArmorQuality2Desc = ..." is modifier.db:ArmorQuality2Desc. Before any heading, or after "[]", an
// entry has no section (its key is its name). The name is everything before the line's first '='
// that no backslash escapes, trimmed; a [part] at its end names one of an entry's several texts
// (a plural's [one] [few] [many] [other]; a csf label's [0] [1]...; an adjective's [f] [n] [pl]).
//
// Tags, the words at a line's end that start with '@' after a space: @ok (a native speaker checked
// it), @stale (the English changed since it was translated), @m @f @n @pl (a noun's gender, csf
// files). Escapes, in names and texts: \n a new line, \t a tab, \s a space (the line is trimmed:
// a text's spaces at either end need it), \\ a backslash, \@ an @ (a text whose last word starts
// with one), \= \[ \] \# those characters in a name. Any other backslash stays as it is.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace nox::strings::langfile {

/// The tags (a line's, OR'd).
enum Tag : std::uint8_t {
    kOk = 1,        ///< @ok
    kStale = 2,     ///< @stale
    kMasculine = 4, ///< @m
    kFeminine = 8,  ///< @f
    kNeuter = 16,   ///< @n
    kPlural = 32,   ///< @pl
};
inline constexpr std::uint8_t kGenderTags = kMasculine | kFeminine | kNeuter | kPlural;

/// One entry line.
struct Line {
    std::string key;      ///< section, separator, name
    std::string part;     ///< what its [part] names
    bool hasPart = false; ///< it has one ("[]" too)
    std::string text;
    std::uint8_t tags = 0;
    int line = 0; ///< its number in the file (from 1)
};

/// A file's entry lines in order. `allowed`: the tags the file's kind has (another one is an error,
/// the line read without it). What can't be read goes to `errors` ("line: why").
std::vector<Line> parse(std::string_view fileText, char separator, std::uint8_t allowed, std::vector<std::string>& errors);

/// A text as a file writes it (parse's escapes; an @ starting its last word escaped).
std::string escapeText(std::string_view text);

} // namespace nox::strings::langfile

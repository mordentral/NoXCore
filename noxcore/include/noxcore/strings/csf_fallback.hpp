// (noxcpp) NoX Core's own text for the game's labels a player's nox.csf lacks, in the player's
// language: lang/csf_<code>.txt beside the program (noxsdl/res/lang, written by
// noxsdl/l10n/csf_fallback.py). Translations made for older releases (the Russian fan csfs) lack
// the labels later ones added (the quests' splash and secret texts, the vote and rank screens),
// which the game would show as the bare label; with a fallback the table gives NoX Core's text in
// the player's language instead. The csf's own text always wins (StringTable::find asks the
// fallback last); English has no file (the English csf has every label).
//
// That is the rule when the player's csf is in the language chosen (a Russian or Korean install
// under ru or ko: the install's own translation kept). When it isn't (an English install under ru,
// ko, or any install under zh, a language no install is in), the rule is the other one, Replace
// (csfFallbackRule): each label the file has replaces the csf's text (StringTable::replaceTexts),
// a label it lacks keeps the csf's, and the speech stays the csf's. So the files cover every label
// the English csf has.
//
// The file: "#@ <hash> [mt]: <codes>" (the English's hash and format codes, for the checks), then
// "<label> = <text>", or "<label>[N] = <text>" for each of a label's several texts. In a text \n is
// a new line, \t a tab, \s a space at either end, \\ a backslash. Read once at start and indexed by
// label (without case, as the game matches); nothing is parsed again.
#pragma once

#include "noxcore/strings/string_table.hpp"
#include "noxcore/util/text.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace nox::strings {

struct CsfFallback {
    std::string language; ///< the code its file is for ("ru")
    /// By label (any case): the entry, its texts in order.
    std::unordered_map<std::string, StringEntry, util::NoCaseHash, util::NoCaseEqual> entries;
    /// Per entry (by label), the format codes its #@ line lists: the English's (the checks).
    std::unordered_map<std::string, std::vector<std::string>, util::NoCaseHash, util::NoCaseEqual> codes;
    std::vector<std::string> errors; ///< "line: why", for the log
};

/// Reads a fallback file's text (UTF-8, a BOM allowed). Each text's whitespace collapsed as the
/// game's own are (collapseWhitespace).
CsfFallback parseCsfFallback(std::string_view fileText);

/// `dir`/csf_<language>.txt.
std::filesystem::path csfFallbackPath(const std::filesystem::path& dir, std::string_view language);

/// The fallback for `language` from `dir`, once: null for English ("" or "en") or without a file.
std::shared_ptr<const CsfFallback> loadCsfFallback(const std::filesystem::path& dir, std::string_view language);

/// How a language's file joins the player's csf: Fill, only the labels the csf lacks (the csf is
/// in that language: `csfInLanguage`, nox::strings::csfIsInLanguage of its guess); Replace, each
/// label the file has over the csf's text (the csf is in another language or unknown, and always
/// for Simplified Chinese, which no install is in).
enum class CsfFallbackRule { Fill, Replace };
CsfFallbackRule csfFallbackRule(std::string_view language, bool csfInLanguage);

/// A text's format codes (%s, %d, %S, %ls, %%, widths...), then a "\n" per new line and a "\t" per
/// tab: what a fallback's text keeps of the English's (the #@ line's codes).
std::vector<std::string> csfFormatCodes(std::u16string_view text);

} // namespace nox::strings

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
// The file (strings/lang_file.hpp's format, ':' joining a section and a name): under a heading
// "[GUIRank.c]", "LivesHeading = <text>", or "Name[N] = <text>" for each of a label's several
// texts. Read once at start and indexed by label (without case, as the game matches); nothing is
// parsed again. An entry tagged @stale (its English changed since it was translated) isn't used.
//
// In the same file, the item names' agreement (only csf_ru.txt so far): the grammatical gender of
// the item nouns (an EquipDef's DESC, modifier.db:ChainTunicDesc), a tag on the noun's line
// ("ChainTunicDesc = Кольчуга @f"; @f, @n or @pl, masculine untagged), and the other forms of the
// adjectives placed before them (the quality and material words), whose text is the masculine
// ("ArmorQuality2Desc[f] = Прочная", [n], [pl]), so an item's name agrees ("Прочная Кольчуга", not
// "Прочный Кольчуга"). strings/item_name.hpp applies them, and only to NoX Core's own words.
//
// Replace never puts a text whose format codes (%s, %d...) aren't the csf's own for that text over
// it (StringTable::replaceTexts): the game formats these texts with printf, and the csf's are the
// ones its code was written for.
#pragma once

#include "noxcore/strings/string_table.hpp"
#include "noxcore/util/text.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace nox::strings {

/// A noun's grammatical gender (its tag): what the adjectives before it agree with.
enum class Gender : std::uint8_t { Masculine, Feminine, Neuter, Plural };

struct CsfFallback {
    std::string language; ///< the code its file is for ("ru")
    /// By label (any case): the entry, its texts in order.
    std::unordered_map<std::string, StringEntry, util::NoCaseHash, util::NoCaseEqual> entries;
    std::vector<std::string> errors; ///< "line: why", for the log
    std::size_t stale = 0;           ///< labels tagged @stale, left out

    // ---- the item names' agreement (none in the file: both maps empty)
    /// By noun label (any case): its gender, when not masculine.
    std::unordered_map<std::string, Gender, util::NoCaseHash, util::NoCaseEqual> genders;
    /// By adjective label (any case): its feminine, neuter and plural forms (Gender - 1).
    std::unordered_map<std::string, std::array<std::u16string, 3>, util::NoCaseHash, util::NoCaseEqual> forms;
};

/// Reads a fallback file's text (UTF-8, a BOM allowed): its texts (each one's whitespace collapsed
/// as the game's own are, collapseWhitespace), genders and adjectives' forms.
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
/// tab: what a fallback's text keeps of the English's (csf_fallback.py check's rule).
std::vector<std::string> csfFormatCodes(std::u16string_view text);

/// Whether two texts have the same format codes (%s, %d...) in the same order (new lines and tabs
/// aside): StringTable::replaceTexts's guard.
bool sameFormatCodes(std::u16string_view a, std::u16string_view b);

} // namespace nox::strings

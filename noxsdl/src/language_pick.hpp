// NoX Core's own text's language, once at start (the game client's and the Content Editor's):
// noxcore.cfg's Language, else nox.csf's, else the system's (SDL's preferred locales), else English
// (nox::l10n::chooseLanguage), from the lang folder beside the program. Logged.
#pragma once

#include "noxcore/strings/csf_language.hpp"
#include "noxcore/strings/l10n.hpp"
#include "noxcore/strings/string_table.hpp"

#include <filesystem>
#include <string_view>

namespace noxsdl {

/// The lang folder beside the program.
std::filesystem::path languageDirectory();

/// Chooses and sets the language (nox::l10n::setLanguage). `csf` may be null; `codepage` is the
/// text convention its text was read under. `csfGuess`, if given, gets the csf's language guess
/// (attachCsfFallback's; left as it is without a csf).
nox::l10n::LoadReport pickLanguage(std::string_view configured, const nox::strings::StringTable* csf,
                                   nox::strings::LegacyCodepage codepage,
                                   nox::strings::CsfLanguageGuess* csfGuess = nullptr);

/// The same for a program that hasn't read the game's files yet (the Content Editor): the game
/// folder's noxcore.cfg (Language, CsfText) and nox.csf read for it.
nox::l10n::LoadReport pickLanguageFor(const std::filesystem::path& gameDir);

/// (noxcpp) Gives `csf` NoX Core's text for the labels it lacks in the language in use
/// (lang/csf_<code>.txt, nox::strings::loadCsfFallback; none for English or without a file), once,
/// after pickLanguage and before anything else reads the table; when the csf isn't in that
/// language (`csfGuess`, pickLanguage's: nox::strings::csfFallbackRule's Replace, and always under
/// Simplified Chinese) its texts over the labels the csf has too. Logged.
void attachCsfFallback(nox::strings::StringTable& csf, const nox::strings::CsfLanguageGuess& csfGuess);

} // namespace noxsdl

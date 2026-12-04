// VoiceLines and Subtitles (subtitles.hpp): the voiced lines' texts by their voice file, and the
// subtitle's time on the screen.
#include "subtitles.hpp"

#include "noxcore/util/text.hpp"

#include <algorithm>
#include <functional>

namespace noxsdl {

std::string VoiceLines::key(std::string_view file)
{
    if (const auto slash = file.find_last_of("\\/"); slash != std::string_view::npos) {
        file.remove_prefix(slash + 1);
    }
    if (const auto dot = file.rfind('.'); dot != std::string_view::npos) {
        file = file.substr(0, dot);
    }
    while (!file.empty() && (file.back() == ' ' || file.back() == '\0')) {
        file.remove_suffix(1);
    }
    return nox::util::lowered(file);
}

void VoiceLines::index(const nox::strings::StringTable& table)
{
    byFile_.clear();
    for (const auto& e : table.entries()) {
        for (std::size_t v = 0; v < e.variants.size(); ++v) {
            if (!e.variants[v].extra.empty()) {
                byFile_.try_emplace(key(e.variants[v].extra), Line{e.label, v}); // (the first entry naming it)
            }
        }
    }
    table_ = &table;
    entries_ = table.entries().size();
}

std::string VoiceLines::text(const nox::strings::StringTable& table, std::string_view file)
{
    if (table_ != &table || entries_ != table.entries().size()) {
        index(table);
    }
    const auto it = byFile_.find(key(file));
    if (it == byFile_.end()) {
        return {};
    }
    // The label's text as the table gives it now: an overlay's (one text) or the fallback's over
    // the file's, else the file's variant the voice is of.
    const auto* entry = table.find(it->second.label);
    if (!entry || entry->variants.empty()) {
        return {};
    }
    const std::size_t v = it->second.variant < entry->variants.size() ? it->second.variant : 0;
    return nox::strings::toUtf8(entry->variants[v].text);
}

std::uint64_t readingMs(std::string_view utf8)
{
    std::uint64_t letters = 0;
    for (const char c : utf8) {
        letters += (static_cast<unsigned char>(c) & 0xC0) != 0x80 ? 1 : 0; // (a UTF-8 letter's lead byte)
    }
    return std::min<std::uint64_t>(1500 + 60 * letters, 12000);
}

void Subtitles::say(std::string text, std::uint64_t nowMs)
{
    hash_ = text.empty() ? 0 : std::hash<std::string_view>{}(text); // (the text as a bubble has it)
    // (A paragraph's blank line left out: one line break between them.)
    for (std::size_t at; (at = text.find("\n\n")) != std::string::npos;) {
        text.erase(at, 1);
    }
    until_ = text.empty() ? 0 : nowMs + readingMs(text);
    text_ = std::move(text);
}

void Subtitles::update(std::uint64_t nowMs, bool voiceBusy)
{
    if (voiceBusy && !text_.empty() && until_ >= nowMs) {
        until_ = std::max(until_, nowMs + 300); // (a moment past the voice's end)
    }
}

const std::string& Subtitles::text(std::uint64_t nowMs) const
{
    static const std::string kNone;
    return nowMs < until_ ? text_ : kNone;
}

} // namespace noxsdl

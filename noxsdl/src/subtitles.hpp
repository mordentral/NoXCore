// (noxcpp) Options' Subtitles (accessibility.hpp): a voiced line's text at the bottom of the game's
// view while it's said, for the lines the game says with no text box of their own.
//
// The voices: a script's ChatTimer line in a solo or co-op story (its speaker's chat bubble shows
// the text where the speaker is in view and chat bubbles are on), relayed to a co-op guest, or
// played back in a replay: every one reaches the client as HostClient::playVoice, a dialog\ file's
// name. An NPC's dialog, a shop's greeting, a story dialog (TellStory, nox.tellStory) and a
// briefing show their text in their own windows, so they get none. The text is the string table's
// whose entry names that voice file (nox.csf's W strings: its variant's, when the entry has
// several): the player's language, a mod's text over it (nox.setText, a strings.patch) first, NoX
// Core's fallback for a label the file lacks last (StringTable::find). A voice no entry names (the
// briefings', the movies') has none.
//
// It stays while the voice plays and for as long as the line takes to read (readingMs), and is
// left out while the text is on the screen already: an NPC dialog or shop window open, a briefing
// up, or a chat bubble drawn with the same text (App::bubblesShown).
#pragma once

#include "noxcore/strings/string_table.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

namespace noxsdl {

/// The string table's voiced lines by their voice file: built once from the table's entries (again
/// only when it's another table or its entries changed), looked up by name.
class VoiceLines {
public:
    /// The text said in `file` (a dialog\ file: any case, with or without its folder and ".wav"),
    /// from `table` as it gives it now; empty when no entry names it.
    std::string text(const nox::strings::StringTable& table, std::string_view file);
    /// How many voice files it knows (after a text()).
    std::size_t size() const { return byFile_.size(); }

    /// A voice file's name as the index keeps it: its stem, lowered ("dialog\F1CAP12E.WAV" ->
    /// "f1cap12e").
    static std::string key(std::string_view file);

private:
    struct Line {
        std::string label;
        std::size_t variant = 0;
    };
    void index(const nox::strings::StringTable& table);

    std::unordered_map<std::string, Line> byFile_;
    const nox::strings::StringTable* table_ = nullptr;
    std::size_t entries_ = 0;
};

/// How long a subtitle of `utf8` stays at least: a second and a half, and 60 ms a letter, to 12 s.
std::uint64_t readingMs(std::string_view utf8);

/// The subtitle shown: the last voiced line's, until its voice and its reading time are done.
class Subtitles {
public:
    /// A voiced line with `text` starts saying at `nowMs` (empty: none, the last one goes).
    void say(std::string text, std::uint64_t nowMs);
    /// Each frame: kept while the voice is still being said (`voiceBusy`).
    void update(std::uint64_t nowMs, bool voiceBusy);
    /// What's shown at `nowMs` (empty: none).
    const std::string& text(std::uint64_t nowMs) const;
    /// The shown text's hash (App::bubblesShown's): 0 with none.
    std::size_t hash() const { return hash_; }
    void clear() { say({}, 0); }

private:
    std::string text_;
    std::size_t hash_ = 0;
    std::uint64_t until_ = 0;
};

} // namespace noxsdl

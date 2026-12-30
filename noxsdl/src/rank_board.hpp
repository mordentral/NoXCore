// The scoreboard (guirank.c, guiDrawRank and its draw): ToggleRank (F9)
// steps through its modes: off, the quest list (quest games only), the full board
// (TeamPlayerRank: the teams, then every player), the teams alone (Teams), the top three (Top3),
// and the WOL ranks (WolRank, online games only: the players with their WOL account names, "--"
// for a score under 1), then off again. The quest list (Noxworld.c:Quest) shows the players and
// their lives (MSG_GAUNTLET 4), health and classes, and in the marker column the keys they hold
// (MSG_GAUNTLET 0x16 / 0x17: a white key's shape for a SilverKey, a yellow one for a GoldKey).
// A game's end opens the full board (the quest list in quests) until the next map. The original shows the
// quest list and the full board modal; here they don't take the mouse.
//
// Drawn over the game at the top left with no background, in the default font: the title (green),
// "your rank N / M" (yellow; your team's in the teams mode), the lesson limit (white) and the time
// left (red), then two panels side by side of five columns: player (cut to 80 wide), a marker for
// whoever carries a flag, the ball or the crown, class, score and ping. Sixteen players to a
// panel. Rows take the palette colour of the player's team (two darker once eliminated), light
// grey without a team, green for observers (listed last); a yellow dot marks our row.
// Players are listed by lessons, most first, or in elimination games (flag 0x400) by deaths,
// fewest first; teams by score the same way.
//
// (noxcpp) After all of these comes one page more, Match Stats, when the server sends its numbers
// (match_stats_page.hpp draws it, not this). It opens by itself at the end of a match of players
// against each other, the full board and the rest after it; at any other end it comes right after the
// page the end opened.
#pragma once

#include "rank_pages.hpp"
#include "text.hpp"

#include "noxcore/client/world.hpp"
#include "noxcore/strings/string_table.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace noxsdl {

class RankBoard {
public:
    RankBoard(Font* font, const nox::strings::StringTable* strings) : font_(font), strings_(strings) {}

    /// ToggleRank: the next mode (rank_pages.hpp's next).
    void cycle(bool quest, bool online, bool stats = false, bool original = true) { pages_.next(quest, online, stats, original); }
    int mode() const { return pages_.page(); }
    bool shown() const { return mode() != 0; }
    /// (noxcpp) On the Match Stats page.
    bool matchStats() const { return mode() == RankPages::kMatchStats; }
    /// The quest list and the full board, which the original shows modal.
    bool modal() const { return mode() == 1 || mode() == 2; }
    /// A quest's start, and its exit's countdown (Gui_Rank_Open): on its first page, whatever it showed.
    void open(bool quest, bool online) { pages_.open(quest, online); }
    /// A game's end (Gui_Rank_ShowOnGameOver): the board opens, keeping the mode it
    /// was in; already on the full board it stays. (noxcpp: `stats`: on Match Stats.)
    void gameOver(bool quest, bool online, bool stats = false) { pages_.matchOver(quest, online, stats); }
    /// Each frame (the board's draw, at its start): once the game is no longer over, the mode it had before.
    void update(bool over, bool quest, bool online) { pages_.update(over, quest, online); }

    /// Draws it on a w x h view (the HUD's scale) for the local player `us`, the timer as it stands at `frame`.
    void draw(SDL_Renderer* renderer, const nox::client::World& world, std::uint16_t us, std::uint32_t frame, int w, int h);

private:
    struct Line {
        std::string text;
        std::uint8_t color = 4;
    };
    using Column = std::vector<Line>;
    using Panel = std::array<Column, 5>;

    std::string text(std::string_view id) const;

    Font* font_;
    const nox::strings::StringTable* strings_;
    RankPages pages_;
};

} // namespace noxsdl

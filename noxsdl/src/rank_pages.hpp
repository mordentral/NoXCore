// Which page of the scoreboard is up (rank_board.hpp): the original's in its order, and NoX Core's own
// Match Stats. No SDL here (the tests use it).
#pragma once

#include <utility>

namespace noxsdl {

class RankPages {
public:
    /// The pages: 0 off, 1 the quest list, 2 the full board, 3 the teams, 4 the top three, 5 the WOL ranks,
    /// and (noxcpp) Match Stats.
    static constexpr int kMatchStats = 6;

    int page() const noexcept { return page_; }

    /// ToggleRank: the next page. `quest`: a quest game (page 1); `online`: a WOL game (page 5).
    /// (noxcpp: `stats`: the server sends the Match Stats page's numbers: it comes last before off, or,
    /// once a match is over, right after the page its end opened, the others then after it. Opened by the
    /// end itself, the full board follows it and the round is as ever. `original`
    /// false: out of a network game, where the game has none of its own pages: that one alone.)
    void next(bool quest, bool online, bool stats = false, bool original = true)
    {
        if (!original) {
            page_ = page_ == 0 && stats ? kMatchStats : 0;
            return;
        }
        const int last = online ? 5 : 4;
        if (std::exchange(opened_, false) && page_ == kMatchStats) {
            page_ = quest ? 1 : 2; // (the board, which the end opens without it)
            return;
        }
        if (page_ == kMatchStats && !stats) {
            page_ = 0; // (its numbers are gone: it wasn't on the screen)
        }
        if (std::exchange(statsNext_, false) && stats) {
            after_ = page_;
            page_ = kMatchStats;
            return;
        }
        if (page_ == kMatchStats) {
            page_ = std::exchange(after_, 0);
            if (page_ == 0) {
                return;
            }
            statsSeen_ = true;
        }
        if (page_ >= last) { // (past it: the WOL ranks, left up from a WOL game)
            const bool seen = std::exchange(statsSeen_, false);
            page_ = stats && !seen ? kMatchStats : 0;
            return;
        }
        // 1 is skipped out of quests.
        page_ = page_ == 0 && !quest ? 2 : page_ + 1;
    }

    /// A quest's start, and its exit's countdown: on its first page, whatever it showed.
    void open(bool quest, bool online)
    {
        place();
        page_ = 0;
        next(quest, online);
    }

    /// A match's end: the board opens, keeping the page it was on; already on the full board it stays.
    /// (noxcpp: which page a match's end opens is decided here and nowhere else. `stats`: Match Stats,
    /// after a match of players against each other whose server sends the numbers.)
    void matchOver(bool quest, bool online, bool stats = false)
    {
        if (stats) {
            // (A match can end with two winners told, a team's by its flags and by its score: the
            // page before the first is the one to go back to.)
            if (saved_ == kNothing) {
                saved_ = page_;
            }
            place();
            page_ = kMatchStats;
            opened_ = true;
            return;
        }
        if (page_ != 2) {
            saved_ = page_;
            page_ = 0;
            place();
            next(quest, online);
        }
        place();
        statsNext_ = true;
    }

    /// Each frame: once the match is no longer over, back to the page it had.
    void update(bool over, bool quest, bool online)
    {
        if (over) {
            return;
        }
        if (page_ == kMatchStats && after_ != 0) {
            page_ = after_; // (come to from the page the match's end left up)
        }
        place();
        if (saved_ != kNothing) {
            const int saved = std::exchange(saved_, kNothing);
            if (saved == 0 || saved == kMatchStats) {
                page_ = saved;
            } else {
                page_ = saved - 1; // (stepping on to it from the one before)
                next(quest, online);
            }
        }
    }

private:
    static constexpr int kNothing = -1;

    /// Match Stats' place is last again.
    void place()
    {
        after_ = 0;
        statsNext_ = false;
        statsSeen_ = false;
        opened_ = false;
    }

    int page_ = 0;
    int saved_ = kNothing;   ///< the page before the match's end
    int after_ = 0;          ///< Match Stats was opened from this page: the ones after it come next
    bool statsNext_ = false; ///< the match's end opened this page: Match Stats is next
    bool statsSeen_ = false; ///< it came early this round: not again before off
    bool opened_ = false;    ///< the match's end opened Match Stats
};

} // namespace noxsdl

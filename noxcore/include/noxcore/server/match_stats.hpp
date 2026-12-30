// What each player did in this match, for NoX Core clients' Match Stats page (net/match_stats.hpp).
// Counted where the thing happens and read by nothing of the game's own: no rule, score or message
// of the original depends on it.
//
//   - Kills, deaths, assists: a player's death, with the killer and assist the kill feed names. A
//     kill of oneself or a team mate isn't one; nor is an assist by one of the victim's own team.
//   - Damage: health really lost (what armour, a shield or a block kept off isn't, nor what was
//     more than it had left). Taken: every loss of a player's. Done: an enemy's (player or
//     creature), to the player behind the blow: its creatures', missiles', traps' and fires' too, and
//     the poison it gave.
//   - Healed: health a spell, potion, food or a vampiric blow really gave back, to who did it, when
//     not an enemy's. Not what comes back by itself or by a worn thing, nor a map's or a mod's script.
//   - Monsters: a creature's death, by the quest's own rule for a kill (a zombie's fall is none).
//   - Flags captured and brought home, goals, and the time with a flag, the ball or a crown.
//
// Kept by player index, cleared as the lessons are: with each map (but the campaign's), when a match
// is left with nobody to play, and as a player leaves. Nothing is counted once the match is over.
#pragma once

#include "noxcore/net/match_stats.hpp"

#include <array>
#include <cstdint>
#include <unordered_map>

namespace nox::server {

class World;
struct Fight;
struct ServerObject;

class MatchStats {
public:
    using Field = net::matchstats::Field;
    using Row = net::matchstats::Row;
    static constexpr std::size_t kPlayers = 32;

    void add(int player, Field field, std::uint32_t by)
    {
        if (0 <= player && player < static_cast<int>(kPlayers)) {
            rows_[static_cast<std::size_t>(player)][field] += by;
        }
    }
    /// A player's numbers (Held in seconds, as they're told; counted in frames).
    Row row(int player) const;
    /// The numbers as they're counted, for a while in which nothing is to count (put back after).
    Row raw(int player) const { return rows_[static_cast<std::size_t>(player) % kPlayers]; }
    void putBack(int player, const Row& row) { rows_[static_cast<std::size_t>(player) % kPlayers] = row; }

    /// Everyone's at 0 (told afresh: takeCleared).
    void clear();
    /// One gone: its numbers, and what it poisoned.
    void forget(int player);
    /// Whether they were cleared (or made) since the last ask.
    bool takeCleared()
    {
        const bool was = cleared_;
        cleared_ = false;
        return was;
    }

    /// Who poisoned `unit` (an extent), by player index; -1: no player. The poison's own bites name nobody.
    void poisoned(std::uint32_t unit, int player);
    int poisonedBy(std::uint32_t unit) const;

private:
    std::array<Row, kPlayers> rows_{};
    std::unordered_map<std::uint32_t, int> poisoners_;
    bool cleared_ = true;
};

/// The player behind a hit on `target` whose damage counts as done (player index), or -1. Asked before the
/// hit lands: a death lets go of who owned what.
int damageBy(Fight& fight, ServerObject& target, ServerObject* source, ServerObject* weapon, int type);
void countDamageDone(World& world, int player, int lost);
void countDamageTaken(World& world, const ServerObject& target, int lost);
/// `given` health back to `target` by `healer` (a player, or what it owns).
void countHealed(Fight& fight, ServerObject* healer, const ServerObject& target, int given);
void countDeath(World& world, const ServerObject& victim, const ServerObject* killer, const ServerObject* assist);
/// A creature about to die, by what last hurt it.
void countMonsterKill(Fight& fight, ServerObject& monster);
/// A flag captured, brought home, a goal.
void countFor(World& world, const ServerObject& player, MatchStats::Field field);
/// Each frame: the time with a flag, the ball or a crown.
void countHeld(World& world);

} // namespace nox::server

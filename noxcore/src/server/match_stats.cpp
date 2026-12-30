// The players' numbers in a match (match_stats.hpp).
#include "noxcore/server/match_stats.hpp"

#include "noxcore/server/combat.hpp"
#include "noxcore/server/enchant.hpp"
#include "noxcore/server/world.hpp"
#include "noxcore/things/object_class.hpp"

#include <algorithm>

namespace nox::server {

namespace {

namespace oc = things::ObjectClass;
using Field = MatchStats::Field;

int indexOf(const ServerObject* o)
{
    return o && o->player ? o->player->index : -1;
}

/// Counting: not in the lobby, nor once the match is over (its last page stays as it ended).
bool counts(const World& world)
{
    return !(world.gameFlags & (GameFlag::GameOver | GameFlag::Chat));
}

} // namespace

MatchStats::Row MatchStats::row(int player) const
{
    Row r = raw(player);
    r[Field::Held] /= 30u;
    return r;
}

void MatchStats::clear()
{
    rows_ = {};
    poisoners_.clear();
    cleared_ = true;
}

void MatchStats::forget(int player)
{
    putBack(player, {});
    std::erase_if(poisoners_, [&](const auto& e) { return e.second == player; });
}

void MatchStats::poisoned(std::uint32_t unit, int player)
{
    if (player >= 0) {
        poisoners_[unit] = player;
    } else if (!poisoners_.empty()) {
        poisoners_.erase(unit);
    }
}

int MatchStats::poisonedBy(std::uint32_t unit) const
{
    if (poisoners_.empty()) {
        return -1;
    }
    const auto it = poisoners_.find(unit);
    return it != poisoners_.end() ? it->second : -1;
}

int damageBy(Fight& fight, ServerObject& target, ServerObject* source, ServerObject* weapon, int type)
{
    World& world = fight.world;
    if (!(target.classes & (oc::Player | oc::Monster)) || !counts(world)) {
        return -1;
    }
    if (!source && !weapon) {
        return type == 5 ? world.matchStats.poisonedBy(target.extent) : -1; // (5: poison)
    }
    const ServerObject* by = fight.killCredit(weapon ? weapon : source);
    if ((!by || !by->player) && weapon && source) {
        by = fight.killCredit(source); // (a thing nobody owns, thrown or shot by someone)
    }
    return by && by->player && isEnemy(world, target, *by) ? indexOf(by) : -1;
}

void countDamageDone(World& world, int player, int lost)
{
    if (0 < lost) {
        world.matchStats.add(player, Field::DamageDone, static_cast<std::uint32_t>(lost));
    }
}

void countDamageTaken(World& world, const ServerObject& target, int lost)
{
    if (target.player && 0 < lost && counts(world)) {
        world.matchStats.add(indexOf(&target), Field::DamageTaken, static_cast<std::uint32_t>(lost));
    }
}

void countHealed(Fight& fight, ServerObject* healer, const ServerObject& target, int given)
{
    if (given <= 0 || !healer || !counts(fight.world)) {
        return;
    }
    const ServerObject* by = fight.killCredit(healer);
    if (by && by->player && (target.classes & (oc::Player | oc::Monster)) && !isEnemy(fight.world, target, *by)) {
        fight.world.matchStats.add(indexOf(by), Field::Healed, static_cast<std::uint32_t>(given));
    }
}

void countDeath(World& world, const ServerObject& victim, const ServerObject* killer, const ServerObject* assist)
{
    if (!counts(world)) {
        return;
    }
    world.matchStats.add(indexOf(&victim), Field::Deaths, 1);
    const auto other = [&](const ServerObject* o) { return o && o->player && o != &victim && (o->team == 0 || o->team != victim.team); };
    if (other(killer)) {
        world.matchStats.add(indexOf(killer), Field::Kills, 1);
    }
    if (other(assist)) {
        world.matchStats.add(indexOf(assist), Field::Assists, 1);
    }
}

void countMonsterKill(Fight& fight, ServerObject& monster)
{
    if (monster.hurtBy == 0 || !counts(fight.world)) {
        return;
    }
    const ServerObject* by = fight.killCredit(fight.world.byExtent(monster.hurtBy));
    if (by && by->player && isEnemy(fight.world, monster, *by)) {
        fight.world.matchStats.add(indexOf(by), Field::Monsters, 1);
    }
}

void countFor(World& world, const ServerObject& player, MatchStats::Field field)
{
    if (counts(world)) {
        world.matchStats.add(indexOf(&player), field, 1);
    }
}

void countHeld(World& world)
{
    if (!counts(world)) {
        return;
    }
    const auto held = [&](const ServerObject* o) { world.matchStats.add(indexOf(o), Field::Held, 1); };
    if (world.gameFlags & GameFlag::CaptureTheFlag) {
        for (const ServerTeam& t : world.teams) {
            if (t.active && world.flagStatus[t.id].state == 1) { // (1: carried)
                held(world.byExtent(world.flagStatus[t.id].carrier));
            }
        }
    } else if (world.gameFlags & GameFlag::FlagBall) {
        for (const ServerObject* ball : world.ballUnits()) {
            if (ball->owner != 0 && !ball->gone()) {
                held(world.byExtent(ball->owner));
            }
        }
    } else if (world.gameFlags & GameFlag::KingOfTheRealm) {
        for (const ServerObject* o : world.playerUnits()) {
            if (!o->gone() && enchanted(*o, Enchant::Crown)) {
                held(o);
            }
        }
    }
}

} // namespace nox::server

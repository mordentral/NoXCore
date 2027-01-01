// The co-op campaign keeping the party together (coop.hpp). The campaign's scripts shut doors and
// walls behind the player who walks on, often for good (War02A's gauntlet: its entrance and each
// arena's door), with one player in mind: another a few steps behind was locked out for the rest
// of the map. So: those a script's shut way cuts off are told, and brought to the one ahead; one
// who falls is back by the party when the way from the checkpoint is shut (respawnPlayer); and
// anyone stuck some other way (a rolled boulder, a stopped lift) asks to be brought: "?unstuck".
#include "noxcore/coop/coop.hpp"

#include "noxcore/server/objects.hpp"
#include "noxcore/server/player.hpp"
#include "noxcore/server/solo.hpp"
#include "noxcore/server/teleport.hpp"
#include "noxcore/server/walk_map.hpp"
#include "noxcore/server/world.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace nox::coop {

namespace {

/// A script's timer runs on after the trigger that started it: a way it shuts within this many
/// ticks is that player's still.
constexpr std::uint64_t kScriptStill = 60 * 30;
/// Shut ways waited on at once at most (each keeps a map of where its player could walk).
constexpr std::size_t kSplitsMost = 4;
/// Someone this near is beside a stuck player, and its creatures this near come along with it.
constexpr float kBeside = 150.0f;
constexpr float kCreaturesBy = 400.0f;

bool playing(const server::ServerObject* u)
{
    return u && !u->gone() && u->player && !u->player->observing && !(u->flags & server::ObjFlag::Dead);
}

bool frozen(const server::ServerObject& u)
{
    return (u.flags & server::ObjFlag::NoUpdate) && u.player && u.player->freezeLock != 0;
}

/// Where can be walked from (x, y) as the map's ways are now: a door no key opens a wall.
/// `switchedOff`: a lift or a teleporter switched off leads on as well (its switch may be anywhere).
server::WalkMap walkFrom(const server::World& w, float x, float y, bool switchedOff)
{
    server::WalkMap m(w, server::WalkMap::Doors::LockedStand);
    m.addTransits(w, switchedOff);
    m.floodOn(server::WalkMap::triangleAt(x, y), 1);
    return m;
}

} // namespace

void CoopDirector::wayShuts(const script::Vm& vm)
{
    server::World& w = world();
    std::vector<server::ServerObject*> living = livingUnits();
    std::erase_if(living, [](const server::ServerObject* u) { return !playing(u); });
    if (living.size() < 2) {
        return;
    }
    // Who went ahead: the player whose trigger shuts it, or whose trigger started the timer that
    // does; with neither, the host (the scenes are the host's).
    const auto among = [&](server::ServerObject* u) { return u && std::ranges::find(living, u) != living.end() ? u : nullptr; };
    server::ServerObject* ahead = vm.caller() ? among(w.byExtent(vm.caller())) : nullptr;
    if (!ahead && scriptBy_ && w.ticks - scriptByAt_ <= kScriptStill) {
        ahead = among(w.byExtent(scriptBy_));
    }
    if (!ahead) {
        ahead = among(server::hostPlayer(w));
    }
    if (!ahead) {
        return;
    }
    // (The doors and walls of one script, and of one that shuts a row of walls bit by bit
    // (War06B's), are one shut way: looked at once the last is shut.)
    for (Split& s : splits_) {
        if (s.ahead == ahead->extent && s.bringAt == 0 && w.ticks - s.shutAt <= kShutLook) {
            s.shutAt = w.ticks;
            return;
        }
    }
    if (splits_.size() >= kSplitsMost) {
        splits_.erase(splits_.begin());
    }
    Split s;
    s.ahead = ahead->extent;
    s.x = ahead->x;
    s.y = ahead->y;
    s.shutAt = w.ticks;
    s.before = std::make_shared<server::WalkMap>(walkFrom(w, ahead->x, ahead->y, true));
    splits_.push_back(std::move(s));
}

bool CoopDirector::heldStill()
{
    return bars_ || !reading_.empty() || (world().gameFlags & server::GameFlag::Paused) != 0;
}

void CoopDirector::togetherTick()
{
    if (!host_ || (splits_.empty() && asked_.empty())) {
        return;
    }
    server::World& w = world();
    if (party_.size() < 2 || wipe_) {
        splits_.clear();
        asked_.clear();
        return;
    }
    const std::uint64_t now = w.ticks;
    for (auto it = splits_.begin(); it != splits_.end();) {
        Split& s = *it;
        server::ServerObject* ahead = w.byExtent(s.ahead);
        if (playing(ahead)) {
            s.x = ahead->x;
            s.y = ahead->y;
        } else if (!ahead || ahead->gone()) {
            it = splits_.erase(it); // (left the game: nobody to be brought to)
            continue;
        }
        if (now - s.shutAt < kShutLook || (s.bringAt != 0 && now < s.bringAt) || heldStill() || (ahead && frozen(*ahead))) {
            ++it;
            continue;
        }
        // Cut off: where the one ahead could walk before it was shut, and can't now.
        const server::WalkMap after = walkFrom(w, s.x, s.y, true);
        std::vector<server::ServerObject*> cut;
        for (server::ServerObject* u : livingUnits()) {
            if (u != ahead && playing(u) && s.before->labelAt(u->x, u->y) != 0 && after.labelAt(u->x, u->y) == 0) {
                cut.push_back(u);
            }
        }
        const std::string name = ahead ? nameOf(*ahead) : std::string("the party");
        if (s.bringAt == 0) {
            if (cut.empty()) {
                it = splits_.erase(it);
                continue;
            }
            for (const server::ServerObject* u : cut) {
                s.cut.insert(server::ObjectRef{u->extent});
                if (const Member* m = memberOfUnit(*u)) {
                    notice(*m, coopmsg::Notice::Info, "The way has closed behind " + name + ": you'll be brought along in 5 seconds.");
                }
            }
            s.bringAt = now + kBroughtAfter;
            ++it;
            continue;
        }
        if (std::ranges::any_of(cut, [](const server::ServerObject* u) { return frozen(*u); })) {
            ++it;
            continue; // (a scene has hold of it: once it's let go)
        }
        for (server::ServerObject* u : cut) {
            if (!s.cut.contains(u->extent)) {
                continue;
            }
            bringTo(*u, s.x, s.y);
            if (const Member* m = memberOfUnit(*u)) {
                notice(*m, coopmsg::Notice::Info, "You've caught up with " + name + ".");
            }
        }
        it = splits_.erase(it);
    }
    for (auto it = asked_.begin(); it != asked_.end();) {
        server::ServerObject* u = host_->unitOf(it->first);
        const Member* m = u ? memberOfUnit(*u) : nullptr;
        if (!playing(u) || !m) {
            it = asked_.erase(it);
            continue;
        }
        if (std::hypot(u->x - it->second.x, u->y - it->second.y) > kUnstuckMoved) {
            notice(*m, coopmsg::Notice::Info, "You moved: stand still for 5 seconds to be brought to the party.");
            it = asked_.erase(it);
            continue;
        }
        if (now - it->second.at < kUnstuckStill || heldStill() || frozen(*u)) {
            ++it;
            continue;
        }
        if (const server::ServerObject* to = unstuckTo(*u)) {
            const std::string name = nameOf(*to);
            bringTo(*u, to->x, to->y);
            unstuckAt_[it->first] = now;
            notice(*m, coopmsg::Notice::Info, "You're with " + name + ".");
        } else {
            notice(*m, coopmsg::Notice::Info, "There's nobody to bring you to just now.");
        }
        it = asked_.erase(it);
    }
}

void CoopDirector::askUnstuck(std::uint8_t peer)
{
    if (!host_) {
        return;
    }
    const auto it = std::ranges::find_if(party_, [&](const Member& x) { return x.peer == peer; });
    const server::ServerObject* u = host_->unitOf(peer);
    if (it == party_.end() || !u || asked_.contains(peer)) {
        return; // (asked already: its 5 s go on)
    }
    if (u->flags & server::ObjFlag::Dead) {
        return; // (told as it fell: back by the party by itself)
    }
    const auto say = [&](std::string_view text) { notice(*it, coopmsg::Notice::Info, text); };
    const auto living = livingUnits();
    if (!playing(u) || std::ranges::none_of(living, [&](const server::ServerObject* o) { return o != u && playing(o); })) {
        say("There's nobody to bring you to just now.");
        return;
    }
    if (heldStill() || frozen(*u)) {
        say("Not during a scene: try again once it's over.");
        return;
    }
    const std::uint64_t now = world().ticks;
    if (const auto last = unstuckAt_.find(peer); last != unstuckAt_.end() && now - last->second < kUnstuckAgain) {
        say("You can do that again in " + std::to_string((kUnstuckAgain - (now - last->second) + 29) / 30) + " seconds.");
        return;
    }
    asked_[peer] = {u->x, u->y, now};
    say("Stand still for 5 seconds to be brought to the party.");
}

server::ServerObject* CoopDirector::unstuckTo(const server::ServerObject& unit)
{
    const server::WalkMap from = walkFrom(world(), unit.x, unit.y, false);
    server::ServerObject* best = nullptr;
    std::pair<int, float> bestRank{};
    for (server::ServerObject* u : livingUnits()) {
        if (u == &unit || !playing(u)) {
            continue;
        }
        const float d = std::hypot(u->x - unit.x, u->y - unit.y);
        const std::pair<int, float> rank{from.labelAt(u->x, u->y) == 0 ? 0 : d > kBeside ? 1 : 2, d};
        if (!best || rank < bestRank) {
            best = u;
            bestRank = rank;
        }
    }
    return best;
}

bool CoopDirector::walkToParty(float x, float y, const server::ServerObject& unit)
{
    const server::WalkMap from = walkFrom(world(), x, y, false);
    bool any = false;
    for (const server::ServerObject* u : livingUnits()) {
        if (u != &unit && playing(u)) {
            any = true;
            if (from.labelAt(u->x, u->y) != 0) {
                return true;
            }
        }
    }
    return !any; // (nobody to be walked to: nothing's cut off)
}

void CoopDirector::bringTo(server::ServerObject& unit, float x, float y)
{
    server::World& w = world();
    const std::uint32_t frame = host_->server().clock().frame();
    // Its creatures (the summon panel's: partyCreatures_) that were by it, or that couldn't walk
    // after it, come along.
    std::vector<server::ServerObject*> creatures;
    for (const PartyCreature& c : partyCreatures_) {
        server::ServerObject* o = c.owner == unit.extent ? w.byExtent(c.extent) : nullptr;
        if (o && !o->gone() && !(o->flags & server::ObjFlag::Dead)) {
            creatures.push_back(o);
        }
    }
    if (!creatures.empty()) {
        const server::WalkMap there = walkFrom(w, x, y, false);
        std::erase_if(creatures, [&](const server::ServerObject* o) {
            return std::hypot(o->x - unit.x, o->y - unit.y) > kCreaturesBy && there.labelAt(o->x, o->y) != 0;
        });
    }
    creatures.insert(creatures.begin(), &unit);
    for (server::ServerObject* o : creatures) {
        const auto [px, py] = server::clearPointNear(w, rng_, x, y, 50.0f);
        server::setPosition(w, *o, px, py, frame);
    }
}

} // namespace nox::coop

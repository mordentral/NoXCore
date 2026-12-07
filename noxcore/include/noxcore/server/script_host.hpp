// The map script's builtins on the server's world (script::Host), and its timers.
//
// Every builtin pops exactly its arguments and pushes its result as the game's does (the table
// in script_host.cpp, counted from each builtin in GAME.EXE). All 211 of the game's are
// implemented; a fallback (pop, push 0, counted in unimplemented()) is kept for safety.
// What the scripts do that a client would see (prints, chat, sounds, effects, music) comes out as
// events for the network side to send.
#pragma once

#include "noxcore/map/sections.hpp"
#include "noxcore/script/script_file.hpp"
#include "noxcore/script/vm.hpp"
#include "noxcore/server/world.hpp"

#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace nox::server {

struct ScriptEvent {
    enum class Kind : std::uint8_t {
        Print,        ///< text (a string-table id) to the caller, a player
        PrintToAll,   ///< text to everyone
        Chat,         ///< object says text (a bubble)
        DestroyChat,  ///< object's bubble goes; object 0: every bubble
        Audio,        ///< sound text at (x, y)
        ObjectSound,  ///< sound number value from object
        WallSound,    ///< text is "open" or "close", at (x, y), for wall material value
        Effect,       ///< effect text from (x, y) to (x2, y2)
        Music,        ///< music value, volume value2
    };
    Kind kind = Kind::Print;
    std::uint32_t frame = 0;
    std::string text;
    ObjectKey object = 0; ///< (this frame's: the host takes the events each frame, a key, not a stored link)
    float x = 0;
    float y = 0;
    float x2 = 0;
    float y2 = 0;
    std::int32_t value = 0;
    std::int32_t value2 = 0;
};

/// A script timer (the exe's "activator"): calls `function` at `frame`, with `arg` pushed if
/// the function takes one.
struct ScriptTimer {
    std::uint32_t frame = 0;
    std::uint32_t function = 0;
    std::uint32_t arg = 0;
    std::uint32_t id = 0;
    ObjectRef trigger; ///< (none, when a builtin sets one; the map's: Links<ScriptTimer>)
    ObjectRef caller;
    /// A saved map's timer, read back: its objects' script ids till resolveTimerObjects.
    std::int32_t triggerId = 0;
    std::int32_t callerId = 0;
    /// (noxcpp) Its place in the host's list, growing as each is added: the host's indexes' key.
    std::uint64_t seq = 0;
};

/// Builtin `id`'s argument count and whether it pushes a result, as the host's table has them
/// (the compiler's builtin signatures are checked against it); for an id in NoX Core's range, what
/// the id says (opcodes.hpp); none for any other.
struct BuiltinArity {
    int args = 0;
    bool returns = false;
};
BuiltinArity builtinArity(std::uint32_t id);

/// Where the map scripts' stopped calls are logged (ScriptHost::stopLog's lines): a program's
/// log (a dedicated server's stderr, noxsdl's SDL_Log). None set: they're only kept in each host. Set it
/// once at start-up, before any server runs.
void setScriptLog(std::function<void(const std::string&)> sink);
/// A line to that log (a map refused for its script: GameHost).
void scriptLog(const std::string& line);

class ScriptHost : public script::Host {
    /// (host_links.hpp: its timers' links, the map's.)
    template <class>
    friend struct Links;

public:
    /// A script that relies on the original game's memory tricks (script::memoryTrickBuiltin) isn't
    /// started: the host runs none in its place, and says so in notices() with the builtin's id.
    ScriptHost(World& world, const things::ThingDb& things, const script::ScriptFile& file, std::uint32_t seed = 1);
    ScriptHost(const ScriptHost&) = delete; // (its timers' indexes hold places in its own list)
    ScriptHost& operator=(const ScriptHost&) = delete;

    script::Vm& vm() noexcept { return vm_; }
    /// The builtin that kept the map's script from starting (its memory tricks), if one did.
    std::optional<std::uint32_t> refusedBuiltin() const noexcept { return refused_; }

    /// scriptRunFirst (map load): globals 0-3 are -2, -1, 1, 0 (the language's
    /// trigger, self, true and false), then GLOBAL (function 1) runs its initialisers.
    void runGlobalInit();
    /// Only the language's four (scriptRunFirst under switch-to-solo: GLOBAL not run).
    void setLanguageGlobals();
    /// Every function whose name begins with `prefix` (MapInitialize, MapEntry:,
    /// PlayerDeath: Plr_UpdateState), in file order.
    void runEntryPoints(std::string_view prefix);
    /// The timers due by `frame`, oldest first, those they start included.
    void runTimers(std::uint32_t frame);
    /// Drops the timers that would run with a deleted object, and its handlers put off.
    void forgetObject(std::uint32_t extent);

    /// The frame builtins see (timers are set from it).
    void setFrame(std::uint32_t frame) noexcept { frame_ = frame; }
    std::uint32_t frame() const noexcept { return frame_; }

    /// A builtin call: a NoX Core mode's answer when it has one (World::modeHooks: ModeHooks::builtin),
    /// else the game's own (gameBuiltin). An id in NoX Core's range is noxBuiltin's (never the
    /// mode's builtin hook: LuauCall asks ModeHooks::mapCall).
    int builtin(std::uint32_t id, script::Vm& vm) override;
    /// A call of a builtin no one has (outside the game's table and NoX Core's range): logged in
    /// notices() once per function and id on this map; nothing done, nothing popped.
    void unknownBuiltin(std::uint32_t id, std::size_t function) override;

    // ---- NoX Core's own builtins, and a mod's calls of the map's functions (maps made for a NoX
    // Core mod: ids kNoxBuiltinFirst to kNoxBuiltinEnd, script/opcodes.hpp)

    /// LuauCalls nested at most this deep (a mod handler that calls a map function, callFunction,
    /// that calls LuauCall again...): the one past it isn't made (0 given, logged).
    static constexpr int kMaxMapCallDepth = 8;
    /// The LuauCall handlers running now (0: none).
    int mapCallDepth() const noexcept { return mapCallDepth_; }
    /// What callFunction did.
    struct FunctionCall {
        bool ran = false;                    ///< it ran to its end
        std::optional<std::uint32_t> result; ///< what it returned (none: it returns nothing, or didn't end)
        std::string error;                   ///< why it was refused (empty: it ran, or the VM's budget stopped it)
    };
    /// A mod's call of the map's function `name` (nox.callMapFunction) with `args`, value i into
    /// parameter i (at most the function's parameters, the rest 0; a script's own call of a
    /// function of two or more binds them the other way round, the first parameter getting the
    /// last argument, as its words are pushed in source order). Refused (`error`) for a name the
    /// script hasn't (or GLOBAL) and too many arguments. Made while the script runs (from a
    /// LuauCall's handler, say) it's a nested call on the running call's budgets with its caller
    /// and trigger; made with none running, it's a call of its own with none (as a timer's), the
    /// stack emptied and its strings dropped after it as a handler's are (callBlock).
    FunctionCall callFunction(std::string_view name, std::span<const std::uint32_t> args);
    /// A mod's call of the map's function `function` (its index: a function value as the script
    /// holds one) as the engine calls an object's script handler: `trigger` its self, `caller`
    /// its other (extents; 0 none), its parameters 0 (a handler takes none). Refused (`error`)
    /// for an index the script hasn't (or 0, 1: the object variables and GLOBAL). Made while the
    /// script runs (from a LuauCall's handler, or a hook a builtin set off) it's a nested call on
    /// the running call's budgets, the running call's caller and trigger put back after it; made
    /// with none running, a call of its own, the stack emptied and its strings dropped after it
    /// as a handler's are (callBlock).
    FunctionCall callHandler(std::uint32_t function, std::uint32_t caller, std::uint32_t trigger);
    /// The thing a script value names (-1 the caller, -2 the trigger, else a script id), as the
    /// builtins find it; null: none.
    ServerObject* scriptObject(std::int32_t value) { return object(value); }
    /// The lines logged about NoX Core's builtins (no mod, no handler, nested too deep, one this
    /// server doesn't have) and calls of builtins no one has, each also to setScriptLog's sink:
    /// once per map for each name (or function and id) and reason, at most kMaxNotices.
    const std::vector<std::string>& notices() const noexcept { return notices_; }
    static constexpr std::size_t kMaxNotices = 64;
    /// The game's own builtin `id` (what builtin() runs with no mode's answer).
    int gameBuiltin(std::uint32_t id, script::Vm& vm);
    /// The cinematic builtins (script_builtins_screen.cpp: UnBlind, Blind, WideScreen,
    /// StartupScreen, DeathScreen, MusicPush/PopEvent, EndGame, ImmediateBlind, ChatTimer).
    int screenBuiltin(std::uint32_t id, script::Vm& vm);
    /// The trigger's (self's) object-variable words, by word offset (function 0's layout): 0
    /// until written. GAME.EXE never allocates them, so it faults where these are used
    /// (OB-210); NoX Core keeps them per object, for its own scripts. Never saved (nor are
    /// they in the exe's ScriptData). A store past objectVarWords() is lost (a script's own
    /// arithmetic could name any word up to 2^31, gigabytes per object); one at it is kept, as the
    /// game's element store one past an array's end writes the next word (OB-211).
    std::uint32_t objectVar(std::int32_t word) override;
    void setObjectVar(std::int32_t word, std::uint32_t value) override;
    /// The object-variable words the script declares (function 0's, at most
    /// script::kMaxLocalWords: ScriptFile::parse refuses more).
    std::size_t objectVarWords() const;
    /// Every object's object-variable words, by extent (only objects that had one written).
    const std::map<std::uint32_t, std::vector<std::uint32_t>>& objectVars() const noexcept { return objectVars_; }

    /// The events since the last call (the newest kMaxEvents at most: a caller that never takes
    /// them, a GameHost's, doesn't keep them all).
    std::vector<ScriptEvent> takeEvents() { return std::exchange(events_, {}); }
    static constexpr std::size_t kMaxEvents = 4096;
    const std::list<ScriptTimer>& timers() const noexcept { return timers_; }
    /// Calls to builtins not implemented yet, by id. (Every one of the game's 211 is now: this stays
    /// empty but for an id past the table.)
    const std::map<std::uint32_t, std::uint32_t>& unimplemented() const noexcept { return unimplemented_; }

    /// Calls `function` with these objects (extents; 0 none) as caller and trigger
    /// (script_callByIndex, as the timers, the dialogs, the entry points and the console's call
    /// do: the strings it makes stay). (noxcpp: a call made with no script running leaves the
    /// stack empty, what the function returns dropped. The exe leaves that word, and every
    /// handler after it waited for good: OB-204, fixed.)
    bool call(std::uint32_t function, std::uint32_t caller = 0, std::uint32_t trigger = 0);
    /// A handler's call (scriptCallByEventBlock): none for one that has run once already or
    /// names no function (the exe's NULL; a once-only one is marked run before it's called).
    /// With a script mid-way (the stack not empty: a builtin set this off) it's put off, at most
    /// 32 waiting, and gives 0. Else it's called, what it returns kept (0 for nothing), the
    /// stack emptied and every string made at run time dropped; then it's off the waiting list
    /// and the first one still waiting is called the same way (noxcpp: one refused there dropped
    /// from the list, the next tried; the exe's stays first and holds up the rest: OB-202, fixed).
    /// What the last call of that chain kept is the result (the exe's one shared word).
    std::optional<std::uint32_t> callBlock(ServerObject::ScriptBlock& block, std::uint32_t caller, std::uint32_t trigger);
    /// The handlers put off, oldest first (handler, caller, trigger).
    struct QueuedBlock {
        ServerObject::ScriptBlock* block = nullptr;
        ObjectRef caller;
        ObjectRef trigger;
    };
    static constexpr std::size_t kMaxQueuedBlocks = 32;
    const std::vector<QueuedBlock>& queuedBlocks() const noexcept { return queued_; }
    /// Whether its function is in the script (the block's index isn't -1).
    bool resolves(const ServerObject::ScriptBlock& block) const
    {
        return !block.function.empty() && vm_.file().find(block.function).has_value();
    }
    /// The function of that name, if the script has it.
    std::optional<std::uint32_t> function(std::string_view name) const
    {
        const auto f = vm_.file().find(name);
        return f ? std::optional<std::uint32_t>(static_cast<std::uint32_t>(*f)) : std::nullopt;
    }
    /// Calls the VM's budget stopped (a script that would have hung the game).
    std::uint32_t stopped() const noexcept { return stopped_; }
    /// A server frame begins: the VM's frame budget afresh (script::Vm::kMaxFrameSteps).
    void newFrame() noexcept { vm_.newFrame(); }
    /// The lines logged for stopped calls (each also to setScriptLog's sink): one per function
    /// and reason on this map, not one per frame. A call stopped at its start because the frame's
    /// budget was already spent is counted in stopped() but not logged (the call that spent it is).
    const std::vector<std::string>& stopLog() const noexcept { return stopLog_; }
    /// The save's ScriptData (server_mapRWScriptData's write side, version 1): with a
    /// compiled script loaded and not game flag 0x400000 (the host's flag 1 is ours
    /// always), GLOBAL's locals and the timers (script_activatorsSave: version 1, the
    /// frame, the count, each frame / function / arg / trigger's and caller's script ids).
    map::ScriptData saveData(std::uint32_t frame);
    /// A saved map's ScriptData read back (server_mapRWScriptData's read side, script_activatorsLoad):
    /// GLOBAL's locals, then the timers at the list's tail, each at `frame` less the save's frame
    /// plus its own, its objects' script ids kept for resolveTimerObjects. False where the exe's
    /// read fails (a version past 1; the timers' version not 1); a short section fails here too
    /// (the exe's reads go on into the next section's bytes). (Wiring, switch-to-solo: read
    /// during the map's sections; then scriptRunFirst sets GLOBAL's first four
    /// (-2, -1, 1, 0) but doesn't run GLOBAL resolves the timers' objects.)
    bool loadData(const map::ScriptData& data, std::uint32_t frame);
    /// script_activatorResolveObjs: the loaded timers' script ids as objects (none
    /// where no object has the id).
    void resolveTimerObjects();
    /// The last timer id given out: the timers' numbering, the game's (never reset by a map change).
    std::uint32_t nextTimerId() const noexcept { return nextTimerId_; }
    void setNextTimerId(std::uint32_t id) noexcept { nextTimerId_ = id; }

    // ---- S5: the creature and object builtins (script_builtins_creatures.cpp) ----
    /// modifier.bin, for the items those builtins give and take (null: anyone may use anything).
    void setModifiers(const things::ModifierDb* modifiers) noexcept { modifiers_ = modifiers; }

private:
    /// The map editor's hot reload (script_reload.hpp, NoX Core's only: never in a game) remaps
    /// the timers between frames.
    friend class ScriptReloadAccess;

    /// One of the creature / object builtins run (its result as builtin()'s), or -1 when `id`
    /// isn't one of them.
    int creatureBuiltin(std::uint32_t id, script::Vm& vm);
    // creatureBuiltin's groups (script_builtins_creatures.cpp): facing, the AI's levels and
    // orders, health and enchantments, the tests, items and gold, spells, the body's state.
    int creatureFacing(std::uint32_t id, script::Vm& vm);
    int creatureLevels(std::uint32_t id, script::Vm& vm);
    int creatureOrders(std::uint32_t id, script::Vm& vm);
    int creatureHealth(std::uint32_t id, script::Vm& vm);
    int creatureTests(std::uint32_t id, script::Vm& vm);
    int creatureItems(std::uint32_t id, script::Vm& vm);
    int creatureSpells(std::uint32_t id, script::Vm& vm);
    int creatureState(std::uint32_t id, script::Vm& vm);
    const things::ModifierDb* modifiers_ = nullptr;
    std::minstd_rand creatureRng_{1};     ///< what their fights, spells and drops draw
    std::uint32_t pickupFrame_ = 0;       ///< Pickup's co-op counts' frame
    int pickupsThisFrame_ = 0;            ///< (g_coopPickupsThisFrame)
    bool carryingTooMuchShown_ = false;   ///< (g_coopCarryingTooMuchShown)
    // ---- (end of S5's) ----

    ServerObject* object(std::int32_t scriptValue);
    void addEvent(ScriptEvent e);
    std::uint32_t startTimer(std::uint32_t frames, std::uint32_t function, std::uint32_t arg);
    void wallOp(int op, std::uint32_t handle);
    void setOn(ServerObject& o, bool on);
    /// Effect(name, x1, y1, x2, y2): "MSG_FX_" + name's message, the prefab's offset
    /// (ox, oy) added.
    void effect(std::string_view name, float x1, float y1, float x2, float y2, int ox, int oy);
    std::string lookupName(std::string_view name) const;

    // gameBuiltin's groups (script_host.cpp), each a group of the game's builtins.
    int gameWalls(std::uint32_t id, script::Vm& vm);
    int gameValues(std::uint32_t id, script::Vm& vm);
    int gameObjects(std::uint32_t id, script::Vm& vm);
    int gameOwners(std::uint32_t id, script::Vm& vm);
    int gameWaypoints(std::uint32_t id, script::Vm& vm);
    int gameMessages(std::uint32_t id, script::Vm& vm);
    int gameQueries(std::uint32_t id, script::Vm& vm);
    int gamePlayers(std::uint32_t id, script::Vm& vm);

    // Dialog, the journal (script_builtins_dialog.cpp): SetDialog, CancelDialog,
    // StoryPic, TellStory, StartDialog, GetAnswer, IsTalking, JournalEntry / Delete / Edit.
    int dialogBuiltin(std::uint32_t id, script::Vm& vm);

    World& world_;
    const things::ThingDb& things_;
    std::optional<std::uint32_t> refused_; ///< (before vm_: it picks the file vm_ runs)
    script::Vm vm_;
    std::uint32_t frame_ = 0;
    std::list<ScriptTimer> timers_;
    std::uint32_t nextTimerId_ = 1;
    /// (noxcpp) The timers' indexes beside the list (whose order is the run's and the save's): the
    /// waiting ones by when they're due, those due in the run under way (runTimers), each by id and
    /// by its place (ScriptTimer::seq), and how many name an object (a saved map's: forgetObject
    /// looks through the list only then). Kept by addTimer, eraseTimer and reindexTimers (a reload's
    /// changes to the list), the list's only writers.
    std::set<std::pair<std::uint32_t, std::uint64_t>> timersWaiting_; ///< (frame, seq)
    std::set<std::uint64_t> timersDue_;
    std::set<std::pair<std::uint32_t, std::uint64_t>> timersById_; ///< (id, seq)
    /// A timer's node in timers_ (a place in that list, as a pointer is: it holds nothing of its own).
    using TimerPlace = std::list<ScriptTimer>::iterator;
    std::unordered_map<std::uint64_t, TimerPlace> timersBySeq_;
    std::size_t timersLinked_ = 0;
    std::uint64_t nextTimerSeq_ = 0;
    void addTimer(ScriptTimer t);
    void eraseTimer(TimerPlace it);
    void reindexTimers();
    std::vector<ScriptEvent> events_;
    std::map<std::uint32_t, std::uint32_t> unimplemented_;
    std::uint32_t wideStrings_ = 0; ///< Unused5e's table count (from the script's load)
    std::map<std::uint32_t, std::vector<std::uint32_t>> objectVars_; ///< by extent
    std::vector<QueuedBlock> queued_; ///< the handlers put off (callBlock)
    std::uint32_t blockResult_ = 0;   ///< what the last handler call kept (callBlock)
    bool wallSounds_ = true;
    std::uint32_t stopped_ = 0;
    std::vector<std::string> stopLog_;
    std::vector<std::uint8_t> stopLogged_; ///< by function: a bit per script::Vm::Stop already logged
    /// A top-level call that the budget stopped: logged once per function and reason.
    void logStop(std::uint32_t function);
    /// A NoX Core builtin's call (its arguments popped, its result pushed as its id says).
    int noxBuiltin(std::uint32_t id, script::Vm& vm);
    /// LuauCall's work: the mod's handler asked (ModeHooks::mapCall), its result (0 when none).
    std::uint32_t luauCall(bool wantsResult, std::span<const std::uint32_t, 5> args);
    /// A line for notices() and the log, unless `key` was logged already on this map.
    void notice(const std::string& key, const std::string& what);
    int mapCallDepth_ = 0;
    std::vector<std::string> notices_;
    std::set<std::string, std::less<>> noticed_;
    /// call()'s run, the stack as the function leaves it (callBlock reads what it returns).
    bool run(std::uint32_t function, std::uint32_t caller, std::uint32_t trigger);
    /// Whether callBlock would run `block` now rather than refuse it (run once, no function).
    bool runnable(const ServerObject::ScriptBlock& block) const;
    std::mt19937 rng_;
    std::minstd_rand wallRng_{1}; ///< a broken wall's debris
};

} // namespace nox::server

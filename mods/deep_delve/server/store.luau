--!strict
-- Character records (design 4.1 and 5): made, read, brought up to date and written, through the
-- mod's store (nox.store) on the host. Single player and self-hosted games keep them on the
-- host's PC; the script never knows where.
--
-- A record is a plain table (numbers, strings, booleans, tables), its key
-- "char/<account>/<class>/<name>", each part made a safe key segment by nox.store.keyOf. The
-- account is what the client gave at its join (a label on a local host, design 5.2); none, "local".
-- Players' own .plr files are never written: the record is the character.

local acts = require("data/acts")
local classes = require("data/classes")
local progress = require("progress")
local atlas = require("atlas")
local affixes = require("affixes")

local store = {}

-- The record's layout version: a record of an older one is brought up to date as it's read.
--   1  the first (Phase 1).
--   2  world.progress: per difficulty tier and act ("<tier>-<act>"), the deepest area reached,
--      the waypoints found and whether the act is cleared; world.bosses counts each act boss's
--      kills by act ("<act>"). Version 1's world.waypoints list went into progress.
--   3  tree = { nodes = { passive node ids taken }, bossPoints (a point for each act cleared the
--      first time at a tier), respecs }; stash = { tabs = { [tab] = { [slot] = item record } } }
--      with every tab there; spells = { spells = { [spell name] = level }, abilities =
--      { [ability] = level }, creatures = { creature names } } (what the tree gives, written by
--      book.luau at every set-up and tree change, so `creatures`, added later in version 3, is
--      there from a record's next set-up; a reader takes none for missing); an item record may
--      carry its level. Version 2's tree list became tree.nodes, and each act it had cleared a
--      boss point.
--   4  options = { lootNames = "alt" | "always" }: the player's choices for its character (ground
--      loot's names shown while Alt is held, or always). Version 3's records get the defaults.
--   5  the acts: each act's progress gains `opened` (the act open to the character at that tier:
--      act 1 always, a later act once the act before it is cleared or once it has been there),
--      and world.act is the furthest act reached or opened at its tier (progress.luau). Version
--      4 had one act, so an act 1 clear left world.act at 1; its step marks every act it has
--      progress in opened, opens the act after each one it cleared, and moves world.act on.
--   6  act 2 opens with two more areas (the climb out of the catacombs) before its fields, so each
--      of its areas' indices is two more than before: its step moves act 2's progress on at every
--      tier (deepest and each waypoint found, + ACT2_OPENING), so a found waypoint is the same
--      area's and the deepest the same place; world.deepest follows.
--   7  atlas = { open, best, runs, cleared = { [biome] = { ranks } } }: the expeditions cleared
--      (atlas.luau). Version 6's records get an empty atlas, open when they cleared the last act
--      of the day (act 2) or any after it.
--   8  every magic, rare, unique or set shield it keeps (worn, carried, in the stash) has its
--      shield's own guard affix (by decision 2026-11-12): one made before guard was gets it once,
--      by this step (affixes.guardOnce: rolled at the level it was made at, a unique's or set
--      piece's fixed; the dead armour quality in its slot gone). Version 8 is its mark: a record
--      steps up once, so a shield never rolls it again. The rolls are the record's own (a stream
--      seeded by its identity), so a record read twice before it's written (a server character's
--      list, then its play) rolls the same.
--   (Act 3, appended after act 2, needed no version: no act's indices moved, and a record that
--   cleared act 2 has act 3 opened as it's read, progress.openAfterCleared.)
store.VERSION = 8

-- How many areas version 6 put in front of act 2's (data/acts.luau's act 2: Old Workings, Cave
-- Mouth).
local ACT2_OPENING = 2

-- The options' defaults, and the values each may take (the first: the default).
store.OPTIONS = {
	lootNames = { "alt", "always" },
}

-- A record's option `name`, its default when it's missing or not one it may take.
function store.option(rec: any, name: string): string
	local allowed: { string }? = (store.OPTIONS :: any)[name]
	if not allowed then
		return ""
	end
	local o = if type(rec.options) == "table" then rec.options[name] else nil
	if type(o) == "string" and table.find(allowed, o) then
		return o
	end
	return allowed[1]
end

-- A record's option `name` set to `value`; whether it may take it.
function store.setOption(rec: any, name: string, value: string): boolean
	local allowed: { string }? = (store.OPTIONS :: any)[name]
	if not allowed or not table.find(allowed, value) then
		return false
	end
	if type(rec.options) ~= "table" then
		rec.options = {}
	end
	rec.options[name] = value
	return true
end

local STASH_TABS: number = require("data/vendor").stash.tabs

-- Whether this host keeps a store at all (a host without one plays, but keeps nothing).
function store.available(): boolean
	return nox.store ~= nil
end

-- A player's character key.
function store.keyFor(player: any): string
	local s = nox.store
	assert(s, "no store")
	local account = if player.account and player.account ~= "" then s.keyOf(player.account) else "local"
	return "char/" .. account .. "/" .. (player.class or "warrior") .. "/" .. s.keyOf(player.name)
end

-- A name as builds before whole names gave it to the mod: each UTF-16 unit past ASCII a '?'. A
-- character kept then is under it (store.olderKeyFor, roster's fallback): played from there.
function store.olderName(name: string): string
	local out = {}
	for _, c in utf8.codes(name) do
		table.insert(out, if c < 0x80 then string.char(c) elseif c >= 0x10000 then "??" else "?")
	end
	return table.concat(out)
end

-- keyFor's key as those builds made it (the same unless the name has a letter past ASCII).
function store.olderKeyFor(player: any): string
	return store.keyFor({ account = player.account, class = player.class, name = store.olderName(tostring(player.name)) })
end

-- A server character's key (roster.luau): "srv/<account id>/<class>/<name>", the account the
-- server's own (accounts.luau), never what the client named.
function store.serverKey(account: string, class: string, name: string): string
	local s = nox.store
	assert(s, "no store")
	return "srv/" .. account .. "/" .. class .. "/" .. string.sub(s.keyOf(name), 1, 60)
end

-- A new level-1 character's record, its class's starting gear in it.
function store.new(player: any): any
	local class = player.class or "warrior"
	local rec = {
		version = store.VERSION,
		identity = {
			name = player.name,
			class = class,
			account = player.account or "",
			hardcore = false, -- (design 7: chosen when the character is made, never changed; later)
			tier = 1, -- the difficulty tier reached (design 7)
		},
		-- points: the levels gained (the passive tree counts its points from the level itself)
		level = { level = 1, experience = 0, points = 0 },
		tree = { nodes = {}, bossPoints = 0, respecs = 0 }, -- see VERSION (tree.luau)
		equipment = {}, -- item records worn
		inventory = {}, -- item records carried
		stash = { tabs = {} }, -- see VERSION (stash.luau)
		gold = { carried = 0, stashed = 0 },
		-- act: the furthest act reached or opened at its tier; deepest: the deepest area index
		-- reached in any act; progress and bosses: see VERSION (progress.luau reads and writes
		-- them).
		world = { act = 1, deepest = 0, progress = {}, bosses = {} },
		spells = { spells = {}, abilities = {}, creatures = {} }, -- what its passive tree gives (book.luau)
		records = { kills = 0, deaths = 0, frames = 0 }, -- frames: time played, in game frames
		options = { lootNames = "alt" }, -- see VERSION
		atlas = atlas.fresh(), -- see VERSION (atlas.luau)
	}
	for t = 1, STASH_TABS do
		rec.stash.tabs[t] = {}
	end
	for _, g in ((classes :: any)[class] or classes.warrior).start do
		local item = { type = g.type, rarity = "normal" }
		if g.worn then
			table.insert(rec.equipment, item)
		else
			table.insert(rec.inventory, item)
		end
	end
	return rec
end

-- Version 1 -> 2: the world's waypoints (a list of area indices, act 1, tier 1) and its deepest
-- area become act 1's progress at the character's tier; bosses (a list, never written by version
-- 1) become kills by act.
local function toVersion2(rec: any)
	local old = if type(rec.world) == "table" then rec.world else {}
	local deepest = if type(old.deepest) == "number" then old.deepest else 0
	local found = {}
	if type(old.waypoints) == "table" then
		for _, v in old.waypoints do
			if type(v) == "number" and not table.find(found, v) then
				table.insert(found, v)
			end
		end
		table.sort(found)
	end
	local tier = if type(rec.identity) == "table" and type(rec.identity.tier) == "number" then rec.identity.tier else 1
	local bosses: { [string]: number } = {}
	if type(old.bosses) == "table" then
		for _, act in old.bosses do
			if type(act) == "number" then
				local key = tostring(act)
				local was: number = bosses[key] or 0
				bosses[key] = was + 1
			end
		end
	end
	rec.world = {
		act = if type(old.act) == "number" then old.act else 1,
		deepest = deepest,
		progress = { [tostring(tier) .. "-1"] = { deepest = deepest, cleared = false, waypoints = found } },
		bosses = bosses,
	}
	rec.version = 2
end

-- Version 2 -> 3: the tree's list of node ids into tree.nodes, a boss point for each act it had
-- cleared at each tier, every stash tab there (old stash contents, never written by version 2,
-- kept where they are), spells in their new layout (worked out again at the next set-up).
local function toVersion3(rec: any)
	local nodes = {}
	if type(rec.tree) == "table" then
		for _, id in rec.tree do
			if type(id) == "number" then
				table.insert(nodes, id)
			end
		end
	end
	local cleared = 0
	if type(rec.world) == "table" and type(rec.world.progress) == "table" then
		for _, p in rec.world.progress do
			if type(p) == "table" and p.cleared == true then
				cleared += 1
			end
		end
	end
	rec.tree = { nodes = nodes, bossPoints = cleared, respecs = 0 }
	local stash = if type(rec.stash) == "table" then rec.stash else {}
	local tabs = if type(stash.tabs) == "table" then stash.tabs else {}
	for t = 1, STASH_TABS do
		if type(tabs[t]) ~= "table" then
			tabs[t] = {}
		end
	end
	rec.stash = { tabs = tabs }
	rec.spells = { spells = {}, abilities = {}, creatures = {} }
	if type(rec.gold) ~= "table" then
		rec.gold = { carried = 0, stashed = 0 }
	end
	rec.version = 3
end

-- Version 3 -> 4: the options, each at its default.
local function toVersion4(rec: any)
	local options = {}
	for name, allowed in store.OPTIONS :: any do
		options[name] = allowed[1]
	end
	rec.options = options
	rec.version = 4
end

-- Version 4 -> 5: every act it has progress in (in version 4, act 1 at its tiers) opened, the act
-- after each one it cleared opened, world.act moved on to the furthest open at its tier.
local function toVersion5(rec: any)
	local world = rec.world
	if type(world.progress) ~= "table" then
		world.progress = {}
	end
	if type(world.bosses) ~= "table" then
		world.bosses = {}
	end
	if type(world.act) ~= "number" then
		world.act = 1
	end
	for _, p in world.progress do
		if type(p) == "table" then
			p.opened = true
		end
	end
	progress.openAfterCleared(rec)
	rec.version = 5
end

-- Version 5 -> 6: act 2's progress at every tier ("<tier>-2") moved on by the areas put in front of
-- it: its deepest (when it had reached any) and each waypoint found; world.deepest at least the
-- deepest any act now has.
local function toVersion6(rec: any)
	local world = rec.world
	for key, p in world.progress do
		if type(p) == "table" and string.match(tostring(key), "^%d+%-2$") then
			if type(p.deepest) == "number" and p.deepest > 0 then
				p.deepest += ACT2_OPENING
				if p.deepest > (tonumber(world.deepest) or 0) then
					world.deepest = p.deepest
				end
			end
			if type(p.waypoints) == "table" then
				local moved = {}
				for _, i in p.waypoints do
					if type(i) == "number" then
						table.insert(moved, i + ACT2_OPENING)
					end
				end
				table.sort(moved)
				p.waypoints = moved
			end
		end
	end
	rec.version = 6
end

-- Version 6 -> 7: an empty atlas, the map table open when it has cleared the last act of version
-- 7's day (act 2, VERSION7_LAST) or any act after it: a version 6 record that cleared act 2 keeps
-- the table version 7 gave it, though act 3 has come since.
local VERSION7_LAST = 2
local function toVersion7(rec: any)
	local a = atlas.fresh()
	rec.atlas = a
	for act = VERSION7_LAST, #acts do
		if progress.isCleared(rec, act) then
			a.open = true
		end
	end
	rec.version = 7
end

-- Version 7 -> 8: each shield it keeps made before guard was given it once (affixes.guardOnce):
-- the worn and carried pieces in order, then the stash's tabs and slots in order, each roll from
-- the record's own stream (seeded by its name, class and account: the same rolls each time the
-- same record is brought up).
local STASH_SIZE: number = require("data/vendor").stash.size

local function toVersion8(rec: any)
	local id = if type(rec.identity) == "table" then rec.identity else {}
	local words = tostring(id.name) .. "|" .. tostring(id.class) .. "|" .. tostring(id.account)
	local seed = 2166136261
	for i = 1, #words do
		seed = nox.mul32(bit32.bxor(seed, string.byte(words, i)), 16777619)
	end
	local stream = nox.mt19937(seed)
	local function draw(): number
		return stream:next() / 4294967296
	end
	for _, list in { rec.equipment, rec.inventory } do
		if type(list) == "table" then
			for _, it in list do
				affixes.guardOnce(it, draw)
			end
		end
	end
	local tabs = if type(rec.stash) == "table" and type(rec.stash.tabs) == "table" then rec.stash.tabs else {}
	for t = 1, STASH_TABS do
		local tab = tabs[t]
		if type(tab) == "table" then
			for slot = 1, STASH_SIZE do
				affixes.guardOnce(tab[slot], draw)
			end
		end
	end
	rec.version = 8
end

-- An older record brought up to date (each version's step in turn).
local function migrate(rec: any): any
	if rec.version < 2 then
		toVersion2(rec)
	end
	if rec.version < 3 then
		toVersion3(rec)
	end
	if rec.version < 4 then
		toVersion4(rec)
	end
	if rec.version < 5 then
		toVersion5(rec)
	end
	if rec.version < 6 then
		toVersion6(rec)
	end
	if rec.version < 7 then
		toVersion7(rec)
	end
	if rec.version < 8 then
		toVersion8(rec)
	end
	rec.version = store.VERSION
	return rec
end

-- The record under `key` (and whether it was brought up from an older version); nil and why when
-- there's none ("none"), it was damaged (the store set the file aside: "damaged"), it's a newer
-- version's ("unreadable") or its file can't be read at the moment ("busy").
function store.load(key: string): (any, string?, boolean?)
	local s = nox.store
	assert(s, "no store")
	local rec, err = s.get(key)
	if rec == nil then
		return nil, err or "none", nil
	end
	if type(rec) ~= "table" or type(rec.version) ~= "number" or rec.version > store.VERSION then
		return nil, "unreadable", nil
	end
	local older = rec.version < store.VERSION
	return migrate(rec), nil, older
end

-- Whether load's `why` means a character is there all the same: never written over.
function store.outOfReach(why: string?): boolean
	return why == "unreadable" or why == "busy"
end

-- Writes a record whole (the store queues it and writes it off the game's thread); whether it was
-- taken, and why not.
function store.save(key: string, rec: any): (boolean, string?)
	local s = nox.store
	if not s then
		return false, "no store"
	end
	return s.put(key, rec)
end

-- Holds a character for this game (one character in two games of this host at once is refused).
function store.hold(key: string): boolean
	local s = nox.store
	return s ~= nil and (s.lock(key))
end

function store.release(key: string)
	local s = nox.store
	if s then
		s.unlock(key)
	end
end

return store

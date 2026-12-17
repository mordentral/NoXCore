--!strict
-- The map table's Acts page (ui/main.luau draws it): every act as its road of areas, from its town
-- to its boss's lair, as one character knows it (progress.luau): each act open or not, cleared or
-- not, how deep it has gone in it, the waypoints it has found; and the area the game is in.
--
-- Built from one record and the acts' table when the window is shown; nothing walks the world.

local acts = require("data/acts")
local monsterData = require("data/monsters")
local progress = require("progress")

local actmap = {}

-- The Acts page's part of the map table's value for a record, the game in area `index` of act
-- `act` (index 0: no act's area, an expedition's run):
--   acts = { { n = its name, tn = its town's, o = open, c = cleared, d = the deepest area reached,
--              b = its boss's name, bt = its boss's type, a = { { t = title, l = area level,
--              w = has a waypoint, f = found it } } } }
--   at   = { a = act, i = area } (nil: on an expedition)
-- (About 1.5 KB for four acts.)
function actmap.value(rec: any, act: number, index: number): (any, any)
	local list = {}
	for a, spec in ipairs(acts) do
		local s: any = spec
		local p = if progress.isOpen(rec, a) then progress.of(rec, a) else nil
		local town: any = s.town or (acts :: any).town
		local areas = {}
		for i, area in s.areas do
			local ar: any = area
			table.insert(areas, {
				t = (ar.title or ar.biome) .. " " .. i,
				l = s.base + i - 1,
				w = ar.waypoint == true or nil,
				f = (ar.waypoint and p and table.find(p.waypoints, i) ~= nil) or nil,
			})
		end
		local boss: any = (monsterData.bosses :: any)[s.boss]
		table.insert(list, {
			n = s.name,
			tn = town and town.name or nil,
			o = p ~= nil,
			c = progress.isCleared(rec, a),
			d = if p then p.deepest else 0,
			b = boss and boss.name or nil,
			bt = boss and boss.type or nil,
			a = areas,
		})
	end
	local at = if index > 0 then { a = act, i = index } else nil
	return list, at
end

return actmap

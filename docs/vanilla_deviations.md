# Deliberate deviations from vanilla 1.2b

NoX Core (the noxcore library and the noxsdl client) is a modern client for Nox 1.2b, written from
scratch from our own analysis of how the game behaves; no code from the original game is
included. It is not affiliated with or endorsed by Electronic Arts or Westwood Studios, and it
needs your own copy of the game. Its game logic is meant to behave exactly as the original's does. The original's bugs that bad
actors can use are fixed; those that have become part of how the game is played are kept. Both
are listed in [original_bugs.md](original_bugs.md).

This file lists the places where noxcpp knowingly behaves differently from GAME.EXE: fixes that
don't change the wire format, what the noxsdl client draws and plays, and noxcpp's own options
and game modes. If something odd shows up against vanilla clients or servers, check here first;
each entry says what the original does, what we do and why, and how to revert.

## How NoX Core hosts: a separate server and client

The biggest structural difference, behind several entries below. In the original, the game you
host (including the solo campaign) and the player you play are one and the same: your player is the
server's own player inside the one program, and never connects to its own game. NoX Core always runs
them as separate instances: the game you host (Host Custom, Game Modes, the solo campaign, co-op) is
a server, and your own client joins it over the network like any other player, on the local machine.

What follows from it:

- Hosting, even the solo campaign, uses a network port; your client's join goes through the same
  lobby and join steps as anyone else's (and can be refused the same way).
- Your client learns about the game only from what the server sends, as a remote player's would:
  anything the original's host knows without being told (its own team in the solo game, its state
  after a saved game is loaded) has to come in a message, or be worked out on the client.
- The server and the client run on their own threads, so a busy game doesn't slow the drawing.
- The result for play is meant to be the same as the original's; where it isn't, the entry here
  says so.

## Conventions for entries

- Each entry heading has a stable id, `VD-nn`. A new entry takes the next unused number,
  wherever it goes in the file; ids are never renumbered or reused. The client display, sound and
  similar lists are grouped under one id each; their items are cited by the id and the item's
  bold words.
- Name the original's code by logical name only: the game's own function name
  (`SrvNet_OnPacket`, `Spell_CastMagicMissile`), a community name without its prefix and address
  (`plrReadVals`), or a few words ("the reliable queue's flush"). No addresses or offsets.
- Say where our version lives (paths under `noxcore/` and `noxsdl/`, or class and function
  names), and refer only to public material: the source and these two documents.

## Transport

### VD-01: Reliable packets are flushed oldest first

- **Vanilla:** the reliable queue is a linked list with new packets added at the head, and a
  flush walks it from the head, so pending packets go out newest first.
- **noxcpp:** `Stream::flush` (noxcore/src/net/transport.cpp) sends them oldest first.
- **Why:** receivers accept only the exact sequence they expect and drop the rest without
  buffering. Newest first means that with seq 5 and 6 pending, 6 arrives first and is dropped,
  and gets through only after the peer's ack triggers a resend, one round trip later. Oldest
  first delivers both.
- **Risk:** only the order within one flush differs; the receiver's check is the same either
  way. A byte-for-byte comparison with vanilla captures would see the reordering.
- **Revert:** iterate `queue_` in reverse in `Stream::flush`.

### VD-02: Reliable messages packed per frame; no MSG_SEQ_IMPORTANT layer

- **Vanilla:** the game queues a player's "important" messages (Net_QueueImportantEx: the reports,
  journal, spell awards, equips...) in its own list; each frame netImportant puts a few of them
  (a per-player count) into that frame's netlist as MSG_SEQ_IMPORTANT
  (0xCC, a u16 per-player number) and resends them on a timer till the client acks them; the
  netlist goes out in one Net_Send. The transport's reliable packets are few.
- **noxcpp:** the server sends each such message transport-reliable (Stream::queueReliable), and
  every message queued for a peer before the next flush joins the same packet while it has room
  (0x400 bytes; noxcore/src/net/transport.cpp). Stock clients take these as any reliable
  messages.
- **Why:** one packet per message put a player's map-load reports (100+ armour equips, journal,
  spells) in 100+ packets at once: with the exe's ack window (original_bugs.md, OB-001 "An ack
  that jumps past 0x20 ...") stale packets were left behind and a later UseMap was lost (the
  client never loaded the map).
- **Risk:** a capture differs from vanilla's (fewer, larger reliable packets; no 0xCC). The
  important layer's per-frame cap and resend rate aren't kept.
- **Revert:** drop the joining branch at the top of `Stream::queueReliable`.

### VD-03: The client doesn't resend its connect packet after SERVER_ACCEPT

- **Vanilla:** the server's accept acks the connect with the connect's own seq (`1F 00`), not the
  next one. The general ack rule then marks that packet for an immediate resend, and the server
  answers the duplicate connect with 0x04 "already joined".
- **noxcpp:** `ClientConnection::control` drops the connect packet (`stream_.forget(0)`) when
  SERVER_ACCEPT arrives, and ignores 0x02-0x04 once connected.
- **Why:** it avoids a pointless duplicate and a refusal message that vanilla has to ignore.
- **Risk:** none known; the server gets one packet fewer.
- **Revert:** remove the `forget(0)` call.

### VD-68: An ack covers the queued packets from the oldest up to it, round the wrap

- **Vanilla:** the reliable stream's ack handler (mode 1) drops the queued packets "before" the
  ack, comparing sequence numbers signed with the ack under 0x20 or over 0xE0 and unsigned between.
  Past about 32 out across the wrap that is wrong both ways: acknowledged packets kept and resent
  for a lap (OB-001), or packets not yet received taken as acknowledged and dropped unsent, the
  peer waiting for them for good (OB-410, OB-424).
- **noxcpp:** `Stream::applyAck` (noxcore/src/net/transport.cpp, `acknowledged`) takes the ack as
  the next sequence the peer expects: it covers the queued packets from the oldest queued up to
  it, counted modulo 0x100 from the oldest. An ack outside the oldest .. our next (stale, reordered,
  or past anything sent) takes nothing. The queue holds at most 200, so the window is never
  ambiguous. Both ends use it: the server's stream to each client and the client's (noxsdl, the
  bots, the headless client) to the server. The ack's resend mark and the 0x26 told to the game
  are as before; the resend timer is untouched. A reliable send refused with a client's queue full
  is told in the host's log with the player's name, at most once every 10 s for a client
  (`ServerTransport::queueFull`).
- **Why:** by the owner's OK (2026-11-09): a lossy guest in a big co-op fight had its stream frozen
  for good, its inventory a potion off (GitHub issue #14).
- **Risk:** none on the wire: the datagrams and acks are the same, and a stock peer's own queue
  keeps its own rule. Where vanilla dropped packets unsent ours keeps resending them till they're
  acknowledged, so a stalled client's queue can fill (200) where vanilla's emptied; sends past that
  are refused, as before, and now logged.
- **Revert:** in `acknowledged`, compare as before: with `ack < 0x20 || ack > 0xE0`,
  `int8_t(seq) < int8_t(ack)`, else `seq < ack`.

### VD-44: A solo game's socket is on the loopback alone, any free port; a hosted game's port is its own

- **Vanilla:** a solo game opens no network socket at all: the server's start makes its
  listening socket only when the game isn't a solo one (game flag 0x800), its own player being
  the server's in the same program. A hosted game binds its port (18590 unless set) on every
  interface; when the bind fails because the port is in use it tries the next port up, again
  and again, until one binds. The bind isn't exclusive, so on Windows another program can still
  bind 127.0.0.1 on the same port afterwards and take what this computer sends there.
- **noxcpp:** a solo game from the menus (a new campaign, Continue, Load: noxsdl's main.cpp,
  the solo callback) is a GameHost that our own client joins over UDP, so it has a socket: on
  127.0.0.1 alone, on a port the system picks. Every port given to `UdpSocket::open`
  (noxcore/src/net/udp_socket.cpp) is bound exclusively on Windows (`SO_EXCLUSIVEADDRUSE`):
  Windows otherwise lets a socket on every interface share a port with one already on
  127.0.0.1, and the more specific one gets what's sent to it. A hosted game's socket
  (`UdpSocket::openHosting`, from LocalHost) takes the next free port up when its own is in use,
  as vanilla's does, and the console and the log say which port it took (`notePortMoved`).
- **Why:** a solo game hosted on 18590 while another program had 127.0.0.1:18590 (a game or a
  server run on the same computer) bound without error, but our client's join reached the other
  program, which refused it as full: the save never loaded. A solo game on the loopback and
  a free port can't meet another program's game, and nothing outside the computer reaches it,
  as nothing reaches vanilla's.
- **Risk:** a hosted game whose port was taken is on another port, as vanilla's would be; the
  LAN list's broadcast asks 18590 only (vanilla's too). The `--solo` test switch still takes
  `--host-port` and `--host-loopback` as given.
- **Revert:** drop the two `settings.loopbackOnly` / `settings.port` lines in the solo callback,
  and the `SO_EXCLUSIVEADDRUSE` block in `UdpSocket::open`.

## Headless client

### VD-04: KEEP_ALIVE while idle

- **Vanilla:** the client sends MSG_KEEP_ALIVE (0xBE) only while downloading a map
  (`netKeepAliveSocket`, called from the map download code). Otherwise its acks
  ride on whatever it happens to send (input, pongs).
- **noxcpp:** `HeadlessClient::gameFrame` queues 0xBE when nothing else went out for 250 ms. In
  the game that never happens, because the client sends its facing every frame like vanilla, so
  in practice it only covers the time between connecting and CLIENT_READY.
- **Why:** until we're in the game nothing else carries our ack; without it the server would
  resend reliable packets it thinks we lost.
- **Risk:** low; the server decoder accepts 0xBE at any time (it only advances past it).
- **Revert:** remove the keep-alive block in `gameFrame`.

### VD-75: A client's packet is read no further once a message in it has let that client go

- **Vanilla:** the server reads the rest of a client's packet after one of its messages disconnects
  that client (a refused character file, a kick), against the player and unit it looked up when
  the packet began. Only a refused save request (0xC1) and its gauntlet messages stop there.
- **Ours:** once the sender is no longer in the game, the rest of its packet is dropped, after any
  message (noxcore/src/server/game_host.cpp, GameHost::onPayload). Reading on had made a blank
  player in its place, which wiped the first slot's known objects and saves waiting, and told
  everyone a player with net code 0 quit. Inside one message too (NoX Core's own hooks, none of
  them the exe's): a character file that lets its sender go isn't told to the mode (onCharacter),
  and a chat line whose mode hook let its speaker go is neither relayed nor read on.
- **Why:** by the owner's decision, 2026-11-14: a player who has been let go has no say in the game.
- **Risk:** low: only the messages a player sent in the same packet after the one that let it go
  are dropped (a mouse move, an input frame).
- **Revert:** none safe: reading on needs the player kept until the packet ends.

### VD-74: Every game tells a player's health and mana changes at once, Westwood Online games too

- **Vanilla:** in a Westwood Online game, the server tells a player a change of their health (or
  mana) only when it is a tenth of the most or more, or when more than 7 frames have passed since
  the last one it told; smaller changes wait. LAN games tell every change.
- **Ours:** every change is told at once, in every game (noxcore/src/server/game_host.cpp,
  GameHost::sendReports).
- **Why:** by the owner's decision, 2026-11-13: the throttle saved bandwidth on the connections of
  its day, which today's don't need. It matters more since a game hosted after Skip Login is a
  Westwood Online game too (VD-38).
- **Risk:** low: a stock client in a Westwood Online game gets up to about eight times the health
  and mana messages while they change a point at a time, and its bars move as smoothly as in a
  LAN game.
- **Revert:** in sendReports, in a Westwood Online game, hold a health or mana change until it is a
  tenth of the most or more than 7 frames have passed since the last one told.

### VD-73: Continual Replenishment keeps a staff's charge percent with its charges (OB-429)

- **Vanilla:** Continual Replenishment adds a charge to a wand or staff every so many frames but
  leaves its charge percent where the last spend put it. An obelisk's recharge sets the charges to
  most x percent / 100 whenever that differs from the charges held, so a staff that had refilled
  itself drops back to a handful of charges near an obelisk with mana in it, then climbs again.
- **Ours:** the percent is set from the charges each time Replenishment adds one
  (noxcore/src/server/item_effects.cpp, ContinualReplenishmentUpdate), as every spend sets it, so
  the obelisk sees the staff as it is and never lowers its charges.
- **Why:** by the owner's decision, 2026-11-13 ("fix it and note it as an original bug"). Delve and
  Undead Tide rewards can put Replenishment1 on a staff.
- **Risk:** none known: only the percent changes, and only on items with Continual Replenishment.
  A stock client is told the charges as before (MSG_REPORT_CHARGES). What follows from it: an
  obelisk no longer spends its mana on such a staff once it has refilled itself (its percent is
  100), and a shop's repair or an item's respawn, which fill the charges, leave it as they find it.
- **Revert:** remove the percent update after `item->charges = now` in ContinualReplenishmentUpdate.

### VD-72: Downloaded maps go to NoX Core's own noxsdl_maps folder, never the game's maps folder

- **Vanilla:** a map the host sends (the server's map not found in the game's maps folder, or found
  with another CRC) is written into the game's own `maps\<name>\` folder, over a same-named map
  that was there, and loaded from there; the game's copy of that map is gone.
- **Ours:** noxsdl saves a downloaded map (its `.map` and the `.nxz` as sent) in `noxsdl_maps\<name>\`
  beside noxcore.exe, or in the player's settings folder (SDL's pref folder) when the program's own
  folder can't be written (noxsdl/src/map_cache_dir.cpp; `--map-cache` sets another), and never
  writes into the game's maps folder. A join looks for the server's map by name and CRC in the
  game's maps folder first, then in noxsdl_maps (HeadlessClient's map check); only when neither
  holds it with the server's CRC is it downloaded. A same-named map in the game's folder with
  another CRC is left as it is: both stay, and each server gets the one with its CRC. The folder
  chosen is logged at start ("downloaded maps: ...").
- **Why:** by the owner's decision, 2026-11-13 ("im fine with nox core downloaded maps being in the
  noxcore folder, and it should be listed as a difference"): NoX Core never writes into the game's
  install (often in Program Files, where it may not be allowed to), and a download never replaces
  the player's own copy of a map.
- **Risk:** the stock client (GAME.EXE) doesn't see NoX Core's downloads: it downloads the map again
  into its own maps folder. A map downloaded by NoX Core isn't in the game's map lists for hosting
  or solo play until copied there.
- **Revert:** pass the game's maps folder as the map cache (`--map-cache <game>\maps`), and let a
  download overwrite a same-named map there.

### VD-79: A character's .plr can hold a labels section of NoX Core's own ("NXCL")

- **Vanilla:** a .plr holds only the game's own sections, each an id, its size and its data, and a
  0 id after the last.
- **Ours:** NoX Core may add one more section, last before the 0 id, its id the four bytes "NXCL":
  where the character was last played (up to 8 places, newest first: a game mode's or the co-op
  campaign's id and title, when, and the mode's own short line such as "level 12, act 3"), for the
  character screens to show and sort by (noxcore/include/noxcore/client/character_notes.hpp). It is
  written only with a write of the file NoX Core makes anyway (the spell bars as a network game is
  left, a quest's or the co-op campaign's save), or once as a network game that isn't a quest ends,
  where the original game writes the character too; never during play. Every .plr write goes through
  one writer (noxcore/include/noxcore/player/character_store.hpp), and the game's own sections are
  written byte for byte as without it. A labels section that is too big or doesn't read is passed
  over: the character reads as ever.
- **Why:** players often don't name their Deep Delve or co-op characters apart; the screens say where
  each was last played. A mod can't reach the player's files, so the client keeps the labels.
- **Risk:** none known for the original game: every reader of a .plr it has skips a section id it
  doesn't know by its size, and a join sends only the server's sections, so the labels never travel.
  When the original game saves the character itself (a network game's end, a quest's save, a solo
  save) it writes only its own sections and the labels are dropped; NoX Core then shows that
  character without them until it plays it again.
- **Revert:** stop passing labels to the character store (setLabels in noxsdl/src/character_play.cpp);
  files that have the section keep reading as before.

### VD-84: A weapon swap whose secondary is refused puts the weapon back on (owner approved 2026-11-28)

- **Vanilla:** the swap key (client_invAlterWeapon) takes the weapon in hand off and, when the
  server reports it off, asks for the secondary. The server refusing it (too weak:
  weapon.c:WeaponEquipStrengthFail; another class's: WeaponEquipClassFail; a Berserker Charge or War
  Cry under way, without a word) or the unreliable ask lost leaves the player empty-handed, and the
  client's swap waits for good (the weapon panel shows no fist).
- **Ours (`noxcore/src/client/headless_client.cpp`, `swapRefused` / `swapWait`):** the refusal's
  line while the swap waits for its equip, or no report for 2.5 s from a server heard meanwhile
  (the wait starts again while the server is quiet for half a second or more, so lag only makes it
  wait longer), ends the swap: the weapon just put away is asked back on (when nothing else is in
  hand) and the secondary stays as it was; should the secondary's equip come after all (a link slow
  one way), it stays the secondary and the weapon asked back on takes it off again; the next equip
  or take-off asked ends that wait. The refusal's line shows as ever. The take-off's own wait is
  the game's: the weapon stays in hand till its report, however late, and the swap then goes on as
  the game's. The host's client and its guests alike (each its own client).
- **Why:** a Hardcore Warrior player's report (2026-11-28): a too-weak warrior's swap left him with
  no weapon.
- **Revert:** drop the `swapWait` call in `tick` and the `swapRefused` call in `onInform`.

## Client display (no effect on the wire)

These change only what noxsdl shows; every one is off with `--stock-effects` or the matching
Options switch unless noted.

### VD-05: Display, input and HUD

- **Loose particles kept out of the black:** the game's particle pass draws every particle
  without a drawable of its own wherever it is, over the line of sight's black too (image fire,
  sparkles on a drawable behind a wall: original_bugs.md, OB-187). noxsdl draws one only where
  the eye sees its ground point (Effects::drawParticles; 2026-10-14). Always on.
- **Spell-limit marker:** the quickbar dims a spell red while the server would refuse it because
  our last one is still out (spell_limits.cpp). Vanilla fails the cast silently. Always on.
- **Soft puffs:** smoke blasts as particle puffs (Smooth FX); toxic clouds likewise, with HD Spell
  FX (VD-48).
- **Per-pixel lighting, smooth effects, glows and bloom:** noxsdl's own (Options' Lighting: Pixel
  Light, Smooth FX and Bloom); the original draws none of them. Per pixel, a cone of light's edges
  fade over the 23 units to each side that the original's light grid blends them across, without the
  grid's steps (light_cone.hpp, SoftKite).
- **Dynamic shadows:** noxsdl's own (Options' Lighting: Dynamic Shadows, off by default;
  light_shadow.hpp, light_occluders.hpp). Walls and shut doors stop each light, and solid objects
  and creatures cast shadows in it, where the original's lights shine through them all: people,
  creatures, trees and poles their own outlines, as the light sees them (shadow_outlines.hpp),
  other things a wedge as wide as they are. What can be picked up and what's walked through (crops,
  plants, rubble, what's breaking) throw their outlines on the floor too, and what lies flat its own shape beside
  it; rugs, floor pieces and what hangs on a wall throw none. The map's own light comes from all round: in it
  what casts a shadow has only a soft shade on the floor right under it, in its own shape: creatures' under their
  bodies and feet, one in the air's below it, an item's close round it, and faintly away from the lamps where they're
  too far to throw a shadow (a barrel's, a crate's or a column's is round its foot, thin stems apart from each other have
  none). There's none where the sun or moon shines on it or a lamp throws its shadow. The glow that shows what can be
  picked up throws no shadows and fills none. How dark the shadows are is Options'
  Shadows, 0-100% (20% by default). What casts a
  shadow is drawn without the one painted into its picture, by finished masks (shadow_pack.hpp):
  the game's own pictures' come with the game and an HD image pack's with that pack, and are made again
  only where the player has changed them, asked first (shadow_setup.hpp), and a painted
  shadow that's an object of its own (a street lamp's) isn't drawn. Cones of light have soft sides. Glowing missiles seen on the screen (pixies, fireballs, energy bolts) light what
  they pass, further than in the original (missile_lights.hpp), and magic missiles' random light is
  evened out. Torches, candles, fireplaces and flames, and whatever else has thing.bin's FLICKER but
  missiles, stir smoothly (a light's reach about its middle one, a little brighter and dimmer, and
  swaying a little where no wall or thing is near), where the original gives each another strength at
  random every game frame, up to a quarter over its own (fire_lights.hpp, `burnEvenly`). Lights carry
  further (the walls and things take more light than the maps were made
  for), and where several overlap their sum is eased towards the art's own brightness, not cut off
  at it, and a shadow takes its light's part of the outcome, or the others would drown it. The glow the
  game gives players, monsters and what can be picked up doesn't fill the outlines other lights
  throw, and a monster's or an item's throws no shadows. Creatures the player can't see cast none. Obelisks, mana
  crystals and floors and walls of crystal glow blue (mana_glow.hpp). Options' Ambient Light leaves
  20-100% of a map's ambient light (all of it by default), or with Auto Ambient (off by default)
  darkens bright places, not dark ones, most where there are lamps, fading from one place to the
  next (auto_ambient.hpp). In a mod's weather (nox.weather), fog and
  snow soften the lights: paler shadows with softer edges, pools of light that fade sooner, and the
  air glowing round each light (air_light.hpp); rain and flakes take the colour of the lights near
  them, and a storm's lightning comes from one side, throwing the shadows of walls, trees and
  creatures for as long as it lasts (sky_light.hpp). Coloured light shows in its own colour on what has little
  of that colour to give back (shine.frag.hlsl); lava, the monster generators maps place and walls of magic give light,
  which the original gives none (glow_lights.hpp); and armour, weapons and whatever else can be picked up and has a
  white light to be found by are lit as other things are, where the original draws them full bright: that light takes
  the colour of the light round it and fades where there's enough, and in the dark or the shade it's nearly as it was
  (LightMap::buildShadows). Not in the 3D view. Extra looks go with it, each
  with a switch of its own (light_looks.hpp; the console's noxsdl lightlooks): soft shade on the floor
  along walls and round barrels, crates and columns (contact_shade.hpp); cooler shade, warmer lamps that waver a little, and
  strong lights that take the floor past its art's own brightness (light_mood.hpp); and creatures,
  things, walls and floors lit pixel by pixel by where the lights are, their shape taken from their
  own pictures, with a bright edge on what stands near a light (relief.hpp); light carried on
  from the floor it falls on, in the floor's colours, round corners and into the shade (bounce_light.hpp);
  a little low mist and dust that show where a light catches them, more on dark maps (ground_mist.hpp);
  and outdoors, which is worked out from the floors, walls and trees (outdoors.hpp), a part of the map's
  own light from one way: a sun, or a moon on dark maps, with long shadows and the shade of clouds (sun.hpp).
- **Escape closes an open inventory** first (as it does the all-sets bar and the spell book),
  before the in-game menu (2026-10-07).
- **The view is drawn behind the newest snapshot** for smooth motion, by a delay that adapts to
  the connection (one frame plus the measured lateness, ~50 ms on a steady line; interpolator.cpp);
  vanilla draws the newest. Options' Smoothing: Smooth Network (the default: everything), Smooth Movement (the
  camera and us; other players then step against the smooth scroll), Off (as vanilla), Match
  Server (Off, a frame drawn as each server update comes, a NoX Core server's movement updates
  between frames included: 30-120 a second, 60 in solo play by default; 2026-11-09, in place of
  Lock to 30 FPS). --predict-movement (an experiment) draws us and the camera ahead of the server
  instead. (Since 2026-10-07, Smooth Movement eases the camera and every
  drawable to each new snapshot over a server frame, no clock: interpolator.hpp.)
- **An update stream that comes out of order is kept from putting things back** (2026-10-12): a
  datagram whose timestamp is older than one already seen (UDP overtaking, over the internet) still
  adds the objects it introduces, but nothing already placed by the newer frame moves back, and it
  makes no snapshot for the smoothing (World::applyStream's `late`). Vanilla applies it whole: us
  and everything back a frame for a frame, which Smooth Network made a visible kick back.
  F10's counter shows them ("late N").
- **--other-units ahead (an experiment; Smooth otherwise):** with Ahead, other players and monsters are drawn
  where they'll be when our input reaches the server (their velocity times the smoothing delay
  plus the learnt input lag, ~9 frames live), so what we aim at is where a spell will land;
  vanilla draws them where the server last said. Newest draws them so (no smoothing delay).
- **The white flash lasts a game frame's time** (MSG_FX_WHITE_FLASH; 2026-11-22, white_flash.hpp):
  the original's handler sets a flag and its next drawn world frame is white, one frame at its 30
  a second. noxsdl draws faster, so every frame begun within 30 ms of the first white one is
  white (4 at 120 Hz, 2 at 60, 1 at 30), timed by the clock, not the game's frame, which stands
  still through a solo level-up's 5 s pause. Always on.
- **An NPC's record goes with its drawable** (OB-145; 2026-11-22, client::World): the original's
  64 NPC records are freed only at a game's start, so after 64 NPC codes seen in a session no new
  NPC is drawn. Ours free one at MSG_OBJECT_OUT_OF_SIGHT or MSG_DESTROY_OBJECT for it (the server
  then reports it again when it's back) and all at MSG_USE_MAP: 64 known at once. Revert: drop
  the `npcs_` erase and clear.
- **Front walls are always translucent** (vanilla's TranslucentFrontWalls, an option there).
- **A door standing on a wall cell is drawn, as the host draws it** (2026-11-21, OB-436): the
  original's host marks the cell each map door's leaf takes and never sweeps or draws a wall there;
  a joining GAME.EXE client lacks the mark, so the wall hides the door. Every noxsdl client works
  the cells out from the map's door records (MapView::doorWalls) and leaves those walls out of the
  line of sight: the host's view.
- **The line of sight's drawing at the screen's resolution** (2026-10-13): the region is
  drawBlack's own (noxcore client::SightRegion: the same sweep, polygon, wall bits and spans), but
  the black is a mask over the polygon drawn at twice the screen's resolution (an anti-aliased
  edge at any zoom), not the game's per-row black fill; it fills by the even-odd rule as the
  game's spans do (a fan from the eye whose triangles each invert what they cover; a renderer
  without custom blending falls back to the plain fan). Soft Shadow
  Edge (nox.cfg SoftShadowEdge, on by default as the game's fast-machine default) draws the
  game's ten black lines (alpha 0xD0 down by 0x14, a game unit apart) into that mask as quads
  scaled with the view. Not changed: which floor is seen (but for the screen's last two rows,
  which the game's black fill leaves black: original_bugs.md, OB-181), which walls are drawn
  and how (but for the improved wall culling, the next item).
  Map objects and live drawables go by the exe's drawable sight test (the eye's line against the
  polygon's edges, then the box rule), and so do the effects that are drawables in the exe (sparks, glow orbs, bubbles, beams, tail links,
  explosions), with SIGHT_DESTROY's deletion, while the overlays a drawable's DRAW draws (name
  plates, health bars, team names, friend dots, damage numbers) go with their drawable's sort.
  What still differs there:
  - the effects drawn over the scene rather than sorted into it (sparks, orbs, beams, tail links,
    the drawables' own glows) are sight-tested where they're drawn, blended between game frames,
    each rendered frame (the exe once a game frame, before the spark draws move them); a
    SIGHT_DESTROY one goes when the first rendered frame of a later game frame begins;
  - the soft puffs (Smooth FX, HD Spell FX) are seen as the drawable each stands in for (a toxic
    cloud's GreenPuff, SIGHT_DESTROY; a smoke blast's Smoke, lingering and fading), each at its own
    spot;
  - the sentry rays (their own pass) are cut to the sight by nine samples along them where the
    exe clips them exactly at the polygon's edges (left open);
  - SightMap::visible (a point up to 2 units past an edge counting, one off the view where its
    line leaves the view) is left for a beam whose ends were never both known, and the minimap's
    and the predicted drawables' own uses (as before);
  - the drawable sight test's points on the screen's edge rows or columns or past them (and the
    sight blockers and doors standing there, by whether the sweep reached them) go against a
    second polygon, worked out the game's way over the screen grown by 264 units on every side
    (noxcore client::SightRegion::buildForDrawables, noxsdl SightMap::drawRegion), not the
    screen's own, whose edges run along the screen's sides: a drawable standing on the screen's
    edge row or past it, whose image reaches onto the screen, is drawn while the eye sees it there
    and hidden while a wall or object is in the way, creatures and players included (2026-12-19;
    original_bugs.md, OB-445). The box rule is the game's, against the screen. Points and blockers
    strictly inside the screen go by the screen's own polygon and sweep, so there the answer is
    exactly the game's (OB-182's slivers included) and who sees whom past walls and pillars is
    unchanged; the cursor's hover and the pickups take the same test.
    The pad's aim and A and the minimap's obelisks also want the drawable's box on the screen
    (SightMap::drawableSeenOnScreen): the game's test never sees one wholly off it.
- **Improved wall culling** (2026-10-14; the console's `noxsdl walls classic on` brings back the game's for comparison). The floor's region,
  the drawables' sight test and the blockers reached stay the game's; only which walls are drawn
  and where they're cut differ (noxcore client::SightRegion::setImprovedWalls / wallView, noxsdl
  SightMap::wallRegion):
  - the walls are worked out by a second sight over the view grown by the wall images' reach (2
    cells left and right, 4 rows above and below, the eye where it was): a wall whose base is just
    past the view's edge but whose image reaches in is drawn when a larger screen would see it,
    whole, not cut straight down where its base leaves the screen or left out (the game's cells end
    at the view's edge and its column test cuts there);
  - the column test doesn't cut a wall where its base is hidden only by the wall's own arms (the
    nearest occluder in that direction is the same cell): a corner turning away behind its front
    arm is drawn whole, not cut through its pillar at its hidden half;
  - (withdrawn) a see-over wall (WALL flag 1 off) whose base only a sight-blocking object hid was
    once drawn whole over the object's dark wedge: doors' leaves from 2026-10-14, pillars and
    other objects too, checked from 2026-11-22 against the same sight worked
    out without the objects. Fences and cages were then drawn floating in the dark past a closed
    double door (wiz02b), and earlier past a room's wall beside a pillar (a Hardcore Warrior
    player's cages). On 2026-12-18 the owner had walls behind objects go back to the original's
    rule: no object excuses a wall, so a door's leaf, a pillar or any other sight blocker cuts or
    hides the walls past it exactly as the classic culling does (and the sight without the
    objects is no longer worked out);
  - a flat base (direction 2) is walked column by column like the sloped ones, so the game's quirk
    of drawing one wholly before a span from that span on is gone.
  Still the game's: which walls are reached at all (walls behind other walls stay hidden, and so do
  their cuts at other occluders' shadow edges), a junction drawn as the direction its seen arms
  make, the half images of directions 8 / 10. Walls drawn just off the screen are marked seen for
  the map as drawn walls are. Cost: a second sweep a frame, some 0.04 ms at 240 walls.
- **Fade Objects** (nox.cfg FadeObjects, on by default as the game's fast-machine default;
  2026-10-14): the rule is the exe's (noxcore client/fade.hpp: the scene sort for the general
  list, CliNet_OnPacket's MSG_OBJECT_IN_SHADOWS keeping the drawable gameFPS frames, the generic
  draw's alpha), drawn the GPU way. What differs:
  - the alpha follows the shown frame's fraction (smooth at any frame rate) where the exe steps it
    once a game frame; the sort and its second go by the shown (smoothed) frame, while the word of
    shadows and its expiry go by the server's frame. Both run the same delay behind the server,
    so they keep step; a jittery delay can end a told drawable a frame early or late, at a fade
    of 8 or less;
  - the halving for object flag TRANSLUCENT (0x4000000) isn't done: no stock thing has the flag
    (and noxsdl doesn't draw the flag's 0x80 outside a fade either);
  - nothing lingers in the 3D view (it has no line of sight).
  As in the exe: the map's own objects linger and fade too; what isn't drawn by the generic draw
  stays at full alpha; the Ghost keeps its own alpha; no fireball sparks while a drawable
  lingers; the expiry comes after the frame's messages; a lingering drawable's enchantment
  effects are drawn with it, unfaded.
- **The summon command list stays on screen at the bottom:** vanilla (wndSummonCreateList) moves a list
  that would go off the bottom to the screen's *width* less its height, below the screen on
  any wide mode; summon_window.cpp uses the height. Always on; revert in `SummonWindow::open`.
- **The scoreboard doesn't take the mouse:** vanilla shows the quest list and the full board
  (F9's first views, and the board a game's end opens) modal (wndShowModalMB). Here that left a player unable to move or fight with no sign
  why (seen live, 2026-10-02), so play goes on under it. Always on; revert by breaking out of the
  mouse-button case in `SDL_AppEvent` while `rankBoard->modal()`.
- **The mouse is read raw, a count a game pixel** (as vanilla's DirectInput, nextMouseEvent), with
  Windows' speed and acceleration on top by default (Options' Win Mouse Accel) and a speed
  multiplier (Mouse). Vanilla had neither switch. Off at x1.00 is vanilla's.
- **Windowed, the menus let the pointer leave the window** (2026-11-09; concept from public PR #16
  by Avrutskiy): vanilla kept the mouse its own throughout. With Options' Display at Windowed, the
  menus, and a game's Escape menu, Options, key bindings, briefings and movies, have the desktop's
  pointer at the desktop's speed (Mouse and Win Mouse Accel don't apply there), free to leave the
  window; the game takes it again once it's over the window. A game being played is as before
  (raw counts, a count a game pixel, kept in the window), and fullscreen and fullscreen windowed
  are as before throughout. Always on; revert: `wantRelative` (mouse_handover.hpp) returning true
  for windowed too.
- **Options' Screen Resolution can be changed in a game** (2026-10-07): all
  four (640 x 480, 800 x 600, 1024 x 768, 1024 x 576) stay clickable and apply at once, the view
  re-fitted the next frame. Vanilla's in-game Options (initOptionsInGame) leaves only the one in use on.
  A game you host is told the new size. Another host keeps the one the join gave it, so a view grown
  past that may show its edges without moving things until the next join. Revert: options_window.cpp's
  `setEnabled(w, !inGame || current)`.
- **1024 x 576 in every install, and the first run's resolution** (2026-10-23): an Options.wnd
  without the 1024 x 576 button (only some installs' files and string tables have it) gets a copy
  of the 1024 x 768 one a row below it, labelled "1024 X 576", working as the file's own does.
  Without a nox.cfg (default.cfg's 640 x 480) or a VideoMode in it, the view is 1024 x 576 (was
  1024 x 768), most screens being 16:9. Revert: options_window.cpp's added button and main.cpp's
  default "1024 576 16".
- **Screen Resolution is a drop-down, with an ultra widescreen 1376 x 576** (2026-10-28): its rows
  don't fit the panel's box as radio buttons, so a drop-down (as the advanced panel's) takes their
  place, labelled "1024 X 576 (16:9)" and "1376 X 576 (21:9)" for the widescreen two. 1376 x 576 is
  3440 x 1440 screens' shape: 576 high as 1024 x 576 and about the area of 1024 x 768 (792k against
  786k units), more of the world sideways and less up and down than a 4:3 player. The server
  sends what the join's screen size covers, as vanilla's does for any size.
- **Larger widescreen resolutions** (2026-12-21, noxsdl/src/resolutions.hpp): 1184 x 666 is 16:9 with
  the area of 1024 x 768. 1280 x 720, 1600 x 900, 1920 x 1080, 2144 x 1206, 2560 x 1440, 3200 x 1800
  and 3840 x 2160 show more of the world than any of the original's, in every kind of game. A
  VideoMode of another size is held to 1024 x 768, or 1376 x 576 when wider than 1024 (viewSizeOf).
  For 2560 x 1080 screens (2027-01-01, #139): 1366 x 576, which fills them at 1376 x 576's scale (that one leaves bars
  of 4 pixels), and 2560 x 1080 itself, a unit a pixel.
  Revert: those rows out of kResolutions.
- **Options' advanced panel has three tabs** (2026-10-14; Lighting with dynamic shadows): General, More
  and Lighting along its top, drawn as the Server Settings' tabs (servopts.wnd's UITabs art); More holds
  the rarely changed switches (Soft Shadow Edge, Fade Objects, Render GUI, Frame Rate), Lighting what
  goes with dynamic shadows, General the rest (Smooth Animations under Art, since 2026-12-31). The game's panel (AdVidOpt.wnd) is one list. It opens on
  General every time.
- **HD images are loaded ahead, and the map waits for them** (2026-10-13; only with the HD
  image pack): an image the pack holds in HD is never drawn as its
  SD original. At start-up the images any map can need (players' bodies, armour and weapons in
  every state, carried and thrown things, spell effects, thing.bin's named images and the spell
  icons: map_preload.cpp sessionImages) are decoded on worker threads and kept for the session
  (cap kSessionCap); as a map loads, its own images (floors, edges, walls, doors, objects,
  monsters) are decoded and kept till the next map (beginMap; caps kPreloadCap / kCompositeShare /
  kTilePreloadCap). The map isn't drawn (the view stays black, the HUD up) till both are in and
  the HD floor in view is composited, at most 20 s (main.cpp holdMap; logged as "map X: shown
  after N ms"). Anything else is read and made in the frame that first wants it; a floor tile's HD
  composite is built on the workers while that frame waits (awaitAsked, 500 ms a round at most,
  then the SD tile). A BC7 pack's images go to the GPU as BC7 on shared pages (gpu_atlas.hpp).
  Vanilla (getImagePixdata) loads each image as it's drawn, through an 8 MB cache
  of video.bag segments that resets only on a colour-depth change, and shows the map at once.
  Without the pack (2026-10-20), a map is held the same way for the few frames it takes to make
  the original images its first view draws (floor tiles and their edges, walls, the map's things
  round the view: MapView::prefetchOriginals, 8 ms of them a frame; ~60-80 ms on Estate): made
  all in its first frame they had stopped the window 150 ms, and 2-12 s under heavy machine load.
  `--hd-placeholders` draws the SD original till the workers' HD
  image is in and doesn't hold the map (the previous behaviour); `--hd-decode-sync` decodes on the
  drawing thread with no workers, no preload and no hold.

- **A CTF flag icon's tooltip is worked out as it's shown** (hud.cpp, Kind::Flag): from the
  icon's state and whether it's our team's (framed) at that moment. Vanilla sets the tooltip
  when the flag status arrives (Gui_Ctf_SetFlagStatus), from the frame as it was then,
  leaves it for a state other than 0-2, and doesn't reset it when Gui_Ctf_Show puts every icon
  back home; so its text could lag the picture. Always on.
- **HUD text is TrueType** (text.cpp; as everywhere in noxsdl), sized and placed to match the
  game's 9-row default / small fonts: capitals 7 game pixels tall, their tops where the exe's
  drawString puts the cell's top (Font::drawGameText). Widths are the TrueType font's.
- **The game's text is in TrueType fonts:** with Options' Original Style Fonts (on by default)
  NoX Core's Nox-style fonts (fonts/ beside the program: the game's letters on its 9- and 15-row
  grid, drawn smooth with the HD images), off Caudex Bold, with Noto Sans for the characters a face
  lacks (text.hpp, font_choice.hpp). Revert: none (the game's bitmap fonts aren't drawn).
- **Russian fan translations are read as real Cyrillic:** their nox.csf stores each letter's
  Windows-1251 byte as the code point (U+00C0-U+00FF) and their .fnt files draw Cyrillic there; the
  game reads and sends the text as stored, and a Russian player's name, chat, .plr name and lobby
  text carry the same bytes. One translation's fonts draw each letter one place on (А at 0xC1, я at
  0xC0), its file stored so. NoX Core tells such a file by its letters (at least 50 in
  U+00C0-U+00FF making 25% or more of its letters, no real Cyrillic, not the header's multibyte
  languages 6 and 8) and finds the shift as the rotation whose letters read most like Russian
  (letter frequencies and case; nox::strings::guessLegacyCodepage, cp1251Shift; logged at start;
  noxcore.cfg's `CsfText = latin1`, `cp1251` or `cp1251:N` overrides it, `auto` by default, taken
  at start). The table is decoded to real Cyrillic once at load, and the program then holds Unicode
  everywhere (its TrueType fonts draw it; wrapping, measuring, mods' text and logs see Cyrillic).
  Where text crosses to the original game it converts, once per message or file
  (strings::fromWire / toWire, with the shift): to and from stock clients the names, chat lines, the
  server's lines, team, shop and NPC dialog names (World::textForStock / textFromStock, chosen per
  client: GameHost::textFor); .plr names (read and written); XWIS lobby chat, game names and the
  MOTD; and the map editor's 8-bit map texts (Windows-1251 there instead of 1252). Between a NoX
  Core host whose own text is Windows-1251 (it says so: lobby::ServerFeature::RecodesText) and NoX
  Core clients of level 12 (lobby::kUnicodeTextLevel) the text goes as real Unicode both ways,
  whatever the client's install keeps: the host recodes a stock client's chat line for them, and
  theirs for the stock clients (lobby::unicodeTextWith). A Latin-1 host passes everything on as it
  came, as GAME.EXE does, so a Russian install's NoX Core game there sends and reads its own
  convention, as a stock Russian game there does: its stock Russian players read it and it reads
  them. A Russian install's game waits for a host's answer to its query before its join (up to
  3 s; a stock host never answers), so its name goes the right way. Latin-1 letters of our own or a mod's text ("Café") go to stock clients as
  their plain letters ("Cafe"), since Windows-1251 has none and their fonts would draw Cyrillic
  there. A new character's file name is its name's first letter as the game makes it ("П00.plr").
  Every other install (Latin-1) sends and stores everything as before, byte for byte. Revert:
  CsfText = latin1.
- **A host's player names are kept whole** (game_host.cpp): the console, its logs, kick and ban
  by name, the kick dialog's ban and co-op's notices use the name as the player has it (UTF-8),
  where NoX Core kept only its ASCII letters ('?' for any other, so a name with one could not be
  banned from the kick dialog). The ban list and kick votes key by the name as Unicode. Modes see
  it whole too; what they kept by the old form stays found: a co-op campaign's runner and a Deep
  Delve character saved under the '?' form are read from there (coop::olderRunnerKey,
  store.olderName). The name in the PlayerInfo the other clients get is the client's bytes as
  sent (GAME.EXE copies it whole); only a Windows-1251 host's reading writes it again.
- **Labels that don't fit their box are fitted** (noxsdl gui.cpp, Gui::fitText): a check box's,
  radio button's, static text's or button's text that the game would draw past its box (wider
  than the box on one line, or wrapped onto more lines than the box holds, over the next row) is
  drawn in the small font on one line when that fits, else wrapped in the small font when the box
  has room for its lines, else the small font's lines the box holds. Worked out once per text,
  box, font and scale, kept on the window. A text that fits is drawn as the game draws it.
- **NoX Core's own text is shown in the player's language** (noxcore/include/noxcore/strings/l10n.hpp;
  the language files in noxsdl/res/lang, the lang folder beside the program): its menus, Options,
  hosting screens, HUD additions, the map editor and the Content Editor. The language is
  noxcore.cfg's `Language = ru` (or `ko`, `en`), else the one nox.csf is in (a Windows-1251 table:
  Russian; Hangul text or the header's language 8: Korean; its common words otherwise), else the
  system's, else English; a language without a file shows English, and so does an entry whose
  English changed since it was translated. Chosen once at start (logged, with the milliseconds it
  took). Russian and Korean ship, machine-translated for now. The game's own text still comes from
  nox.csf. What crosses to other programs stays English: the map editor's history labels in an
  edit session's bytes (shown translated), the hosted server's messages, saved files.
- **An official Korean install's text is drawn** (noxsdl text.cpp): its nox.csf is UTF-16 Hangul
  (header language 8), which the game draws with its own multibyte font sets; NoX Core's faces had
  no Hangul, so every string of such an install drew nothing. Noto Sans KR's Hangul
  (fonts/NotoSansKR-SemiBold-Hangul.ttf, a subset: the syllables, jamo and CJK punctuation) is now
  the last face of each chain, after every other, so Latin, Cyrillic and Greek text draws exactly as
  before; the map editor and the Content Editor merge it into their font. Japanese (language 6)
  still has no font.
- **8-bit text from the original game shows its accents** (noxcore client/world.cpp, the lobby's
  game names and MOTD): a narrow chat line's bytes past 0x7F are Latin-1 letters (or a Russian
  install's Windows-1251), as the game widens them, where NoX Core showed U+FFFD; a game name in
  UTF-8 (a NoX Core host's) still reads as UTF-8. Display only: nothing sent changes.
- **nox.csf stored without its tags' inversion is read the other way round:** when most of its
  strings decode to nothing but U+F800 and up (plain UTF-16 under the inverted tags, or the reverse,
  as a re-encoding tool can leave it), every string is read the other way round
  (StringTable::tagsSwapped; a game hosted with it sends the text so read). The game shows such a
  file as unknown characters. Revert: none wanted.

### VD-06: Solo cinematics and briefings (noxsdl/src/cinematics.cpp)

The fades, widescreen bars, map intro, chapter / death screens and the load menu after a death
are the exe's (records, timings, levels, texts, voices, music). Where noxsdl differs:

- **The ending movie and the credits from the game:** EndGame leaves the game and the main menu
  plays movies\<Class>.vqa, then rolls the credits over the menu. noxsdl's main menu rolls the
  credits for its Credits button, but the ending doesn't go through the menu: the movie plays from the game (over
  its black, the game going on unseen) and then the credits (the same screen, text, voice and
  music) roll there, the game left when they end. Revert: leave the game first and run the movie
  and `showBriefing(0xFF, 1)` from the main menu.
- **TrackData is written at once:** EndGame's bit for the class is saved in nox.cfg when it's
  set (the exe keeps it till nox.cfg's next save).
- **The briefing and load menu are scaled to the window** like noxsdl's other 640 x 480 screens;
  the exe draws them at 1:1, centred, at a bigger resolution.
- **The screen's "client frames" run at 30 a second of real time**, independent of noxsdl's
  frame rate (the exe ran one a game frame in a solo game); their darkening is drawn per pixel
  as the exe's 16-bit saturating subtract, on 8-bit channels.
- **A fade from black always ends the map intro's black** (original_bugs.md, OB-442; the owner's
  call, 2026-11-28): first, before its record is taken (`FadeRecords::fromBlack`), so with the four
  records full the black can't stay over a drawn map. Revert: end it after the record, and only when
  there's one.

### VD-67: A black screen with nothing under way frees Escape after 5 s, and a load's is ended (noxsdl/src/screen_watch.hpp)

The exe refuses Escape (the in-game menu) while the map isn't drawn, and nothing but the game's
own calls ends that black. noxsdl watches it (issue #14: a co-op guest left black at a load,
Escape refused): in a game, the map not drawn with nothing under way (no fade, no widescreen or
bars, no briefing, load menu or message box, no movie, the map not held for its HD images) for 5 s
of the client's running time (a main thread parked for our host's save or load doesn't count):

- **Escape opens the in-game menu** from then on (still refused during a fade or the widescreen,
  as the exe).
- **A black the game's scripts didn't put up is ended** (the fades stopped, the map drawn, a log
  line): MSG_USE_MAP's, a fade to black's message, a saved game's load's map intro, or a co-op
  guest's relayed call of those. A script's own (Blind, ImmediateBlind, a chapter screen's map
  off) is left: the campaign has open-ended ones that wait for the player at a way out (Con05b /
  War05b / Wiz05b's FadeOut, Con10d / War10d's TeleportPlayer, War04a's ClearScreen; its timed
  ones are 3.2 s at most, Wiz10d's). In the campaign's normal play nothing reaches 5 s: the exe's
  behaviour unchanged there.

Revert: `Cinematics::refuses`'s `!watch_.stuck()` and the watch's `stopAllFades` in
`Cinematics::update`.

### VD-07: The main menu's Solo (noxsdl/src/menus.cpp)

The screens, their lists, questions and files are the exe's (client/solo_menu.hpp). Where noxsdl
differs:

- **No CD check:** the CD check (the game CD's kind, 2 for the full game's) always passes.
- **--save-dir moves the solo saves too** (noxsdl's option, none in vanilla): a solo game's
  AUTOSAVE / SAVE%04d / WORKING go under the folder named, as the characters do.
- **No movie:** none is played on this way into the game in the exe either (a new character goes
  from the looks screen straight to its class's first map and chapter screen).

### VD-08: The main menu's Solo Quest (noxsdl/src/menus.cpp, cinematics.cpp)

The quest chosen, the host's chat map (So_Druid), OTQuest.rul's startSoloQuest, the quest's
briefing screens (MSG_GAUNTLET 0x0C / 0x0D / 0x0E: their pictures, texts, things, colours, layout,
blinking and timings) are the exe's. Where noxsdl differs:

- **Straight to the character screen:** the exe opens the Online screen and noxworld's game list
  and presses Network, Host and the world map's So_Druid itself; noxsdl skips
  those screens and hosts the quest from the character screen. Revert: run the menus' Online
  path with those presses.
- **No expansion check:** the expansion check (the SKU over 0x24FF, else InformExpansion) always passes;
  every copy noxsdl runs on has the quest's maps.
- **The quest screens are scaled to the window** as the chapter briefings are, in noxsdl's fonts;
  the things on the start screen are drawn from their thing.bin art (ThingArt: their animation by
  the client frame), where the exe makes drawables and runs their draw functions.

### VD-09: A quest's game over, shared keys and saves (noxsdl/src/quest_windows.cpp, main.cpp, noxcore/src/client/solo_saves.cpp)

GGOver.wnd and SKey.wnd (MSG_GAUNTLET 2 / 0x18), the inventory's SharedKeyMode icon, the quest
list's key marks, the locks on quest doors, the client's quit and its keeping of SAVEDATA are the
exe's. Where noxsdl differs:

- **The two windows are centred in the 640 x 480 layout scaled to the window** (as the MOTD's),
  where the exe centres them at their size on its screen.
- **The key marks' ring** is plotted as twelve game pixels (drawCircle's own points for
  radius 2 not read), each scaled with the board.
- **The host leaves a quest at once:** the exe's host quitting saves every quest
  player and sends each its SAVEDATA before it closes; noxsdl's host goes as out of any game.
  Revert: run GameHost's questSaveAndKick for everyone in clientQuit's host branch and wait.
- **Our summon order in a kept save is 4:** a client's own Player record's (set once there,
  nothing else sets it on a client); a host's would be its server Player's SummonOrderAll.
- **No character file, no save kept:** a game joined without one (--connect without --plr) logs
  that the host's save had nowhere to go; the exe always has clientCurSave.

### VD-10: The host's Server Settings (noxsdl/src/server_options.cpp)

The in-game menu's Gameplay Controls opens servopts.wnd for the host as the exe does: the Game
page's name, game type (in a chat map), maps of the type, limits, Defaults, "Form a new game", Go
and Cancel (ServOpts.c). Where noxsdl differs:

- **A Bots tab of its own**, after Game and Server: bots the hosted game runs (noxcore's BotSquad
  joined to it over the loopback): how many of each class, the difficulty, those in the game and
  All Leave. They go when the hosted game ends. Revert: drop addBotsPage and the callbacks.
- **"Form a new game" goes to So_Druid:** the exe goes back to the chat map the host picked on
  noxworld's world map (from switchChatMap); noxsdl's Host has
  no world map yet.
- **Host and Host Quest start on So_Druid:** the exe's Host (0x2712) and Host Quest (0x2713) show
  the world map, whose click picks the chat map; noxsdl hosts So_Druid straight away. As in the
  exe (SrvNet_OnClientReady), the host's arrival in a chat map out of a quest brings the Server
  Settings up; the Sanctuary help (sanctuaryHelp) and a WOL host's connection type window that
  the exe shows first instead aren't done. In a quest the window
  isn't shown: its first load's OTQuest.rul begins the quest at once.
- **The game list's description box shuts on a press outside it (noxcpp, 2026-10-11):** the exe's
  box (serverInfoBlockCheckExp) is modal till Join or Escape; noxsdl's also shuts on a mouse press
  anywhere outside it (the press does nothing else).
- **Host Quest/Delve (noxcpp, 2026-10-11):** the game list's Host Quest button (0x2713) reads
  "Host Quest/Delve" and asks first (dlg.wnd, its Yes and No as Quest and Delve). Quest is the
  stock Host Quest above. Delve hosts Delving Mode here (server/delve_host.hpp, VD-23): a
  network character (as joining a delve server), its generated lobby, the portal's
  run; DEL_1 and DEL_LOB written in the game's maps folder and deleted when the host closes; no
  Server Settings for its host (the director picks its maps).
- **Defaults** puts back the type's limits the game began with (the exe refills the fields from
  the settings); like the exe it deletes the map's user.rul and reads its own .rul.
- **The Server tab's pages are loaded with the window**, hidden, and filled as they're shown; the
  exe makes and destroys each page's window as its tab is chosen. The Teams page's lists are
  refilled twice a second (the exe's are told of each change).
- **The General page is the LAN one** (general.wnd) on WOL too: wGeneral.wnd's connection type and
  update rate (rateUpdate: updates every 1-4 frames, MSG 0x9F to the clients) aren't
  done yet; nor nox.cfg's rate. GameHost::setNetRate has the rest (the change told, MSG_RATE_CHANGE;
  a WOL game's players flushed every `rate` frames), the rate staying 1 till they come.
- **Latency compensation** is set and announced (report.c's lines), but the host's own input isn't
  held back by it yet (ctrlevent_add_ticks: the exe's host client is in-process).
- **The message of the day** window (motd.wnd) also closes with Escape.
- **Access:** the experience limits stay hidden as the file has them; a ban is by name (the exe's
  Ban also keeps the player's serial). "Limit Clients Max Resolution" is shown in the game list
  as the exe's, which nothing enforces.
- **The game list's view of the game** (the discover's SERVER_INFO) is made anew each frame (the
  map, its mode, the name, the Access settings), as the exe makes it for each discover (GameHost
  had kept the first one: a fix).
- **Advanced...** (advanced.wnd: rule sets, spells, weapons, armour) is the exe's, its pages
  loaded with it and shown in turn (the exe makes each page's window as it's chosen). The rule
  sets are listed by their file names; the exe lists the 8.3 short names (cAlternateFileName,
  which Windows leaves empty for a name that is already 8.3, so its list shows blank lines). Save As is
  usable whenever a name is typed that isn't the map's or "user" (the exe checks the name as the
  field is left). The spell and item lists step a font height and a pixel a line, as the exe's
  draw does (the file's 16 for the spell list isn't a line height).
- **The rules are enforced by the server:** the spells a game's rules leave out can't be cast and
  the weapons and armour can't be picked up (GameHost::applyRules at each map load). In the exe
  the masks only go to the clients (MSG_GAME_SETTINGS_2) for them to keep to. The Flag is never
  kept from being picked up, even though Disable All clears its bit (1) as the exe's does.
- Not yet: a guest's read-only view and a quest's settings.

### VD-11: Hosting: the update rate to noxsdl players (GameHost::sendSubstep, MSG_NOXCPP_SUBSTEP)

A game noxsdl hosts can update noxsdl players 60, 90 or 120 times a second instead of 30: the
Server tab's General page has noxsdl's own Update Rate button (30 / 60 / 90 / 120 Hz, kept in
noxcore.cfg as ServerUpdateRate). The game itself stays at 30 frames a second:
logic, timers, scripts and every decision run on the classic frame, and each frame's state is the
stock server's (the substeps' positions are put back at the frame's start). Between frames the
server carries the important objects (players, monsters, missiles) on by their motion and sends
each identified client where those it knows are (MSG_NOXCPP_SUBSTEP 0xF2: the substep, the frame,
the objects' net codes and positions, unreliable), which noxsdl blends in at frame + k/m. One
goes every substep, the header alone when nothing it knows moved, so the client's clock keeps the
rate (Smooth Network then waits about half a frame, not one and a half: measured 17-21 ms at
120 Hz against 49 ms at 30, hosting locally). A client of level 20 or
above is told these places with their fractions (16ths of a unit: a byte more a record), and with each frame's
update its own unit's and those the update moved: drawn from whole units, a walk wobbled to either
side of its line and a stop was pulled onto the unit. The rules on both sides go by the whole units
as ever, and a stock client's bytes are the stock server's. Every game noxsdl hosts (solo and Solo
Quest too) runs at the setting, 60 unless it's changed.
noxsdl's own host runs on its own thread (LocalHost: each millisecond, the substeps as they're
due): at 60 fps a 120 Hz host had sent its substeps in pairs every 16.7 ms; now about every
8.3 ms. Its lock is its own: the SDL loop's frame never holds it up (a 200 ms frame each second
had left 215 ms gaps between the host's substeps; now 16.7 ms as ever), so a solo game's server
also runs on through a slow client frame, where GAME.EXE's one loop would wait (its map changes
wait for the client's CLIENT_READY, as a network game's do; kept so, 2026-10-14). The host's calls into its own client
are queued in order with the messages it sends it (local_host.hpp). What the server reads of its
own client between those calls (the widescreen on or moving, a briefing up, the map drawn, an
award flying, the inventory grid's room for a pickup check) is the client's view as its last frame
published it, the calls still queued guessed on top: up to a frame late, where GAME.EXE reads its
client there and then.
Between frames the important objects go k / m of the way to where the next frame takes them, but
never into a wall (the frame's own move trace, its body's radius on: they hold at their last clear
substep): their motion, or for a player walking, running or standing the next frame's own move
(predictedFrameMove: Plr_UpdateState pushes it by the state and facing the last frame left, its
new controls only steering the frame after, so a start, run or stop is shown as the frame makes
it). Nothing is carried on while the next frame moves nothing (a solo game paused, a match over,
a map's load asked for). The server reads its players' packets only in the frame, as the exe
does: what comes between frames waits for the next one. The frames
themselves are the classic ones at every rate (tested at 30 and 120 Hz with the controls coming
in between frames).
Identification: before joining, noxsdl sends the game list's extended query (00 00 F0 "NXSD")
from the socket it then connects from; a noxcpp server marks that connection (a query from that
address and port at most ten minutes before the connect, other queries in between or not: an
older one, or another port's, leaves it a stock client's, sent none of noxcpp's own
messages), a stock server drops
the query (its packet handler: no connection yet), and a stock client never asks, so neither ever sees the
message. Checked live against a stock GAME.EXE server on XWIS: the join went as usual.
Not to a game the list had from XWIS alone that answered none of its pings (a GAME.EXE host
started from Westwood Online answers no discover ping: its receive takes 0x0C only in a LAN
game): that join sends nothing before its TRY_JOIN, as the 1.2b client's (LiveSession's
`stockShaped`), and the game list sends such a host only the stock ping, its query only to a
server that answered one (ServerBrowser::pollUdp). An XWIS game chosen while its ping is still
out ("Checking...") is joined once the ping has answered or run out, or after at most 3 seconds
(identify_wait.hpp's PingWait), the "Attempting to connect" dialog and its Cancel up meanwhile;
the 1.2b client waits for no ping (only for XWIS to let it into the game's channel: VD-25).

### VD-12: noxsdl on a noxcpp server: fresh input (HeadlessClient::setFreshInput)

Joined to a server that answered its extended query, noxsdl also sends its facing, moving and
cursor as they change between its 30-a-second input frames (at most every 8 ms; one-off
controls, attacks, jumps and spells, keep to the input frames), so the server's next frame takes
the newest instead of what the client's own timer last sent: on average 35 ms from a move to the
server's frame taking it becomes 19 (test). The server's frames read them as GAME.EXE reads any
client's (only the newest of each move stands, the last facing wins); a stock server is never
sent them.

### VD-45: Hosting: map downloads to NoX Core clients of level 4 (server/map_send.cpp)

- **Vanilla:** a client without the map is sent its .nxz in 512-byte blocks
  (MSG_MAP_SEND_PACKET), one each even server frame while it has at most 2 of them
  unacknowledged (SrvNet_MapSendNextBlock and the map send pass): about 7.5 KB/s, so a generated
  area of 15 KB takes 2 s and a 300 KB map 40 s.
- **Ours:** a client that identified at client level 4 or above (lobby::kFastMapSendLevel) is sent,
  for its first two requests after each map load (later ones get the stock stream), the same file
  in the same messages, but in blocks of 1018 bytes (the most a reliable packet carries), up to 8
  of them every frame, odd ones too (64 a frame to all such clients together, round robin), while
  it has fewer reliable packets out unacknowledged than its window: 8 at the start, 20 at most
  (keeping its own packets in flight under the 32 sequence numbers its acknowledgement compares
  safely, as every NoX Core-only paced sender does: GameHost::reliableRoom, 24 for them all; a
  bulk sender such as this one leaves the last 4 to the small ones), halved to 2 at least when a frame's blocks go
  unacknowledged past 100 ms and twice the round trip (the quickest a frame's first packet was
  acknowledged, timed by the send itself; 1 s before one is), opened again as they're acknowledged
  in time (the client takes reliable packets in order only, so on a lossy link few in flight cost
  least). The transport's resends are unchanged. Measured: Estate's 49 KB over loopback between
  two noxcore.exe in 0.24 s instead of 6.5 s (a Deep Delve area's 14 KB in 36 ms); in the tests'
  pretend network 0.53 s instead of 6.6 at a 100 ms round trip, 1.33 s instead of 11.6 at
  300 ms, and quicker than the stock stream through loss and reordering too (8.1 s against 9.3
  with a seventh of the datagrams lost and a fifth reordered). A send whose player leaves stops
  there, fast or stock (VD-60, OB-163). Stock clients and NoX Core clients below level 4 get the
  stock stream, byte for byte and frame for frame.
- **Why:** generated maps download at every area change; the party waits for its slowest.
- **Risk:** none for stock clients, but a stock player in slot 30, whose download waits on another
  stream's map packets (OB-162), waits on a fast send's up to its length (only in a 31-player
  game; a hold of up to a second). A level 4 client on a slow link is sent at most 20 KB ahead,
  2 KB at the window's least, after losses.
- **Revert:** take out the `fast` branch in `GameHost::onRequestMap`.

### VD-46: Hosting: NoX Core's own messages paced within the acknowledgement's span (GameHost::reliableRoom)

- **Vanilla:** no such messages. The reliable stream's acknowledgement compares sequence numbers
  safely only within 32 of each other (OB-001, OB-410).
- **Ours:** NoX Core's paced senders add a reliable packet only while the client has fewer than 24
  out unacknowledged (`GameHost::reliableRoom`; the bulk ones fewer than 20,
  `reliableBulkRoom`), the game's own messages never held. For NoX Core clients (released ones
  too) that paces, with the same bytes: a mode's UI source and assets (to 20 out; a queue of 24
  before), nox.send (false at 24 out: send it again later) and its views (held, in order, past
  24; a client without the UI still gets them as text), its weather (waits at 24; 100 before), an
  edit session's messages (each member's outbox: a join's document goes over a few round trips,
  not in one burst), its mod files and list (to 20, leaving the live view its room; the list
  framed as a file) and its live view (at most 12 frames, its creatures cut by size).
- **Why:** past 32 out, a packet could be taken as acknowledged and dropped unsent, and the
  client's stream stopped for good. Since VD-68 (2026-11-09) our stream's acknowledgement is safe
  up to the queue's 200; the pacing is kept as it was.
- **Risk:** on a long round trip these go somewhat slower than before. Stock clients get none of
  them.
- **Revert:** the senders' room checks.

### VD-13: Hosting: the port opened by UPnP (noxsdl/src/port_mapper.cpp)

A network game noxsdl hosts asks the router to forward its UDP port to this computer (UPnP,
miniupnpc), and removes the mapping when the game ends. Where it can't (no UPnP router, the router
refusing, or behind another NAT), a centred message says so once the host is in, with the port to
forward by hand. GAME.EXE leaves the port to the player. Solo games and Solo Quest don't map.

### VD-14: Centred messages (noxsdl/src/centred_messages.cpp)

- **Sized and placed as the HUD:** the exe draws them in its default font at its resolution;
  noxsdl's line is 10 of the game's pixels tall scaled by the HUD's scale, at the exe's place in
  the view (3/4 down, less 15 scaled).
- **A player joining:** the exe prints cdecode.c:PlayerJoined for every MSG_PLAYER_JOIN (0x2D);
  noxsdl for a player the client hadn't been told of (HeadlessClient's PlayerJoined). Revert:
  print it from the message itself (serverMessageText).

### VD-15: Movies (noxsdl/src/movie_player.cpp, legal_screen.cpp)

When they play and how they're skipped are the exe's (noxcore client/movies.hpp); the VQA
frames and sound are its decoder's (noxcore video/vqa.hpp). Where noxsdl differs:

- **HD movies:** HDVideo\<NAME>.mkv beside noxcore.exe plays instead of the VQA (FFmpeg,
  hd_video.cpp); not in the stock game. Revert: remove the HDVideo folder (or --no-hd-movies).
- **Played in a window too:** GAME.EXE in a window (dxFullScreen off: render flag 0x10 set)
  plays no movie at all (the movie player skips it, the chain goes on); noxsdl plays them
  windowed and full screen alike. Revert: skip the movies when noxsdl isn't full screen.
  An HD movie is timed as its VQA (the VQHD's frame rate and count), and is played when only it
  is there (no VQA): noxsdl's own.
- **Scaled to the window:** the exe switches the display to 640 x 480 for a movie and puts the
  640 x 400 picture at y 40; noxsdl draws that 640 x 480 scaled to fit the window and centred, as
  it draws the menus (smoothly filtered). The pointer isn't drawn, as the exe hides it.
- **After a switch to full screen** (Options' Display: Fullscreen), a movie begins only 3 s later, with
  clicks and keys ignored till then: the monitor can be black a while as its mode is set, and the
  start-up's first logo played unseen.
- **Frames by the mixer:** frame n shows once the mixer has played n / 15 s of the movie's sound
  (the exe times frames by its own DirectSound buffer), and none is dropped (the exe
  drops frames only when it falls behind). The sound plays on our mixer at full volume beside the
  held music, instead of the VQA library's own DirectSound with the game's Miles device released
  ; the wait for the music to fade is at most 3 s here.
- **Start-up for automation (noxsdl's options, none in the exe):** --menu-clicks, --mouse-script
  and --screenshot go straight to the main menu (as noxsdl did before the movies); --startup
  plays the start-up anyway; --movie NAME plays one movie first; --no-movies plays none while the
  chains go on (the exe's -safe, engine flag 0x200, does that too, along with a 640 x 480 window,
  no sound and no threads; Shift held as a movie starts skips it in both); --hd-dir DIR looks for
  the HD movies and FFmpeg there. Revert: drop the options.
- **The legal screen:** its 300-frame count runs at 30 a second of time (the exe counts the frames
  it draws); 9999 shows noxsdl's version after "V:" (the exe's own version string); 9998, which
  the exe fills from eight bytes of its own file at offset 0x1C, stays empty.
- **TrackData's 0x80** (the intro seen) is written to nox.cfg once the intro ends, at once (the
  exe sets it when its start-up chain returns and saves nox.cfg at exit).

### VD-34: A summoning's spell-bar slot darkens for want of mana

- **Vanilla:** quickBarWarriorDraw darkens a slot's top by the share its spell's cost exceeds the
  client's mana, the cost read by spellManaCost's ordinary mode (the spell's byte in thing.bin).
  That byte is 0 for every summoning, which the server charges from its own per-creature price
  table instead, so a conjurer's summon slots stay bright however little mana is left
  (original_bugs.md, OB-223).
- **Ours:** for the summonings the spell bar reads the same per-creature price the server charges
  (things::summonManaCost in noxcore/include/noxcore/things/spell_ids.hpp, the one table both use;
  noxsdl/src/quickbar_mana.hpp's slotManaCost), so a summon's slot darkens and refills by the
  exe's own formula exactly as an ordinary spell's does: 15 for a Bat up to 85 for an Ogre
  Warlord. Every other spell, Charm included, keeps its thing.bin cost. The trap tray reads the
  same prices, which matters only for Summon Bomber, the one summoning thing.bin lets into a trap:
  its tray slot darkens below 30 and the slots after it are judged with its 30 paid, as the
  server charges it in a trap. Always on; nothing changes on the wire or at the server.
- **Why:** a deliberate, approved deviation (2026-10-20): the original's behaviour is an unhelpful
  bug, the slot looking castable while the server refuses the cast for want of mana.
- **Revert:** drop the isSummonSpell branch in slotManaCost (the slot then reads thing.bin's 0).

### VD-48: HD Spell FX: the poison cloud, Force Field, Reflective Shield and water drawn anew

- **Vanilla:** the spells' looks are sprites. A toxic cloud puts a GreenPuff or GreenSmoke
  animation within its reach every other frame, rising and fading. The Force Field (the Shield
  enchantment) is SphericalShieldAnim over the unit at half alpha. The Reflective Shield (its
  enchantment) is the ReflectiveShield* type of the unit's facing, an eight-frame looping animation
  of a disc of water (rings of ripples seen from the front, water seen through from behind, a
  sliver edge on), drawn at the facing's offset from the unit, behind it while it faces away (NW,
  N, NE) and in front otherwise, for as long as the enchantment lasts.
- **Ours:** Options' HD Spell FX (off by default since 2026-10-29, by decision; the More page;
  noxcore.cfg `HDSpellFX`) draws
  them as noxsdl's own shader effects instead (noxsdl/src/effects_draw.hpp, `fxdraw::spellFx`):
  - the toxic cloud as soft, billowing puffs (noxsdl/src/effects_rain.cpp, effects_puffs.cpp; the
    fx_puff shader), seen as the GreenPuffs they stand in for;
  - the Force Field as a glassy honeycomb sphere straight over the unit (noxsdl/src/effects_enchant.cpp;
    fx_barrier);
  - the Reflective Shield as the same disc of water at the screen's resolution
    (noxsdl/shaders/fx_ripple.frag.hlsl): rings of ripples running out from its middle a ring per
    loop of the game's animation, the softer light of water seen through from behind, a bright
    sliver edge on, lit by the light at the unit's feet as the sprite is. Its shape for each facing
    is the art's (noxsdl/src/reflect_ripple.hpp), drawn about the middle of the art's first image
    where the game draws it, in the sprite's place in the scene's order, so it follows the
    shield's place, facing and life as the sprite does. The 3D view still draws the sprite.
    **Off for now (by decision, 2026-10-29):** the front's ripples came out too large and too 3D
    against the original's (the back view was close); the Reflective Shield draws the original
    sprite whatever the switch (`kRippleShield` in effects_enchant.cpp) until it's reworked.
    The shader and the shapes stay in the code.
  - the Water floors (Water, and WaterNoTeleport, which has Water's tiles) at the floor target's
    resolution (noxsdl/src/hd_water.hpp, water_base.hpp; shaders/fx_water.frag.hlsl), in world
    space, in the water's place in each tile (the whole tile, or its share where edges blend the
    water in or out, as the HD floor composite mixes them), in place of the water's tiles whatever
    the image source (the pack's own water tiles included). It is made from the
    floor's own tiles (video.bag's, whatever the image source): the original's colours, murk and
    flecks smoothly upsampled with a fine grain below the texel, kept within the tiles' own range.
    The original draws only the first of the floor's six frames (FrameOffset stays 0 in 1.2b:
    vanilla water stands still); ours runs the six frames smoothly one into the next, the loop in
    4 s (`HdWater::kFramesPerSecond`). Over that murk, a water surface of our own: waves that bend
    and shade it, a sheen off them from the game's lights, a band lapping at the shore with a little
    foam, and ripples and splashes where the game's things are in the water (a creature standing or
    wading, a missile ending over it, a thing falling into it, an item turning up in it, a creature
    dying in it: water_ripples.hpp, from what the client already knows of its drawables). Off, the
    floor is drawn as ever, from whatever the image source gives (the pack's tiles where it has
    them).
  Smooth FX keeps the rest (sparks, rays, glows, lines and dots, and the smoke blast's soft dust).
  Both need the GPU renderer's shaders (greyed without). Purely what the client draws: nothing
  changes in the game, on the wire or at the server.
- **Why:** by decision (2026-10-29): the spells drawn anew get a switch of their own, apart from the
  smoothing of the original's own shapes, and the Reflective Shield joins them.
- **Revert:** switch HD Spell FX off (or `--stock-effects`, the console's `stockeffects on`): each
  is drawn exactly as the original's sprites. In code, leave `fxdraw::spellFx` unset in
  applyExtras (noxsdl/src/app_settings.cpp).

### VD-64: The solo menus, the inventory's secondary weapon and the chat's lobbies, fixed

By the owner's decision (2026-11-04), seven of the original client's own bugs, none of them on the
wire but the secondary weapon's report (MSG_REPORT_SECONDARY_WEAPON, sent less):

- **The main menu's Solo counts the numbered saves (OB-151):** the original's count looks for
  AUTOSAVE alone (its SAVE%04d checks get no number), so saves in SAVE0001-SAVE0013 without an
  AUTOSAVE couldn't be reached from the main menu. Ours counts all fourteen
  (`noxcore/src/client/solo_menu.cpp`, `countSaveFiles`).
- **The secondary weapon stays one when it's moved within the inventory (OB-156):** the original
  makes it none as soon as it's taken from its cell, the server told. Ours does that only where the
  drag ends with it dropped out of the inventory, worn on the doll or quick-clicked (used or worn);
  moved to another cell, put back or dropped on its own box, it stays the secondary
  (`noxsdl/src/inventory.cpp`, `endsSecondary` in inventory_grid.hpp).
- **A failed load says so (OB-147):** the original's save menu puts up the error box and closes it
  at once, and an AutoLoad answered Yes closes the box its failure put up. Ours closes the question
  first and keeps the error box; an answer closes only the box answered
  (`noxsdl/src/cinematics.cpp`, `loadSlot` and `dialogAnswer`).
- **The save menu can always be left (OB-148):** with no saved game the original turns Cancel
  (Quit after a briefing or a death screen) off too, so after a death with no save the menu
  couldn't be closed. Ours leaves it on; Load is still off without a save (`fillLoadMenu`).
- **AutoSave comes back (OB-149):** pressed while dead, the in-game menu's AutoSave goes grey for
  the rest of the game in the original. Ours turns it on again when the menu opens with the player
  alive, after a load (`noxsdl/src/quit_menu.cpp`, `layout`).
- **The chat warns when the one whispered to leaves (OB-190):** ours says
  WolUser.c:LostSelection (and plays 0xE2) when the last user picked for private messages leaves
  the lobby, as the original meant to; what's typed next goes to the lobby
  (`noxsdl/src/menus_wolchat.cpp`, `removeUserLine`).
- **Clicking a lobby while in none joins it (OB-191):** the original joins lobby 0 (nothing) and
  leaves "Updating channel list..." up. Ours joins the lobby clicked (`Menus::onChat`).

The decisions are in `noxsdl/src/menu_rules.hpp`.
- **Revert:** each in its place: count AUTOSAVE alone; clear the secondary at the drag's start;
  close the box after the load and after any 0x20 answer; tie Cancel to a saved game; leave
  AutoSave off; no LostSelection; join -1 from none.

### VD-66: Keys are named as the player's keyboard prints them; the spell bar shows its bindings

- **Vanilla:** keys are read by their place on the keyboard (DirectInput's codes, which nox.cfg's
  key names stand for), and named by a fixed table of a US keyboard's names. The spell bar's letters are default.cfg's A S D F G and the
  potions' X C Z whatever the bindings. On an AZERTY keyboard, the key printed A is nox.cfg's Q
  (ToggleInventory), while the bar shows "A" over the first slot, whose key is printed Q.
- **Ours:** keys still go by place, so every layout plays as the original. A key that types a
  character is named as the player's layout prints it (`InputBindings::layoutName`, by SDL's
  keymap; the rest keep the game's names), in the Controls window, the "press a key to chat"
  notice and on the HUD. The bar's slots and the potions show the key each is bound to
  (`InputBindings::slotLabels` / `potionLabels`: the control's first single-key binding; a
  combination or no binding shows nothing), so a rebinding shows there too. AZERTY's bar reads
  Q S D F G and its potions X C W.
- **Why:** by the owner's decision (2026-11-06), after a French player pressed A to cast and got the
  inventory.
- **Revert:** `layoutName` returning nothing, and hud.cpp's `kSlotKeys` / `kPotionKeys` drawn again.

### VD-83: The health bottle's key and slot take any health potion after the game's three (owner approved 2026-11-28)

- **Vanilla:** the meters' health slot, its key (QuickHealthPotion) and the controller's D-pad up
  take only RedPotion, else Meat, else RedApple, by name (guiHealthManaInit, the meters' re-pick).
  A health potion of another type (a mod's: the Hardcore Warrior pack's data makes its Yellow,
  White and Black potions health potions) is never drunk by it, nor shown on it.
- **Ours (`noxsdl/src/bottle_slots.cpp`):** those three first, in that order, as ever; then the
  first stack, row by row, of any other type thing.bin makes a health potion by its data (class
  FOOD, subclass HEALTH_POTION), found once per thing.bin (`BottleSlots::Types::otherHealth`, by
  type id). The slot shows that potion and its stack's count. Other food stays out; the mana and
  cure poison slots are as they were. Stock thing.bin has one more such type, RedPotion2 (a
  respawning red potion): a player carrying it and none of the three now drinks it by the key.
- **Why:** a Hardcore Warrior player's report (2026-11-28, on a controller): the pack's potions
  never went on D-pad up.
- **Revert:** drop the grid walk after the three in `BottleSlots::pick`.

### VD-85: A warrior's controller: D-pad left swaps weapons, D-pad right drinks cure poison (owner approved 2026-11-28)

- **Vanilla:** no controller. NoX Core's default pad layout puts the previous and next spell sets on
  the D-pad's left and right, which do nothing for a warrior (no spell sets).
- **Ours (`noxsdl/src/pad/pad_bindings.cpp` `padControlFor`, `pad_game.cpp` `padPress`):** for a
  warrior (not a multiclass one, whose bars have sets), the pad's PreviousSpellSet is SwapWeapons and
  its NextSpellSet QuickCurePoison, on whatever buttons they're bound to; the bindings and
  noxcore_controller.cfg stay as they are, so a file with the old default lines does it at once, and
  a player who bound the D-pad's buttons to something else gets that. The keyboard's keys, other
  classes and LT's layer (LT + left / right: team chat, chat) are as before. The Controller screen
  names the two rows (and the picture's callouts) "Warrior: Swap Weapons" / "Warrior: Quick Cure
  Poison" in a warrior's game, as before in another class's, and "Previous Spell Set (Warrior: Swap
  Weapons)" outside a game; the HUD's swap and cure poison prompts show a warrior the spell sets'
  buttons when they're buttons alone (`actionButtonsFor`).
- **Why:** the owner's call on a Hardcore Warrior player's report (a warrior on a controller).
- **Revert:** drop the mapping in `padPress` and the `TitleFor` / `actionButtonsFor` calls.

### VD-88: An item held while the inventory closes up is filed anew when let go (owner approved 2026-12-18)

- **Vanilla:** a dragged item let go anywhere but another cell goes back to the cell it was taken
  from; a cell that has meanwhile taken another type (the grid closed up as something else went,
  or a pickup filed into it) refuses it, and the item stays out of the grid: carried but unseen,
  and food or a potion leaves its bottle slot showing it with nothing to use (OB-444).
- **Ours (`noxsdl/src/inventory.cpp` `Inventory::putBack`, `InventoryGrid::putBack`):** refused
  there, it's filed anew as a pickup is (the first stack of its type with room, else the first
  empty cell), and food re-picks the bottle slots. Local only: nothing new is sent.
- **Why:** the owner's call on a player report of a potion slot stuck on a potion no longer shown.
- **Revert:** in `Inventory::putBack`, put it back at its cell only (`InventoryGrid::put`), for the
  mouse's drags.

### VD-87: Select Spell Set 1-5 pick a spell set directly (owner request 2026-12-17)

- **Vanilla:** a spell set is chosen with Previous / Next Spell Set, or Select Spell Set's taps (one
  tap the first set, each further tap within half a second the next).
- **Ours (`noxsdl/src/spell_set_keys.hpp`, `live_controls.cpp`):** five more controls, Select Spell
  Set 1 to 5, each choosing its set at once, with the same limits as Select Spell Set (nothing for a
  warrior, nor while all five sets are shown); Select Spell Set's next tap starts again from the
  first set. None has a key by default (1-5 stay the spell slots). Options' Input Config lists them
  under Select Spell Set; their keys are kept in noxcore.cfg (`SelectSpellSet1Key = K` ... `None`
  for no key), never in nox.cfg, which the original game also reads and would refuse with a control
  it doesn't know. A key works only while no binding, chat macro or mod hotkey has it. On a
  controller they are actions on the Controller screen (noxcore_controller.cfg), no button by
  default. Local only: nothing new is sent.
- **Why:** the owner asked for a key per spell set.
- **Revert:** drop the five controls (`spellsetkeys`) and their Input Config rows.

### VD-86: A solo save whose host inventory window doesn't match the server's writes the server's order (owner approved 2026-11-28)

- **Vanilla:** a solo save's Inventory section (plr_rwInventory) takes its things in the host's
  inventory window's cell order when the window lists as many as the host holds. A cell naming a
  net code the host doesn't hold fails the section, and with it the whole save ("Game saved." never
  shown, no save made). A window listing one code twice while another thing is missing writes
  that thing twice and loses the other.
- **Ours (`player_save.cpp` `writeInventory`):** the window's order is kept only when it lists
  exactly the things held, each once. When it lists as many but not the same ones (a code not
  held, a code twice), the things are written in the inventory's order, as when the window lists
  fewer, and the log says so: `save: the host's things written in the server's order: ...`, with
  the window's codes not held, the codes listed again and the things held but not listed. A
  window listing fewer or more is unchanged (the inventory's order, nothing logged).
- **Why:** the owner's call on a Hardcore Warrior report: saves failed for good once the host's
  window and the server disagreed. The window's order is only where things sit in the grid.
- **Revert:** in `writeInventory`, take the window's order whenever its count matches and fail the
  section on a code not held.

### VD-102: The cloak is always drawn over the other armour

- **Stock:** facing down-left, down or down-right (AnimDirs 6-8), the cloak is drawn first, under
  the other armour, except in RUN, AXE_STRIKE, HAMMER_STRIKE and RAISE_SHIELD. Otherwise it's drawn
  after the other armour.
- **Ours (`playerLayers`, noxsdl/src/player_art.cpp):** for players and NPCs, the cloak is always drawn
  after the other armour, in every animation and direction. Shields keep their usual place: facing
  AnimDirs 0, 3, 6 or 7 a shield is drawn after the cloak. Weapons keep their order too.
- **Why:** an original bug (original_bugs.md, OB-453): under the other armour, a tunic, breastplate or
  robe hid the cloak's collar.
- **Revert:** in `playerLayers`, draw the cloak before the armour loop when facing AnimDirs 6-8 and
  `order` isn't RUN (6), AXE_STRIKE (35), HAMMER_STRIKE (39) or RAISE_SHIELD (40), and skip the
  later drawing of the cloak in that case.

## Sound (no effect on the wire)

The engine's logic is the exe's; these are where the output differs.

### VD-16: Sound output

- **Mixing:** float mixing at the device's rate with cubic resampling, instead of Miles' 16-bit
  mix at 22050 Hz; each channel's gain glides across a render block rather than stepping when
  a ramp moves, and a soft knee above 0.8 rounds off what would clip. Miles' 127-step volume
  and pan become continuous. Revert: none needed for behaviour; the levels are the same.
- **Pan:** Miles' pan law isn't documented; noxsdl uses a balance (centred, both sides at full
  volume; one side falls off as the other stays full). Revert: `balance()` in mixer.cpp.
- **Timing:** server sounds are held until the render clock reaches their frame, so they line up
  with the interpolated drawing (Smooth Motion's delay, about 50 ms, after they arrive). With Smooth Motion
  off they play as they come, as vanilla does.
- **Sample cache:** Miles' 1 MB cache and the eviction of lower-priority sounds when it fills
  aren't copied; decoded samples stay while they're used (a 64 MB budget).
- **Server options changed:** the ServerOptionsChange sound isn't played for a session's first
  game settings (vanilla compares with the game list's copy, which matches anyway).
- **CD fallback:** music and speech are read from the game folder only; vanilla also tries the
  CD, and pauses the music for speech when both stream from it.

## Client: screenshots and gamma (no effect on the wire)

### VD-17: Screenshots and gamma

- **Screenshots (F12):** the game names them nox1.bmp, nox2.bmp... from 1 again each run, writing
  over earlier ones; noxsdl takes the next number not yet used.
- **Gamma (Insert / Delete):** the game set the display's hardware gamma ramp; noxsdl draws the same
  ramp over the finished frame with a shader (GPU renderer only; without it gamma has no effect).
  It keeps the level in noxcore.cfg, starting at 1 (no change), and doesn't read nox.cfg's Gamma:
  on today's Windows the original's ramp often did nothing, so players' files carry levels that
  would brighten everything here (seen: menus too bright for a player).

## Server

### VD-18: A change of the game's mode sends the settings at once

- **Vanilla:** MSG_GAME_SETTINGS goes at a join, at a console "set" (mainloop's
  SrvNet_BroadcastGameSettings after gameSettingsUpdated) and at the game's
  reset; a quest begun (startSoloQuest's countdown, game flag 0x1000) sends none before it dresses
  the players (MSG_PLAYER_RESPAWN), and the host's own client, in the same process, reads the
  flags as they are, so it puts on the quest's weapon (Cli_ResetPlayerDefaultOutfit).
- **Ours:** noxsdl's host client is a separate client that knows the flags only from the
  settings, so GameHost::tellModeChange sends them to every player before a frame's other news when
  that frame changed the flags (& 0x7FFF0). Without it a conjurer's quest bow wasn't drawn till
  it was put on again. Revert: make GameHost::tellModeChange record the flags without sending.

### VD-19: An important message to everyone reaches only those in the game as it's queued

- **Vanilla:** a Net_QueueImportantEx node to everyone (0xFF, or 0x80 | a player's index) is kept
  till each player in the game when it was queued (g_playersInGameMask) has it, and
  netImportant sends it to any ready player that hasn't had it:
  a player that came in (INCOMING_CLIENT) after it was queued gets it too if, at its CLIENT_READY,
  the node still waits on another (one slow to ack; after a map change, one still loading).
- **Ours:** it's held for (or sent to) the players in the game as it's queued, and never sent one
  not in yet (GameHost::sendImportantToAll): the same whenever the others ack before the newcomer's
  ready, and without depending on their timing.
- **Revert:** keep each message to everyone with the players it waits on, and send it at a
  CLIENT_READY while one of them hasn't had it.

### VD-20: The host's own player is known by its client's address

- **Vanilla:** the host's own player is index 0x1F, its client in the same process: it isn't sent
  MSG_UPDATE_GUI_GAME_SETTINGS (Plr_CreateFromJoinData) nor a new MSG_RATE_CHANGE
  (0x9F), and while it loads a map (game flags 0x900000) the main loop doesn't tell the Server
  Settings window's changes.
- **Ours:** noxsdl's own client is a network client with a slot like any other; noxsdl tells the
  host its game socket's address (GameHost::setHostPeer), which stands for 0x1F there (and a solo
  game's slot 0x1F as before). MSG_GAME_SETTINGS (0x9F too) still goes to it (above).
- **Revert:** none needed while the host's client is a network client.

### VD-21: A map that fails to load reloads the current one

- **Vanilla:** the map load failing (the map missing or corrupt) sends MapAccessError to everyone,
  shows the MapCorrupt dialog and ends the game (Game_SetContinueMenuOrHost(0); the tick returns
  before its end).
- **Ours:** GameHost::loadNextMap loads the map that was running again, so a dedicated server keeps
  going (kept so, 2026-10-07).
- **Revert:** end the game in loadNextMap's failure branch instead of reloading.

### VD-22: The map vote (server/map_vote.hpp, GameHost::voteFrame, MSG_NOXCPP_MAPVOTE)

- **Vanilla:** a finished match waits 10 s (300 frames) and loads the map cycle's next map (or
  the same one); the players have no say, and a running match never changes map unless the host
  or a sysop loads one.
- **Ours (on unless switched off: the General page's Map Vote, noxcore.cfg's ServerMapVote;
  never in a quest or a solo game):**
  - At a match's end, with the map cycle on, the server picks up to four of the cycle's maps for
    the game's mode (its next first, the map just played left out), or of all its maps for the
    mode when the cycle lists none for it (fewer than two to pick from: no vote). With the cycle
    off no vote comes up by itself: the same map again, as stock. It announces them in chat as numbered
    lines. Players vote by saying a number; noxsdl players also see a window with each map drawn
    from above (noxsdl/src/map_thumbnail.cpp, map_vote_window.cpp) and click one; an arrow at
    the window's top right folds it to its title line (at the top of the screen) and back. The vote runs
    20 s: the game-over wait is held till it ends (Server::holdGameOver), then the map with the
    most votes is loaded (a tie goes to the first listed; no votes, the cycle's next as stock).
    While that vote holds the match's end, connects are taken and the clients updated, with the
    transfers (GameHost::endVoteHolds; stock refuses connects and sends nothing in its 10 s): a
    client joining or loading then gets in and sees the vote, not a black screen till the next map.
  - In a match any player can call a vote: a stock one by saying "?MapVote" (in any case), a
    noxsdl one with the in-game menu's Vote Map (MSG_NOXCPP_MAPVOTE kCall): 30 s, and the map
    changes at once when more than half the players pick the same one.
    One can be called once every 5 minutes, from the last one called, whatever came of it (the
    refusal says how long is left); a match ending closes it.
  - On a chat map (no match ends there) a called vote offers the other chat maps, the So_ social
    maps, and the game stays a chat game.
  - noxsdl's in-game (Escape) menu: its Vote button is "Vote Map" where a vote can be called,
    which sends MSG_NOXCPP_MAPVOTE kCall. The server tells identified clients whether one can (the vote
    on, not a quest: MSG_NOXCPP_MAPVOTE sub 3) at the join and whenever it changes; elsewhere,
    stock servers included, the button stays off (the stock kick vote isn't done).
  - The number and "?MapVote" lines are still relayed as chat. Stock clients see only chat lines;
    noxsdl clients that identified (the extended query) also get MSG_NOXCPP_MAPVOTE (0xF3: opened,
    the tally, closed) and call and vote with it alone: their chat is only chat (the chat
    commands are the stock client's).
- **Revert:** Options::mapVote = false (or the General page's box off).

### VD-23: Delving Mode (server/delve*, MSG_NOXCPP_MODE_F4)

- **Vanilla:** no such mode. A quest shows its rules, stage and results screens and sends each
  player its quest save at a level's end.
- **Ours (a delve server only: noxsdl's Host Quest/Delve, VD-10):**
  - Generated quest levels from a chat lobby: a run of acts, each a map of rooms with forks
    between them, the party choosing its way as it goes.
  - GameHost::Options::questScreens off: a quest map starts faded in (MSG_FADE_BEGIN {1, 1}) with
    no MSG_GAUNTLET 0x0E / 0x0D / 0x0C. questSaves off: no quest save is sent (the players play
    their network characters, which a stock client would overwrite with it).
  - noxsdl players that identified get the run's map (MSG_NOXCPP_MODE_F4 0xF4: the acts done, the
    act under way and where the party is, its fork's two acts) at their join and with each level
    made, and see it behind a MAP button left of the meters (modes/delve/ui/delve_map_window.cpp).
    Stock players are told the same in text lines.
  - A thing of a map's carried into the next one (a picked-up potion, a chest's armour, a staff)
    keeps its number there, as the exe's keep their NetCode across the switch: the new map's thing
    of that number takes a fresh one at the load (its map number still names it), so the holder's
    client sees no change and keeps its inventory window's secondary weapon and quiver. Only if the
    number were taken all the same (a guard, not expected) is the thing numbered afresh and its
    holder's client told MSG_REPORT_DROP for the old number, then MSG_REPORT_PICKUP /
    _MODIFIABLE_PICKUP, _ITEM_HEALTH, _CHARGES and _EQUIP for the new (Server's load, after the
    carry). It runs at any server's map change (solo, quest or network game).
  - Multiclass for noxsdl players (GameHost::Options::multiclass, on for Delve; a player whose
    client identified with the extended query, PlayerControl::multiclass): any class's spells,
    abilities and guides learned (books) and used, any class's weapons and armour
    (Items::classMay), a conjurer's mana and a warrior's strength (applyStats: a weapon's or
    armour's strength wanted, and a weapon's damage over it, a warrior's), its abilities in a
    book of their own (abilityLevels: a warrior's are
    spells 1-5's levels in the exe). Told the client with MSG_NOXCPP_MODE_F4 kMulticlass at each
    CLIENT_READY; noxsdl then shows one book and bars of spells and abilities (an ability's id
    tagged). Stock clients' players play their classes exactly as stock; nothing reaches a .plr.
  - Alert monsters (GameHost::Options::monstersAlert, set by hookDelveHost): a delve's
    monsters look for enemies all about them, as an ALERT one does (Monsters::look skips its
    "in front, the cosine at least 0.5" test). Same reach (a quest's 640), same line-of-sight
    check, same look timing. They notice a party coming in from the side or behind at once,
    instead of when it crosses their front. A map can't ask for it: spawnFixup takes a placed
    creature's ALERT bit from its type, as the exe does. Off in every other game.
  - Records (DelveRecords, a delve_records.txt kept only where the dedicated servers keep their
    leaderboard; a game hosted from noxcore.exe keeps none): each run's deepest level, party and classes, filed as the run
    ends. Passing the deepest on record is told to everyone. "?record" (also "?records" or
    "?deepest") in chat lists the top five to the one who asked (a stock client's line is
    taken, not relayed). noxsdl gets the top ten as MSG_NOXCPP_MODE_F4 kRecords: a "TOP" button
    in the lobby, and the record to beat on the run's map. The lobby has a records board in its
    middle (SignShop01, the game's largest sign; its own text is a string id, so it can't show
    the table): a player coming within 100 of it is told the top five in chat lines, at most
    every 20 s, not again while it stays there.
  - A fallen party (every one at its quest's game over): the run ends three seconds on. Each
    one's things and gold are gone, and its spells, abilities and guides are cut back to its
    class's first (startQuest's grants; revokes told). Then it's back to the lobby, where its
    respawn gives it its class's clothes again (playerMakeDefItems). In the stock quest a
    game over is answered and played on.
  - A fresh seed for every run after a server's first (DelveDirector::runSeed_).
  - Campfires (DelveDirector::runCampfire): no heal (levels heal between them); each player by
    the fire strengthens one known spell a level, free, once there, to 5 (past a quest's 3;
    not a quest's once-only spells, nor a group's members, which rise with their head). A
    noxsdl player picks from a window (MSG_NOXCPP_MODE_F4 kCampfire to it, kUpgrade back: 0xF4
    now goes client to server too, identified clients only). A stock player is told the
    spells in numbered text lines and answers with a number in chat; GameHost::Options::onChat
    takes that line, so it isn't relayed. The new level goes to the client as
    MSG_REPORT_SPELL_AWARD. It's celebrated with the level-up sound (0x386), a LevelUp glow and
    a rain of coloured sparks (MSG_FX_BLUE/YELLOW/CYAN/VIOLET_SPARKS) for 2.5 s.
  - Barrels and crates (DelveDirector::runBarrels): a stock one breaks with nothing inside
    (CreateObjectDie). A delve's each roll as the level starts: low loot one in three (a reward
    marker of weapons, armour, gold and potions two stages down), a small first-tier creature one
    in seven, a gem one in sixty. Given where it broke.
  - Elites (DelveDirector::makeElite): from depth 4 a fight's few monsters (one every three
    levels deeper, three at most), an elite room's champion, a lone champion and a guardian from
    act 2 get traits: Swift (Hasted), Vampiric (Vampirism), Reflective (ReflectiveShield), each
    for good; Tough (half again its health); Regenerating (a fiftieth of its health a second).
    Told to everyone with the level's line. Each fight elite carries a reward.
  - Mysteries: a room of their own, rolled as the level's made: a stash (two potions), a purse
    (a little gold), a healing shrine, a mana obelisk, a skirmish (three or four of the tier below
    and a small find), 16% each; a campfire (as above) or a lone champion (three times its health,
    a reward three stages up dropped as it dies), 10% each. A campfire mystery only on a way with
    no mystery before it.
  - An act's rooms: any way through it meets one shop at most and two campfires at most (row 5's
    and a mystery's).
  - Blessings (DelveDirector::runAltar, runBlessings): every act has a blessing room (an altar,
    DunMirAltar1), one at most on any way. Each player at the altar takes one of three blessings
    for the rest of the run, once there: Vigor, Wisdom, Might (a quarter more health, mana or
    strength each time: stacks), Swiftness (Hasted for good), Thirst (Vampirism for good),
    Warding (ProtectFromFire, ProtectFromElectricity and ProtectFromPoison for good), Renewal (a
    fortieth of health and mana back every two seconds), Fortune (10 + 5 x depth gold at each
    level's start). Wisdom only to casters, Might only to fighters (multiclass both). A raised
    number put back by the class's (a respawn, a new map) is raised again; health and mana go to
    the client as MSG_REPORT_TOTAL_HEALTH / _MANA. A noxsdl player picks from three cards
    (MSG_NOXCPP_MODE_F4 kBlessing to it, kBless back). A stock player is told them in numbered
    lines and answers with a number in chat (taken, not relayed); "?blessings" lists its own.
    Celebrated as a campfire's pick. The run over (a fallen party, or back in the lobby), the
    raised numbers go back and the enchantments come off.
  - Bonus objectives (DelveDirector::runObjective): a fight from depth 2 has one, told after the
    level's line ("Bonus: ..."): Purge (slay every monster that was there with the party's
    first in, a charmed one counted), Hunt (one of them made an elite of two traits, the
    quarry), Seals (three OrbPoolWithOrb placed, first in the side rooms; one of the party
    within 45 breaks one: it's turned off, MSG_DISABLE_OBJECT, drawn as the empty pool,
    ForceOfNatureRelease's sound), Swift
    (through a gate within 60 s + 10 s a segment: 20 + 10 x depth gold each, paid as the next
    level opens). Done: a reward marker's find a stage up at each one's feet (Swift: the gold).
    Progress is told in text lines; noxsdl draws it beside the MAP button (MSG_NOXCPP_MODE_F4
    kObjective, its clock counted down on the client).
  - Bot bosses (DelveDirector::runBotBoss): from act 2, half the guardians are a champion
    played by a bot of a random class (bot::NetBot in the server's process, joining over
    loopback UDP; the server loops pass the director their port). It's let into the locked game,
    taken out of observing, never quest-active (no lives, no part in the quest's exits, tallies
    or difficulty), put on a team of its own ("Champion": isEnemy makes it the party's foe,
    every client told by MSG_TEAM_MSG), set in the arena with its class's gear, spells (Death Ray
    from act 3) or abilities, health one and the act's number times, a caster's mana three
    times. Its level has no monsters (they'd be its foes too). Fallen, it's kept down (its
    questGameOverAt set) and quits three seconds on; the gates open as a guardian's. Not in
    within 20 s: the monster guardian stands in. It has no "[BOT] " prefix (a champion's name).
  - A wiped party's quest game over cleared as it's sent back and as a run begins.
  - Difficulties (DelveDifficulty, chosen in the lobby by "?difficulty <name>", a name's start
    enough; a run keeps the one it began with): Adventurer (as above), Veteran (monsters' health
    and count x1.25, elites from depth 3, one more every 2 levels, 4 at most), Nightmare (x1.6
    health, x1.5 count, elites from depth 2 of two traits, 5 at most, a champion or guardian a
    trait more, bot bosses play hard), Oblivion (x2.2 health, x1.75 count, elites every level
    from depth 2, 6 at most, as Nightmare's otherwise). Told in each level's line; records file
    it; a lobby sign says how.
  - Raised health kept (DelveDirector::keptHealth_): the difficulty's, Tough's and a
    champion's or guardian's health is put back within a second where the quest's rescale
    (questRescale, as the party's size changes) set an unhurt creature to its stock health
    The rescale itself is unchanged.
  - GameHost::Options::onChat sees a noxsdl player's lines too (Delve's "?" commands: ?record,
    ?blessings, ?difficulty; a campfire's or altar's number). The map vote still reads a stock
    client's chat alone.
  - Optional, off by default (setUpDelveHost's conjurers; the stock client keeps the quickbar
    of the class it joined with, so its spells there show "No Icon", and books follow the forced
    class): every player a conjurer in a run (GameHost::Options::forceClass 2), whatever its
    character: as the run begins (startQuest,
    before the class's start: Charm, Lesser Heal, a Bow) its class becomes 2 and its MSG_NEW_PLAYER
    goes to everyone again (GameHost::syncClasses; the stock client takes its own class from it:
    meters, book, bars, what it may wear: CliNet_OnPacket 0x2D), ahead of the next map's
    MSG_USE_MAP. Only in a quest without quest saves (forcedClass): the lobby isn't a quest, and a
    stock client leaving a non-quest network game writes its .plr's spell bars under its class
    (Game_FinishQuit), so there each keeps its own; back in a game with none forced (the lobby),
    its own class again (what the class can't use taken off, kept). Nothing of it reaches a .plr:
    quest saves are off and a stock client saves none on leaving a quest.
- **Revert:** don't run a delve server; questScreens / questSaves default on elsewhere.

### VD-24: Undead Tide (server/tide*, MSG_NOXCPP_MODE_F5)

- **Vanilla:** no such mode.
- **Ours (a tide server only: noxsdl's Host, as Delving Mode's):** a quest of one generated arena (UTD_1,
  written anew each run) from a generated chat lobby (UTD_LOB), hosted as Delving Mode's is
  (questScreens and questSaves off, its creatures alert: see above). The game's rules play on as
  stock; the director (TideDirector, outside the frame, as Delve's) only drives them:
  - Nothing to use by hand: as a player's unit first stands in the arena, its book, abilities and
    guides are emptied on the server (a cast or an ability by hand refused), but nothing is revoked
    on its client (since 2026-10-19: a revoke takes the spell off the client's bars, and the lobby
    is a network game without the quest flag, so GAME.EXE's Game_FinishQuit (and noxsdl's) writes
    the client's sections, the bars among them, into the .plr on quit: the bars were saved empty).
    Every weapon, wand and quiver it holds is deleted (a respawn's outfit gives a warrior a sword again: taken
    each frame). Worn armour stays. No bare-handed punch either (World::noBareHands: the Action
    with nothing in hand starts no attack, as in a chat game).
  - No extra life: its quest lives 0 at the run's start (QuestGameStartingExtraLives is 2); one
    that leaves and comes back mid-run gets its own lives again (an ankh's kept, no fresh ones).
    Out of lives (the quest's game over) it's out of the run: one that answers the game over's OK
    and comes back is put to observing again (Plr_GoObserver) till the run ends. A stock quest
    plays on with fresh lives.
  - Auto-weapons, kept in the director's own table (never in the player's records), fired by the
    server with the player as their source, whatever state the player is in (stunned, held...):
    a blow all round the player (Fight::attack as a war hammer's area, the loadout's damage, type 0
    with no weapon, a pairing no stock blow makes; yellow sparks, MSG_FX_YELLOW_SPARKS, where it
    lands); stock spells cast at the loadout's level as their power, the caster not knowing them
    (Spells::cast, its facing turned to the foe for the cast alone): Fireball, Death Ray, Meteor,
    Fist of Vengeance and Toxic Cloud at the nearest foe, Pixie Swarm and Earthquake about the
    player, Force Field (Shield) on it while foes are near; one fist and one meteor of its own at a
    time (none cast while the last falls, so the spell's "TooMany" refusal is never told);
    Multishot one more cast at the next nearest foe every two levels; Magic Missile
    (Spells::cast at the loadout's level as its power, the caster not knowing it; its own count
    in the air holds; each missile after the director's chosen foe, where Spell_CastMagicMissile
    takes the one under the player's cursor or the nearest to the cursor); arrows (an
    ArcherArrow made as a bow looses one, no bow or quiver, two, one more a level and one a
    Multishot level, fanned 8 apart; their harm the arrow's by the player's strength); Force of Nature's
    ring (since 2026-10-12): not DeathBalls but MagicEnergy sprites (a plain looping animation: a
    DeathBall's client draw, DeathBallUpdateDraw, sprays sparks each frame and buried the screen),
    up to five (the level; strength past five, Multishot's, turns it faster), placed each frame
    about the player for 4 s, out of their harm's reach of it; each harms as a DeathBall would, by
    the director (Missiles::damageAt from it, DeathBallNearbyDamage of crush out to
    DeathBallOutRadius, from 10 frames on, the player spared, the kill the player's by its owner).
    Being no DeathBalls, DeathBallUpdate's cancel and a Counterspell pass them by; World::heldBalls
    (the earlier rings' exemption) stays empty.
    Each hostile auto-weapon ends invisibility and the map start's invulnerability for
    good, as the stock hostile cast and an attack do (a timed invulnerability stays).
  - The tide: creatures of the biome made (CreateObject) just out of each player's view on a clock,
    their sight 450 (as a map's MonsterXfer may set it). Their health set by the director: the
    tide's own monster.bin's quest health (without the quest's multiplier) a quarter more
    each minute and more late (below: harder throughout); an elite's and the dawn's guardian's the
    network game's, 20% more a minute from the second; 40% more a player in play past the first;
    kept so: the quest's rescale at a change
    of the party's size (questDifficultyTick) is undone for them. The waves each
    minute from the second (middling creatures till the fifth minute, then hard ones); from the
    third, an elite with each, one a player: stock enchantments for good (Hasted, Vampirism, a
    reflective shield, more as the run goes on), three times the health (to five by minute 20);
    slain, a CryptChest
    (ChestCollide: a touch opens it), whose opening gives the player nearest it a free pick. The
    dawn's guardian (the biome's worst: a Lich Lord in the Crypt...) two minutes before dawn
    (TideDirector::Options::bossSeconds; at dawn with dawnWins off), six times the health (three more a player past the
    first), Hasted and Vampirism; slain, the party goes on to the next stage (below). One
    not fighting nor seeing an enemy is sent at the nearest player every 1.5-2 s as a map
    script's Walk sends one (Report + FAR_MOVE_TO); one left 1600 behind deleted. The slain's
    bodies are deleted 3 s after they die (a zombie that got up joins the tide again).
  - Soul gems: a BlueOrb / GreenOrb / RedOrb (lights, not items: no one can pick one up) made
    NO_COLLIDE where one dies, drawn to a player within 70 (more with Magnet) and gone into its
    XP; 2 minutes at most, 400 on the ground. Now and then an Ankh (AnkhCollide's life, as
    stock) or a piece of armour (a fresh RewardMarker of kind 0x10, the quest's own tables); one
    piece in three charmed, told to everyone ("A warded Leather Helm lies there..."), its effect
    the director's while it's worn by a player in play: Warding casts Shield on it every 20 s (the
    stock spell, power 3), Repulsion throws the tide within 140 off it every 8 s (applyForce 60,
    MSG_FX cyan sparks). The item itself stays a stock one.
  - A caster's mana is its XP bar (2026-10-12: the stock client has no window of the
    run's): set each frame to its most mana x its XP / the level's need, so the mana tube fills as
    soul gems come in and empties at a level up; told as any mana change (MSG_REPORT_MANA). Nothing
    in a run spends mana. A warrior has none (the stock client draws it no mana tube).
  - The damage players take: the quest's multiplier (World::questDamage, PlayerDamage's) set by
    the director each frame of a run, 15% at its start to 100% at dawn, a fifth more each stage
    past the first (the quest's own is 50% at
    stage 1: a network game's creatures hit hard, a zombie 20 every 10-30 frames).
  - Levels (the director's, not the player's: Player->Level and its XP stay as stock): each one
    offers three picks as a text line to a stock player ("Level 3! Say 1-3: ..."), answered by the
    number in chat (GameHost::Options::onChat takes the line, not relayed); to a noxsdl player as
    MSG_NOXCPP_MODE_F5 kOffer instead (no line), answered by a click or a key in its window, sent back
    as kPick (GameHost::Options::onTideMessage, read from an identified peer only, for the offer
    open now: a pick naming another offer's level is dropped), or by the number in chat all the
    same; unanswered 10 s, the first taken. A level up makes the player invulnerable 3 s and gives it a fifth of its health
    back, with the level-up sound and a LevelUp glow. The picks: a weapon's level, a new weapon of
    the player's class's (tideWeaponClasses), a passive's level. Vitality raises its most health
    (MSG_REPORT_TOTAL_HEALTH told; put back on after a respawn's numbers), Recovery heals it a
    little each half second, Haste shortens the weapons' waits, Magnet draws gems from farther,
    Multishot adds arrows, balls and casts, Wisdom adds XP. "?tide" / "?me" tells a player its
    loadout.
  - The second set (2026-10-12): 25 more auto-weapons (37 in all, 12-15 new for each
    class), a table in tide.cpp (its classes, spell, aim, reach, enchantment, waits). Stock spells
    cast as the first set's (Spells::cast, the player not knowing them): Burn, Ring of Fire
    (Cleansing Flame: one ring of its own at a time, so the spell's "TooManySpells" is never told),
    Confuse, Fear, Freeze, Slow, Stun, Blind on the nearest foes not under it yet, never the night's
    guardian (Stun the light foes it can hold first: a heavy one is only slowed); Poison and Meteor
    Shower on the nearest; Shock and Vampirism on the player while it's without them; Inversion and
    Turn Undead about it; Doom (Death) on the strongest foe near, never the night's guardian.
    Firewalk is in the table but no class's pick (its stock flames are nobody's and burn the
    party). Only a hostile spell (flag 0x20) ends the player's invisibility, as a stock cast by a
    user, and none while the Invisibility pickup's time runs. The director's own: Shockwave (the tide within reach thrown back by applyForce and
    hurt, impact), Gather (drawn in), War Cry (Held), Harpoon (the nearest foe set at the player's
    side, not the guardian, and hurt), Cleave (a wider sword blow that throws the struck back),
    Crossbow (an ArcherBolt at each of the nearest foes, loosed as a crossbow's); a stock Push or
    Pull would move every player within 600 too. Summonings (Wolves, Bear, Will-o'-wisps):
    summonAt (a stock summoning's end) near the player, its creatures (the player's creature list
    told), four at most in all counted by heads (past the stock control's limit, which counts sizes
    under 5: two wolves, or one wisp), brought back as they fall; the bear a BlackBear, from level 3
    a Bear.
  - Pickups: stock items (potions, Meat, amulets, a CrystalBall, Ruby /
    Emerald / Diamond) dropped by the slain (an elite's 40%, the guardian's always, the rest by
    their worth), NO_COLLIDE, their PICKUP the stock trap's (a thing given only to its owner: none,
    so no hand takes them), Meat made no Food (no creature eats it), and used at once by the
    player in play touching one (within 30), gone a minute on, 25 on the ground at most: health
    back, a cure, Haste, a Force Field (Shield), Vampirism, Invisibility, Invulnerability (6 s),
    every weapon ready, every soul gem's worth drawn in, a blast (150 impact within 350), the tide
    frozen or afraid about the player, XP. Armour drops only what a class in the run may wear
    (modifier.bin's CLASSUSE; drawn again up to six times, else none).
  - More creatures a biome: the same low ones, a fourth or fifth middling and hard one, the hard
    sprinkled into the trickle from the sixth minute (3% a minute, 25% at most), and specials
    (stock creatures of their own ways, each with its monster.bin entry and a way to harm:
    spellcasting wizards, beholders, wisps, mimics, albino spiders, urchin shamans, cherubs) in a
    group (up to four) about each player every 40 s from the third minute, told to everyone.
  - Harder throughout (2026-10-12): the tide's health
    x(1 + 0.25 m + 0.015 m^2) at minute m (12x by minute 20), elites' and the guardian's 20% more a
    minute, 40% more a player past the first; the trickle every 1.5 s from minute 8, 1 + 2m/3 at a
    time, 8 + 10m about a player; waves up to 5 a player; elites 3x health rising to 5x by minute
    20; the guardian 6x (+3x a player); the players' damage taken (World::questDamage) 15% at the
    start to 100% by dawn.
  - Stages (2026-10-12): the guardian's fall doesn't end the run: the tide breaks (no
    more creatures, those standing invulnerable) and 8 s on the arena's map is written again in
    another biome (the same one with TideDirector::Options::biome set) and loaded through the quest (World::exitTo, as Delving Mode's floors), the
    party's runners kept (levels, weapons, passives, kills), those out brought back (their game
    over cleared, back in play, no extra life), the clock anew. Each stage past the first: the
    tide 60% tougher and a quarter more of it, elites from the first minute with a trait more,
    the players' damage taken a fifth more (World::questDamage 4 at most). The quest's rejoin after
    a load (questFrame's, run every frame once past in the exe) is made the load's one-off: the
    director puts its clock away once it has fired, so the run's watchers stay watching. The run
    ends only when the tide has taken everyone
    (its record and results the stage's, the whole run's time). MSG_NOXCPP_MODE_F5 kHud and kResults
    carry the stage as a last byte (an older noxsdl stops before it).
  - Changes of 2026-10-12: no ankh drops at all (no extra lives but the shrine's); the
    night's guardian comes at dawn and only its fall carries the party on (Options::dawnWins off:
    dawn alone no longer ends the stage; a guardian left 1600 behind is set back near the nearest
    player, one gone another way comes again); the arena's scenery (immobile or obstacle things of none of the
    working classes, with no collide of their own: DefaultCollide, NoCollide, AudioEventCollide or
    none) NO_COLLIDE as the run begins, so nothing snags the players or the tide; fewer
    lights and effects: a soul gem falling within 80 of one on the ground is merged into it (its
    worth added, a Blue / Green / Red Orb by the sum), at most 150 on the ground, and one pixie
    swarm and one toxic cloud of a player's at a time (as its fists and meteors); Force of Nature's
    ring drawn as MagicEnergy sprites, not DeathBalls (above).
  - A difficulty (Delving Mode's four and numbers: Adventurer, Veteran, Nightmare, Oblivion):
    the tide's health x1 / 1.25 / 1.6 / 2.2, its numbers (the trickle, its cap, the waves) x1 /
    1.25 / 1.5 / 1.75, elites from minute 3 / 2 / 2 / 1, one more elite trait from Nightmare.
    Set in the lobby by anyone's "?difficulty <name>" (told to everyone; "?difficulty" alone tells
    it; refused once the run has begun), or by a noxsdl player's answer at the gate: a noxsdl
    player stepping on the lobby's gate is asked (MSG_NOXCPP_MODE_F5 kAsk) instead of beginning the
    run, its answer (kChoose) setting it and beginning; walking off puts the question away, and one
    left on the gate unanswered 15 s begins it (an older noxsdl knows no question); a difficulty
    change re-sends the open questions. A stock player on the gate begins at once. On Oblivion the
    first hard wave (its elite) comes at the first minute, not the second. Back to Adventurer after each run; filed with the run's
    record and shown on the board ("on Nightmare").
  - The players' own characters are never written (questSaves off, as Delving Mode's): beyond the
    server's own saves (the quest's level-won save, the 30 s game-over kick's), a client's request
    on quitting or Save (MSG_REQUEST_SAVE_PLAYER 0xC1), in a run or in the lobby (a chat map, where
    the in-game Save is enabled), is answered with an 8-byte SAVEDATA (GameHost 0xC1 case, whenever
    questSaves is off), under the 700 bytes GAME.EXE's client save handler (and noxsdl's keepSaveData) refuse
    without writing, so the .plr stays as it was and the client leaves as after a save (it shows
    "Wol.c:WolApierror" a moment). Stock, the server sends the unit as it is, which here is the
    mode's stripped one: it was written over the player's character (reported 2026-10-11).
  - A player's run is keyed by its WOL account and player name ("account/name"; the name alone with
    no account): two players of one name on different accounts have their own.
  - Revive shrines: a while after a player falls for good (60 s; again after each use while some
    are still out, those still in the game) a SoulGate rises 260-400 from a player in play, its collide set to
    DefaultCollide (the soul gate's look alone: no checkpoint, no warp-vote clock), told to
    everyone. A player in play within 45 of it brings back every fallen player who's watching (its
    game over answered): its team joined and out of observing as the quest's own rejoin does
    (the quest rejoin's joinTeam / leaveObserver), set beside the shrine (nearSoulGate), whole, 3 s
    invulnerable, no extra life; the shrine is spent (deleted). One still at its game over waits
    for the next.
  - Records: each run's end is filed (TideRecords: tide_records.txt, kept only where the dedicated
    servers keep their leaderboard; a game hosted from noxcore.exe keeps none; best
    first: the later stage, then the guardian slain sooner, then dawn reached, then the longest
    stand), "a run for the
    board" told when it places in the top ten. The lobby has a SignShop01 (the game's largest sign)
    at its centre; a player coming within 100 of it is told the best five as text lines (each
    naming four of the party at most, every one of the mode's lines at most 250 characters: the
    message's count is one byte; the file's runs merged in before each write, so two servers on
    one file keep each other's) (a sign's
    own text is a string table id: a stock client could show no other), at most every 20 s, not
    again while it stays there.
  - The run ends when everyone is out (the tide has taken them all); with
    TideDirector::Options::dawnWins on (off by default: tests' short runs) dawn (winSeconds, 20
    minutes by default) or the guardian's fall also ends it, won; the
    survivors invulnerable 11 s while the results are read, then everyone's things (but worn
    clothing) deleted and back to the lobby.
  - noxsdl players (identified clients) are told whether they're in a run (MSG_NOXCPP_MODE_F5 0xF5,
    kState, as it changes); in one, noxsdl's game-over window (GGOver.wnd) says "The Tide Takes
    You", its generators and secrets lines empty, and "You're out of this run. OK: watch the others
    till it ends. Quit: leave the game." in place of the quest's penalty question. Stock clients
    keep the quest's window and words. In a run each noxsdl player is also sent its run every 10
    frames (kHud: level, XP, the clock, the guardian's time and dawn's, kills, each weapon's level
    and wait, the passives), its offers (kOffer) and, at the end, the results (kResults: the best
    dozen players), all reliable; every open offer is closed at the run's end, no pick taken then; noxsdl draws them (tide_window.*: an XP bar and the clock along the top, the weapons'
    icons with their waits swept round, three level-up cards, a results window till OK). The
    MSG_NOXCPP_MODE_F5 op (0xF5) is framed both ways as MSG_NOXCPP_MODE_F4 (0xF4) is.
  - Listed as "Undead Tide" in the lobby and "Tide 3m" in a run (whole minutes: each change sends
    MSG_GAME_SETTINGS to every client).
  - On every noxcpp host, not a tide server's alone: map folders named UTD_* (as DEL_*, Delving
    Mode's) are left out of the Server Settings' map list and the quests' map list
    (GameHost::mapChoices / scanMaps; isTideMapName, isGeneratedMapName). The stock game lists
    every map folder.
- **Revert:** don't run a tide server (and drop the two name filters in game_host.cpp).

### VD-39: The co-op campaign (modes/coop, MSG_NOXCPP_COOP)

- **Vanilla:** the story campaign is one player's (a solo game: game flag 0x800 without 0x2000,
  the host's own player in slot 0x1F); nobody else joins it.
- **Ours (a co-op campaign host only: noxsdl's Host Custom > Co-op Campaign; modes/coop):**
  - The world runs the solo game's flags, maps and scripts unchanged; up to three guests join it
    (GameHost::Options::soloGuests) in their own slots below 0x1F, into team 1 ("COOP") with the
    host, by the host. GetHost stays the host: only the host sets off story scenes.
  - Same class only: the lobby refuses another class (the Access settings' classes refused; the
    game list shows them refused); noxsdl names the campaign's class in its "couldn't join" line.
    A guest whose character comes out of another class past that (a character file the host's
    checks didn't refuse, VD-90) is told why, what it summoned or laid goes at once (by every class
    it has been: PlayerControl::classesHad), and it's let go at the next tick, its character not
    kept; its key is refused the same way for the rest of the session (CoopDirector::tick).
  - Where a script gives a builtin the host ("the player"): Frozen holds every player, MoveObject
    moves the party (the others at clear points about the host), JournalEntry / Edit / Delete
    are every player's, HasItem is true when any player holds the thing, AwardSpell is every
    player's. On anyone else, and with no guest in, every builtin is the game's.
  - A guest's IsCaller(GetHost()) is false as the game's, and the guest is told "Only the host can
    set this off." (at most once in 10 s for the same trigger). Anyone talks to an NPC at any
    time, as in the game's quest (two at once included), but a guest's click on one whose talk can
    play a scene (MSG_DIALOG 1: its start or end function, or a function either calls or hands a
    builtin such as a timer, calls WideScreen, Blind, ImmediateBlind, StartupScreen or EndGame) is
    refused with "Only the host can start this talk: it can play a story scene." A talk's functions
    serve every stage of it, so such an NPC is the host's at every stage (148 of the campaign's 779
    talks: the story's people and the quest-givers). Each guest is told the rule as it comes in.
  - As the host's scene begins (its bars up), every other living player more than 120 from the
    host is put at a clear point within 50 of it.
  - Kill XP to the killer and gold to whoever takes it, as the game; a script's experience and gold
    for the host (GiveXp, ChangeGold's gain) are every player's in full, a charge (ChangeGold
    below 0) the host's alone.
  - The party's size scales the game: each player past the first adds 0.6 of each monster's and
    generator's own health (a whole one stays whole, a hurt one keeps its share; summoned and
    owned ones aside)
    and 0.15 to the damage players take (the quest's way of it); both go back as the party
    shrinks. Alone: the solo game's numbers. Saves hold the monsters' own numbers (the party's
    scale is put back after the save).
  - One key ring: a door locked with a key takes any party member's key of its kind (used up as
    the toucher's would be); a leaving player's keys go to the host; a chapter's start takes
    every player's keys and journal entries of its kinds, as the game does the host's.
  - A leaving guest's things leave with it, as a quest's leaver's do, never dropped as a solo
    game's: its character (kept in the Party folder, or its own file) has them, and a drop left a
    copy on the floor at each leave (issue #12). Its keys, War01A's sponsorship letter and the
    Oblivion staves go to the host first (left about it with no host on its feet).
  - A spell book, ability book or field guide used up as it's picked up is put back where it lay
    (the same book) while another of the party hasn't had it yet (a spell book: is below the level
    the taker reached); a put-back spell book can't be taken by one already at that level.
  - A book, ability book or field guide a script hands the host (Pickup(GetHost(), book): Wiz01A's
    Lesser Heal from Horvath, Con02A's Charm and spider guide, the teachers' Inversion, ...; in a
    guest's own talk, the talker) is every player's: each other player below the taker's level of
    that spell now (an ability or creature it doesn't know) gets the same award as its own use of
    the same book (the award's sound, text and book flight on its client, stock or NoX Core), and
    no copy is put back on the floor. Any other thing a script hands the host that way (gold,
    gear, potions, food) is every player's too: each other player picks up its own of the same
    (its modifiers, charges and amount) as the host's pickup goes (gold's amount and line, a potion
    drunk when it doesn't overfill, the class's gear), once each; one too heavy to carry ("carrying
    too much") isn't left anywhere. The host's own full-pack rule (its client's grid: the cheapest
    thing dropped) stays the host's, as a guest's grid isn't the server's to see. Keys (the party's
    ring shares them), War01A's sponsorship letter and the Oblivion staves stay the host's (or
    the talker's).
  - A guest brings its own character: a NoX Core guest's client sends its file's server sections
    when the host greets it (as a quest client's at its join), loaded onto it as a quest's are.
    A character no solo game saved (no GameData of its own: a network character, or a stock
    guest's quest character) comes in with a new solo character's book (no spells, abilities or
    creatures known; not a quest's first spells either), and a NoX Core guest's spell bars start
    empty with it; the file on disk isn't written. One a campaign saved (its "(Co-op).plr", or a
    solo-campaign character) keeps its own, as does a returning player's campaign character.
  - Its saves are the co-op campaigns' own (Save\Coop under the solo saves' root, the same
    layout), never the solo game's. Each save keeps the party beside the game: a Party folder in
    WORKING (copied to the slot with the rest) with each guest's character (the server's sections,
    as a quest player's) and party.txt (who, which map and where, the creatures each owns). A
    guest leaving has its character kept there at once.
  - Each player keeps its own explored minimap across saves, loads and revisits (the owner's
    decision of 2026-11-08). The host's is the game's (the map copies' wall and obelisk bytes). A
    NoX Core guest, which loads each map's own file, tells the host the walls it draws and the
    map's obelisks it marks for the first time (about once a second); the host keeps them by
    runner and map in the Party folder (<file key>.seen) and gives them back as each map loads for
    it, a saved game's or a revisit's. A stock guest sees every wall (0x10000), as before.
  - A player the campaign knows (by account and name) gets its campaign character back as it
    joins (its own file isn't asked for), and every guest gets its own after the host loads a
    saved game (where it stood, its creatures its own again). A guest the loaded save keeps no
    character for is taken as a player joining then (issue #12, the owner's decision of
    2026-11-07): the host's .plr's load empties every player's spells, field guide and abilities
    (the solo game's god-mode reset, which tells no client), so it gets its level's numbers and
    abilities from its experience, as a character's load gives them, then the catch-up below (the
    party's lowest level, the party's book); its things, experience and health stay its own, and
    it's put by the host. A new player below the party's
    lowest level is given the experience to it (catch-up, a level at a time), and every new player
    is given the party's book: each spell, creature and ability another player knows, at the best
    level any has it (told without sound or flight, as a character's load tells them: its book
    has them, its spell bars stay as they were). A party that starts together has nothing in it.
  - At each save a NoX Core guest is sent its campaign character and keeps it beside the one it
    joined with, as "<name> (Co-op).plr" (a network character's file); the one it joined with is
    never written (unless it was that co-op file itself). A guest's character is kept only once
    it's its own (given back, or its file in) and of the campaign's class; one down is kept on its
    feet.
  - The host's own client's calls (the bars, fades, black, the map intro, a line's voice, the
    ending) reach NoX Core guests too (MSG_NOXCPP_COOP kCine, with the host as the scene's actor:
    a guest's view follows it while the bars are up); stock guests get the fades and black as
    MSG_FADE_BEGIN and the music as the network game's MSG 0xE5 - 0xE7, no bars.
  - A chapter screen (StartupScreen / DeathScreen) is every player's: NoX Core guests are shown it
    and the world stays paused till each is done reading (the host's own screen's end held), or the
    host types "?skip", or a minute and a half goes by; a stock guest gets MSG_CHAPTER_END itself
    (its own class's chapter: the campaign's) and isn't waited for. Once the host and the NoX Core
    guests are done the world goes on, a slow stock guest's unit standing in play behind its screen;
    a DeathScreen gives a stock guest only its fade to black, till the host's load's map start.
    A NoX Core guest's DeathScreen fades back to the game (no load menu: the host loads).
  - With a guest in, a level-up, an award's flight and the host's menus don't pause the world (a
    level-up's moment ends a second on, its player free), and their unpauses end no other pause; a
    map's load, a fade's and a chapter screen's pauses stand. The host alone pauses as the game.
    The world running meanwhile, a second level-up within another's moment (or during the host's
    award flight) gets no LevelUp effect, sound or text (its level is given).
  - The party gathers at an exit: the first player on it holds it and everyone is told; it takes the
    party when every living player is at it, 30 s after the first came (told at 10 s left), or at
    the host's "?go" (any time in those 30 s), never while the host is down or held by a script's
    freeze (a scene: it goes once the scene lets the host go, or by the scene's own move onto a way
    on, below). A player who touched it is at it till it walks off: free to walk (not held by a scene or a talk, not falling, down a
    shaft, on a lift or in the air) and over 150 from it. So a solid cave mouth two can push at
    once, a pit dropping the party onto the next map's way on one at a time and a lift's shaft
    that carries each one off it all gather (issue #5). The party goes from the server's tick,
    not only at a touch: as the exit's own touch would (its WORKING save, every talk closed, each
    player's glyphs on the ground gone). Given up only once everyone who came to it has walked
    off and nobody has touched it for two seconds. Exits that lead to the same map are one
    gathering; one to another map waits till it's over. Alone, or the only one alive: as the
    game. An exit the host lands on by a script's MoveObject (a scene's way on, often under Blind
    and out of the map: Wiz03A's after Horvath's talk, the SEG2 switches, MapSwitch, ...) takes
    the party at once, as the solo game's host goes; when the script froze the party first
    (Wiz03A's GotoWiz03b: the solo game's frozen host never takes it, OB-423) the party is let go
    of the freeze as it goes, as the map change would. A known scene whose move puts the frozen
    host on no exit (modes/coop's kScriptTraps, by map and waypoint: Wiz03C's GotoWiz03b, its
    Wiz03bExitWP out in the rock, OB-423) takes the party through the exit it meant the same way
    (Wiz03C's way back up to Wiz03B, "Wiz03b.map:HideoutRearWP"), by the owner's decision of
    2026-11-05; alone, the solo game's player stays frozen in the dark there. An exit touched,
    while a script's black is up (Blind or ImmediateBlind, not yet UnBlind / ImmediateUnBlind), by
    the player whose trigger put it up takes the party at once the same way (issue #12: War02B's
    lift, whose trigger freezes the party and blinds it, then carries its rider down onto the way
    out; the others, in the dark wherever they were, could never come to it, and the lift took the
    rider back up into the freeze); another player's touch in the dark gathers as above.
  - Every player is told each other player's health as a quest's server tells its players
    (MSG_TEAM_MSG 0x0C, its share, whenever it changes): stock guests (under the quest's flags) and
    NoX Core clients draw the bar over each other player, as the quest does, while their own
    bars are up.
  - The friend dot (the small dot in our team's colour over a creature on our friends list) is
    drawn over the party's creatures alone, as a team game draws it over a team's (by decision):
    team 1 is the party's here, and the friends list holds the story's NPCs, its allied creatures,
    the fish and the party's summons alike. A NoX Core client the co-op campaign greeted
    (MSG_NOXCPP_COOP kHello; host or guest) draws it over its own summons and charmed creatures
    (its summon panel's: MSG_REPORT_ACQUIRE_CREATURE) and over every other member's, which the
    host tells NoX Core clients (MSG_NOXCPP_COOP kCreatures: the party's creatures by net code, as
    the list changes and as a player comes in), since the client isn't told whose a creature is
    and the campaign's allies are of the summons' kinds. The story's NPCs, maidens, shopkeepers,
    allies (Con05A's GruntAxes, War06B's wolves...) and wild friends (the fish) get none. The solo
    campaign (game flag 0x800, no co-op greeting) still draws none, as the game; outside the
    campaign the dot is unchanged. Players never had the dot (MonsterDraw's alone). A stock guest,
    told the quest's flags, gets nothing new and draws its quest's dot (every friend but a
    shopkeeper).
  - The players' names over their heads are drawn as any network game draws them (PlayerDraw's:
    grey or the team's colour, us too, none while a chat bubble is up or over an invisible player
    we can't see), by decision: the game draws none in a campaign game (game flag 0x800), the
    flags the host's client and NoX Core guests are told. A NoX Core client the co-op campaign
    greeted (host or guest) draws them (noxsdl's name_plate.hpp, App::partyNames); a stock guest,
    told the quest's flags, always drew them (the game's quest does). The solo campaign still
    draws none. A name's colour is its player's team as the client knows it, and a solo game
    tells no team change (only a network game's Team_AddMember sends one): so at each member's
    CLIENT_READY the host tells it the other members' team, and them its own (MSG_TEAM_MSG sub 1,
    NoX Core clients only), and every NoX Core client knows the whole party in team 1 (before,
    the host's client knew none of the guests'). A stock guest is told nothing new (one in before a
    NoX Core guest doesn't know that guest's team, as before).
  - Chat is the game's: a line from any player (TEXT_MESSAGE) reaches every player of the party,
    stock guests too, with its bubble and console line; team chat reaches them all (team 1). The
    director takes only the host's "?skip" and "?go", and anyone's "?unstuck". (noxsdl opens its chat box in every game, the
    solo game's too, where the game's client doesn't; left open by decision.)
  - Only a party wipe loses. A player who falls while another lives keeps what it holds (nothing
    dropped), the pending save stands, the map's PlayerDeath functions don't run, and it's back on
    its feet 10 s on (the game's respawn, its things kept) by the party's checkpoint: where the host
    stood as the map first ran; what it wears is told to every client again (MSG_PLAYER_DIED took
    it off). When the last one falls the death is the game's (the save off, the map's PlayerDeath
    functions once: DeathScreen and the host's load menu, even if that player leaves in its dying
    second) but nothing is dropped; the guests are told to wait for the host's load, and nobody
    comes back meanwhile. Players down as the party leaves a map are back at the next one's
    checkpoint. When no living player can be walked to from the checkpoint any more (a door or
    wall shut behind the party, a lift switched off), it's back by the living player nearest where
    it fell instead.
  - The party is kept together. The campaign's scripts shut doors and walls behind the player who
    walks on, often for good (War02A's gauntlet entrance and arena doors), with one player in mind.
    A player a script's LockDoor, WallClose, WallGroupClose or a toggle cuts off from the one whose
    trigger shut it (a timer's: the last player whose trigger ran a script; else the host) is told
    so, and is brought to that one 5 s later if it's still cut off; the host too. Cut off means it
    could walk there just before and can't now: doors no key opens and shut secret walls stand in
    the way, lifts, pits and teleporters lead on, solid things aren't looked at. Nobody is moved in
    a scene, a chapter's screen or a pause. Its summoned and charmed creatures come along.
  - "?unstuck" in the chat (any player, stock guests too), or Unstuck in a NoX Core client's in-game
    menu: after 5 s of standing still the player is brought to the nearest living player it can't
    walk to, else to the nearest not beside it, else the nearest; once in 30 s. For what shuts no
    door or wall: a rolled boulder, a stopped lift.
  - A guest loads each map from its own copy of the map's file (never a visited map's saved copy,
    which is the host's); what that file draws and the world no longer holds is hidden on the
    guest's screen as it comes in (MSG_DESTROY_OBJECT with the map number's high bit), the file's
    breakable walls the copy left out are broken on it, and every MSG_DESTROY_WALL to a guest
    names the wall by its file's id (the copy numbers them without those left out).
  - A guest's character comes without its game: its file's GameData (quest variables, magic walls,
    the briefing, the saved map) isn't applied; the world's stay the host's.
  - A player's talk (the host's or a guest's) is shown to the others: a NoX Core player gets each
    line (kDialog, in its console), a stock one a line "<talker> is talking to <NPC>." as it opens.
    The host's talk in a scene (under its bars, or a talk that can play one) opens the game's own
    dialog window for every other player too (the host's MSG_DIALOG 3: its text, voice, portrait
    and buttons), closed as the host's closes (MSG_DIALOG 4); their answers do nothing (no talk of
    theirs), only the host's go on with it.
  - A guest coming in during a scene gets its bars and is held as the party is.
  - Stock (GAME.EXE) guests: the game is listed as a quest (a stock player brings a quest
    character) and a stock guest is told the quest's network flags (0x1000, 0x2000, 0x10000,
    0x20000) in place of the world's solo mode (no solo menu, no saves of its own); its character
    is read and written as a quest's: a quest character comes in (its level then by the
    campaign's rules, its experience), and each save sends it back as the quest's save flow does
    (MSG_GAUNTLET 0x1C {1}, SAVEDATA, Attrib mode 4) with only what a quest's read takes (no food
    but potions, nothing off the quest's tables: the whole character stays in the campaign's
    Party folder), its Quit's save request answered the same way. A returning stock guest gets
    the campaign's character, not the file it comes with. Its party loss is MSG_GAUNTLET 0x0D's lock screen with the
    chapter's loss picture (never MSG_CHAPTER_END's loss kind: its own load menu would hold it),
    the ending the stock credits (MSG_CHAPTER_END {0xFF, 1}). It has no bars, map intro, chat
    voices or ending movie (no stock message exists), and its screen shows the quest's ankh and
    stage. NoX Core guests are told the world's flags and keep network characters.
  - NoX Core guests get MSG_NOXCPP_COOP (0xF7: the greeting, the party, the notices), framed as
    0xF6; stock guests get the notices as the server's lines (MSG_TEXT_MESSAGE from no one: in
    the middle of the screen for a few seconds, and in the console).
- **Revert:** don't host one (every hook the core gives a mode is a no-op without one).

### VD-80: The console's `load`: a co-op campaign's party to a campaign map; the installed mods' maps

- **Vanilla:** the host console's `load <map>` (ParseCmd.c, a cheat) loads a network map that
  allows the mode being played. Out of a network game (a solo game) it takes a campaign map (type
  1) instead, with no mode test: the map's own file from the maps folder, never a visited map's
  saved copy in WORKING (no switch-to-solo), nothing saved first, the copy left as it is; the map
  starts anew (MapInitialize, then MapEntry), the player at a player start, and no AUTOSAVE after
  it (mapLoadOrSaveMB(1)). A map of the wrong kind (a solo map in a network game, a network map in
  a solo game) is passed over without a word. A name not in the maps folder is "CannotAccessMap".
- **Ours:**
  - The solo game's load is GAME.EXE's (a co-op campaign's too, stock or a campaign mod's). A map
    of the wrong kind is refused with "NoMapLoadNewMode" rather than silently.
  - In a co-op campaign (modes/coop: GameHost::Options::consoleLoad) the director is asked first
    (CoopDirector::consoleLoad): while a save is asked for or waiting (a map's AUTOSAVE in its
    first second), or with the host down, it says it can't now and nothing loads; else the party is
    made ready to leave (every talk closed, the glyphs on the ground gone, a script's freeze let
    go), then the console loads the map as above. (Until 2026-11-23 the party went as through a way
    on: the WORKING save first and a visited map's saved copy, so a map passed through came back
    as it was left with the party at its old way out: a Hardcore Warrior author's report.)
  - A name the game doesn't find (its mode's own maps, then the maps folder, as every lookup) is
    looked for in the other installed mods' maps (each mod's maps\, indexed as the mods are read).
    One mod's is loaded, and is this game's map of that name from then on (GameHost::findMap: its
    download, a way back to it); its .rul files are read beside it, never written. In two or more:
    it names them, and `load <mod id>/<map>` loads that one. A name the game has itself stays the
    game's (the mod's is refused, said so), and a mod with game data of its own is refused (its
    maps want its tables: host that mod). Every refusal of the map's type stays as GAME.EXE's (said
    as above): a plain network game still refuses a solo map, a mod's included.
  - The host's own client finds such a map's file as the host does (GameHost::hostMapLookup: the
    mode's maps, then those the console took from other mods, a copy shared under its own lock as
    the client reads it on its own thread), so it never downloads it from its own game; a mod
    that ships no .nxz is played by the host as well, and since 2026-11-24 its guests download it
    in a network game too: a mode's own map or a console-pinned one without a .nxz is sent built
    from its .map (GameHost::mapSendLoadMap; a maps-folder map without one is still CompressFail,
    as GAME.EXE).
  - For testing specific maps (the owner's request of 2026-11-22; the host's own client by the
    owner's decision of 2026-11-22).
- **Revert:** host_console.cpp's `load` without consoleMapOf and Options::consoleLoad (CoopDirector
  sets it in configure); the host's client's lookup without the pinned maps (hostMapLookup); the
  wrong kind's refusal without its line.

### VD-81: A co-op campaign's guests need the sysop's password for the host's commands

- **Vanilla:** a client's MSG_SERVER_CMD runs a map script function by name (1) or a host console
  command (2) for a sysop (a client that gave the sysop's password, MSG_SYSOP_PW), or for anyone in
  a solo game (game flag 0x800: SrvNet_OnServerCmd). The game's solo game has no one but its host.
- **Ours (`noxcore/src/server/host_console.cpp`, GameHost::onServerCmd):** a solo game with guests
  (the co-op campaign, stock or a campaign mod's: GameHost::Options::soloGuests) has others in it
  too, so the solo game's exemption is the host's own player's alone (GameHost::isHostPlayer).
  A guest is treated as in a network game: refused unless it gave the sysop's password. A solo
  game with no guests, the plain campaign, is as before (its one player is the host).
- **Why:** otherwise any guest's client that sends the message runs any of the host's commands
  (kick, ban, cheat, exec, set, load) and any map function: the owner's decision (2026-11-22).
- **Revert:** take `isHostPlayer` out of onServerCmd's test.

### VD-42: A mode's dead players keep their things (World::keepThingsOnDeath)

- **Vanilla:** outside a quest a dead player's things go on the ground round it (Plr_Die's
  dropAllItems, all but its street clothes), every client forgets what it wore (MSG_PLAYER_DIED),
  and its respawn strips it and gives the default outfit (playerMakeDefItems, MSG_PLAYER_RESPAWN
  flag 1). A quest's dead player keeps everything and respawns with flag 0.
- **Ours (only a mode that asks: GameHost::Options::keepThingsOnDeath, a script's configure key
  `keepThingsOnDeath = true`):** outside a quest a dead player keeps its things as a quest's
  does. Only a carried flag or crown still drops, on the ground beside it as before. After
  MSG_PLAYER_DIED its worn weapons and armour, all but the street clothes, are reported to
  everyone again (MSG_REPORT_*_EQUIP, as to a joining player), so every client draws it as it
  stands; a worn thing that leaves a dead player's inventory is told to everyone, as in a quest.
  Its respawn sends MSG_PLAYER_RESPAWN flag 0 and gives nothing. In a quest it does nothing. Gold
  is untouched either way (Plr_Die never takes it). A match's end still drops and re-dresses
  everyone. So does a map change outside a quest (everyone's outfit made anew, as always).
- **Revert:** don't set it (off in every game unless a mode turns it on).

### VD-43: A mode's book (World::modeOwnsBook)

- **Vanilla:** outside a quest a network game's player knows everything from its join
  (unitInitPlayer's spellAwardAll1 / 2 / 3): every spell at 3, every creature in its field guide,
  every ability usable whatever its level (Abil_TryExecute's network-game test), and a warrior's
  values read again give all five at 5. Reward books, field guides and spell pedestals add to it,
  and a summoning doesn't ask for the field guide (Spell_SummonStart asks only in a quest or
  co-op). The client's book lists every spell, ability and creature (guiSpellSortList's same
  test). A spell not in the book, cast from the bar or the book, is refused without a word.
- **Ours (only a mode that asks: GameHost::Options::modeOwnsBook, a script's configure key
  `bookIsTheMod = true`):** outside a quest the book is the mode's. A player joins with no
  spells, abilities or field guide creatures and has only what the mode grants (its spells,
  abilities and field guide creatures: nox.grantSpell, nox.raiseSpell, nox.setAbility,
  nox.grantCreature).
  - An ability whose level is 0 is refused as in a quest (MSG_INFORM 2, 3 and the "can't"
    sound); reading a warrior's values gives none.
  - Which casts are taken is as before (they always asked for the spell's level), but a player's
    spell is cast at its level in a versus game too (spellGetPower's 3 for every spell there is
    the stock book's). A spell not granted, cast from the bar or the book, gets the line a spell
    spoken by hand that isn't known gets ("plyrspel.c:SpellUnknown", no sound).
  - Reward books and field guides are refused (the refusal sound, the book kept) and a pedestal
    grants nothing; a summoning wants the creature in the field guide, as a quest's. A map's own
    scripts still grant spells. Wands, staves and other items that cast are as before.
  - NoX Core clients of level 2 that named ModeUi are told (MSG_NOXCPP_MODEUI's kBook) and list
    only what was granted. Stock clients, older NoX Core clients and the bots are sent nothing
    and still list everything, but can use only what was granted (bots: a known limit; the bot
    manager never hosts a mode with the key).
  - In a quest (or a quest game before its quest begins) or a solo game it does nothing.
- **Revert:** don't set it (off in every game unless a mode turns it on).

### VD-47: A map object keeps its number when a thing put down later shares it

- **Vanilla:** a map object's number isn't unique: a thing brought from another map, a saved
  player's thing, or a thing a creature or chest of the map held keeps its own number when it's
  dropped. The lookups by number (a script group's members, the movers `Move` sets off and the
  thing a mover finds when it starts, a client's code for a map object) take the thing put on the
  map last, so the dropped thing takes the map object's place (OB-412, OB-413). A save lists such
  things ahead of the map's own, so after a load they keep it.
- **Ours:** the thing that has been on the map longest is taken, the map's own: of things with one
  number, the one put in the world first, and of one load's, the later record (a save lists the
  newer things first) (`World::byMapNumber` in `noxcore/src/server/world.cpp`). A dropped thing
  never takes a group, a mover, a lever or a sign from the map's own thing. A held thing is still
  never taken, as in the original.
- **Why:** by decision: it is what NoX Core did before it followed the original's lookup, and an
  edited saved player's things, dropped in a network game, could otherwise turn a map's levers,
  signs and scripted groups off for everyone.
- **Revert:** in `World::byMapNumber`, take the newest instead: replace the comparison
  `o->born <= best->born` with `o->born > best->born` (the original's order, the list's head
  first).

### VD-49: Picking up and working things wants them within reach

- **Vanilla:** MSG_TRY_GET (picking a thing up) and MSG_TRY_COLLIDE (working a lever, button,
  chain or sign) act on whatever the code names, wherever it is (SrvNet_OnPacket's 0x73 and 0x7B;
  OB-007, OB-009). The stock client offers both only within 75 of where it shows its player.
- **Ours:** the thing must be within `GameHost::kServerReach` (300) of the player's unit, centre
  to centre: the client's 75 and a margin of 225 for what changed while the ask was on its way (the
  client's view lags the server's by a round trip and more; a warrior runs 8.4 a frame, 10.5
  hasted, so the margin is over 0.7 s of a hasted run). Past it the ask does nothing, as one
  refused for another reason does
  (`noxcore/src/server/game_host.cpp`, `withinReach`). A mode's own pickups (`nox.pickUp`) are the
  mode's to place, unchanged.
- **Why:** by the owner's decision (2026-11-04): a modified client picked up items and threw levers
  anywhere on the map. A stock client's ask is never past the reach.
- **Revert:** drop the `withinReach` tests in the TryGet and TryCollide cases.

### VD-50: A player's creatures and team are its own

- **Vanilla:** MSG_TRY_CREATURE_COMMAND (0x78) orders or watches whatever creature its code names,
  anyone's or a map's monster (OB-042); MSG_TEAM_MSG's join (10) and switch (11) move whoever the
  code names, other players and monsters too (OB-037).
- **Ours:** a creature named by its code must be the sender's own (owned by its unit, or one it
  controls: `controls`); the order to all its creatures (code 0) is as before. A team join or switch
  must name the sender's own unit. Anything else does nothing. The stock client only ever names its
  own creatures (its creature window lists those it was told of) and its own player (the
  scoreboard's team flags and a team's news; the host's GUI moves the host alone), so it sees no
  change.
- **Why:** by the owner's decision (2026-11-04): a modified client could order or watch anyone's
  creatures and move other players between teams.
- **Revert:** drop the owner test in the TryCreatureCommand case and the own-unit test in the
  TeamMsg case (`noxcore/src/server/game_host.cpp`).

### VD-51: Shops: a stack buy pays as it goes, a refused buy costs nothing, a stack sell refuses as a sale does, a repair needs the need and the gold

- **Vanilla:** a stack buy reads the player's gold once and checks each item against that (OB-098,
  1.2b); a buy whose pickup refuses the item (carrying too much) takes the gold and loses the item
  (OB-099); a stack sell sells the first of the type whatever they are, quest items, glyphs and worn
  things too (OB-100); a repair charges its price (at least 1) and mends the item whether it needs
  it or the player can pay (OB-101).
- **Ours (`noxcore/src/server/trade.cpp`):**
  - a stack buy checks each item against the gold left; short, the buy stops with TRADE 0x1B (not
    enough gold), as a single buy does;
  - a buy the pickup refuses takes nothing: the stock item goes back into the shop's keeping, its
    stock entry and the keeper's record stay (a quest's new gem or ankh is let go); the player
    hears the pickup's own refusal;
  - a stack sell passes over worn things, and a quest item or a glyph is refused as a single sale
    refuses it ("CantSellQuestItem" / "CantSellItem", 0x39D), which ends the stack;
  - a repair of something that needs none plays 0x39D (as the cost's ask does) and charges
    nothing; with the gold short it sends TRADE 0x1B with what's lacking and mends nothing.
- **Why:** by the owner's decision (2026-11-04): a modified client bought stacks for one item's
  gold, sold quest items, glyphs and worn things, and repaired for free; an ordinary player lost
  gold on a buy it couldn't carry. The stock client asks the repair's cost first and buys stacks it
  can pay for, so its normal play is unchanged.
- **Revert:** in `onTradeMessage`, pass the gold read before the loop to `buy` (0x17), drop the
  Equipped and `refuseSale` tests (0x19) and the two tests before the repair (0x1A); in `buy`, drop
  the `taken` branch.

### VD-52: File transfers are tied to their connection

- **Vanilla:** a transfer's accept, data and cancel (MSG_XFER 1, 2, 5) take the stream by its id
  alone, so any client could open, feed, finish or cancel another's transfer (the finished file
  then counted as its own); a send its receiver never accepts holds one of the 0x20 send streams
  for good; an abort (6) doesn't count the send down, so the frame's send walk runs on for good
  (OB-078).
- **Ours (`noxcore/src/server/xfer.cpp`):** an accept counts only from the send's own connection
  and for a send not yet accepted; data and a cancel only for the connection's own receive stream;
  an ack, done or abort only for an accepted send. A send not accepted within
  `Xfers::kAcceptFrames` (900 frames, as a receive waits for its data, counted from the first frame
  that sees the send), or whose connection leaves, is let go unannounced (its receiver has no
  stream of ours to cancel). An abort counts the send down. The acknowledgements of data are sent
  as before. The list of ended sends keeps only the last `Xfers::kEndedKept`.
- **Why:** by the owner's decision (2026-11-04): a modified client could tamper with other players'
  transfers (their saved characters). A stock client accepts at once and uses its own streams only.
- **Revert:** in `Xfers::receive`, drop the peer and state tests of subs 1, 2 and 5 and the count
  down in 6; in `Xfers::frame` and `peerGone`, drop the unaccepted sends' branch; in `sendStream`,
  drop the state test.

### VD-53: Each player has its own freeze holder

- **Vanilla:** who froze a player (a script's Frozen 1, a dialog's or shop's 0) is kept in one
  global for every player: while it's set, a dialog's thaw does nothing for anyone, so a script's
  Frozen on one player kept another frozen after its dialog ended (OB-130).
- **Ours:** each player keeps its own (`PlayerControl::freezeLock`; `freezeUnit` /
  `unfreezeUnit`): a dialog's end under the player's own script freeze still doesn't thaw it, and
  another player's freeze no longer matters. The co-op party, frozen together by a scene, is frozen
  player by player as before.
- **Why:** by the owner's decision (2026-11-04): a bug ordinary players hit in quests and co-op.
- **Revert:** keep the lock in one `World` field again, as before.

### VD-54: An answer to a dialog cancelled meanwhile ends the talk

- **Vanilla:** a dialog's answer ends the talk (MSG_DIALOG 4, no longer talking) only while its NPC
  still has both functions; a script's CancelDialog while the dialog was open, or the NPC gone, left
  the player talking for good: no exits, no picking up, dropping or working things (OB-129).
- **Ours (`noxcore/src/server/dialog.cpp`, `dialogAnswer`):** such an answer still sends MSG_DIALOG
  4 and ends the talk, without calling the end function (there is none). A CancelDialog doesn't
  close a dialog that's open (stock maps cancel one in its start function); the player's answer
  ends it.
- **Why:** by the owner's decision (2026-11-04): a bug ordinary players hit.
- **Revert:** in `dialogAnswer`, return without the MSG_DIALOG 4 and the clear for an NPC without
  its functions.

### VD-55: A quest save of 64 KiB or more reaches a NoX Core client whole

- **Vanilla:** the server keeps the count of a saved player's server sections in 16 bits and sends
  only that many bytes; the stock client writes only the size's low 16 bits of what it's sent
  anyway. A save of 64 KiB or more (a very full inventory) arrives cut short and won't load; at a
  multiple of 64 KiB nothing is sent (OB-089).
- **Ours:** an identified NoX Core client is sent all of it (`saveDataSent(.., whole)`), and the
  NoX Core client writes all it's sent (`solo_saves::keepSaveData`); the transfer's size is 32 bits
  on the wire, as the stock one's is. A stock client is sent what it was (it would keep only those
  16 bits whatever it got): its saves under 64 KiB are as ever, and one of 64 KiB or more still
  arrives cut short, the stock client's own limit.
- **Why:** by the owner's decision (2026-11-04): a bug ordinary players hit.
- **Revert:** pass `whole` false in `GameHost::savedPlayer`, and keep the size's low 16 bits in
  `keepSaveData`.

### VD-56: Death's end counts one elimination death

- **Vanilla:** when a player's Death enchantment runs out it's killed, and its death is counted
  again after (playerIncrementElimDeath): in elimination the kill's scoring counted it already, so
  the player lost two lives (OB-056).
- **Ours (`noxcore/src/server/enchant.cpp`):** in an elimination game (not an arena or KotR) the
  extra count is made only when the kill's scoring didn't count one: the player loses one life.
  Every other game counts as before: with no killer the end's count is the only one; an arena
  death with an assist is counted by both, as the exe's is. The lesson report is sent as before.
- **Why:** by the owner's decision (2026-11-04).
- **Revert:** call `addDeath` whatever the game and the deaths before.

### VD-57: A glyph's Fireball, Burn, Fist and Cleansing Flame kills are credited to its caster

- **Vanilla:** a glyph going off casts its spells from itself; Fireball, Burn's flame, Fist of
  Vengeance and Cleansing Flame's ring are made the glyph's, which is freed the same frame, so they
  harm on with no owner and the wizard isn't credited with the kill (OB-023). Its Meteor, Meteor
  Shower, Toxic Cloud, Magic Missile and Pixie Swarm are the caster's.
- **Ours (`noxcore/src/server/spells.cpp`, `creditFrom`; `Fight::killCredit`):** those four stay
  the glyph's, as in the exe, and carry a credit link to the caster (`ServerObject::creditTo`).
  Only a kill's credit reads it, where the owners end short of a player: the player's death
  (`playerDies`: the kill feed's killer, the mode's scoring and `playerKilled`), a solo game's kill
  experience (`awardKillXP`), a quest's kill count, the mode's `objectKilled` and Undead Tide's
  slayer. Harm, sides, friendly fire, self-damage, the "one at a time" checks, monster AI, hit
  causes and the removal of a leaving player's things go by the owner, as in the exe.
- **Why:** by the owner's decision (2026-11-04): the credit only.
- **Revert:** drop the `creditFrom` calls (or make `killCredit` return `parentPlayer`).

### VD-58: A trap whose Glyph isn't laid gives its spells' mana back

- **Vanilla:** each spell of a trap is paid for (at its trap price) as it's spoken; when the Glyph
  is cast its queue is cleared, laid or not, and only the Glyph's own cost (0) is given back when it
  fails (too many traps or bombers by then, no room for the bomber) (OB-022).
- **Ours (`Spells::refundTrap`):** a trap chant that ends with its spells still queued (the Glyph
  not laid) gives each one's trap price back; so does a conjurer's whose bomber couldn't be
  summoned.
- **Why:** by the owner's decision (2026-11-04).
- **Revert:** clear `trapCount` instead of calling `refundTrap`.

### VD-59: Blue flames hiss twice a second for good

- **Vanilla:** blue flames (ManaDrainCollide) keep their last hiss's frame in 16 bits and compare
  it sign-extended: from frame 0x8000 (about 18 minutes in) they hiss every frame (OB-050).
- **Ours (`noxcore/src/server/collide.cpp`):** the whole frame is kept (`ServerObject::soundFrame`,
  32 bits in the padding the 16 used): a hiss at most every half second for the whole game, the
  same as before the 18th minute.
- **Why:** by the owner's decision (2026-11-04).
- **Revert:** keep the frame's low 16 bits and compare them sign-extended.

### VD-60: A player's map download ends when it leaves

- **Vanilla:** a player leaving mid-download leaves its map sender sending: blocks go to its closed
  stream till the file is done, and a player who joins the slot meanwhile is sent the rest of the
  old download (OB-163).
- **Ours (`GameHost::mapSendPeerGone`):** the sender is let go and the count of sends under way
  goes down, as a cancel does, for the stock send as for the fast one (VD-45).
- **Why:** by the owner's decision (2026-11-04).
- **Revert:** let it go only when it's fast, as before.

### VD-61: The console's respawn switches turn off; a remote sysop sees its command's output

- **Vanilla:** "set monsters respawn on|off" and "set weapon respawn on|off" set the server
  option (8, 2) for both words (OB-047); a remote sysop's command (MSG_SERVER_CMD 2) prints its
  lines on the host's screen alone (OB-048).
- **Ours (`noxcore/src/server/host_console.cpp`):** "off" clears the option. A sysop's command's
  lines are also sent to the sysop as text messages (MSG_TEXT_MESSAGE), as they were with the test
  commands on; the host's console gets them as before.
- **Why:** by the owner's decision (2026-11-04).
- **Revert:** set the options for both words; echo to the sysop only with `testCommands`.

### VD-65: A shield a two-handed weapon took off goes back on with a one-handed weapon

- **Vanilla:** wearing a two-handed weapon (a bow, a crossbow, the great sword, the war hammer, the
  ogre axe, a staff) takes off the shield worn (Obj_PlayerEquipWeapon), and nothing remembers it:
  going back to a one-handed weapon, by the swap key or from the inventory, leaves the shield in the
  pack till the player wears it by hand (GitHub issue #8). The client's only re-equip of this kind is
  a bow's quiver.
- **Ours (`noxcore/src/server/items.cpp`, `Items::equipWeapon` and `putShieldBack`):** the server
  remembers the shield a two-hander took off (`PlayerControl::shieldTakenOff`). When the player next
  wears a weapon that goes with a shield (not a quiver, not another two-hander), it's worn again
  through `equipArmor`, with its class and strength checks and its equip reports, so a stock
  client's inventory shows it worn as it does a shield picked up and worn. Both swap orders do it:
  the two-hander taken off and the one-hander worn (the swap key), or the one-hander worn straight
  over it. It isn't put back once it has left the inventory (dropped, sold, traded, broken), once
  a shield or armour of its kind has been worn meanwhile, or after a death or a respawn; another
  two-hander worn in between keeps it waiting. It's kept across a map change with the shield, and
  never saved. A NoX Core server does this for stock clients too: they're sent only the shield's
  ordinary equip report.
- **Why:** by the owner's decision (2026-11-05): it feels unintended. A player swapping weapons
  lost the shield's protection without noticing.
- **Revert:** drop the `putShieldBack` call in `equipWeapon`.

### VD-69: A cleared enchantment set is owed to those last told one, known or not

- **Vanilla:** a changed enchantment set (MSG_REPORT_ENCHANTMENT) is owed to the players who know
  the object, and to the others only while it has some; one seen again is told only a set with
  bits. A client that missed the object's out-of-sight notice (the unreliable update lost), or got
  the report before a record the update had no room for, keeps the old set if it clears while the
  player doesn't know the object: a creature stays invisible on that client till the next map
  (OB-425).
- **Ours:** each object keeps the players last sent a set with bits (`ServerObject::enchantTold`,
  set or cleared as game_host.cpp's `special` sends the report); when the set clears, their report
  stays owed though they don't know the object (enchant.cpp's `setEnchantments`), and the "0" goes
  when they next see it. A slot forgotten (a map loaded, a player gone: `GameHost::forgetObjects`)
  clears its bit. The message is the same, so stock clients are told too.
- **Why:** by the owner's OK (2026-11-09): GitHub issue #14, "near the Heart of Nox all Mages
  invisible" (the Galava wizards cast Invisibility).
- **Risk:** a player last told a set and since out of sight gets one more report when it sees the
  object again; nothing else changes. Four bytes an object.
- **Revert:** in `setEnchantments` drop `o.enchantOwed |= o.enchantTold;`.

### VD-82: "cheat re-enter" lasts the game it's typed in; "cheat level" past 127 takes no experience

- **Vanilla:** the console's "cheat re-enter" (outside a network game) sets a global no game
  clears: every later game of the run lets players shut out of play (status 0x100) back in. "cheat
  level N" past 127 (its low byte, a signed char) reads XPTable before its start for the
  experience (original_bugs.md, OB-440).
- **Ours (`noxcore/src/server/host_console.cpp`):** World::reenterAllowed, kept from map to map
  (Server's world setup) for the rest of the game being hosted, no further; such a level's
  experience is 0. The rest of both cheats is the game's.
- **Revert:** a process-wide switch for re-enter; nothing to take for the level (the game's value
  is memory outside the table).

### VD-90: A guest's own character file is taken once, and read with a quest's checks (owner approved 2026-12-19)

- **Vanilla:** the solo game has no remote guests. A network game reads a client's SAVE_SERVER with
  the network's rules (its class, spells and things as the file has them); a quest's read
  refuses a file whose class the game refuses or whose book holds another class's spell, and its
  writer leaves out what's over the quest's limits.
- **Ours (a solo game's guest: a co-op campaign's; `GameHost::onFile`, `server::GuestChecks` in
  `noxcore/src/server/player_save.cpp`):** the guest's own file is taken once a connection, up to
  60 s after its first CLIENT_READY (a co-op guest sends it as the host greets it); a later one is
  ignored, and the host's log says so. It's refused whole (nothing of it applied; the guest plays
  on with the character its join made) when its class is one the game refuses or none of the
  three, it has a second Attrib or Spellbook section, its book holds a spell of another class
  (unless the game is multiclass) or past level 3, or it carries more than a quest's 0xA00 things.
  Its enchantments aren't cast (nor a warrior's Berserker Charge or Tread Lightly under way; the
  cool-downs stand), and what it carries over a quest's limits is left out: at most nine of each
  potion, the Infinite Pain wands up to ForceOfNatureStaffLimit. The host's own save and load are
  as before.
- **Why:** by the owner's decision, 2026-12-19: a guest's client could otherwise send any
  character, any number of times.
- **Risk:** none for an honest guest: the campaign's own pickup holds nine of a potion at most (a
  file with more failed its read part-way before: its gold taken, its things lost).
- **Revert:** pass no checks to `loadSentPlayerData` in `GameHost::onFile`, and drop the once and
  60 s rule there.

### VD-91: A player held out of play has no say in a vote and isn't counted in one (owner approved 2026-12-19)

- **Vanilla:** every player votes in a kick vote or a quest's vote, and each counts towards its
  "all but one" (no player is held out of play in the stock game).
- **Ours (`GameHost::onVote`, `updateVotes`, `castVote`, `callVote`):** a stock player a NoX Core-only
  game holds out of play (Options::stockRefusal) can't start or cast a kick vote, a quest's vote
  or the map vote, and isn't counted in their tallies (`voteCount`, `mapVoters`). Nor is its
  MSG_TRY_ABILITY taken.
- **Why:** by the owner's decision, 2026-12-19: a player who can't play has no say over those who
  do.
- **Revert:** drop the `heldOutPeer` / `heldOutUnit` checks in those functions.

## Menus: Westwood Online (no effect on the wire)

### VD-25: A game whose XWIS channel can't be joined is joined all the same

- **Vanilla:** WOLAPI's one session lasts from the login through the chat, the game list and the
  game (a host's game is its channel on that session; a guest stays logged in too), till the
  player logs off. A guest picking a listed game first joins its channel (WOLAPI's
  RequestChannelJoin: `JOINGAME #<host>'s_game 1 <key>`) and sends the host its TRY_JOIN only once
  XWIS has said it's in (the event sink's channel-join answer, in the "joining a game" state);
  the host's own game code does nothing when a guest joins its channel (no check of the channel's
  users at its TRY_JOIN, nothing sent to the guest), and WOLAPI sends no UDP of its own (its pings
  are ICMP).
- **Ours:** the same one login, kept through the game (Menus::wol_; Menus::keepWolLogin while the
  menus don't run): a guest joins the channel first (Menus::enterGameChannel), stays in it for the
  game and leaves it back at the game list; a hosted game is its channel on that login (XwisHost).
  Beside that:
  - Refused, or unanswered for 5 seconds, the TRY_JOIN goes to the host anyway: the host doesn't
    look at its channel, and says itself when it's full or closed.
  - The channel isn't asked for when XWIS never answered the login's version check (numeric 379):
    it closes the connection on a guest's JOINGAME then. (Seen 2026-11-13 on logins a few minutes
    after the last one from the same address.)
  - The login lost during a game, a hosted game logs in by itself, under the same nick, and is
    posted again; a guest is logged in again back at the game list.
  - Skip Login has no login to join a channel on; its hosted game's is its own.
- **Before 2026-12-23** NoX Core logged off XWIS before every game and never joined a game's
  channel, so whatever counts a server's players by its channel missed ours.
- **Revert:** drop the versionChecked and kChannelWaitMs fallbacks in noxsdl/src/menus_wolchat.cpp.

### VD-26: The chat's Clans and Ladder buttons are off

- **Vanilla:** the chat window's buttons 0x786 / 0x787 open http://battleclans.westwood.com/nox/index_%d.html and
  .../westwoodonline/tournaments/nox/rankindex_%d.html (%d: the SKU & 0xF) in the browser.
- **Ours:** off and marked " - WIP" (menus_wolchat.cpp): Westwood's sites are long gone.
- **Revert:** SDL_OpenURL those addresses on the two clicks.

### VD-27: The welcome's message of the day shows as the chat opens

- **Vanilla:** the text WOLAPI collects from the welcome reaches the game's WOL event handler,
  which keeps and shows it only in state 7 (the chat); the chat's set-up shows what it kept each
  time the chat opens.
  Whether the login's welcome arrives while the state is already 7 wasn't settled from the code.
- **Ours:** kept at the login (Menus::chatEvent's Motd) and shown each time the chat opens.
- **Revert:** drop the wolMotdLines loop in Menus::setupChat.

### VD-38: The game list: servers.txt in both lists, the LAN in Westwood Online's, Skip Login

- **Vanilla:** the game list's refresh (refreshServerList) asks one place, by mode. Network (LAN
  play) broadcasts the discovery query on the game port and lists the games that answer, nothing
  else: no internet games and no join by address (the screen's Find is Westwood Online's "Find
  User in a Game"); with none, the list is empty under "Join a server by clicking on its icon.".
  Westwood Online asks the WOL connection for the Nox game channels alone. The login screen's
  Register makes a new account.
- **Ours:** Network is LAN play as in the original: XWIS is never asked
  (ServerBrowser::setXwisListing(false), Menus::refreshGames), and a game hosted from Network is
  not posted to XWIS, even after an earlier login. Beside that (noxsdl/src/browser_screen.cpp,
  noxcore/src/lobby/browser.cpp):
  - Both lists also ping the servers named in servers.txt (beside the program or in the game
    folder) or with --server, marked "list" in the From column; in Network's list they come
    after the LAN's games.
  - Westwood Online's list also has the LAN's games, beside XWIS's.
  - Register is Skip Login (Menus::onLogin): Westwood Online's list with no login name, XWIS
    listed through a throwaway listing nick, games joined with no account name. A game hosted
    from there is posted to XWIS (and is a WOL game, as a logged-in host's) under a generated
    login, "NoX" and six hex digits with the nick as its password (lobby::xwisGuestNick,
    Menus::hostLogin); before 2026-11-13 it was LAN only.
  - --browse opens Network's list.
  - The saved logins are where the game keeps them, the registry, on Windows; elsewhere, with no
    registry, in noxcore_logins.cfg beside noxcore.cfg, readable by its owner only
    (noxcore/src/io/wol_login.cpp).
- **Revert:** Options::servers left empty (no servers.txt); in Westwood Online's list,
  Options::lan off; Register's own screen back in place of Skip Login.

### VD-71: The login and chat screens draw their large text smaller

- **Vanilla:** the login (wolapi.wnd) and chat (wolchat.wnd) load while the shell is up, so their
  windows that give no FONT (the login's every window; the chat's buttons and entry field) get
  "large": the buttons, labels and the login list in the large font at its full size, on boxes
  sized for less (the login list's 10-unit lines; the chat's own lists give FONT = default). The
  login list scrolls as if six lines showed.
- **Ours:** those windows keep the large font, drawn at 0.8 of its size (a 12.8-unit line:
  `wol_screens::kLargeScale` in noxsdl/src/wol_screens.hpp, Window::largeScale, Menus::loadWolScreen),
  so every label fits its box, noxsdl's longer ones too ("Skip Login", the " - WIP" marks); the
  login list scrolls by the lines its box shows at that size (four). Their message boxes
  (Connecting..., the login's errors, the channel and game lists' waits, the disconnect notice,
  logging off: Menus::wolDialog) are drawn the same way, the title's box grown down to its lines so
  a title that wraps stays inside the box (dlg.wnd centres the title on one line's height, so a
  second line started above the box's top edge). The login's how-to text (noxsdl's) is drawn in the
  default font in the screen's empty right-hand panel instead of across the top. The game list's
  columns keep a gap that grows with the text, and a cut name ends in "...".
- **Why:** the owner asked for these screens' text smaller (2026-11-10): the large face overflowed
  and wrapped off its buttons. Of the small font, the large one scaled down, and a mix of the two,
  the large one scaled down looked best and keeps the menus' large lettering.
- **Revert:** `kLargeScale` 1 (the full size; the labels overflow again).

### VD-70: XWIS's way in: servserv at xwis.net:4005, then xwis.net:4000, then servserv.westwood.com:4005; the login without SERIAL

- **Vanilla:** before a login the game asks WOLAPI for the server list with the SKU from the
  registry (HKLM SOFTWARE\Westwood\Nox, SKU: 9472 on an English install), version 0x10004, the
  nick and its encoded password, and a 30-second timeout. WOLAPI sends servserv.westwood.com:4005
  its query (verchk, verchk, lobcount, whereto with the CD key from the registry, QUIT) and hands
  the game the list once 607 ends it. The game offers the chat servers (605) whose name starts with
  a digit and whose codes include its language (the SKU's low four bits) in a server-choice
  window, the first one picked, and connects to the one chosen with a 30-second timeout. With
  servserv out of reach, silent or listing none, the player gets an error and stays off line.
  The 30 seconds are WOLAPI's deadline for a connection to open. The chat login sends, in this
  order: `CVERS 11020 9472` (WOLAPI 1.20's version and the SKU), `PASS supersecret`, NICK,
  `apgar <password> 0`, `SERIAL <CD key>` (always sent: `SERIAL ` with nothing after it when the
  install has no CD key in the registry), `USER UserName HostName irc.westwood.com
  :RealName`, `verchk 32512 720916` (WOLAPI's
  product code for the language and its chat version number) and `SETOPT 17,33` (others may
  find and page the player). The community's patched WOLAPI.DLL (1.15, in community repack
  installs) sends the same lines but asks servserv at xwis.net:4005 instead.
- **Ours:** `lobby::XwisConnection` (noxcore/include/noxcore/lobby/servserv.hpp) sends the same query, always as
  English Nox (SKU 9472) and with an empty CD key, and takes the first matching chat server
  without a window. By decision, 2026-11-11, it goes in this order:
  1. servserv at xwis.net:4005, as the community-patched client does, and the chat server it
     names;
  2. if that fails, the chat server xwis.net:4000 directly;
  3. only if that also fails, servserv at servserv.westwood.com:4005 and the chat server it
     names (skipped when it has the address step 1 asked).
  A step fails when its name can't be looked up or its connection is refused (the next step
  starts at once), when a connection isn't open in 30 seconds, or when a servserv doesn't answer
  in the stock 30 seconds (`kServservTimeoutMs`), closes before 607 or names no chat server for
  the language. Each step's outcome is logged ("XWIS: xwis.net:4005 gave chat server ...",
  "XWIS: servserv failed (...), using xwis.net:4000", "XWIS: failed (...), asking servserv
  servserv.westwood.com:4005"). Every login on the chat server (the WOL chat, a player's login
  check, the game list's listing login, a hosted game's post) has 30 seconds
  (`kXwisChatTimeoutMs`) from the chat connection's start to its welcome; a hosted game's post
  not in its channel by then tries again 30 seconds later. The chat login (lobby's
  `xwisLoginLines`) sends the stock lines in the stock order, without SERIAL: by decision,
  2026-11-11, no CD key is read or sent (whereto's serial stays empty too). An error reply to
  verchk or SETOPT is passed over, and nothing waits for their answers.
- **Why:** servserv first is how both the stock and the community clients find the chat server,
  and the community client's xwis.net:4005 reached XWIS where xwis.net's own chat address didn't
  (public issue #14); xwis.net:4000 directly keeps NoX Core working wherever it worked before;
  servserv.westwood.com is the stock client's own way in, for a network where xwis.net is out
  of reach. The wait times and login lines are the stock client's (the owner's call,
  2026-11-11). XWIS lists one chat server, so a choice window would only add a click.
- **Risk:** a servserv that names a server only for another language is passed over; a
  non-English player is seen as English. With every way in silent, the game list waits up to
  two minutes (two servservs, the chat connection and the login) before saying so. XWIS takes
  logins without SERIAL today; were it to require a CD key, NoX Core's logins would be refused.
- **Revert:** servserv.westwood.com:4005 alone in `XwisRoute::servservs`'s default, no fallback
  (`XwisRoute::fallback` failing), and a server-choice window over
  `ServservSession::chatServers()`; a SERIAL line in `xwisLoginLines` (only with a new decision
  on the CD key).

## Server: memory safety

### VD-28: The map grid's point cell is clamped to the grid

- **Vanilla:** the grid's link puts an object's point node in its NewPos's cell unclamped (a
  coordinate below 0 its own value, original_bugs.md, OB-195): out of the grid's arrays.
- **Ours:** clamped to the grid (MapGrid::link), so nothing is written past it.
- **Revert:** none wanted (memory safety); no stock map places anything there.

### VD-29: A deleted thing leaves the object list at the frame's sweep (the grid a frame later)

- **Vanilla:** delayedDeleteObject marks it (0x20); at the deleting tick's end the delete sweep
  takes it off the updatable list, and at the next tick's end the free pass frees it (its slaves
  passed on, its owner let go, its things dropped, servFinalizeDelObject: off the grid, the
  object and missiles' lists, MSG_DESTROY_OBJECT to the clients).
- **Ours:** World::sweepDeleted at the deleting frame's end takes it off
  the updatable list and out of the objects (World::dying_), but leaves it linked in the grid and
  the missiles' list till the next sweep, its owner field as it was: the next frame's searches find
  it as the exe's do (several callbacks have no 0x20 test). What still differs meanwhile: a
  walk of every object (ours' objects) doesn't meet it; its owner's lists and its slaves are let go
  of at the first sweep, not the second. (The clients are told it's gone as it's freed, the frame
  after, as the exe's are: issue #100.)
- **Revert:** keep the swept ones in the objects till the next sweep, each walk of them taught to
  skip 0x20 where the exe's does; let go of the owner at the second sweep.

### VD-30: The ray walk ends when a band repeats

- **Vanilla:** mapTraceRay heading below 0 from column or row 0 walks the same band for ever
  (modf chopping -0.1 / 23 to -0: original_bugs.md, OB-198): the game hangs.
- **Ours:** World::traceRay ends the walk, the ray clear, when a band's cell is the last one's
  again (only that case: every other band moves a cell on); the cells left are off the map.
- **Revert:** none wanted (a hang is no behaviour to keep); no stock map gets there.

### VD-31: A waypoint outside the map grid is filed in no cell

- **Vanilla:** waypointMapRegister files it past the grid's arrays (original_bugs.md, OB-199);
  the nearest-waypoint search never reaches it.
- **Ours:** MapGrid::registerWaypoint files it nowhere: the same searches, no memory written.
- **Revert:** none wanted (memory safety).

### VD-76: monster.bin's reader reads on where the game's stops

- **Vanilla:** servParseMonsterDef stops reading the whole file at an unknown key (the record
  being read freed), an unknown strike, die or dead function name, or damage type: every monster
  after it is left without its numbers. readStr loses a word's letters before a `//` inside it
  and reads on into the next line. monsterList frees every record when one names no thing type.
  Of two records of one name the later is found (the list is built and searched from the front).
  MISSILE_NAME's NULL is compared with case.
- **Ours:** parseMonsterDb (`noxcore/src/things/monster_db.cpp`) reads on: an unknown key is
  passed over with its value; an unknown function name is none; an unknown damage type leaves the
  type as it was (always one of the 18); a `//` ends the word and runs to the line's end; NULL in
  any case is none; of two records of a name the later stands, in the earlier's place (the game's
  choice). MonsterDb::keepThingTypes drops a record whose name is no thing type and empties a
  MISSILE_NAME no type has. Each is a line in MonsterDb::problems (at most 100, then one line for
  the rest), which every host logs. The shipped file has none of these: it reads with no line
  noted, exactly as the game reads it (a test holds this).
- **Revert:** stop at the first noted place, as the game does (a modded file's later monsters then
  without their numbers); not wanted: content packs patch monster.bin.

### VD-89: thing.bin loads with an unknown COLLIDE, DIE, DAMAGE or DAMAGESOUND function, with a warning (owner approved 2026-12-19)

- **Vanilla:** the server's thing reader looks each function line's name (the value's first word,
  matched case and all) up in that key's table. For COLLIDE, DIE, DAMAGE, DAMAGESOUND and XFER a
  name the table hasn't fails the read of the whole thing.bin, and the game doesn't start. (For
  UPDATE, INIT, CREATE, DROP, USE, PICKUP and the client's CLIENTUPDATE it changes nothing: the
  line before it stands. Ours does the same: `ThingDef::lastAttribute` skips such lines.)
- **Ours:** `things::parseThingDb` (`noxcore/src/things/thing_db.cpp`) refuses the file only for
  XFER, with an error naming the type and the name: an object of such a type couldn't be saved
  (solo saves, the objects carried to the next map, the map editor's saves). For COLLIDE, DIE,
  DAMAGE and DAMAGESOUND it loads the file with the name kept, which picks no handler (the server
  picks them by the game's names only, so the type acts as one with no such function), and
  writes one warning line for each such line to the program's log (the content-pack log),
  naming the type, the key and the name. A content pack's or mod's thing.patch matches
  (`noxcore/src/content/thing_patch.cpp`): such a line is made with the same warning, an unknown
  XFER name is refused. The shipped thing.bin has none of these names: it loads with no warning.
- **Revert:** refuse the file in `things::unknownFunctionNameRefused` for all five keys, as the game
  does; not wanted: a modded file's harmless line would stop the game.

### VD-77: A WebWand's spark is made and lasts 20 frames, where the game faults

- **Vanilla:** FireWandUse's createSpark writes the spark's count and kind into update data and
  its damage into collide data the shipped Spark type doesn't have: the host crashes
  (original_bugs.md, OB-433), before useFireWand's sound.
- **Ours:** the spark is made as the rest of createSpark makes it (its three draws, its place
  and velocity, its classes and flags, raised to 28) and goes after 20 frames, the count the
  missing data held (a decay: `fireWandUse` in `noxcore/src/server/items.cpp`); then sound 9 at
  most once a second, by the wand's timer, as useFireWand goes on to do. The spark has no update
  and no touch, as its type has none.
- **Revert:** none wanted (a crash is no behaviour to keep); unreachable in a stock game (no map
  places a WebWand, no class may wield one: OB-421).

### VD-37: "Exact Original Maths" switched off: the server's floats rounded to nearest

- **Vanilla:** the game runs its FPU in chop mode (rounding towards zero) at 53 bits for all its
  figuring: every float result is the exact one cut towards zero.
- **Ours:** the same, by default: the server's figuring runs with the processor's own rounding
  set towards zero for its thread while it works (util::RoundingScope,
  `noxcore/src/util/rounding.cpp`), and the figures keep the game's own order of
  operations, stores and constants. The host setting Exact Original Maths (Options, More; saved
  as ExactMaths in noxcore.cfg; the dedicated server's `--nearest-maths` turns it off) applies to games this
  program hosts and to solo, quest and map editor sessions, not to games joined. Switched off,
  the same code rounds to nearest: damage after armour, potion healing, carry capacity,
  experience and wear can then come out a point different now and then, and positions, missile
  paths and sight edges differ in their last bits.
- **Revert:** switch it back on (the default).

### VD-92: A player's important queue before its ready is capped; its asks that only grow it wait for its ready (owner approved 2026-12-19)

- **Vanilla:** the important messages wait in one pool for every player, 3072 of up to 150 bytes in
  a network game; when it's full the player holding most is let go. A client's
  REQUEST_TIMER_STATUS and INFO_BOOK_DATA are answered through it whenever they come, and its
  INCOMING_CLIENT is taken each time (each sends it every player again). Any packet is word from
  it for the silence check.
- **Ours (`GameHost::hold`, `closeOverflowed`, `onPayload`):** each player's queue is its own, held
  till its CLIENT_READY; past GameHost::kMaxHeld (20000) messages or kMaxHeldBytes (4 MiB) the
  player is let go as a silent one is (the host's log says so). A normal join or map change holds
  a few dozen. Before its ready a player's REQUEST_TIMER_STATUS and INFO_BOOK_DATA are ignored
  (the stock client asks for the timer only when a TIMER_STATUS it got is stale, and for a book
  only in play), and INCOMING_CLIENT is taken once a join (the stock client sends it once, as its
  game starts). A packet of nothing but such ignored messages isn't word from a player not yet
  ready: it doesn't put off the 90 s silence check.
- **Why:** by the owner's decision, 2026-12-19: a client that never readies could otherwise grow
  its queue without end (each one-byte ask queued an answer), and keep itself in by sending them.
- **Risk:** a timer ask that crosses a map change unanswered leaves the client's timer as the last
  TIMER_STATUS had it till the next.
- **Revert:** take the asks in `onPayload` as before, and drop the caps in `hold`.

## Map scripts

### VD-32: Object variables run (a NoX Core-only feature, off in the tools unless enabled)

- **Vanilla:** a compiled script's function 0 lays out "object variables", words each object is
  meant to carry for the script, and the interpreter reads and writes them through the trigger
  object's script-variable pointer; nothing ever gives an object that storage, so a script that
  touches one crashes the game (original_bugs.md, OB-210). No stock map has one.
- **Ours:** the server's script host keeps each object's words as the interpreter's addressing
  implies (ScriptHost::objectVar / setObjectVar in noxcore/src/server/script_host.cpp): 0 until
  written, gone with the object, never saved; with no trigger (timers, entry points, polygons)
  reads give 0 and stores are lost. A map that uses them therefore needs a NoX Core server.
- **In the tools:** the compiler (`int object.hp;`, `object.hp`) refuses them unless
  `CompileOptions::allowObjectVariables` is set (noxcore/include/noxcore/script/compiler.hpp),
  with an error saying why and how to enable them; the map editor sets it only from its Editor
  Settings option "Allow NoX Core-only script features (object variables)", default off. With the
  option off, a map whose script already has them is shown read-only and its script kept as it is.
  The decompiler always reads them. A map saved with them is marked as needing NoX Core in the
  editor's `.nxe` sidecar (never in the .map, which stays readable by the original game) and the
  map validator warns that it needs a NoX Core server.
- **Revert:** have ScriptHost::objectVar / setObjectVar give no storage (the original game
  crashes there instead, so there is no faithful behaviour to restore); leave the compiler option
  off.

### VD-78: Scripts built on the original game's memory tricks are refused, clearly

- **Vanilla:** the interpreter never range-checks a CallBuiltin's id. Some community maps use that:
  a call of an id far past the table (973229) jumps into the interpreter's own stack and runs the
  map's machine code, which installs extra builtins (211-218) that read and write raw memory. The
  original game runs them.
- **Ours:** NoX Core never runs map-supplied machine code or raw memory access. Until now such a
  map hung or half-ran (an unknown id pops nothing, the stack drifts, a loop spins till the step
  budget). Now a script calling any builtin id from 211 up outside NoX Core's own range
  (1024-2047) is refused (`script::memoryTrickBuiltin`, one walk of the code at load):
  - a game host (GameHost) never loads such a map: as its first map it throws `MapRefused` (noxsdl
    shows the notice); picked (Server Settings' Go, the console's load, a vote) or reached by an
    exit, the game stays on its map, loaded again as for a map that can't be read (a solo game's
    from the copy its exit just saved; with no copy, as after a saved game's load, afresh from its
    file), and everyone is told; such maps are left out of the Server
    Settings' list, the map vote and the map cycle;
  - the server's script host never starts such a script (any other load: a bare Server);
  - the map editor shows it read-only, whatever its settings, and its validator warns.

  The words: "<Map> uses memory tricks of the original game that NoX Core does not run. Look for a
  NoX Core version of it." No stock map calls such an id.
- **Revert:** none wanted (the owner's decision: NoX Core never runs these scripts).

### VD-33: A host's goodbye and a client's leave wait in the background

- **Vanilla:** a host quitting with other players sends them MSG_SERVER_QUIT and sits in a modal
  "Please Wait... / Shutting down server..." box till they have all answered (original_bugs.md,
  OB-230: no limit), then ends its session. A client leaving waits for its OUTGOING_CLIENT's ack in
  a loop of 50 ms sleeps, up to 20 s, the window neither drawn nor taking input meanwhile (the
  whole 20 s when the server has gone).
- **Ours:** noxsdl's host goes back to the menus at once; the game it left keeps running on its own
  thread till every player has acked or 5 s have passed (2 s more at most when the program quits),
  then closes every stream with SERVER_CLOSE (LocalHost::retire, noxsdl/src/local_host.cpp). The
  client keeps its 20 s wait for the ack but its window goes on drawing and taking input.
- **Ours, the leaving notice:** while the client waits for that ack, noxsdl says so in a small
  window drawn like the lag window (discon.wnd's, its buttons left off): "Leaving the game: the
  server isn't answering. Waiting up to 20 seconds for it to confirm..." with the seconds left
  counting down (noxsdl/src/leaving_notice.hpp, DisconWindow::setNotice; the wait so far from
  HeadlessClient::quitWaitedMs). After the lag window's Exit it shows at once; after an ordinary
  leave only once the wait has lasted a second, so a quick leave shows nothing. The wait itself
  and what follows it (the game list, with the Timeout notice after Exit) are as before.
- **Why:** a frozen window on leave is what the player reported as the game hanging; the clients
  see the same messages, in the same order, either way. The exe's window stands frozen through
  the client's wait, saying nothing; ours keeps drawing, so it tells the player why nothing seems
  to happen for up to 20 seconds.
- **Revert:** destroy the host at once in LocalHost::retire after beginQuit (the players then get
  only SERVER_CLOSE, as if every ack were in). For the notice: pass nothing to
  DisconWindow::setNotice in main.cpp's frame.

## Server: hangs

### VD-36: The latency report gives up when no player can be picked

- **Vanilla:** the server's latency report (SrvNet_BroadcastNextPlayerLatency: MSG_REPORT_ALL_LATENCY
  every 500 ms) walks the players round from the last one reported for the next that is the host's
  own player or has a latency over 0. With no host's player in the game (a dedicated server) and
  every latency 0 (as each is till its first five round trips are in) the walk never ends
  (original_bugs.md, OB-226): the server hangs.
- **Ours:** GameHost::reportNextLatency (noxcore/src/server/game_host.cpp) walks the players once
  round and, finding nobody, reports nothing that time; whenever there is someone to report it
  picks the same player the exe's walk does, so pings work as they do on a stock server.
- **Why:** a hung server is no behaviour to keep, and keeping ours was approved. Clients see the
  same reports whenever the exe's search would have ended.
- **Revert:** none wanted (it would hang a dedicated server); to match the exe exactly, loop the
  search until it finds a player.

### VD-40: Text messages are cut at 254 characters

- **Vanilla:** the server's text message (MSG_TEXT_MESSAGE: scripts' Print, PrintToAll and Chat,
  the server's lines, a unit's speech) carries its length with the end in one byte, and the
  clients copy the text into a fixed stack buffer: 255 characters wrap the length and every client
  misreads the rest of the packet; 256 or more crash them (original_bugs.md, OB-342). A host's
  content pack (strings.patch) can make such a text.
- **Ours:** World::textMessage (noxcore/src/server/world.cpp) sends at most the first 254
  characters, so the length byte is at most 255; shorter texts are sent byte for byte as before.
- **Why:** a crash or a misread packet is no behaviour to keep, and cutting it was approved.
- **Revert:** none wanted (a stock client would crash).

### VD-41: A map script's call is stopped after 1,000,000 instructions (a frame's after 2,000,000) or past a nesting depth

- **Vanilla:** the script interpreter runs a function until it returns, however long that takes:
  a map script that loops for ever hangs the server, and every player in the game with it
  (original_bugs.md, OB-400). A custom map carries its own script, so loading a broken or hostile
  one is enough.
- **Ours:** the interpreter counts the instructions it runs (script::Vm in
  `noxcore/src/script/vm.cpp`). One top-level call (a timer, a handler, an entry point such as
  MapInitialize, a dialog's function), with the script functions it calls and the handlers its
  builtins set off while it runs, may run 1,000,000 (Vm::kMaxSteps). All the calls of one server
  frame may run 2,000,000 between them (Vm::kMaxFrameSteps, started afresh at each frame by
  ScriptHost::newFrame). A call that reaches either is stopped at that instruction: it and every
  script call it was in end there, what they had already done stays done, and the server goes on
  with its frame. Once a frame's budget is spent, that frame's later calls stop before their first
  instruction; the next frame has the whole budget again. Each stop is logged (the dedicated
  server's stderr, noxcore.exe's log) once per function and reason on a map, not once a call or a
  frame (ScriptHost::stopLog, setScriptLog). Instructions are counted, never timed, so a stop
  falls on the same instruction on every machine and in every replay. A stopped call is never
  resumed, so the script's value stack is emptied at the stop: the words it left would otherwise
  hold up the map's later handlers, which wait for an empty stack.
- **Why:** a hung server is no behaviour to keep, and the cap was a decision. Measured over the
  stock maps (every map's start and first ten seconds, the solo campaign chains, the quest and
  co-op runs), the largest single call runs 2,057 instructions (G_Mines's MapInitialize) and the
  busiest frame 2,073: the budgets are about 500 and 1,000 times those, so no stock map comes
  near them and every script under them runs exactly as before. A release build runs about 1.2 to
  9 nanoseconds an instruction (more when each turn calls a costly builtin): a looping call is
  stopped within a few milliseconds, and a map that loops every frame costs its server at most
  about 2 to 20 ms of script a frame. A handler set off inside a running call counts towards that
  call's budget, so a loop that sets one off each turn runs out too.
- **Also, the depth:** where the original nests without limit until it runs out of stack and
  crashes (OB-401), a call is stopped the same way when its script functions nest more than 256
  deep (a function that calls itself without end; Vm::kMaxDepth), or the handlers its builtins
  set off while it runs nest more than 32 deep (a generator's onHurt that damages its own
  generator; Vm::kMaxNested). A handler goes on from the depth it was set off at, so both count
  across the whole call. Each script call takes about 256 bytes of the server's stack in a
  release build and each nested handler about 2 KB: at both limits about 128 KB, of the 1 MB a
  server thread has. Stock maps nest at most 3 script calls and 2 handlers.
- **Revert:** raise Vm::kMaxSteps and Vm::kMaxFrameSteps in
  `noxcore/include/noxcore/script/vm.hpp`. No value matches the original exactly: it has no limit
  and hangs. The depth limits (Vm::kMaxDepth, kMaxNested) are best kept: without them a map can
  crash the server.

### VD-62: A mover at a fork whose every link leads back goes back

- **Vanilla:** a mover at a waypoint with two or more links draws a random one that isn't where it
  came from, in a loop with no way out: when every link leads back (a custom map's waypoint linked
  twice to the same one) the server hangs (OB-032).
- **Ours (`Objects::moverUpdate`):** with every link back where it came from it goes back there,
  drawing nothing. Any other fork draws exactly as before, so stock maps' movers (and the random
  draws after them) are unchanged.
- **Why:** by the owner's decision (2026-11-04): a hung server is no behaviour to keep.
- **Revert:** none wanted (it would hang the server).

### VD-63: A script call with nothing running leaves the stack empty; a refused waiting handler is dropped

- **Vanilla:** a timer's, dialog's, entry point's or the console's call (script_callByIndex)
  leaves the value a function declared to return one on the script stack; from then on every
  handler finds the stack not empty and is put off, and none runs again (OB-204). A handler put off
  that's refused at its turn (a once-only one, marked run before it was put off; a pickup handler,
  whose function is cleared right after) stays first on the waiting list, so no handler behind it
  ever runs (OB-202).
- **Ours (`ScriptHost::call`, `ScriptHost::callBlock`):** a call made with no script running
  empties the stack after it (a call nested in a running script leaves its words to that script, as
  before). A waiting handler that would be refused is dropped from the list at its turn (the shared
  result zeroed, as its refused call did) and the next one waiting is called. The refused one still
  doesn't run. No stock map's timer, dialog or entry-point function returns a value, so stock maps
  run as before. The editor's lints for such functions stay, for maps run on stock servers.
- **Why:** by the owner's decision (2026-11-04): either stopped a custom map's handlers for good.
- **Revert:** in `ScriptHost::call`, drop the `resetStack`; in `callBlock`, call the first waiting
  handler whatever it is.

### VD-93: The save lists' lines are short, one row each

- **Stock:** each save's line has Windows' short date with the time, and "<name> the <class> -
  <place>", all in the large font. With today's four-digit years, a long name or a long place the
  line wraps, and the list's columns no longer line up.
- **Ours (`save_list.cpp`, `solo_saves::whenText`):** the date and time in the small font, the year
  only for a save from another year; "<name> the <class> - <place>", cut with "..." when it's too
  long, a long name before its class and place. The
  same on the Load Game screen, the in-game Save/Load menu and the list of backups.
- **Why:** every save stays on one row and reads at a glance.
- **Revert:** in `savelist::fill`, make the lines as the stock ones and leave out `setColumns`.

### VD-94: The client's `sysop` command is out for now

- **Stock:** `sysop <password>` in a joined game sends the server the password (MSG_SYSOP_PW). When
  it's right, the player may give the server its console commands from then on.
- **Ours (`noxsdl/src/console_commands.cpp`):** the command says it isn't in NoX Core yet. Our servers
  still take the password from the original client.
- **Why:** it can be abused.
- **Revert:** send the password in the command's handler; the server's side is done.

### VD-95: The HD animations' bow is drawn over the clothes facing left

- **Stock:** facing up-left, left and down-left (AnimDirs 0, 3 and 6) the weapons are drawn under the
  clothes, whatever they are. A bow is held on the side toward the eye there, so the shirt and the
  trousers cut it in two while the head and the hands don't.
- **Ours (`playerLayers`, `PlayerLook::hdArt`):** with HD animations in use the bow goes over the
  clothes at those three. Its pictures have what is really in front of it cut out already. The
  original's pictures, and every other weapon, are drawn in the stock order.
- **Why:** the bow stays whole.
- **Revert:** leave out `bowOver` in `playerLayers`.

### VD-96: An Oblivion staff saved without its enchantments gets them back

- **Stock:** the Heart of Oblivion and the Oblivion Wierdling are enchanted as they are made, and a save
  or map names an item's enchantments, so a staff loads with exactly what was saved.
- **Ours (`readObject`, world.cpp):** either staff loaded with no enchantment at all is given its own.
  One with any enchantment keeps what it has.
- **Why:** builds up to 1.0.3 made them without, and characters were saved that way.
- **Revert:** leave out the `enchantOblivionStaff` call in `readObject`. Meant to go by itself: only for a while,
  until those characters have been loaded once (from 2027-01-09 on).

### VD-97: A sentry that doesn't turn points at its start as a saved game loads

- **Stock:** a save has a sentry's angle for now, and it loads with exactly that.
- **Ours (`readObject`, world.cpp):** in a saved game's copy, one whose turn speed is 0 is pointed at its start.
  A turning one, and a map's own, keep the angle the file has.
- **Why:** builds before 2026-12-25-5 aimed such sentries due east, and games were saved that way.
- **Revert:** leave out the `switchToSolo` check in `readObject`. Meant to go by itself: only for a while,
  until those saves have been loaded once (from 2027-01-09 on).

### VD-98: A chest puts nothing right at a wall (#137)

- **Stock:** a chest lays what it holds on three spots on its side (a crypt chest, which has no facing: the
  opener's side). It only asks whether a wall cuts off the way to a spot. One that ends right at a wall is
  taken, and the item lies half in or behind it.
- **Ours (`chestDrop`, collide.cpp):** a spot with less than an item's room (10) to a wall counts as cut off
  too: the item is at the opener's feet, as the game does it for the others.
- **Why:** a potion in War04b's crypt lay behind the wall.
- **Revert:** leave out `room` in `chestDrop`.

### VD-99: The quiver is seen on the back

- **Stock:** a player's or NPC's worn quiver has pictures, but the draw of the worn weapons starts after it: it's
  never seen.
- **Ours (`playerLayers`, player_art.cpp):** it's drawn, over the clothes when the back or a side is seen, else
  right after the body. Under a cloak it isn't. In the 3D view it hangs on the back in every action; in 2D it's
  missing in the actions the game has no picture of it for, unless the HD animations' pack has one by name
  (`packQuiver`; pack_export.hpp says how they go in).
- **Why:** one sees who is out with a bow, and the pictures are the game's own.
- **Revert:** leave out the two `showsQuiver` parts in `playerLayers` and `quiverMaterials`.

### VD-100: The scoreboard has one page more, Match Stats

- **Stock:** F9 goes through the board's own pages (the full board, the teams, the top three) and off again. They
  show each player's score, class and ping. In a solo game F9 does nothing.
- **Ours (`match_stats.cpp`, `match_stats_page.cpp`, `rank_pages.hpp`):** a NoX Core server also counts what each
  player did in the match: kills, assists, deaths, damage done and taken, health given back, and what the mode is
  about (flags captured and brought home, goals, monsters, the time with a flag, the ball or the crown). A NoX Core
  client shows it as one more page, last before off. The end of a match of players against each other opens it by
  itself, and F9 goes on from it to the full board and round as ever; the next map puts back the page that was up
  before. It says who won, or that nobody did, in the place of the original's picture of a victory or defeat, which
  shows on the other pages. At any other end, and on a server that doesn't send the numbers, the board opens as it
  did. The board's own pages are as they were. In a solo game or the campaign, which have none, F9 shows this one
  alone. While it is up, a vote for the next map keeps to its small row at the top and the page stays below it.
- **What counts:** health really lost, so not what armour or a shield kept off, nor more than was left. What a
  player's creatures, missiles, traps, fires and poison do is the player's. Harm to oneself or a team mate counts
  as taken, not as done. Assists are those the kill feed names, but for a team mate of the one who died. Healed is
  what a spell, potion, food or a vampiric blow gave back to oneself or a friend. The numbers start afresh with
  each map, except in the campaign.
- **Why:** players wanted to see more of a match than its score, and to see it when it ends.
- **No change to the game:** nothing in it reads the numbers. The original's players, and NoX Core clients from
  before it (client level 20 and below), are sent nothing.
- **Revert:** leave out `statsFrame` and `sendStatsTo` in `GameHost`; without the numbers there is no such page. For the
  original board at a match's end alone: `RankPages::matchOver` without its `stats`.

### VD-101: The copper sword a warrior starts the campaign with is copper at once
- **What differs:** the sword in hand, in the 2D and 3D views and on the inventory's figure, has its copper blade from
  the start. In the original it is plain steel there until it is put away and taken out again, while its picture in the
  inventory is copper all along.
- **Why:** the original's client loses the sword's material when it dresses the player (OB-171).
- **No change to the game:** the sword is the same one, and nothing else is told or sent.
- **Revert:** `client::World::resetOutfit` with `{material1, 0xFF, 0xFF, 0xFF}`.

NoX Core dedicated server (noxserver)
=====================================

Hosts a Nox game with no window and nobody playing on the machine: for a home server, a spare PC
or a rented one. Players on NoX Core and on the original game can both join.

It needs a copy of your Nox folder (maps, thing.bin, gamedata.bin and the rest). It uses no
graphics or sound, so any small machine will do.

Starting it
-----------
In a terminal, in the folder noxserver is in:

  Windows   noxserver --host Estate --name "My server" --game-dir "C:\GOG Games\Nox"
  Linux     ./noxserver --host Estate --name "My server" --game-dir ~/nox

Without --game-dir it looks where the NoX Core client looks: NOX_DATA, the current folder, then
the usual installs. "quit" or Ctrl+C stops it. noxserver --help lists every option.

To try it out first, add --local: only players on the same machine can join.

Letting players in
------------------
- Open UDP port 18590 in the machine's firewall, and forward it to the machine in your router if
  it's at home. --port picks another.
- Players on your network see the game in Network Game. Others can add your address with
  Add/Remove there.
- To be in the online game list too, give an XWIS login:

    Windows   set NOXSERVER_XWIS_PASSWORD=yourpassword
              noxserver --host Estate --xwis YourNick
    Linux     NOXSERVER_XWIS_PASSWORD=yourpassword ./noxserver --host Estate --xwis YourNick

  A new nick becomes your account. Use one you don't play with: a login can only be used in one
  place at a time.

Examples
--------
  Capture the flag, teams, 10 captures or 20 minutes:
    noxserver --host CapFlag --mode ctf --teams --lessons 10 --time 20
  Eight players, a password, a message for everyone who joins:
    noxserver --host Estate --max-players 8 --password sesame --motd motd.txt
  Delve, or Undead Tide (their lobbies are made for you):
    noxserver --delve
    noxserver --undead-tide
  A mod from the mods folder beside noxserver, by its id:
    noxserver --mod deep_delve

The co-op campaign is hosted from the NoX Core client only.

Weapons and armour come back 30 seconds after someone takes them, as the original game starts out.
--no-weapons-respawn turns that off, and so does "set weapon respawn off" in the console.

Maps change after each match by the game folder's mapcycle.txt, or the file --map-cycle names.
Without one the same map is played again. With a cycle, NoX Core players vote for the next map
when a match ends. --no-map-cycle turns the cycle off: the same map is played again unless a
player calls a vote. --no-map-vote turns voting off.

Use --camper-alarm to mark campers. The alarm is always on in CTF and Elimination.

The console
-----------
Type host commands while it runs:

  list users                who's in
  show game, show mode      current game and active mode
  kick NAME, ban NAME       out, or out for good
  load MAP                  change maps within the current mode, or leave a chat lobby
  newgame                   return to the So_Druid chat lobby
  newgame chat So_Beach     use a different chat map
  newgame ctf CapFlag       start a new match directly, without a lobby
  newgame arena Estate      switch back to Arena
  newgame arena Estate teams 4   start with four fresh teams
  newgame arena Estate ffa       start without teams
  broadcast TEXT            a message to everyone
  set lessons N, set time N, set players N
  help                      the rest

In a standard network game, newgame MODE MAP starts a fresh match even on the current
map. MODE is arena, ctf, flagball, kotr or elimination. The map must support that mode.
CTF and Flag Ball enable team play. The server stays up and connected players load the
new map. This does not change the startup settings or switch into or out of mods or Quest.

Team management
---------------
  team list                 show team IDs, scores, rosters and unassigned players
  team create "Red Foxes"   add a team and enable team play
  team rename 1 Reds        use a unique name (up to 19 UTF-16 units)
  team assign 1 "Player One"  move an active player by name
  team delete 1             redistribute that team's players; last team turns teams off
  team balance              fill gaps, moving only enough players to even the sizes
  team shuffle              randomly redistribute the players
  team clear                remove all teams and return to free-for-all
  set teams on|off          enable default teams if none exist, or clear all teams
  set autoassign on|off     distribute unassigned players when enabled; the engine
                            also reshuffles when leaving a non-chat match
  set teamdamage on|off     allow or prevent damage to teammates

Omit the newgame suffix to keep existing teams. Explicit teams [N] replaces them
and distributes players; N defaults to 2. Arena and Elimination accept 2-16 teams
(colours repeat after nine). CTF and Flag Ball require two teams; use teams 2 to
replace a larger roster. KotR supports ffa or teams 2 on maps with matching crowns.
Change the team count for flag and crown modes with newgame, not during play.
In chat, with autoassign off, players choose teams by proximity to flags only
when all teams have bases. Use quotes around names containing spaces.

With --sysop PW, players on the original game who know the password can use them from the game,
with its console's sysop command.

Running it as a service (Linux, systemd)
----------------------------------------
/etc/systemd/system/noxserver.service:

  [Unit]
  Description=NoX Core server
  After=network-online.target

  [Service]
  User=nox
  WorkingDirectory=/home/nox/noxcore
  ExecStart=/home/nox/noxcore/noxserver --host Estate --name "My server" --game-dir /home/nox/nox
  Restart=on-failure

  [Install]
  WantedBy=multi-user.target

Then: systemctl enable --now noxserver. To run several servers on one machine, give each its own
--port.

Building only the server
------------------------
It needs a compiler, CMake and Ninja, and none of the graphics or sound packages:

  Windows   cmake --preset msvc-release -DNOX_BUILD_SDL=OFF
            cmake --build --preset msvc-release --target noxserver
  Linux     cmake --preset linux-release -DNOX_BUILD_SDL=OFF
            cmake --build --preset linux-release --target noxserver

It's then in build/<preset>/noxserver. BUILDING.txt has the rest.

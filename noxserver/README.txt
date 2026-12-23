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
Without one the same map is played again. NoX Core players can also vote for the next map.

The console
-----------
Type the original game's host commands while it runs:

  list users                who's in
  kick NAME, ban NAME       out, or out for good
  load MAP                  change the map
  broadcast TEXT            a message to everyone
  set lessons N, set time N, set players N
  help                      the rest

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

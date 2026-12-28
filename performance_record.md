# Performance work: record of changes and timings

28 December 2026. Made and measured on `main` at `0b98934`, then moved onto the parent project's `main` at `2fca8b5`, where the main numbers were taken again and
the checks run again ("On the new `main`", below). The rule: nothing may change what the game does or draws. Each change is a commit of
its own, in the order they have here.

## In short

| at 2560x1440, on the machine described at the end | before | now |
|---|---|---|
| CPU time of a frame in play: Estate, 8 bots, all light looks | 1.20 ms | 0.75 ms |
| the same, dynamic shadows and all looks off: CPU | 0.62 ms | 0.27 ms |
| single player (war01a): CPU | 1.30 ms | 0.85 ms |
| first person, in play: CPU | 1.56 ms | 1.05 ms |
| the map editor, its first view: CPU | 1.82 ms | 1.03 ms |
| the map editor, zoomed out over war01a (the dearest view there is): CPU | 11.3 ms | 4.8 ms |
| the whole frame in play, the graphics card's part too * | 1.60 ms (about 625 a second) | 0.86 ms (about 1160) |
| start to the first picture | 0.76 s | 0.48 s |
| start to being in a hosted game | 1.22 s | 0.81 s |
| the whole program in play, vsync on at 240 Hz | 34% of a core | 24% |
| shaders compiled in the middle of a game, a new version's first game of 40 s * | 6-28 ms, up to 12 ms in one frame | 0.1 ms |
| shaders compiled in the frame a coloured light first comes into view in, a new version's first time * | 116 ms | 20 ms |

(\* before the last move, see below; the others on `2fca8b5`.)

Thirteen changes, 38 files. Every picture and every network message compared came out the same as before, to the last bit, but for two small animations that also
differ between two runs of the old program (see "How it was checked"). What it costs is under "What it costs".

## The changes

Times are milliseconds of a frame at 2560x1440 on the machine described at the end. "CPU" is our work and SDL's up to the
wait for the graphics card; "whole" is the whole frame. `estate8` is a hosted game on Estate with 8 bots, dynamic shadows and all
six looks on. Builds in one table were timed in turns in one run; the same build varies by 2-3% between runs, so numbers from
different tables don't add up exactly. The numbers with changes 1 to 12 are from `0b98934`.

### 1. SDL: a pipeline that's bound already isn't bound again

`cmake/patches/sdl3_gpu_pipeline_binds.cmake`. SDL's renderer binds the graphics pipeline for every draw. Nine draws in ten have
the pipeline of the draw before, and each bind makes the Direct3D 12 part set all its state and copy the draw's descriptors again.

### 2. SDL: one upload buffer, kept

`cmake/patches/sdl3_gpu_texture_uploads.cmake`. Each `SDL_UpdateTexture` made a buffer on the graphics card and let go of it (a kernel
allocation both ways). On `0b98934` dynamic shadows updated a texture every frame: 9.2% of the CPU's time went into making the buffer and 7.1%
into destroying it. Now 2 MB are kept, and a frame's updates go in one after the other.

- **This one had a bug, which I found late and fixed.** An update almost as wide as its texture's rows (1985 to 2047 pixels of a
  2048 page) lost the end of its last rows. My first check of 396 pictures passed all the same, as the images happened to come in
  smaller pieces; the later, repeatable check showed dots at tile corners and thin lines on walls in 7 rooms. SDL's patches have had a
  test of their own since (`sdlcheck`, below).
- The new `main` sends up the one texture that changes every frame, the shadow table, through a buffer of its own (`LightMap::copyRows`), which does there what this did on
  `0b98934`. The two get along; this one helps every other update: a new image, a glyph, a piece of the minimap.

### 3. SDL: the object checks remember what they found

`cmake/patches/sdl3_object_checks.cmake`. 5500 times a frame SDL locks a table and looks up a texture or the renderer in it, 6.4% of
the CPU's time. Each thread now remembers the last ones it found, until any object is made or destroyed. The checks are as strict as
before.

| estate8 | CPU mean | p50 | p95 | p99 | max | whole p50 |
|---|---|---|---|---|---|---|
| baseline | 1.117 | 1.099 | 1.182 | 1.471 | 3.31 | 1.433 |
| + 1 | 1.072 | 1.060 | 1.140 | 1.370 | 2.27 | 1.423 |
| + 2 | 0.997 | 0.988 | 1.065 | 1.218 | 2.88 | 1.151 |
| + 3 | 0.901 | 0.891 | 0.965 | 1.060 | 3.87 | 1.054 |

### 4. Optimised builds are compiled and linked as release builds are

`cmake/NoxOptimize.cmake`. The `msvc-release` preset is CMake's RelWithDebInfo, whose own flags are half a debugging
build's: `/Ob1` inlines only what's marked inline, and `/INCREMENTAL` sends every call through a jump table and keeps unused code in. Now
the compiler inlines as `/O2` does, and the link is a plain one (`/INCREMENTAL:NO /OPT:REF /OPT:NOICF`).

| estate8 | CPU mean | p50 | p95 | p99 | max | whole p50 |
|---|---|---|---|---|---|---|
| changes 1-3 | 0.957 | 0.941 | 1.039 | 1.171 | 4.46 | 1.108 |
| changes 1-4 | 0.854 | 0.845 | 0.922 | 1.033 | 2.59 | 1.007 |

- `noxcore.exe` is 29 MB instead of 54.
- **The exact original maths is left as it was.** noxcore, the modes and Luau, which figure with the processor's rounding set towards
  zero as the original game does, keep `/Ob1`: with more inlined, the compiler could work more sums out beforehand, and it rounds to nearest.
- The linker keeps one copy of an inline function that both the client and noxcore have, and that can be the client's, with more inlined. So I
  compared the machine code of all 26,743 such functions: 56 figure in floats, 21 of those differ, and all 21 do the same float
  operations in the same order (the server's float dice among them). Nothing is worked out beforehand in them.
- A point against incremental links besides: Visual Studio's linker crashed in one while I worked (`LNK1000: Internal error during
  IncrBuildImage`), cured by deleting `noxcore.ilk`.
- The tools get it too. `noxshadows` makes the same files, byte for byte (113,799 of the game's images; the HD pack's 2,827), the first in 0.84 s
  instead of 0.95.

### 5. The sight is kept while nothing in it has changed

`noxsdl/src/sight.cpp`. Every frame worked out the three regions we see (floor, walls, objects) and drew the mask that blacks out the rest,
at twice the screen's size. Both depend only on whole numbers: the view, the walls near it and what stands in the way. Now they're
compared with the last frame's, and worked out or drawn again only when one differs. The mask is compared by its corners as they come
out, so a zoom, a shake or an option can't be missed.

### 6. The floor's tiles are kept between frames

`noxsdl/src/map_view.cpp` (`drawKept`). Every frame drew each floor tile in view into the floor's own texture: about 420 of the frame's
518 draws. Tiles always lie on whole texels there, so what stays in view stays the same to the last bit. Now a second texture holds the
tiles alone and only the strips that come into view are drawn; standing still, none. Water, decals and light go on top as before. It's drawn
whole again when the zoom, the map's tiles, an image or the image cache changes. The old way is still there for a map editor session's
pending edits, tiles still being made, big views in pieces, and SDL's other renderers.

- **My first version was wrong, and the picture check caught it.** Tiles reach past the view's right and bottom edge; mine was black there. I
  had reasoned that nothing reads those texels, but the relief's shader now and then reads one texel past the view. The ends are kept too now.

### 7. SDL: one Direct3D device at the start, not two

`cmake/patches/sdl3_d3d12_one_device.cmake`. To see whether Direct3D 12 works here, SDL loads it, makes a whole device and throws it
away; a moment later it loads everything again and makes the real one. Now the first is kept until the real one is made, which then costs
next to nothing (Direct3D gives the same device out again). Not in debug mode, or with a Direct3D of the program's own.

| changes 5, 6 and 7 together | CPU mean | p50 | p95 | p99 | whole p50 |
|---|---|---|---|---|---|
| estate8, standing: changes 1-4 | 0.850 | 0.845 | 0.910 | 1.007 | 1.005 |
| estate8, standing: changes 1-7 | 0.670 | 0.663 | 0.732 | 0.810 | 0.828 |
| running round and round: changes 1-4 | 0.843 | 0.842 | 0.976 | 1.062 | 1.013 |
| running round and round: changes 1-7 | 0.729 | 0.718 | 0.890 | 0.965 | 0.902 |

### 8. The files' cipher and checksum

`noxcore/src/crypto/blowfish.cpp`, `crc.cpp`. Maps, `thing.bin` and saves are encrypted (Blowfish), and packs are checked whole (CRC-32). A
tenth of the start-up went into decrypting every map to list its game modes, and as much into the shadow pack's checksum. Four blocks now go
through the cipher side by side (none needs another's), and the checksum takes 16 bytes a step instead of one. Whole numbers only: no
rounding, and nothing asked of the processor that any x64 one hasn't got.

| MB/s, one fast core | before | after |
|---|---|---|
| checksum | 807 | 5247 |
| decrypting | 208 | 721 |
| encrypting | 244 | 733 |

Start-up, medians of 7 starts, with and without this change: first picture 573 -> 481 ms, in the game 977 -> 782 ms.

### 9. Small things found in crowds and in the 3D view

- **Coloured sprites take turns with 16 render states** (`state_ring.hpp`, `sprite_cache.cpp`, `gpu_atlas.*`, `gpu_shaders.*`). A team's or an
  armour's colours are numbers given to a render state, and SDL sends off all it has queued before it changes the numbers of a state that's in the
  queue. With one state, every coloured sprite ended a render pass and started another.
- **`flatDistance` for `std::hypot`** in the hot loops (`flat_distance.hpp`; shadows, 3D view). It's the same sum in doubles, without the call and
  the checks round it. Microsoft's: 2.9 billion tries; GCC's on Linux: 1.4 billion; none differs.
- **The wait for new floor tiles** went through its whole list again for each tile that came in (`SpriteCache::awaitAsked`).
- **The kept upload buffer** (2) starts over after a read-back too, not only after a present.

| | before (1-8) | after | |
|---|---|---|---|
| estate8, standing: CPU | 0.664 | 0.632 | |
| running round and round: CPU | 0.710 | 0.660 | |
| CTF with 12 bots: CPU | 0.666 | 0.624 | |
| 3D view, estate8: CPU | 1.100 | 1.051 | `flatDistance` alone |
| the benchmark's stress room: CPU | 1.91 | 1.82 | one render state against 16 |
| the benchmark's stress room: whole | 3.16 | 2.95 | the same: fewer render passes |

### 10. The floor from far out: the map editor and the viewer

`map_view.cpp`, `lighting.cpp`, `sprite_cache.*`, `image_map.hpp`. The dearest view in the whole program was the editor zoomed out over a big
campaign map. A floor that big is drawn in pieces of 4096 x 4096 texels, and each piece did the whole view's work again:

- **The light grid** was worked out into pixels and uploaded for every piece, the same one each time. Now once a frame.
- **Every floor decal in view** was drawn into every piece, nearly all of them outside it. Now the first piece notes where each one lies, and
  the others draw those that reach into them. (What isn't drawn as a plain picture is still drawn into each.)
- **The clock was read for every image used**, to know later which weren't. Now once for each pass over them (`SpriteCache::OneLook`). An image's
  "last used" is then a few milliseconds early at most; it decides what's let go after 3 s or a minute without use.
- **Images are found through a small table** in front of the tree they're kept in (`ImageMap`). All that erases from the tree goes through the
  same class, so the table can't point to an image that's gone.

| CPU mean / whole p50 | baseline | changes 1-9 | changes 1-10 |
|---|---|---|---|
| editor, war01a at zoom 0.15 | 10.86 / 12.43 | 7.45 / 8.78 | 4.41 / 4.70 |
| editor, Estate at zoom 0.2 | 2.94 / 3.86 | 2.15 / 2.55 | 1.43 / 1.63 |
| viewer, Estate at zoom 0.125 | 3.93 / 4.34 | 2.79 / 2.96 | 2.47 / 2.64 |

### 11. Images and maps are unpacked twice as fast

`noxcore/src/video/nxz.cpp`, `noxsdl/src/sprite_cache.cpp`. The averages above hide single long frames, so I looked for those too, in games with a
player in play. One kind was `video.bag`'s segments being unpacked in the middle of a frame, 0.2 ms each, several in a row when something new comes into
view. The decoder took its input bit by bit and sorted its 274 symbols with `std::sort` at each new table. Now it takes 8 bytes at once and sorts by
counting. The format and the encoder's output are the same to the byte.

- 224 -> 494 MB/s over everything there is to unpack here (`video.bag`, `video8.bag`, 54 maps: 13,494 pieces, 383 MB). Maps open faster by it too.
- The client keeps the last 128 segments it unpacked instead of 32 (4 MB at most instead of 1). Running about in Estate for 22 seconds, that's 309 to
  unpack instead of 581, and 12 frames that lose more than 0.3 ms to it instead of 45.
- Both decoders got the same 60,000 damaged streams: the same bytes or the same error for each, but for 381 where the old one's shift was wider than a
  number has bits (undefined in C++); the new one calls those damaged.

### 12. Shaders are made ready before a fight needs them

`noxsdl/src/draw_once.hpp`, `gpu_shaders.*`, `hd_water.cpp`, `frame.cpp`. The other kind was longer: the graphics driver compiles a shader when something is
first drawn with it, 5 to 20 ms each here, 49 ms for the HD water, and the frame waits. So the first glow, puff of smoke or shield of a game made it stutter,
in the middle of a fight. The driver remembers compiled shaders for the next start, but by the program's folder: a new version unpacked into a
new folder starts from nothing.

Now each of our effects' shaders is drawn with once, unseen (a triangle without area, into a texture of one pixel), one a frame from the first frame on,
and the water's as a map with water starts.

| shaders made ready after a game's first second (40 s a game): how many, ms together, the longest | before | now |
|---|---|---|
| Estate, 16 bots: the first game from a new folder | 4, 21.2, 10.8 | 1, 0.0, 0.0 |
| ... the second | 7, 13.2, 12.2 | 0 |
| running about in Estate, 8 bots: the first | 8, 27.9, 11.7 | 0 |
| ... the second | 9, 18.3, 17.0 | 1, 0.1, 0.1 |
| CTF, 12 bots: the first | 8, 27.3, 11.1 | 3, 0.1, 0.1 |
| ... the second | 8, 1.4, 0.4 | 1, 0.0, 0.0 |
| single player, war01a: the first | 2, 5.6, 5.6 | 2, 0.1, 0.0 |
| ... the second | 2, 0.4, 0.3 | 2, 0.1, 0.1 |
| all of a game's, its first second too: the first game | 44-54, 308-381 ms | 105-110, 424-481 ms |
| ... the second | 44-55, 7-25 ms | 104-109, 12-13 ms |

(A second game still had long ones before when it brought an effect the first one hadn't.)

So the work isn't gone, it's done in the first second, one shader a frame, and there's about 100 ms more of it in that first game: shaders it may never need are made too.

### 13. The coloured light's shaders too

`noxsdl/src/relief.cpp`, `draw_once.hpp`. The one change made for the new `main`. It has a pass that's drawn only where there's coloured light, lava or embers in view
(`shine.frag.hlsl`), and its shader takes the driver longer than any other, 85 ms. With the two others it needs, all in the frame one of them first comes into view in,
that's the longest stop of all. Now each is drawn with once, as in 12, when dynamic shadows come on.

| a walk through con02a in the viewer, a new version's first time: ms of shaders compiled | 1-12 | 1-13 |
|---|---|---|
| up to the first picture | 270.2 | 370.6 |
| on the way | 0.0 | 0.0 |
| as the coloured light comes into view | 115.8 | 19.9 |

Of the 20 that are left, 16 are the HD images' coloured sprites, which a game has in its first frame (your own character), and 4 one of SDL's own shaders. (Measured on
`b600490`, five commits before `2fca8b5`; none of these shaders has changed since.) Coming back from first person makes these render states again; that frame, 11.3 ms by itself,
takes 0.4 ms more.

## All together: baseline against the first twelve

On `0b98934`. Both with the same measuring code, in turns, the Message of the Day's window closed.

| in play, the HUD up; ms | turns | CPU mean | p99 | whole p50 |
|---|---|---|---|---|
| Estate, 8 bots | 2 | 1.213 -> 0.698 | 1.501 -> 0.810 | 1.600 -> 0.863 |
| Estate, 16 bots | 2 | 1.207 -> 0.718 | 1.445 -> 0.854 | 1.603 -> 0.881 |
| running round and round, Estate, 8 bots | 2 | 1.160 -> 0.692 | 1.567 -> 0.916 | 1.561 -> 0.868 |
| CTF, 12 bots | 2 | 1.033 -> 0.598 | 1.213 -> 0.698 | 1.238 -> 0.776 |
| single player, war01a | 4 | 1.303 -> 0.818 | 1.487 -> 0.926 | 1.643 -> 0.976 |
| single player, a forest (war03a) | 2 | 0.730 -> 0.471 | 0.867 -> 0.581 | 0.961 -> 0.633 |
| jumping about the map, twice a second | 3 | 0.915 -> 0.560 | 1.513 -> 0.826 | 1.276 -> 0.742 |
| Estate, 8 bots, the 3D view | 3 | 1.140 -> 0.760 | 1.283 -> 0.882 | 1.306 -> 0.903 |
| Estate, 8 bots, dynamic shadows and all looks off | 2 | 0.631 -> 0.255 | 0.732 -> 0.321 | 0.793 -> 0.401 |
| the forest, the same off | 2 | 0.363 -> 0.165 | 0.424 -> 0.212 | 0.502 -> 0.286 |

| watching (`estate8`: Estate, 8 bots, no HUD), the viewer and the editor; ms | turns | CPU mean | p99 | whole p50 |
|---|---|---|---|---|
| estate8 | 2 | 1.127 -> 0.627 | 1.403 -> 0.761 | 1.463 -> 0.792 |
| estate8 at 1920x1080 | 3 | 1.122 -> 0.638 | 1.475 -> 0.758 | 1.458 -> 0.778 |
| estate8 in the 3D view | 3 | 1.500 -> 1.039 | 1.763 -> 1.188 | 1.641 -> 1.177 |
| estate8, dynamic shadows and all looks off | 3 | 0.589 -> 0.214 | 0.780 -> 0.270 | 0.733 -> 0.349 |
| estate8 without the card's shaders (`--no-gpu`) | 3 | 0.412 -> 0.206 | 0.528 -> 0.289 | 0.445 -> 0.220 |
| viewer, Estate at zoom 0.25 | 2 | 3.582 -> 2.313 | 4.138 -> 2.607 | 3.990 -> 2.498 |
| viewer, Estate at zoom 0.125 | 2 | 4.009 -> 2.445 | 4.706 -> 2.744 | 4.437 -> 2.602 |
| map editor, Estate, its first zoom (0.75) | 2 | 1.784 -> 1.043 | 2.030 -> 1.174 | 2.169 -> 1.257 |
| map editor, Estate at zoom 0.2 | 2 | 2.994 -> 1.467 | 3.521 -> 1.679 | 3.899 -> 1.688 |
| map editor, war01a at zoom 0.15 | 2 | 10.571 -> 4.444 | 11.663 -> 5.100 | 12.162 -> 4.723 |

| the lighting benchmark's rooms, all looks, ms, best of 2 turns | CPU | whole |
|---|---|---|
| even | 0.748 -> 0.412 | 1.427 -> 1.010 |
| creatures | 0.589 -> 0.297 | 1.259 -> 0.873 |
| crowd | 1.172 -> 0.725 | 1.985 -> 1.452 |
| stress | 2.477 -> 1.764 | 3.620 -> 2.723 |

| start-up, ms since the program was started, medians | renderer made | first picture | in the game |
|---|---|---|---|
| into a hosted game (7 starts) | 472 -> 301 | 757 -> 487 | 1199 -> 791 |
| into the map editor (5 starts) | 462 -> 297 | 758 -> 521 | |

| everyday use, vsync on at 240 Hz (3 turns): the whole program, driver and hosted server too | % of a core | private memory, MB |
|---|---|---|
| in play, 8 bots | 37.3 -> 22.8 | 1020 -> 1082 |
| the same in the 3D view | 35.0 -> 23.9 | 1047 -> 1053 |
| map editor | 51.1 -> 30.2 | 915 -> 931 |
| main menu | 5.1 -> 4.4 | 555 -> 559 |

| server, a minute of play, best of 3 turns | ms of CPU per second of play | map load, ms |
|---|---|---|
| Estate, 16 bots | 5.34 -> 5.17 | 46 -> 29 |
| Estate, 31 bots | 16.3 -> 16.6 | 46 -> 30 |
| CTF, 16 bots | 3.89 -> 3.78 | 47 -> 30 |
| TakRP, 12 bots | 5.80 -> 5.63 | 55 -> 37 |
| G_LOTDD, quest, 6 bots | 3.06 -> 2.91 | 62 -> 44 |
| G_Lava, quest, 6 bots | 6.39 -> 6.22 | 57 -> 38 |
| G_Mines, quest, 4 bots | 2.75 -> 2.53 | 60 -> 41 |

## On the new `main`

`2fca8b5` is twelve commits on from `0b98934`: soft shade in things' own shapes, coloured light, glowing lava and light on items (#128), coloured light drawn only where there
is some, armour values, the smaller HUD, the options' lists, Dispel Undead (#132 to #135), and for the 3D view the 2D view's lighting, rain and snow, bridges to walk over and gear
that fits better. The changes went onto it without a conflict. Of the 38 files only `lighting.*`, `map_view.*`, `sprite_cache.*`, `view3d.cpp` and `relief.cpp` have new code next
to theirs; the others are byte for byte the ones checked on `0b98934`, SDL and its patches among them.

`2fca8b5` against all thirteen, in turns:

| CPU time of a frame, ms | turns | mean | p50 | p99 |
|---|---|---|---|---|
| in play, Estate, 8 bots | 2 | 1.204 -> 0.749 | 1.192 -> 0.744 | 1.398 -> 0.877 |
| in play, CTF, 12 bots | 2 | 1.159 -> 0.681 | 1.144 -> 0.672 | 1.390 -> 0.827 |
| running round and round, Estate, 8 bots | 2 | 1.194 -> 0.801 | 1.205 -> 0.794 | 1.805 -> 1.141 |
| single player, war01a | 2 | 1.301 -> 0.848 | 1.298 -> 0.840 | 1.562 -> 0.993 |
| first person, Estate, 8 bots | 2 | 1.564 -> 1.053 | 1.548 -> 1.037 | 1.860 -> 1.258 |
| in play, Estate, 8 bots, dynamic shadows and all looks off | 2 | 0.623 -> 0.268 | 0.616 -> 0.265 | 0.824 -> 0.346 |
| map editor, Estate, its first zoom (0.75) | 2 | 1.817 -> 1.032 | 1.798 -> 1.024 | 2.026 -> 1.159 |
| map editor, war01a at zoom 0.15 | 2 | 11.306 -> 4.760 | 11.255 -> 4.755 | 12.044 -> 5.220 |

| the lighting benchmark's rooms, all looks, ms, best of 2 turns | CPU | whole |
|---|---|---|
| even | 0.651 -> 0.427 | 1.350 -> 1.060 |
| coloured-lights | 0.670 -> 0.464 | 1.416 -> 1.128 |
| floor-lava | 0.685 -> 0.458 | 1.423 -> 1.115 |
| creatures | 0.456 -> 0.307 | 1.119 -> 0.914 |
| crowd | 1.002 -> 0.716 | 1.779 -> 1.459 |
| stress | 2.430 -> 1.947 | 3.667 -> 2.974 |

| | before | now |
|---|---|---|
| start-up into a hosted game, medians of 7: renderer made, first picture, in the game | 476, 760, 1222 ms | 304, 484, 806 ms |
| everyday use, in play, vsync on at 240 Hz (3 turns): % of a core; private memory | 33.9; 1052 MB | 24.2; 1092 MB |

By then frames were held to the screen's 240 a second with vsync off too, by the driver or Windows and not by the game. So there's no whole frame to give in play (the benchmark's
rooms aren't shown while they're timed), and with a pause after each frame the CPU's part takes a little longer than at full speed. Both builds had it alike.

| Checked again on `2fca8b5`, all thirteen in | How much | Result |
|---|---|---|
| Rooms and places in the 2D view, in four settings (coloured lights, lava, embers and items in light among them) | 396 pictures | all the same |
| First person, in three settings; without the card's shaders | 297; 99 pictures | all the same |
| The 3D view from above, in three settings; first person with models (both with a small model pack of my own, 10 plain shapes for 76 things) | 297; 99 pictures | all the same |
| Rain, snow, storm and fog, each in the 2D view, in first person and from above in 3D | 1,188 pictures | all the same |
| 33 maps from far out, in three settings | 396 pictures | all the same |
| The map editor | 140 pictures | all the same |
| The HUD and the game's windows | 34 pictures | the same, but for the console's blinking cursor. (Once an autosave had failed in the old build and its message was in the picture, see "Found and left alone"; the same when repeated.) |
| The kept floor against one drawn from nothing, a moving, zooming view | 47,009 frames | none differs |
| The same with images let go all the time | 3,436 frames | none differs |
| The same in the map editor while tiles are painted and erased | 10,009 frames | none differs |
| The server: nine scenarios with two seeds | 18 games | all the same |
| The build of everything and the project's tests (`ctest`): Visual Studio, and GCC 13 on Ubuntu 24.04 | | no new warnings; pass |
| On `b600490`: a whole build from nothing with Visual Studio; and each commit that changes the program's own code, by itself | | passes; each compiles and links |

## How it was checked

This is what was done on `0b98934`, with the first twelve changes (13 and what was repeated are above). The programs compared differ only in those; both have the same measuring
code. "The same" means to the last bit. Unless a line says otherwise, it was run on the last version of the code.

| What | How much | Result |
|---|---|---|
| Rooms and places in the 2D view, in four settings (light looks off, all on, dynamic light off, original art) | 396 pictures | all the same |
| The 3D view, in three settings | 297 pictures | all the same |
| Without the graphics card's shaders (`--no-gpu`) | 99 pictures | all the same |
| 33 maps from far out, zooms 0.125 to 0.7, in three settings | 396 pictures | all the same |
| The map editor: ten maps, HD and original art, seven zooms | 140 pictures | all the same |
| The HUD, inventory, map, console, controller screen and option pages over a world that stands still, with and without shaders | 34 pictures | the same, but for the health bar's bubbles and the console's blinking cursor, which differ between two runs of the baseline too |
| Four of those on Vulkan | 16 pictures | all the same |
| The kept floor against one drawn from nothing, each frame of a moving, zooming view over 29 maps | 47,859 frames | none differs |
| The same with images let go all the time | 7,955 frames | none differs |
| The same in the map editor while tiles are painted and erased at random (19,216 of them) | 9,996 frames | none differs |
| The server: every datagram both ways and the whole world each frame, a minute of play, nine scenarios (deathmatch, CTF, quests, Tide, Delving), six of them with seven seeds | 45 games | all the same |
| SDL as the project has it against the patched one: random updates, draws, target switches, read-backs, and textures used after their end (Direct3D 12, Vulkan, a second thread making and destroying objects) | 72 seeds | all the same |
| The cipher and the checksum against plain ones, every length to 600 bytes, 40 keys | | none wrong |
| The decoder against the old one: every packed piece in the game's files, 400 of the encoder's, 60,000 damaged | 73,894 pieces | the same (see 11) |
| A game on Vulkan with the Vulkan SDK's validation layer watching | 1 game each | nothing reported, before or now |
| The project's own tests (`ctest`): Windows and Linux | 2 | pass |
| A whole build from nothing, SDL downloaded and patched by the build itself: Visual Studio, and GCC 13 on Ubuntu 24.04 | | builds, no new warnings |
| The project's tools, before and now: `noxshadows`, `noxmodels` (36 textures, 2 files packed) and ten pages of the Content Editor | 113,799 + 2,827 images looked at; 38 files; 10 pages | the same files, byte for byte; the same pages, but for two with a picture that moves (they differ between two runs of the old one too) |

**Not checked:** characters drawn as 3D models (there's no real model pack on this PC; for things a small one of my own stood in, above); how it looks on Linux (it was only built and tested there); other
graphics cards than this one. There are no unit tests of the engine in this tree, so the comparisons above are what the claim rests on.

**On the picture checks.** The baseline itself draws some rooms in one of two pictures from run to run (a few pixels 1/255 apart): HD images are put on
their texture pages in the order they're first drawn, which depends on timing. So the checks have a repeatable mode: once the view stands still, every
image is let go and made again in drawing order. Then the baseline draws exactly one picture a room.

## What it costs

- **Links take longer.** A build after a change in one file takes 9.8 s instead of 5.6 (7.8 instead of 3.8 for a file of noxcore's), as the program is linked whole
  each time. The way back, if that's worth more to you than the 6% of a frame it brings: take the second `foreach` out of `cmake/NoxOptimize.cmake`.
- **The first build after this one is a whole one** (the flags and SDL have changed): about five minutes here.
- **Memory:** 4 to 62 MB more in all, the most in play in 2D (1020 -> 1082), and about 28 MB more of the graphics card's at 2560x1440 (the kept floor).
- **The first second** compiles all effect shaders (see 12): about 100 ms more of it on the first start from a new folder, 5 ms on later ones, spread over the frames.
  With dynamic shadows on another 100 ms, in their first frame (see 13).
- **Four more SDL patches to carry.** Like the ones there were, they stop the build with a message if a new SDL's code isn't what they expect.

## Tried and dropped

- **More of a draw's state left as it is** (viewport, the shaders' numbers, the vertex buffer's place): 0.908 ms against 0.910. No gain.
- **More image decoding threads** (4 now; 6, 8 and 12 tried): first picture 486, 482, 488 and 486 ms. No difference.
- **A change to the glow shader's order of work**: faster, but some pixels come out 1/255 different.
- **Leaving out the zoomed-out floor's empty pieces**: one costs the graphics card 12.5 microseconds. Not worth it.

## Found and left alone

These would need a change in behaviour, or gain little. The first two are yours to decide.

- **A minimised window** still draws every frame and costs as much as an open one: 22% of a core here (37% before). Not drawing then would save most of it.
- **The graphics card's time** is the light looks themselves: 710 microseconds a frame in 46 passes in `estate8` (793 in 53 before). The largest: the lights added
  up 92, bounce light 57, the relief's second picture 52, ground mist 44. Making them faster means changing shaders, and that changes pixels by 1/255.
- **One frame of 11-15 ms in a game's first second:** the first time the graphics card falls one frame further behind, SDL makes another set of vertex buffers, some 40
  at once. With vsync on both builds do it (before: 16-23 ms). Without vsync only the new one does, as the old one never got far enough ahead of the card.
- **A jump to a part of the map not seen yet** (a teleport) has one frame of 9-17 ms: it waits for its floor tiles, on purpose, and uploads their images.
- **Start-up:** Direct3D and the graphics driver are 45% of what's left. Reading the game's files on several threads might save another 100 ms, but errors and
  the log would come in another order.
- **The 3D view:** walls 25%, the floor's texture 23%, handing it all to the graphics card 22%. Real work, with no single waste left in it.
- **The server** needs 0.5-1.7% of a core with up to 31 players.
- **An autosave can fail** ("The game could not be saved."): twice in my test games, several running at once, both times in the old build. `solo_save.cpp` writes `Player.plr`
  and opens it again at once to add the client's part. Something else having the file just then is my guess (a virus scanner), not proven. None of the changes touches it.
- Small ones: `LightMap::build` fills its grid even when the light is worked out for each pixel (4.5% at the farthest zoom); `SpriteCache::original` looks images up by a
  text (1.8%); the Controller screen adds 0.45 ms while it's open.
- Looked at and fine: map loading on the client, the map vote's pictures (66-392 ms, on a thread of their own), sound, the other windows.

## How it was measured

- Intel Core i9-14900K, GeForce RTX 5090 (driver 32.0.16.2147), 64 GB, Windows 11, 2560x1440 at 239 Hz.
- Everything was built and measured in a private copy with measuring code in it. None of that code is in these changes.
- Builds were timed in turns (A B B A), one at a time, with nothing else running, on the fast cores.
- Server: the real `GameHost` with the project's own bots in one process on a clock of its own.
- Client: the real game, hosted with bots, no vsync unless it says otherwise. "In play" is a player in the game with the HUD up; the tables of single changes, and
  whatever is called `estate8`, watch the same game without a HUD.
- "% of a core" comes from the processor's own cycle counter (`QueryProcessCycleTime`). Windows' user and kernel times are no use here: they're charged by the clock's tick, and
  a program that wakes in step with the screen is charged up to a third too little or too much.
- "In the game" start-up times in the tables of single changes hold about 50 ms of my own measuring code, in every build alike. Those of all changes together don't.

### The baseline, for later comparisons

| server, a minute of play | ms of CPU per second of play | frame p50 | p99 | max |
|---|---|---|---|---|
| Estate, 16 bots | 5.277 | 0.172 | 0.282 | 0.350 |
| Estate, 31 bots | 16.210 | 0.536 | 0.866 | 1.016 |
| CTF, 16 bots | 3.882 | 0.127 | 0.236 | 0.333 |
| TakRP, 12 bots | 5.770 | 0.188 | 0.285 | 0.361 |
| G_LOTDD, quest, 6 bots | 3.012 | 0.099 | 0.141 | 0.184 |
| G_Lava, quest, 6 bots | 6.337 | 0.208 | 0.265 | 0.316 |
| G_Mines, quest, 4 bots | 2.720 | 0.089 | 0.122 | 0.171 |
| Undead Tide, 5 bots, in play | 4.07 | | | 0.84 |
| Delving, 5 bots, in play | 1.33 | | | 0.37 |

A frame of `estate8` before: 518 draws, 460 of them with the pipeline of the draw before; 1499 render commands; 52 render passes; 970 KB of vertices; 5533 of
SDL's object checks; 1 texture update.

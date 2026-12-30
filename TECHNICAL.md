# Technical notes

## Structure

- `source/gx.c`, `gx_tex.c`, `shaders/gx.v.pica`: immediate-mode layer on citro3d:
  - Collects vertices, bundles them by state, draws transparent geometry after opaque geometry, fog via a texture (see Real hardware).
  - Textures from the DS palettes are expanded to RGBA5551 and kept in an LRU cache.
- `source/n3ds.c`, `n3ds_snd.c`, `n3ds_mus.c`: startup, SD access, input, timing, map sub-screen, sound (ndsp), music (TinySoundFont).
- `source/g_save.c`: save games (state is written to the file and re-created on loading)
- `source/w_file.c`: WAD RAM cache
- `tools/`: Python helpers for working with the game data (all take the file as first argument)
  - `wadlist.py`: all lumps of the WAD (name, size, offset); the list is long, so write it to a file: `python3 wadlist.py DOOM64.WAD > lumps.txt`
  - `wadlumps.py`: lumps of the WAD, optionally only those containing a text, or a hex dump of one lump
  - `mapsectors.py`: sectors of a map with a special (light effects etc.) and the area they cover
  - `mapcameras.py`: cameras of a map and the lines that start a camera scene
  - `sf2info.py`: structure of the SoundFont (sizes, samples, loops, presets)
  - `wadcompare.py`: compares two WADs lump by lump (e.g. the WAD from the ROM with the one from the remaster)
  - `wadprobe.py`: decodes the PNG and WAV lumps of the remaster WAD and compares them with ours
  - `dlsinfo.py`: structure of a DLS file (DOOMSND.DLS of the remaster)
  - `sf2dls.py`: compares the music instruments of DOOMSND.SF2 with DOOMSND.DLS
  - `mapcheck.py`: thing types, flags and line/sector specials of the maps that the engine does not know
- All other files: 
  - engine from the DS port
  - GPU accesses in `r_draw.c`, `r_data.c`, `r_main.c`, `st_main.c`, `m_main.c`, `d_main.c` etc. were replaced by GX calls
  - The ARM assembly routines (`d_base.s`) were rebuilt in C in `m_fixed.c` and `r_main.c`.

## Rendering

- Renderer converted from the DS's direct GPU registers to the PICA200 (citro3d)
- Skies (horizon graphics, fire):
  - Drawn in pieces of at most one texture width (texture repeat in 2D passes did not work reliably)
  - Scroll offset comes from the view angle, with the correct sign -> the sky scrolls with the view
- Cloud skies: drawn as a scrolling plane with thunder flashes
- Without a sky (e.g. level 21) none is drawn
- *Flashing: Reduced*: sectors with hard switching lights (strobe, broken light, fire flicker, found by their light thinker) are drawn with a slow pulse instead; glowing and running lights stay as they are. Only the drawing changes, not the game logic
- Differences from the DS version:
  - The DS's 1/16 shift of the 3D scene to the left was not adopted
  - 60 fps: logic at 30 Hz/tics, frames interpolated (`source/r_interp.c`) at up to 60 Hz

## WAD Loading

- The entire WAD (~18 MB) is loaded into RAM at startup
- Loading from SD card is slow: individual SD reads cost 8-10 ms each

## Music

- Rendered with TinySoundFont (MIT license, `tsf.h`/`tml.h`)
- Adapted to int16 samples for the 3DS
- Runs in its own thread: New 3DS on core 2 (32728 Hz), Old 3DS on core 1 with a 40% CPU limit (27273 Hz)
- ndsp is only driven from the main thread
- The entire SoundFont (~5 MB) is loaded into RAM at startup
- Sound on real HW needs DSP firmware dumped in `sdmc:/3ds/dspfirm.cdc`
- On exit the music thread is stopped first, then graphics and log are closed

## Save games

- *Save Game* and *Load Game* are in the pause menu (Load also in the main menu)
- 6 slots: `save1.sav` ... `save6.sav` in the data folder
- X on a used slot deletes it
- Saved: the whole state of the level (player, monsters and objects, moving doors and lifts, lights, switches, counters)
- Loading builds the level and puts the saved state in (fast, independent of play time)
- log.txt says "checksum matches" or "DEVIATION" after loading
- Not saved: laser shots in flight and debug cameras
- Save games of other versions cannot be loaded

## Settings/Logging

- All options of the Options menu and the FPS counter are stored in `settings.cfg`
- Also writes `log.txt` (startup, memory, errors) -> useful for debugging, include it when reporting problems!
- Both files are in the data folder `sdmc:/3ds/doom64/`
- Errors (`I_Error`) are shown on the top screen and written to `log.txt`

## Performance

- VSync:
  - Every frame starts at the vblank (`C3D_FRAME_SYNCDRAW`) -> even frame delivery
  - A frame that needs more than 16.7 ms from the vblank to its end is shown at 30 fps
  - *Options > Display > VSync*: On (default) or Off (no waiting: can be faster in heavy scenes,
    but the picture may tear)
  - With VSync off the bottom screen is only sent again after its buffers have switched (two
    vblanks), so the map does not tear; it may keep its picture for a frame
  - *Options > Display > FPS Limit*: 30, 40, 50, 60 (default) or Off (no limit). With VSync on only
    30 and 60 can be selected (the frame always starts at the vblank)
- Stereoscopic 3D:
  - Switched on and off by the 3D slider of the console
  - The 3D scene is drawn twice (once per eye); HUD, menu and sky stay at screen depth
  - Right eye reuses the draw calls of the left eye: same batches, only another matrix
    (no second sorting and merging)
  - The culling has one occlusion table per eye, so nothing is missing in one eye
- Faster BSP culling, especially with 3D:
  - No divisions by constants (the ARM11 has no divide instruction, every division is a slow
    VFP division)
  - Each corner of a node box is projected once
  - The occlusion table is checked 4 columns at a time
- Bottom screen map:
  - Walls are built once in map units; the GPU turns, moves and scales them with a matrix every frame
  - Rebuilt only for a new zoom, the Computer Map or the cheat; newly seen walls are added
  - Player arrow and things are built every frame and turned with the same matrix
  - Only things on the screen are built
  - At far zoom (whole level, far) things are filled triangles, otherwise outlines
- Textures in VRAM:
  - World and sprite textures are stored in VRAM, which the GPU reads faster
  - The CPU cannot write there, so they are copied over by the GPU
  - Textures that do not fit (or fonts) stay in normal memory
  - Freed when a new level starts
- Fewer draw calls, faster batch sorting and merging:
  - Opaque batches are sorted by texture, in one pass per frame (no qsort)
  - Batches with the same texture and state are merged into one draw call through an index
    list (the vertices are not copied)
- Faster wall, floor and texture setup:
  - The GPU texture of every texture is kept, no search in the texture table
  - Vertices are written straight into the vertex buffer
  - Blended wall colors with two divisions instead of six
- Floors and ceilings:
  - Cheaper texture lookups and texture coordinates
  - The finished vertices of each floor and ceiling are kept between frames and only rebuilt when texture, height, scrolling or light changes
  - No clipping on the CPU: the GPU clips the triangles itself (no artifacts seen on real hardware)
- Text:
  - Small text is drawn from one font texture in one batch

## Real hardware

Some errors only show on the real 3DS, not in Azahar (it does not copy the GPU exactly).
Changes to the drawing must be tested on the console.

- The fog unit of the GPU is not used:
  - With it, parts of walls and floors went missing, you could see what is behind them (e.g.
    MAP3, MAP38)
  - Where it happened depended on:
    - the glow
    - the order of the batches
    - switching the fog on and off
  - Changing one of them only moved the errors to other places
  - Without fog or without glow everything was fine
  - Now: the vertex shader puts the distance into texture coordinate 1, texture unit 1 looks up
    the fog in a texture (1024x8, alpha = how much of the color stays), the third texture combiner stage mixes the color with the fog color
  - The texture holds what the fog unit made of the DS fog curve (its table: 128 entries indexed by the depth value) -> the fog looks the same
  - Same fps as with the fog unit
  - The glow gets a black fog (black adds nothing -> the glow fades into the fog like the surface below it)
- Sprites are drawn after walls and floors: sorted among the walls, distant sprites flickered
- The glow lies 1/16 map unit in front of the surface; closer, it went missing or showed errors
- The glow is collected and drawn at the end; drawn in between, walls went missing

## CIA

- `assets/`: icon, banner image and sound, makerom description (`doom64.rsf`)
- Old 3DS: 64 MB mode like the Homebrew Launcher; New 3DS: 124 MB, 804 MHz, L2 cache
- makerom 0.19.0 drops the minor version number (Project_CTR issue #169), 0.18.4 works

## Developer Mode

*Pause menu > Debug > Developer Mode* shows these values in green on the bottom screen:

- **RAM:** C heap plus linear memory, used/total (the code and stack of the program are not included)
  - Heap used/total: mostly the WAD copy and the SoundFont, plus the zone memory
  - Linear used/total: GPU/DSP buffers (textures, sound)
  - WAD / SF2: size of the two big blocks held in RAM
- **Zone:** memory of the zone allocator
  - Static: stays allocated (level data, tables)
  - Cache: may be freed when needed
  - Audio: sound effects
- **Batches / Vertex / Tris:** draw calls, vertices and triangles sent to the GPU in the last frame; VRAM tex is the texture data in VRAM
- **Bsp / Scene / Game tic:** milliseconds
  - Bsp: walk through the BSP tree, finds the visible walls and sectors
  - Scene: turns the visible parts into vertices
  - Game tic: one run of the game logic (30 Hz)
- **HUD / Map:** status bar and bottom screen map (average per frame, ms); draw is building the player arrow and things
- **GPU:** drawing time on the GPU in milliseconds per frame (only reliable on real hardware)
- **Logic / Build / Submit:** how a frame is split (average of the last second, ms)
  - Logic: game logic; Build: frame assembled on the CPU; Submit: handed to the GPU
  - Flush / Sync / Cmds / End: the steps of Submit (cache flush, wait for the GPU and vsync, draw commands, frame end)
  - Sync is idle time: at 60 fps a frame has 16.7 ms, so a large Sync means there is headroom
- **Music:** render time per audio buffer (average, worst case of the last second) against the budget (31 ms on the New 3DS, 38 ms on the Old 3DS), and the number of voices playing
  - If the worst case gets close to the budget, the music will stutter

The text itself costs time (about 7 fps on an Old 3DS in heavy scenes): measure real frame rates with it off.
# Doom 64 for the Nintendo 3DS

Based on [svkaiser/doom64DS](https://github.com/svkaiser/doom64DS) by Samuel Villarreal (GPL, built on Doom64EX).
The renderer was converted from the DS's direct GPU registers to the PICA200 (citro3d).

**Status:** runs on a New 3DS and in Azahar at a constant 60 fps, and on an Old 3DS at 60 fps almost
everywhere (30 fps in the heaviest scenes, 30-60 fps with 3D), including music, saved settings, save
games, touch controls, stereoscopic 3D and gyro aiming. Known issues and plans: see `TODO.md`.

## How this was made

This port was created with AI assistance: the code was written by Claude Sonnet 5.5 (Anthropic) and guided/tested by me.
The code is only syntax-checked in the AI's workspace.
I compile it in WSL with devkitpro and give test results with logs, screenshots and crash dumps.

## Data

The game needs the DS-format `DOOM64.WAD`. You can generate it from your own copy of the **US version of the Doom 64 N64 ROM** with the tool in `wadgen/` (Windows build in `wadgen/msvc6/bin`; the `Content` folder must be next to the exe). Place the result here:

    sdmc:/3ds/doom64/DOOM64.WAD

For music, also add the Doom 64 SoundFont (the MIDI notes are inside the WAD):

    sdmc:/3ds/doom64/doomsnd.sf2

Without this file the game runs without music.

Missing or wrong files are reported:

- `DOOM64.WAD` missing, damaged, or not a Doom 64 WAD: error text on the bottom screen with the path (START exits)
- `doomsnd.sf2` or `dspfirm.cdc` missing: the game runs, *Options > Volume* says "No music" or "No sound" at the slider
- Save slots that cannot be used (damaged, other version) show *Invalid*

No game data from Doom 64 is included in this repository.

## Display

- all 2D graphics (HUD, weapon, menus, logos, loading image) are drawn 1:1 (no upscaling)
- Top screen: 3D view in widescreen (400 px wide)
- Bottom screen: 
  - permanent map that follows the player (only redrawn when something changes)
  - no map in the title/demo level
  - Level statistics (kills, items, secrets, time) are drawn on top of the map
  - the FPS counter can be switched on in *Pause menu > Debug > FPS Counter*

## Controls

| Button | Action |
|---|---|
| Circle Pad | Forward/back, strafe (*Pad Mode: Turn*: forward/back, turn) |
| C-Stick (New 3DS) | Turn |
| D-Pad | Forward/back, turn (*Pad Mode: Turn*: forward/back, strafe) |
| R / ZR | Fire |
| A | Use |
| L / ZL | Run (*Options > Controls*: toggle (default) or hold) |
| X | Next weapon |
| Y | Previous weapon |
| Select | Cycle map zoom (far / medium / near) |
| Touch screen: drag | Turn |
| Touch screen: `1`-`8` | Select weapon |
| Touch screen: `M` | Map on/off |
| Start | Menu |

Fire, use, run, next/previous weapon, map zoom and the gyro button can be reassigned in *Options > Controls > Remap Buttons*:

- two buttons per action; a button can only belong to one action
- Left/Right picks the button, A assigns (then press the new button), X clears
- *Pad Mode* sets what the Circle Pad does left/right: strafe (default) or turn (for the Old 3DS, which has no C-Stick)
- *Gyro Aim*: turning the console turns the view while the gyro button (default B) is held. A switches it on and off, Left/Right sets the strength. Without a gyro button it is always on

## Save games

- *Save Game* and *Load Game* are in the pause menu (Load also in the main menu)
- 6 slots: `save1.sav` ... `save6.sav` in the data folder
- X on a used slot deletes it (A confirms, any other button cancels)
- Saved: the whole state of the level (player, monsters and objects, moving doors and lifts, lights, switches, counters)
- Loading builds the level and puts the saved state in (fast, independent of play time)
- log.txt says "checksum matches" or "DEVIATION" after loading
- Not saved: laser shots in flight and debug cameras
- Save games of other versions cannot be loaded

## Building (WSL)

Requirements: devkitPro with `devkitARM`, `libctru`, `citro3d` and `picasso` for shader assembly.

    cd doom64-3ds
    make clean && make -j$(nproc)

Result: `doom64.3dsx`, `doom64.smdh`.

Debugging:

- *Pause menu > Debug > Developer Mode* shows memory use, vertex/batch counts and timings (CPU and GPU) on the bottom screen.

## Structure

- `source/gx.c`, `gx_tex.c`, `shaders/gx.v.pica`: immediate-mode layer on citro3d:
  - Collects vertices, bundles them by state, draws transparent geometry after opaque geometry, fog via LUT.
  - Textures from the DS palettes are expanded to RGBA5551 and kept in an LRU cache.
- `source/n3ds.c`, `n3ds_snd.c`, `n3ds_mus.c`: startup, SD access, input, timing, map sub-screen, sound (ndsp), music (TinySoundFont).
- `source/g_save.c`: save games (state is written to the file and re-created on loading)
- `source/w_file.c`: WAD RAM cache
- `tools/wadlist.py`: lump list of the WAD
- All other files: 
  - engine from the DS port
  - GPU accesses in `r_draw.c`, `r_data.c`, `r_main.c`, `st_main.c`, `m_main.c`, `d_main.c` etc. were replaced by GX calls
  - The ARM assembly routines (`d_base.s`) were rebuilt in C in `m_fixed.c` and `r_main.c`.

## Technical notes

### Rendering

- Skies (horizon graphics, fire):
  - Drawn in pieces of at most one texture width (texture repeat in 2D passes did not work reliably)
  - Scroll offset comes from the view angle, with the correct sign -> the sky scrolls with the view
- Without a sky (e.g. level 21) none is drawn
- Differences from the DS version:
  - The DS's 1/16 shift of the 3D scene to the left was not adopted
  - 60 fps: logic at 30 Hz/tics, frames interpolated (`source/r_interp.c`) at up to 60 Hz

### WAD Loading

- The entire WAD (~18 MB) is loaded into RAM at startup
- Loading from SD card is slow: individual SD reads cost 8-10 ms each

### Music

- Rendered with TinySoundFont (MIT license, `tsf.h`/`tml.h`)
- Adapted to int16 samples for the 3DS
- Runs in its own thread on core 2
- ndsp is only driven from the main thread
- The entire Soundfont (~14 MB) is loaded into RAM at startup
- Sound on real HW needs dsp firmware dumped in `sdmc:/3ds/dspfirm.cdc`
- On exit the music thread is stopped first, then graphics and log are closed

### Settings/Logging

- Settings (brightness, gamma, volumes, messages, status bar, FPS, turn speed, run toggle/hold, button assignment, VSync, FPS limit, map on/off) are stored in `settings.cfg`
- Also writes `log.txt` (startup, memory, errors) -> useful for debugging, include it when reporting problems!
- Both files are in the data folder `sdmc:/3ds/doom64/`
- Errors (`I_Error`) are shown on the top screen and written to `log.txt`

### Performance

- Vsync:
  - Every frame starts at the vblank (`C3D_FRAME_SYNCDRAW`) -> even frame delivery
  - A frame that needs more than 16.7 ms from the vblank to its end is shown at 30 fps
  - *Options > Display > VSync*: On (default) or Off (no waiting: can be faster in heavy scenes,
    but the picture may tear)
  - *Options > Display > FPS Limit*: 30, 40, 50, 60 (default) or Off (no limit). With VSync on only
    30 and 60 can be selected (the frame always starts at the vblank)
- Stereoscopic 3D:
  - Switched on and off by the 3D slider of the console
  - The 3D scene is drawn twice (once per eye); HUD, menu and sky stay at screen depth.
    Costs frame time, mostly on the Old 3DS
  - The culling has one occlusion table per eye, so nothing is missing in one eye
- Bottom screen map:
  - Lines are drawn by the GPU as thin rectangles
  - Vertices are rebuilt every second tic (15 Hz), in the lighter frame after the tic
  - Every frame the cached vertices are copied into the vertex buffer (one batch)
- Textures in VRAM:
  - World and sprite textures are stored in VRAM, which the GPU reads faster
  - The CPU cannot write there, so they are copied over by the GPU
  - Textures that do not fit (or fonts) stay in normal memory
  - Freed when a new level starts
- Fewer draw calls:
  - Opaque batches are sorted by texture
  - Batches with the same texture and state are merged into one draw call
- Floors and ceilings:
  - Cheaper texture lookups and texture coordinates
  - The finished vertices of each floor and ceiling are kept between frames and only rebuilt when texture, height, scrolling or light changes
  - No clipping on the CPU: the GPU clips the triangles itself (no artifacts seen on real hardware)
- Text:
  - Small text is drawn from one font texture in one batch

### Developer Mode

*Pause menu > Debug > Developer Mode* shows these values in green on the bottom screen:

The text itself costs time (about 7 fps on an Old 3DS in heavy scenes): measure real frame rates with it off.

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
- **HUD / Map:** status bar and bottom screen map (average per frame, ms); Map includes collecting the lines (draw) and sending them to the GPU
- **GPU:** drawing time on the GPU in milliseconds per frame (only reliable on real hardware)
- **Logic / Build / Submit:** how a frame is split (average of the last second, ms)
  - Logic: game logic; Build: frame assembled on the CPU; Submit: handed to the GPU
  - Flush / Sync / Cmds / End: the steps of Submit (cache flush, wait for the GPU and vsync, draw commands, frame end)
  - Sync is idle time: at 60 fps a frame has 16.7 ms, so a large Sync means there is headroom
- **Music:** render time per audio buffer (average, worst case of the last second) against the budget of 31 ms, and the number of voices playing
  - If the worst case gets close to 31 ms, the music will stutter

## License

GPL 2.0, like [Doom64EX](https://github.com/svkaiser/Doom64EX?tab=GPL-2.0-2-ov-file)
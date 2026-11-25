# Doom 64 for the New Nintendo 3DS (port of Doom 64 DS)

Based on [svkaiser/doom64DS](https://github.com/svkaiser/doom64DS) by Samuel Villarreal (GPL, built on Doom64EX).
The renderer was converted from the DS's direct GPU registers to the PICA200 (citro3d).

**Status:** runs on a New 3DS and in Azahar at a constant 60 fps, including music, saved settings,
save games and widescreen. Known issues and plans: see `TODO.md`.

## How this was made

This port was created with AI assistance: the code was written by Claude Sonnet 5.5 (Anthropic) and guided/tested by me.
The code is only syntax-checked in the AI's workspace.
I compile it in WSL with devkitpro and give test results with logs, screenshots and crash dumps.

## Data

The game needs the DS-format `DOOM64.WAD`, which is not included. You can generate it from your own copy of the **US version of the Doom 64 N64 ROM** with the tool in `wadgen/` (Windows build in `wadgen/msvc6/bin`; the `Content` folder must be next to the exe). Place the result here:

    sdmc:/3ds/doom64/DOOM64.WAD

For music, also add the Doom 64 SoundFont (the MIDI notes are inside the WAD):

    sdmc:/3ds/doom64/doomsnd.sf2

Without this file the game runs without music.

No game data from Doom 64 is included in this repository.

## Display

- all 2D graphics (HUD, weapon, menus, logos, loading image) are drawn 1:1 (no upscaling)
- Top screen: 3D view, either widescreen or 4:3 centered (*Options > Display*)
- Bottom screen: 
  - permanent map that follows the player (only redrawn when something changes)
  - no map in the title/demo level
  - Level statistics (kills, items, secrets, time) and FPS are drawn
  on top of the map
  - the FPS display can be toggled in the menu

## Controls

| Button | Action |
|---|---|
| Circle Pad | Forward/back, strafe |
| C-Stick (New 3DS) | Turn |
| D-Pad left/right | Turn, up/down forward/back |
| R / ZR / B | Fire |
| A | Use (hold A to run) |
| ZL | Run (*Options > Controls*: hold or toggle) |
| X / Y | Change weapon |
| Start | Menu |
| Select | Cycle map zoom (far / medium / near) |

## Save games

- *Save Game* and *Load Game* are in the pause menu (Load also in the main menu)
- 6 slots: `save1.sav` ... `save6.sav` in the data folder
- Saved: level, difficulty, the player state at level start and all inputs since then
- Loading rebuilds the level and replays the inputs without video/sound (takes a few seconds depending on play time)
- Works only while the game runs deterministically
- After the replay, the game state is compared with the saved one:
  - match: log.txt says "checksum matches"
  - mismatch: log.txt says "Loading save: DEVIATION"
- Cheats from the debug menu are not saved

## Building (WSL)

Requirements: devkitPro with `devkitARM`, `libctru`, `citro3d` and `picasso` for shader assembly.

    cd doom64-3ds
    make clean && make -j$(nproc)

Result: `doom64.3dsx`, `doom64.smdh`.

Switches for debugging (append to `make`):

- `EXTRA_CFLAGS=-DGX_CULL_SWAP` swaps front/back face culling. Use it if walls/floors are missing
  or only visible from behind.
- `EXTRA_CFLAGS=-DDOOM_PROFILE` makes the FPS display show additional timing information

## Structure

- `source/gx.c`, `gx_tex.c`, `shaders/gx.v.pica`: immediate-mode layer on citro3d:
  - Collects vertices, bundles them by state, draws transparent geometry after opaque geometry, fog via LUT.
  - Textures from the DS palettes are expanded to RGBA5551 and kept in an LRU cache.
- `source/n3ds.c`, `n3ds_snd.c`, `n3ds_mus.c`: startup, SD access, input, timing, map sub-screen, sound (ndsp), music (TinySoundFont).
- `source/g_save.c`: save games by replay
- `source/w_file.c`: WAD RAM cache
- `tools/wadlist.py`: lump list of the WAD
- All other files: 
  - engine from the DS port
  - GPU accesses in `r_draw.c`, `r_data.c`, `r_main.c`, `st_main.c`, `m_main.c`, `d_main.c` etc. were replaced by GX calls
  - The ARM assembly routines (`d_base.s`) were rebuilt in C in `m_fixed.c` and `r_main.c`.

## Technical notes

### Rendering

- Skies (horizon graphics, fire) are drawn in pieces of at most one texture width, because texture repeat in 2D passes did not work reliably. The scroll offset is computed from the view angle with the correct sign so that the sky scrolls with the view.
- Without a sky (e.g. level 21) none is drawn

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

- Settings (brightness, volumes, messages, status bar, widescreen, FPS, turn speed, run hold/toggle) are stored in `settings.cfg`
- Also writes `log.txt` (startup, memory, errors) -> useful for debugging, include it when reporting problems!
- Both files are in the data folder `sdmc:/3ds/doom64/`
- Errors (`I_Error`) are shown on the top screen and written to `log.txt`

### Other differences from the DS version

- The DS's 1/16 shift of the 3D scene to the left was not adopted.
- 60 fps: logic at 30 Hz/tics, frames interpolated (`source/r_interp.c`) at up to 60 Hz

## License

GPL 2.0, like [Doom64EX](https://github.com/svkaiser/Doom64EX?tab=GPL-2.0-2-ov-file)
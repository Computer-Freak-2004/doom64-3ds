# TODO list

## Save games
- Loading must be fast and independent of play time. The current replay approach (`g_save.c`)
  re-simulates all tics since level start, so a level played for an hour takes long to load and is
  more likely to hit a determinism deviation.
- Replace it with real state serialization. Doom64EX already has save game code (`p_saveg.c`) that
  the DS port descends from: check it and adapt it (mobjs, thinkers, sectors, lines, players,
  specials, pointers between them), including the 3DS-specific state (interpolation, map).
- Before that, measure the current load time for long sessions: log the duration and tic count per
  load, then test a long level (e.g. one hour of play). Keep the replay as a fallback until the new
  code is proven.
- Cheats from the debug menu should be saved too (see Debug).

## Rendering
- Rotating lights are missing: in level 1, in the last room, the lights rotate in a circle in
  Doom64EX (PC). In the DS port, and therefore on the 3DS, they stay static. Probably a feature of
  the newer Doom64EX that the DS port never got. Find out how Doom64EX does it (animated light
  sprites, texture or light effect?) and whether it can be added; check other levels for the same.
- Menu flicker (cosmetic, rare): when switching menu pages (e.g. Options, Debug), the geometry in
  the background is broken for 1-2 frames (several triangles of walls/floors missing, shown
  black). Seen a few times on a real New 3DS, never in Azahar, and no longer reproducible after
  a rebuild (10 page switches without it). Not the VRAM textures (also happens with
  `-DGX_NO_VRAM`), not texture eviction (nothing logged), log.txt shows no errors. Since it is
  hardware-only, look for timing or cache problems (buffer reuse, a missing flush) rather than
  clipping. Only worth more time if it shows up again.

## Performance
- Goal reached: the New 3DS holds 60 fps with room to spare (about 100 fps in the worst scene) and a
  real Old 3DS runs at 60 fps almost everywhere. In the heaviest scene (level 24) it reaches about
  35 fps with VSync off and 30 fps with VSync on. An Old 3DS can be simulated on a New 3DS (Luma
  menu: 268 MHz, L2 cache off), but the real one is slower (Scene ~19 ms instead of 13-15 ms).
- Worst case: level 24 (spot with many batches). The numbers below are from the simulated Old 3DS
  with Developer Mode on (its text costs about 7 fps). GPU is no longer the limit (4.7 ms), the CPU is:
  - Bsp ~7 ms, Scene ~15 ms (Walls ~4.7, Flats ~9, Sprites ~1), Cmds ~11.5 ms (Sort 1.4, Copy 1.7,
    ~440 draw calls at ~18 us each)
  - Flats: ~6.5 ms for creating ~1400 triangles (about 2.5 us per triangle), of which the
    clip test is a part; about a third of all triangles need the full test
  - `-O3` instead of `-O2` gave no real gain
- Ideas for the rest (~10 ms):
  - Cache the finished floor/ceiling vertices per subsector (they only change in color); costs memory
    (probably 1-2 MB per level), check on Old 3DS
  - Test a whole subsector against the view frustum once instead of every triangle
  - Smaller vertex (24 bytes now): less memory traffic when writing and merging
  - Fewer draw calls: a texture atlas would be needed for much fewer than ~440
  - Bsp: look for cheaper culling
  - Index buffer (tried, not kept): indexed fans for floors/ceilings worked and brought Scene from
    ~15 ms to ~13 ms on simulated Old 3DS, but the version for walls hung/crashed while loading,
    so everything was reverted. Only worth retrying with more time and a dedicated test.
- Textures: world and sprite textures live in VRAM (max. ~4.3 MB used, 512 KB kept free). Ideas: smaller
  formats (ETC1, 4 bit).
- VRAM: New 3DS has 10 MB, Old 3DS 6 MB. Check on a real Old 3DS what fits and that the rest in normal
  memory works (level load needs the staging copies in linear memory for a moment). Font textures
  are not in VRAM: a slider texture (128x16) was corrupted there, cause unknown.
- Map: collecting the lines (rotate + clip, ~1.6 ms on simulated Old 3DS) could be cheaper
  (reject lines far outside the visible area before rotating).
- Memory: the line cache (~370 KB), the sort buffers (~220 KB) and the VRAM staging copies at level load
  (up to ~4.5 MB, temporary) are new buffers. Check the free memory on a real Old 3DS.

## Debug
- Cheats from the debug menu are not stored in save games.

## Code cleanup
- Review all new code and tidy up. Do it in small rounds, each tested separately, with no behavior
  changes mixed in.
- Remove dead paths: leftover DS hardware code (GPU registers, unused texture paths, `#if` blocks
  for features that do not exist here) and temporary debug code or diagnostic logs from bug hunting.
- Merge duplicates (e.g. the segmented sky/fire drawing in `r_draw.c`, similar helpers that grew
  one after another).
- Build once without `-w` in the host syntax check to find unused variables, functions and includes.
- Make comments match the current state, not intermediate steps. Simple things get a short comment,
  complex things (and the comment at the top of a file, max. 4 lines) are explained in enough detail
  to be understood without reading the code twice. Do not compress them to fragments.
- Remove temporary diagnostics: `dbg_tk` / `dbg_n` counters and `DBG_TEXINIT` in `gx_tex.c`, the
  unused `acc_tk` in `d_main.c`, and check `DOOM_PROFILE` (keep it only if still useful).
- Bottom screen leftovers: `I_DmaBGBusy` (stub), check whether `BGMAIN_WIDTH/HEIGHT` can move to `am_main.c`.
- Remove the unused `GX_VIRT_W` / `GX_VIRT_H` in `gx.h`. Then consider dropping `GX_2D_SCALE` (1.25):
  it is only used by the scaled 2D pass (`GX_Begin2D`) for the sky and fire sky (`r_draw.c`), the menu
  background and the screen flash (`m_main.c`, `st_main.c`). Convert them to real 400x240 coordinates.

## Code guidelines
- Keep it simple and readable. The target is one fixed platform (400x240 top, 320x240 bottom), so
  nothing has to adapt to other screen sizes.
- Fixed positions are written as plain x/y numbers with a short comment (e.g. `ST_DrawNumber(96, 220, ...)`),
  not as chains of constants and calculations. Coordinates are easy to picture, derived values are not.
- Use a named constant only if the value appears in several places or its meaning is not clear from
  the call.
- Comments: see "Code cleanup" (short for simple things, detailed for complex things).

## Options / features
- Controls: add a button remap screen under Options -> Controls (stored in `settings.cfg`).
- Default bindings follow this rule: one action may have up to two buttons, but one button must never
  trigger several actions (done: fire on R/ZR, run on ZL, use on A; B is unused for now). The remap
  screen must enforce the same rules (max. two buttons per action, no button on two actions).
- More options in the settings menu.
- Optional stereoscopic 3D (only if performance allows; must be switchable).

## Input
- Gyro aiming (optional, switchable, with sensitivity setting; test on New and Old 3DS).
- Touch controls, especially for Old 3DS (no C-Stick): e.g. turning/looking and weapon switch via
  the bottom screen. Open design question: the bottom screen already shows the map, so the touch
  areas must not hide it (transparent zones, or touch only active in a corner/strip).

## Error handling
- Clear, readable error messages instead of aborting silently: missing `DOOM64.WAD`, invalid or
  wrong WAD, missing `dspfirm.cdc` (continue without sound, say so), missing or broken SoundFont,
  corrupted save or `settings.cfg` (fall back to defaults and log it).

## Release (target: version 1.0, tentatively 24.12.)
- Version numbers: the current state is 0.5, the release is 1.0. Show the version in the log and on
  the title/menu screen; keep it in one place (Makefile/header) so the 3DSX, CIA and README agree.
- CIA build (important, but not needed for testing): add `bannertool`/`makerom` steps to the
  Makefile, keep 3DSX as the main test target.
- Icon (SMDH) and banner for 3DSX/CIA: provided by the project owner.
- Set the FPS counter to off by default (`m_showfps` in `m_main.c`).
- README for release: data instructions (WAD, SoundFont), AI disclosure, GPL note, changelog.

## wadgen (data extraction)
- `wadgen` only produced `DOOM64.WAD`, never `DOOMSND.SF2`. Cause found in the source: the switch
  `//#define USE_SOUNDFONTS` in `wadgen/WadGen.h` is commented out. Without it, the sound effects go
  into the WAD as `SFX_xxx` lumps and no SoundFont is written; with it, it is the other way round.
  This port needs both (SFX lumps from the WAD, music from the SoundFont), so wadgen should be
  patched to write both and rebuilt. Not tested yet (the prebuilt `WadGen.exe` may differ).
- Document the exact requirements: needs a matching Doom 64 ROM (checked against a list of MD5
  sums; the US version is reported to work), and the `Content` folder must lie next to the exe.
- Fix `wadgen/CMakeLists.txt` (lists `Png.c`, which does not exist) or remove it from the README.
- Then rewrite the "Data" section of the README with the verified steps.

## Hardware / performance targets
- Aim for at least 30 fps on every 3DS model.
- So far all logs come from a New 3DS at full speed (804 MHz, L2 cache, 4 cores). One extra test on
  the same device with the clock lowered and L2 cache disabled (Luma3DS settings) still reached
  about 30 fps. That is not a real Old 3DS: it still has the extra cores and more app RAM.
- Test on a real Old 3DS (2 cores, music thread must share core 1 with the system, less app RAM):
  check frame rate, memory use (WAD RAM cache + SoundFont) and audio dropouts.
- The log shows the device model (Old/New 3DS) and the memory. The clock and L2 cache state cannot
  be read from the app (a Luma-simulated Old 3DS still reports "New 3DS").
- Pick sensible defaults per model (e.g. smaller texture budget on Old 3DS).

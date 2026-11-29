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
- Consider dropping `GX_2D_SCALE` (1.25):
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
- Optional stereoscopic 3D (must be switchable). Performance should be enough now: the second eye
  only needs another draw with a shifted camera matrix.

## Input
- Gyro aiming (optional, switchable, with sensitivity setting; test on New and Old 3DS).

## Error handling
- Clear, readable error messages instead of aborting silently: missing `DOOM64.WAD`, invalid or
  wrong WAD, missing `dspfirm.cdc` (continue without sound, say so), missing or broken SoundFont,
  corrupted save or `settings.cfg` (fall back to defaults and log it).

## Release (target: version 1.0, tentatively 24.12.)
- Version numbers: the current state is 0.7, the release is 1.0. Show the version in the log and on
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

# TODO list

## Plan
- 0.9 (feature complete): rotating lights and the missing sector specials, wadgen fix + data
  docs, README (what Doom 64 is, own data needed). Then play the whole game once and look for bugs.
- 1.0 (target 24.12.): bugfixes only, code cleanup, version number, and as the very last step
  icon/banner and the CIA build.
- Not planned for 0.9: more options (circle pad sensitivity/deadzone) unless they come for free.

## Rendering
- Rotating lights are missing (0.9, needs a save and a PC/Nightdive video): in level 1, in the last
  room, the lights rotate in a circle in Doom64EX (PC). In the DS port, and therefore on the 3DS, they stay static. Probably a feature of
  the newer Doom64EX that the DS port never got. Find out how Doom64EX does it (animated light
  sprites, texture or light effect?) and whether it can be added; check other levels for the same.
- Missing sector specials (0.9, at least the one for the rotating lights): the log shows
  "Unknown Sector Special" for 13 (level 7), 18 (level 10) and 207 (level 21); `P_AddSectorSpecial`
  only knows 1, 2, 3, 8, 9, 11, 17, 202, 204, 205, 206, 208 and 666. Look up what Doom64EX does for
  these (the rotating lights in level 1 may be one of them) and add what is missing, or document
  why it is not needed.

## Code cleanup
Goal: better readability. The behavior must not change: only refactoring, clearer names and
better/updated comments.

- Review all new code and tidy up. Do it in small rounds (one file or one group), each tested on
  New and Old 3DS separately, with no behavior changes mixed in.
- Order, from the diff against upstream (own code and risk):
  1. Large own files: `m_main.c`, `gx.c`, `g_save.c`, `n3ds.c`, `gx_tex.c`, `n3ds_mus.c`, `r_bsp.c`
  2. Heavily rewritten: `r_draw.c`, `r_data.c`, `st_main.c`, `d_main.c`, `g_game.c`, `am_main.c`,
     `p_tick.c`, `r_interp.c`
  3. Small changes: the other changed files, whenever they are touched
  4. Leave alone: `tsf.h`, `tml.h` (third-party, MIT) and the files unchanged from upstream (game
     logic such as `p_enemy.c`, `p_doors.c`, `p_floor.c`, ...)
- Remove dead paths: leftover DS hardware code (GPU registers, unused texture paths, `#if` blocks
  for features that do not exist here) and temporary debug code or diagnostic logs from bug hunting.
- Merge duplicates (e.g. the segmented sky/fire drawing in `r_draw.c`, similar helpers that grew
  one after another).
- Fix all compiler warnings (do not just hide them). So far they were never seen: the Makefile
  switches the old ones off with `-Wno-...` (unused variables/functions, format, pointer sign,
  int/pointer conversions, implicit int and declarations, return mismatch).
  - First step: add a `SHOWWARN=1` switch to the Makefile that turns the gcc 16 errors for old C
    into visible warnings (`-Wno-error=int-conversion`, `-Wno-error=implicit-int`,
    `-Wno-error=implicit-function-declaration`, `-Wno-error=incompatible-pointer-types`,
    `-Wno-error=return-mismatch`) and adds `-Wextra`, and drops the `-Wno-...` flags.
  - Then `make clean && make SHOWWARN=1 2>&1 | tee build.log`, sort the warnings by file and kind,
    and fix them file by file together with the cleanup rounds (also unused includes).
  - Conversions and implicit declarations can hide real bugs: fix them without changing the behavior.
  - At the end remove the `-Wno-...` flags and the switch, so the normal build shows all warnings.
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
- Readable variable names, also for short-lived ones (`eye_shift`, not `es`). Rename the short names
  in every file that is changed anyway (old DS port code stays as it is otherwise).
- Comments: see "Code cleanup" (short for simple things, detailed for complex things).

## Release (target: version 1.0, tentatively 24.12.)
- Version numbers: the current state is 0.8, the release is 1.0. Show the version in the log and on
  the title/menu screen; keep it in one place (Makefile/header) so the 3DSX, CIA and README agree.
- README for release: data instructions (WAD, SoundFont), what Doom 64 is and that your own data is
  needed, AI disclosure, GPL note, changelog (the data part belongs to 0.9, see wadgen).
- Set the FPS counter to off by default (`m_showfps` in `m_main.c`).
- No absolute paths in the binary: `CFLAGS += -ffile-prefix-map=$(CURDIR)=.` in the Makefile
  (check with `strings doom64.3dsx | grep /home`).
- Credits for `tsf.h` and `tml.h` (TinySoundFont, TinyMidiLoader, MIT) in the README license part.
- Last step of 1.0: icon (SMDH) and banner, provided by the project owner, and the CIA build
  (`bannertool`/`makerom` steps in the Makefile; 3DSX stays the main test target).

## wadgen (data extraction, 0.9)
- The samples of presets 12 and 18 of the generated SoundFont have a negative DC offset (found in
  level 14: 8-12 voices add up to more than full scale). The music code removes it with a high-pass
  filter, so this is optional: remove the offset from the samples in wadgen, which also avoids the
  small low-frequency thump at every note on/off.
- `wadgen` only produced `DOOM64.WAD`, never `DOOMSND.SF2`. Cause found in the source: the switch
  `//#define USE_SOUNDFONTS` in `wadgen/WadGen.h` is commented out. Without it, the sound effects go
  into the WAD as `SFX_xxx` lumps and no SoundFont is written; with it, it is the other way round.
  This port needs both (SFX lumps from the WAD, music from the SoundFont), so wadgen should be
  patched to write both and rebuilt. Not tested yet (the prebuilt `WadGen.exe` may differ).
- Document the exact requirements: needs a matching Doom 64 ROM (checked against a list of MD5
  sums; the US version is reported to work), and the `Content` folder must lie next to the exe.
- Fix `wadgen/CMakeLists.txt` (lists `Png.c`, which does not exist) or remove it from the README.
- Then rewrite the "Data" section of the README with the verified steps.

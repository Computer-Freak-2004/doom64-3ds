# TODO list

## Plan
- 1.0 (target 24.12.): bugfixes only. Play the whole game once and look for bugs, then tag v1.0.
- Not planned for 1.0: more options (circle pad sensitivity/deadzone) unless they come for free.

## Rendering
- Missing sector specials (optional): the log shows "Unknown Sector Special" for 13 (level 7), 18
  (level 10) and 207 (level 21); `P_AddSectorSpecial` only knows 1, 2, 3, 8, 9, 11, 17, 202, 204,
  205, 206, 208 and 666. Look up what Doom64EX does for them (`tools/mapsectors.py` shows where
  they are) and add what is missing, or document why it is not needed.

## Hotfix 1.0.1

- End credits are not drawn correctly.
- After the end credits, the menu can no longer be opened.
- CIA version with three digits: `CIA_VERSION` = `(major<<10) | (minor<<4) | patch`
  (1.0.1 = 1025).
- Build the CIA with makerom 0.18.4 (0.19.0 bug, see below) and check the
  version in FBI.
- Changelog, tag `v1.0.1`, release zip.

## After 1.0 (optional)
- Remove unused includes (needs the real compiler to be sure).
- Old 3DS: faster music mixing (`tsf.h`), so the full rate (32 kHz) fits into the 40% of core 1.
- CIA version: makerom 0.19.0 drops the minor number (Project_CTR issue #169). Fine for 1.0;
  for 1.1 and later use makerom 0.18.4 or a fixed version.
- Old 3DS performance, goal: 30 fps with 3D also in large areas. Measured in level 16
  (fps with Developer Mode off, times from Developer Mode):

  | | fps | Bsp | Scene |
  |---|---|---|---|
  | New 3DS 2D | 96 | 2.7 ms | 2.5 ms |
  | New 3DS 3D | 65 | 5.5 ms | 2.5 ms |
  | Old 3DS 2D | 34 | 8.3 ms | 7.0 ms |
  | Old 3DS 3D | 22 | 17.1 ms | 7.1 ms |

  - With 3D the BSP time doubles exactly, Scene stays the same: the cost is the per-eye work in
    `r_bsp.c`. The tree is walked once, but every wall and node is projected and checked
    against two occlusion tables (`occludeBuffer[2]`), and the eye margin (`R_EyeMargin`)
    keeps more nodes open. Ideas:
    - Project a point once for the middle and derive both eyes from it (the eye shift is a
      simple term per depth) instead of the full projection per eye (`R_ScreenColumn`).
    - A combined table "closed for both eyes" for a quick reject of nodes and walls; check the
      single eyes only where it is open.
    - Check that the eye margin is not larger than needed.
  - Also without 3D the Old 3DS spends 8 ms in the BSP and 7 ms in Scene (about 3x the New 3DS,
    as the clock speed): node bounding box checks, the divisions in the projection, and building
    the vertices are the places to look at.
  - Measure each step on the Old 3DS in level 16 with 3D, and check for missing walls at the
    screen edge in both eyes after every change.
- Sprite lighting like the N64: in a sector with a light effect (blinking, glowing) the N64 adds
  the light level to the sprite color (texture x thing color + light level, see `r_phase3.c` of
  the RE, `gDPSetPrimColorD64(..., sector->lightlevel, ...)`), so a sprite in a bright flash
  becomes almost white (e.g. the demon key in MAP30). Here the light level is added to the
  modulation color (texture x (thing color + light)), so a sprite never gets brighter than its
  texture. Plan: a second texture combiner stage for sprites that adds a constant color (the
  light level), in one pass. The constant is per draw, so lit sprites get their own state (one
  small draw call each); sprites with light level 0 stay batched. Measure on the Old 3DS.
- Freelook: the N64 original has none (autoaim; the 2020 remaster has it as an option). 
  Needs a pitch in the projection, the BSP culling for the larger view, the sky
  and sprites following the pitch, and the autoaim matching the view. Would fit well with gyro
  aiming. Optional, off by default.
- Episodes: an episode select in the main menu (New Game), like the 2020 remaster:
  - Episode 1: "The Absolution": MAP01-MAP28 and the secret levels, as now.
  - Episode 2: "Fun Levels": MAP25-MAP27 and MAP32 Hectic. On the N64 only reachable by
    password, here so far only by the debug warp. Comes first: it builds and tests the episode
    select without new data.
  - Episode 3: "The Lost Levels": MAP34-MAP39 and the fun level MAP40 from the 2020 remaster
    (needs the player's own remaster files).
    - Remaster `DOOM64.WAD` vs. ours: same layout, MAP01-MAP33 have exactly the same sizes (same
      map format), and the texture and sprite lists are identical (no new textures needed; only
      extra: green blood GBLDA0-D0). New: MAP34-MAP40, DEMO4LMP, and bigger MAPINFO, ANIMDEFS
      and SKYDEFS (entries for the new maps).
    - Step 1 (ROM + remaster): WadGen copies MAP34-MAP40 into our WAD and merges MAPINFO,
      ANIMDEFS and SKYDEFS. Everything else keeps coming from the ROM.
    - Step 2 (remaster only, no ROM): WadGen converts everything from the remaster. Textures and
      sprites are compressed, palettes are 24 bit (ours 16 bit), sound effects SFX_033-123 are
      WAV (44 byte header + 16 bit, ours raw). Music: the MIDI lumps are almost the same; the
      instruments are in `DOOMSND.DLS` (54 instruments, the same 33 samples SFX_000-032 as
      ours, byte-identical sizes) and must be converted to SF2 (TinySoundFont reads only SF2;
      check loops, envelopes and tuning). `tools/dlsinfo.py` lists a DLS file.
    - Engine: maps above 33, save games for the new maps, and the compatibility fixes of
      azamorapl/doom64-complete-edition (GPL 3) as far as the maps need them (nightmare flag,
      things > 4096, projectile traps, switch texture size).
    - The new maps are bigger (up to 395 KB, the old ones up to 257 KB): check the memory on
      the Old 3DS.

## Code guidelines
- Keep it simple and readable. The target is one fixed platform (400x240 top, 320x240 bottom), so
  nothing has to adapt to other screen sizes.
- Fixed positions are written as plain x/y numbers with a short comment (e.g. `ST_DrawNumber(96, 220, ...)`),
  not as chains of constants and calculations. Coordinates are easy to picture, derived values are not.
- Use a named constant only if the value appears in several places or its meaning is not clear from
  the call.
- Readable variable names, also for short-lived ones (`eye_shift`, not `es`). Rename the short names
  in every file that is changed anyway (old DS port code stays as it is otherwise).
- No bare `{ }` blocks inside functions: declare variables at the top of the function
  or move the code into a small helper function with a clear name.
- The build shows all warnings (`-Wall -Wextra`, except unused parameters and fall-through):
  keep it free of warnings.
- Comments match the current state, not intermediate steps. Simple things get a short comment,
  complex things (and the comment at the top of a file, max. 4 lines) are explained in enough detail
  to be understood without reading the code twice. Do not compress them to fragments.
- Leave alone: `tsf.h`, `tml.h` (third-party, MIT) and the game logic from the DS port and
  Doom64EX (`p_enemy.c`, `p_doors.c`, `p_floor.c`, ...).

## Release 1.0
- Test the installed CIA: starts from the HOME Menu, music on the New 3DS (core 2), enough memory
  on the Old 3DS (log), FBI shows version 1.0.0.
- Play the whole game once, fix what comes up, then tag v1.0.

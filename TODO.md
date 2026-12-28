# TODO list

## 1.1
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
    - Step 2 (remaster only, no ROM): WadGen converts everything from the remaster.
      `tools/wadcompare.py` and `tools/wadprobe.py` compared our WAD with the remaster WAD
      lump by lump; almost everything converts back exactly (byte-identical):
      - MAP01-MAP33: identical.
      - Palettes (PAL*): 24 bit in the remaster, but every value is our 5 bit value x 8, so
        `>> 3` gives back exactly our palette.
      - Textures (503), graphics (14, e.g. TITLE, EVIL, FINAL) and sprites (947) are indexed
        PNGs (4 or 8 bit, PLTE, tRNS, sprite offsets in the `grAb` chunk): sizes, offsets and
        pixels match, the palettes too. Only SLIMEB differs: WadGen changes its first palette
        color on purpose (so the nukage is not see-through); do the same.
      - Exceptions: STIMA0, PSTRA0, MEDIA0 have different pixels (probably the red cross
        replaced, as in the other remasters); without the ROM they keep the remaster look.
        The keys (RKEYA0, YKEYA0, BKEYA0) have the same pixels but a different palette
        (check which entries). SYMBOLS and SFONT are RGBA and larger (new characters): cut
        out the original area and map the colors to our palette.
      - Sound effects SFX_033-SFX_123: WAV with 22050 Hz, every sample doubled; every 2nd
        sample is exactly ours.
      - Missing in the remaster, to be made by WadGen: SFX_000-SFX_032 (the instrument
        samples, in `DOOMSND.DLS`), the small SND* MIDI lumps (sound effect -> instrument)
        and LOADING.
      - Music: the MIDI lumps are the same except MUSAMB01-04, MUSAMB08, MUSAMB12 and
        MUSTITLE (slightly different in the remaster, use those). The instruments are in
        `DOOMSND.DLS` (54 instruments, the same 33 samples SFX_000-032 as ours) and must be
        converted to SF2 (TinySoundFont reads only SF2; check loops, envelopes and tuning).
        This is the biggest open part. `tools/dlsinfo.py` lists a DLS file.
    - Engine: maps above 33, save games for the new maps, and the compatibility fixes of
      azamorapl/doom64-complete-edition (GPL 3) as far as the maps need them (nightmare flag,
      things > 4096, projectile traps, switch texture size).
    - The new maps are bigger (up to 395 KB, the old ones up to 257 KB): check the memory on
      the Old 3DS.

## 1.2
- Missing sector specials (optional): the log shows "Unknown Sector Special" for 13 (level 7), 18
  (level 10) and 207 (level 21); `P_AddSectorSpecial` only knows 1, 2, 3, 8, 9, 11, 17, 202, 204,
  205, 206, 208 and 666. Look up what Doom64EX does for them (`tools/mapsectors.py` shows where
  they are) and add what is missing, or document why it is not needed.
- WadGen as a webapp on GitHub Pages, so it runs independent of OS in any browser (WebAssembly, Emscripten?)
- Custom PWADs: load Doom 64 maps made by the community. `w_merge.c` (from Chocolate Doom
  via the DS port) can already merge a PWAD into the IWAD, but nothing calls `W_MergeFile` yet.
  - Find out which formats the PWADs use: most are made for Doom64EX or the 2020 remaster
    (KEX), with their own map format, scripts (MACROS) and lumps. Check what the engine
    understands and what is missing; start with a simple PWAD that only replaces maps.
  - Choose the PWAD in the menu (a list of `sdmc:/3ds/doom64/pwads/*.wad`) and keep save games
    apart per PWAD.
  - Check the memory on the Old 3DS (the WAD is kept in RAM).
- Freelook: the N64 original has none (autoaim; the 2020 remaster has it as an option). 
  Needs a pitch in the projection, the BSP culling for the larger view, the sky
  and sprites following the pitch, and the autoaim matching the view. Would fit well with gyro
  aiming. Optional, off by default.
- Old 3DS: faster music mixing (`tsf.h`), so the full rate (32 kHz) fits into the 40% of core 1.
- Remove unused includes (needs the real compiler to be sure).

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
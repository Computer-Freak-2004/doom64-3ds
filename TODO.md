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
  - MAP37 (the biggest map, 395 KB) loads fine on the Old 3DS: 30 fps without 3D, 19 fps
    with 3D.
- Lost Levels: play through MAP34-MAP40 and check that switches look and work right.
  `tools/mapcheck.py` found nothing in MAP34-MAP40 the engine does not know (thing types, thing
  options, line and sector specials), so the fixes of Doom 64 Complete Edition (they were for
  the N64 engine) are not needed here.

## 1.2
- Missing sector specials (optional): the log shows "Unknown Sector Special" for 13 (level 7), 18
  (level 10) and 207 (level 21); `P_AddSectorSpecial` only knows 1, 2, 3, 8, 9, 11, 17, 202, 204,
  205, 206, 208 and 666. Look up what Doom64EX does for them (`tools/mapsectors.py` shows where
  they are) and add what is missing, or document why it is not needed.
- WadGen as a webapp on GitHub Pages, so it runs independent of OS in any browser (WebAssembly, Emscripten?)
- Custom PWADs: load Doom 64 maps made by the community. `w_merge.c` (from Chocolate Doom
  via the DS port) can already merge a PWAD into the IWAD, but nothing calls `W_MergeFile` yet.
  - Goal: everything that runs in Doom 64 EX. https://www.doom64.com/maps/maplist.html lists
    about 190 community maps and campaigns: about 90 for Doom 64 EX, 50 for the 2020 remaster,
    35 for Doom 64 EX+, the rest for other ports (CE, GZDoom, ...).
  - The remaster maps use our map format (the Lost Levels run unchanged). For EX and EX+ find
    out what they add (map format, MACROS, specials, textures and other lumps), check a few of
    them with `tools/mapcheck.py` and start with a simple PWAD that only replaces maps.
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
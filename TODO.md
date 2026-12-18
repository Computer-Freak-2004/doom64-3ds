# TODO list

## Plan
- 1.0 (target 24.12.): bugfixes only, version number, README, and as the very last step
  icon/banner and the CIA build. Then play the whole game once and look for bugs.
- Not planned for 1.0: more options (circle pad sensitivity/deadzone) unless they come for free.

## Rendering
- Missing sector specials (optional): the log shows "Unknown Sector Special" for 13 (level 7), 18
  (level 10) and 207 (level 21); `P_AddSectorSpecial` only knows 1, 2, 3, 8, 9, 11, 17, 202, 204,
  205, 206, 208 and 666. Look up what Doom64EX does for them (`tools/mapsectors.py` shows where
  they are) and add what is missing, or document why it is not needed.

## After 1.0 (optional)
- Remove unused includes (needs the real compiler to be sure).
- Consider dropping `GX_2D_SCALE` (1.25): it is only used by the scaled 2D pass (`GX_Begin2D`)
  for the sky and fire sky (`r_draw.c`), the menu background and the screen flash (`m_main.c`,
  `st_main.c`). Convert them to real 400x240 coordinates.
- Old 3DS: faster music mixing (`tsf.h`), so the full rate (32 kHz) fits into the 40% of core 1.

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
- Version number: `APP_VERSION` in the Makefile (3DSX, CIA, log and title screen use it) to 1.0,
  CHANGELOG "Unreleased" to "v1.0".
- README for release: data instructions (WAD, SoundFont), what Doom 64 is and that your own data is
  needed, AI disclosure, GPL note, changelog.
- Credits for `tsf.h` and `tml.h` (TinySoundFont, TinyMidiLoader, MIT) in the README license part.
- Last step: icon (SMDH) and banner, provided by the project owner, and the CIA build
  (`bannertool`/`makerom` steps in the Makefile; 3DSX stays the main test target).

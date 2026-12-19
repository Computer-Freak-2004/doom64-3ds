# TODO list

## Plan
- 1.0 (target 24.12.): bugfixes only, version number and license file. Then play the whole game once and look for bugs.
- Not planned for 1.0: more options (circle pad sensitivity/deadzone) unless they come for free.

## Rendering
- Missing sector specials (optional): the log shows "Unknown Sector Special" for 13 (level 7), 18
  (level 10) and 207 (level 21); `P_AddSectorSpecial` only knows 1, 2, 3, 8, 9, 11, 17, 202, 204,
  205, 206, 208 and 666. Look up what Doom64EX does for them (`tools/mapsectors.py` shows where
  they are) and add what is missing, or document why it is not needed.

## After 1.0 (optional)
- Remove unused includes (needs the real compiler to be sure).
- Old 3DS: faster music mixing (`tsf.h`), so the full rate (32 kHz) fits into the 40% of core 1.
- CIA version: makerom 0.19.0 drops the minor number (Project_CTR issue #169). Fine for 1.0;
  for 1.1 and later use makerom 0.18.4 or a fixed version.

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
- License file: `LICENSE` with the full GPL 2.0 text in the project root (the README links to it;
  the text can be taken from doom64DS). The MIT notice of TinySoundFont/TinyMidiLoader stays in the
  headers of `tsf.h` and `tml.h`, no extra file needed.
- Test the installed CIA: starts from the HOME Menu, music on the New 3DS (core 2), enough memory
  on the Old 3DS (log).
- Version number: `APP_VERSION` in the Makefile (3DSX, CIA, log and title screen use it) to 1.0,
  CHANGELOG "Unreleased" to "v1.0".

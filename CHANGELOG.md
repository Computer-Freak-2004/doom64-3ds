# Changelog

## v1.1.1 - Hotfixes and Display improvements

- Controls
  - Added a C-Stick deadzone slider in *Options > Controls* (#4)
- Display
  - The map shows everything that needs a key in the color of the key (not only doors)
  - "You found a secret area!" and the new "You found a secret item!" are shown in yellow on their own line, other messages below them (as in the remaster)
  - Lightning brightens the sky more
  - Debug menu: show messages for all toggles
  - The credits have a new page with the Doom64 EX fan credits and the 3DS port
- Bugfixes
  - The sky is drawn behind the walls in 3D (it looked like it was in front of them, #3)
  - A new game no longer keeps the demon keys and the backpack of a loaded save
  - After dying with a backpack, the maximum ammo stays doubled (it was reset, and a new backpack did not double it again)
  - Fix crash when loading a save made while the laser fades

## v1.1 - The Lost Levels and performance improvements

- Menu
  - Added episode select (The Absolution, Fun Levels, The Lost Levels with the remaster WAD)
- Display
  - Sprites are lit like on the N64 and get brighter in blinking light (example: demon key in level 30)
  - Light, sky and fog colors use 24-bit colors instead of 15-bit (smoother gradients)
  - The touch button for the map is labeled "MAP" instead of "M" (#2)
  - The finale text is now centered (it was a bit too far right)
- Performance
  - Faster BSP culling, especially with 3D
  - Right eye reuses the draw calls of the left eye
  - Faster batch sorting and merging
  - Faster wall, floor and texture setup
  - Faster sprite lookup in big rooms with many things
  - Map is drawn by the GPU: no slowdown or stutter at far zoom, drawn at 30 fps
- Performance comparison (VSync off, no FPS limit): 

| | Old 3DS 2D | Old 3DS 3D | New 3DS 2D | New 3DS 3D |
|---|---|---|---|---|
| MAP16 | 38 -> 53 (+39%) | 23 -> 41 (+78%) | 118 -> 161 (+36%) | 75 -> 122 (+63%) |
| MAP36 | 25 -> 35 (+40%) | 15 -> 27 (+80%) | 83 -> 113 (+36%) | 52 -> 86 (+65%) |
| MAP37 | 31 -> 44 (+42%) | 19 -> 34 (+79%) | 100 -> 139 (+39%) | 65 -> 110 (+69%) |
- Bugfixes
  - Fixed a crash in Panic (MAP40) when a line special moves things while you cross it
  - Fixed a crash in Panic (MAP40) when monsters look for the player
  - Fixed floors and walls disappearing on real hardware in some places, like in MAP3 and MAP38 (the fog no longer uses the fog unit of the GPU)
  - The teleport sound was missing or very quiet (the sound at the start of the teleport took the place of the one at the destination)
  - Loading a save of a level that is not in the WAD shows a message instead of an error
  - The intermission after the Lost Levels showed "TITLE" instead of the level name
  - The intermission plays the sound for the next level again, as on the N64
  - Fixed black squares on doors (MAP36)
  - Bottom screen: Fixed tearing with VSync off
  - Log lines from the music thread no longer run into other lines
- WadGen
  - Can make `DOOM64.WAD` and `DOOMSND.SF2` from the 2020 remaster (Steam, GOG, ...) instead of the N64 ROM
  - The WAD from the remaster includes the Lost Levels (MAP34-MAP39) and the fun level Panic (MAP40)
  - `DOOMSND.SF2` is about 2 MB smaller: sound effects removed, the game plays them from the WAD
  - Errors are shown with an error icon, and a missing `Doom64.kpf` or `DOOMSND.DLS` stops WadGen right at the start

## v1.0.2 - Control enhancements

- Controls
  - Added a Circle Pad deadzone slider (*Options > Controls*), useful against stick drift
  - The gyro strength slider goes a bit lower on the left half
  - Added Strafe Left/Right remapping
- Menu
  - The Controls and Buttons menus scroll when they don't fit on the screen

## v1.0.1 - Hotfixes

- Bugfixes
  - Fixed a crash when quitting the game, mostly on Old 3DS (#1)
  - The end credits now show the monsters and their names, the final picture is centered
  - The menu can be opened during the end credits

## v1.0 - CIA build and final polish

- Docs
  - Rewrote README with screenshots
  - put technical notes from README in TECHNICAL
  - Added LICENSE (GPL 2.0)
- Display
  - Flashing option (*Options > Display*): blinking lights pulse slowly, softer lightning
  - Monsters and items flicker with the light of their own sector
  - Version number on the title screen
  - Gamma: stronger brightening at the high end
  - Brightness above default adds a minimum light, so very dark places stay visible (more with gamma)
  - Old 3DS: VSync is off by default for better performance
  - Bottom screen: four map zoom steps (same for each level), the zoom is saved
  - Bottom screen: weapon numbers are grayed out until weapon is acquired
  - Bottom screen: the 2nd and 3rd demon key are in the right order
  - Switches sit closer to the wall (no visible gap up close)
- Audio
  - Sound effects maximum volume slightly lower
  - Music is a bit quieter so loud pieces no longer sound compressed
- Build
  - add CIA build with icon and banner
- Code cleanup
  - Platform, sound and save game code tidied up, clearer variable names
  - Graphics code tidied up (merged duplicate code, clearer names)
  - Game and menu code tidied up (smaller functions, removed dead DS code)
  - Removed the scaled 2D mode (GX_2D_SCALE) -> the sky is drawn in screen pixels
  - All compiler warnings fixed (`-Wall -Wextra`)
  - Removed the periodic music log line
  - No absolute paths in the binary (`-ffile-prefix-map`)
- Bugfixes
  - The second gyro button was not saved to `settings.cfg`
  - Light glow is closer to surfaces
  - Old 3DS: closing the Rosalina menu no longer freezes the console (music at 27 kHz, 40% of core 1)
  - Images wider than 256 pixels (like the Midway credits) are no longer squeezed
  - Title screen: the credits no longer start while using the menu
  - Fix missing sky in first frame of a level
  - Reduced flashing: only hard flashing lights (strobes, broken lights, flicker) pulse, at their original brightness
  - Wide sprites (weapons, ammo boxes) no longer disappear at the screen edge
  - Fixed a crash some time after loading a save game (level 21 after the teleporter)

## v0.9 - Stereoscopic 3D, gyro aim, WadGen

- Controls
  - Gyro aiming (*Options > Controls > Gyro Aim*: On/Off with a strength slider), only while a button is held (default B)
  - Button assignment moved into its own menu (*Controls > Remap Buttons*)
  - Run toggle state is saved
- Display
  - Stereoscopic 3D, switched on and off with the 3D slider of the console
  - Bottom Screen: Doors are colored on the automap
  - Bottom Screen: Unmaker Upgrades (Artifacts) are now displayed
  - Melt transition at the end of a level
  - Level start fades in from black
  - Refine the screen flashes (Berserk, Damage, BFG, Rad Suit...) -> weaker, 256 alpha steps
  - Show credits (id and Midway) with title music after idle title screen
  - Title map: the horned demon fades in after the camera sequence
- Menu
  - Menu refinements
- Build
  - SMDH (icon, title) is embedded in the 3DSX
- Bugfixes
  - Save games made after finishing a level could not be loaded ("bad object")
  - Map cameras were missing after loading a save game
  - Light effects (running, flickering and pulsing lights) now glow on floors, ceilings and walls like in the original, instead of only brightening them
  - Fixed distant sprites (monsters, items) flickering on real hardware
  - Fixed floors disappearing on real hardware (glow is now drawn after the sprites)
  - Fixed the missing world for a single frame after menu changes (rare, real hardware)
  - Fixed geometry missing at the screen edge in 3D mode
  - Fixed lasers missing when shooting into the open sky
  - Old 3DS: Keep the 3D mode enabled so the 3D LED stays on
  - Old 3DS: 2 MB more heap space
  - Fix wrong picture at the start of the level transition without VSync
- Debug
  - All Weapons cheat now includes the Unmaker upgrades
- WadGen
  - now writes `DOOMSND.SF2` (5 MB) besides `DOOM64.WAD` with a log file
  - builds with CMake on Linux and Windows (MinGW-w64)
  - removed the old VS6 project and the prebuilt exe

## v0.8 - Save states, menu rework, error handling

- Bugfixes
  - Music in level 14 sometimes broke up: a DC offset in some SoundFont samples added up until the mix clipped (now removed by a high-pass filter)
  - Level 20: parts of buildings behind a wall were visible above it
  - Level 24: thin lines between the pillars (walls further back were hidden too early)
  - Save/Load menu: the slot block is centered now (lines stay left aligned)
  - Pad Mode "Turn": the D-Pad strafes now (Circle Pad turns, D-Pad strafes)
  - Menu: the 3D background sometimes broke for a frame when changing pages (a frame was sent twice)
- Error handling
  - Clear error text (bottom screen) when `DOOM64.WAD` is missing, damaged or not a Doom 64 WAD
  - *Options > Volume* says at the sliders when the sound (`dspfirm.cdc`) or music (`doomsnd.sf2`) is missing
  - Save menu: unusable saves show *Invalid*, with a message when loading or saving fails
  - Saving writes a temporary file first, so a full SD card cannot destroy an existing save
- Save games
  - Saves now store the game state instead of replaying inputs: fast loading (old saves no longer load)
  - Music keeps playing when loading a save of the same map
  - X on a used slot deletes the save (with a confirmation)
- Menu
  - Controls
    - Button assignment (two buttons per action)
    - New defaults: run mode Toggle, turn speed 3/4
    - *Pad Mode*: the Circle Pad can turn instead of strafing (for the Old 3DS)
  - Display
    - Gamma slider (next to Brightness)
  - Navigation
    - Holding Up/Down repeats
    - B goes back one menu
- Audio
  - Music is louder, with a soft limiter against clipping
- Debug
  - The music log line shows the DC offset

## v0.7 - Old 3DS support, touch controls

- Bugfixes
  - Music on Old 3DS: if the SoundFont does not fit into memory, the RAM copy of the WAD is released
  - Music on Old 3DS: the music thread gets more CPU time (the intro stuttered)
  - Old 3DS: 8 MB less linear memory and 8 MB more heap, so WAD and SoundFont both fit into RAM
  - HOME menu and sleep mode: the music thread stops rendering (the HOME menu was slow)
- Performance
  - Faster text rendering (one texture and one batch instead of one texture per character)
  - Floor and ceiling vertices are kept between frames
  - Removed the CPU clipping of triangles (no artifacts on real hardware; Old 3DS worst case 35 -> 44 fps)
- Controls
  - Touch screen
    - Drag on the bottom screen to turn
    - Weapon buttons 1-8 (current weapon in red)
    - Map on/off button (saved in the settings)
  - L also runs (an Old 3DS has no ZL)
- Options
  - Display menu: VSync (On/Off) and FPS Limit (30, 40, 50, 60, Off)
- Debug
  - Log shows the device model (Old/New 3DS) and the memory at start
- Code cleanup
  - Removed temporary timing counters and diagnostics, unused DS leftovers and dead code

## v0.6 - bugfixes and performance

- Bugfixes
  - Map zoom (SELECT) cycles three steps
  - Turn speed no longer depends on running
  - Brightness setting is applied when a level loads
  - Crash when shooting with No Clip inside a wall
  - Intermission text no longer flashes at full brightness before fading in
  - Map arrow no longer flickers while moving
  - Missing wall strips (gaps and lines) fixed by more exact wall culling
  - Radiation suit tint stays visible while taking damage or picking up items
- Polish
  - C-Stick turning ramps up
  - Remove widescreen option
  - HUD: health/armor further from center
  - Remove double button bindings
  - Higher brightness
- Performance
  - Bottom screen map drawn as GPU lines instead of a texture (much faster, especially on Old 3DS)
  - Map lines are rebuilt every second tic (15 Hz), in the lighter frame
  - Opaque batches sorted by texture (less GPU time in heavy scenes)
  - World and sprite textures stored in VRAM (GPU time in heavy scenes halved)
  - Sorted batches with the same state merged into one draw call (about half as many)
  - Faster triangle clipping, texture lookup and texture coordinates for floors and ceilings
  - Faster fixed-point math (multiplication inline, division as a floating-point divide), BSP traversal about 2-3 ms faster on Old 3DS
- Debug menu improvements
  - Dev Menu: old DS stats working again, new stats for 3DS (RAM, WAD/SF2, GPU, music)
  - Moved FPS counter to the debug menu

## v0.5 - first working port

- Renderer
  - New PICA200 renderer (citro3d) replaces the DS GPU code
  - 60 fps (30 Hz logic, interpolated frames)
  - Widescreen on the top screen
- Bottom screen
  - Permanent map (native 320x240)
  - Level statistics and FPS display
  - Map zoom on SELECT
- Sound
  - Music via TinySoundFont and the Doom 64 SoundFont
  - Sound effects via ndsp
- Save games
  - 6 slots (saved by replay)
  - Settings stored in `settings.cfg`
- Stability
  - Debug log (`log.txt`) and readable error screen
  - Fixes for sky scrolling, level 21, exit crash and save checksum

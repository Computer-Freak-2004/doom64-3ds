# Doom 64 for the Nintendo 3DS

Doom 64 was originally released for the Nintendo 64 in 1997. Despite its name it's very different from Doom 1 and 2 in terms of atmosphere and music.
This port for the 3DS is based on [svkaiser/doom64DS](https://github.com/svkaiser/doom64DS) by Samuel Villarreal, which is built on Doom64EX, his reverse-engineered PC port. The DS port was missing many features like music and saving, which were added in this port.

## Screenshots

![Level 1](/screenshots/lvl1.png) ![Level 13](/screenshots/lvl13.png) 
![Level 34](/screenshots/lvl34.png) ![Level 37](/screenshots/lvl37.png) 
![Level 4 display menu](/screenshots/lvl4_menu.png) ![Level 23 buttons menu](/screenshots/lvl23_menu.png)

## How this was made

This port was created with AI assistance: the code was written by Claude Sonnet/Opus 5.5 (Anthropic) and guided/tested extensively by me.
The code is only syntax-checked in the AI's workspace.
I compile it in WSL and give test results with logs, screenshots and crash dumps.

## Universal-DB

This port is also available on [Universal-DB](https://db.universal-team.net/3ds/doom-64-3ds), so you can install and update it with Universal-Updater. You still need the zip from the latest release for WadGen: follow the Quick Start section, but skip steps 3 and 4.

To install the 3DSX in the same place as the manual installation (`/3ds/doom64/` instead of `/3ds/`), turn on *Settings > Directory settings... > Put 3DSX files in folder* in Universal-Updater.

## Quick Start

1. Download the zip from the latest release.
2. Extract the zip on your computer.
3. Copy the `/3ds` folder to the root of your SD card.
4. Optionally copy the `doom64.cia` file to the `/cias` folder on your SD card.
5. Go into the `/wadgen` folder and run `WadGen.exe` (on Windows) or `WadGen` (on Linux). You need the *US 1.0 Doom 64 N64 ROM in Z64 format* or the *`DOOM64.WAD` from the folder of the 2020 Nightdive Remaster* (the other remaster files must stay next to it).
6. On Windows: select the ROM or WAD in the file picker and press Open.
7. On Linux: give the path to the ROM or WAD as an argument, like `./WadGen /path/to/rom.z64`
8. Wait until WadGen is done. If you get an error, check that you are using the correct ROM or WAD (see *Data* section).
9. Copy `DOOM64.WAD` and `DOOMSND.SF2` to your SD card in `sdmc:/3ds/doom64`.
10. Run the game from the Homebrew Launcher or install the CIA to play it from the HOME Menu. Enjoy!

## Features

- New 3DS: constant 60 fps with or without stereoscopic 3D
- Old 3DS: mostly 60 fps without 3D, 30-60 fps with 3D
- 3 episodes: The Absolution, Fun Levels and The Lost Levels (The Lost Levels need the 2020 Remaster)
- Stereoscopic 3D support
- Gyro aiming
- Touch controls
- Music with the original instruments (SoundFont)
- Saving and loading (6 slots)
- Additional settings for Controls (Button Remapping) and Display (FPS Limit, Reduced Flashing)
- Bottom screen integration with map, weapon selection and stats

## Data

The game needs two data files, which you generate from your own copy of the game.
You can use either:

 - the US 1.0 Doom 64 N64 ROM in Z64 format
 - `DOOM64.WAD` 1.1 from the Nightdive 2020 Remaster (Steam, GOG, ...), in the game folder together with `Doom64.kpf` and `DOOMSND.DLS`

The Lost Levels are only included when you use the Remaster.

The tool included in `wadgen/` will generate the data files. Build instructions can be found in `wadgen/README.md`. The `Content` folder must be located next to the WadGen executable.

WadGen writes these files next to the program:

- `DOOM64.WAD`: graphics, levels, sound effects, music tracks
- `DOOMSND.SF2`: SoundFont with the instruments of the music

Without `DOOMSND.SF2` the game runs without music. Copy both files to `sdmc:/3ds/doom64/`.

SHA256 Checksums:

- N64 ROM: `d3404a7e8ca9d20ba034651932e67aa90c6c475c5f4738f222cd1e3056df935f`
- Nightdive `DOOM64.WAD` 1.1: `05ec0118cc130036d04bf6e6f7fe4792dfafc2d4bd98de349dd63e2022925365`

No game data from Doom 64 is included in this repository, except the logo and sound effect for the CIA.

## Display

All 2D graphics (HUD, weapon, menus, logos, loading image) are rendered at their original resolution without upscaling.

- Top screen: Widescreen gameplay in 2D or stereoscopic 3D
- Bottom screen:
  - Permanent map that follows the player and only redraws when needed
  - Map is hidden in the title screen level
  - Level statistics (kills, items, secrets, time) display over the map
  - FPS counter available under *Pause menu > Debug > FPS Counter*

### Settings

- VSync: 
  - on: smoother frame delivery (locks to 20, 30 or 60 fps depending on frame rate)
  - off: lower input delay but may cause tearing
- FPS Limit: 
  - with VSync: 30 or 60 fps
  - without VSync: 30, 40, 50, 60 fps or unlimited
- Flashing: 
  - Normal or Reduced 
  - Reduced replaces hard flashing lights like strobes and broken lights with slower pulses

## Controls

| Button | Action |
|---|---|
| Circle Pad | Forward/back, strafe (in *Pad Mode: Turn*: forward/back, turn) |
| C-Stick (New 3DS) | Turn |
| D-Pad | Forward/back, turn (in *Pad Mode: Turn*: forward/back, strafe) |
| R / ZR | Fire |
| A | Use |
| B | Gyro Hold (aim with gyro while held) |
| L / ZL | Run (*Run Mode*: toggle or hold) |
| X | Next weapon |
| Y | Previous weapon |
| Select | Cycle map zoom (whole level / far / medium / near) |
| Touch screen: drag | Turn |
| Touch screen: `1`-`8` | Select weapon |
| Touch screen: `MAP` | Toggle map |
| Start | Menu |

### Settings

- *Pad Mode* sets what the Circle Pad does when pressing left/right: strafe or turn (for the Old 3DS without C-Stick)
- *Pad Deadzone*: how far the Circle Pad must be pushed before it moves the player (helps against stick drift)
- *C-Stick Deadzone*: the same for the C-Stick (New 3DS)
- *Gyro Aim*: turning the console turns the view while the gyro button is held. A toggles it on and off, Left/Right sets the strength. Without a gyro button it's always on.

Fire, use, run, strafe left/right, next/previous weapon, map zoom and the gyro button can be reassigned with *Remap Buttons*:
- up to two buttons per action
- each button can only belong to one action

## Troubleshooting

- No sound at all: dump the DSP firmware to `sdmc:/3ds/dspfirm.cdc` (Rosalina menu: Misc. options > Dump DSP firmware)
- No music: put a valid `DOOMSND.SF2` in `sdmc:/3ds/doom64`
- `DOOM64.WAD` not found: copy the `DOOM64.WAD` made by WadGen to `sdmc:/3ds/doom64`
- `DOOM64.WAD` is corrupted: create it again with WadGen and copy it to `sdmc:/3ds/doom64`
- Game crashed: open an issue with a photo of the exception screen and your log from `sdmc:/3ds/doom64/log.txt`

## Building (Linux/WSL)

### Requirements
- devkitPro with `devkitARM`
- `libctru`
- `citro3d`
- `picasso` for shader assembly
- `bannertool` and `makerom` for CIA

### Build

    cd doom64-3ds
    make clean && make -j$(nproc)

The build produces `doom64.3dsx` and `doom64.cia`.

### Debugging

The *Pause menu > Debug > Developer Mode* option shows memory use, vertex/batch counts and timings (CPU and GPU) on the bottom screen.
More about the structure, rendering, music and performance can be found in [TECHNICAL.md](TECHNICAL.md).

## Changelog

See [CHANGELOG.md](CHANGELOG.md)

## License

This port is licensed under GPL 2.0 (see [LICENSE](LICENSE)).

- [doom64DS](https://github.com/svkaiser/doom64DS) and [Doom64EX](https://github.com/svkaiser/Doom64EX) by Samuel Villarreal: GPL 2.0
- [TinySoundFont](https://github.com/schellingb/TinySoundFont) and TinyMidiLoader by Bernhard Schelling: MIT (see `tsf.h` and `tml.h`)
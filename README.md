# Doom 64 for the Nintendo 3DS

Doom 64 was originally released for the Nintendo 64 in 1997. Despite its name it's very different from Doom 1 and 2 in terms of atmosphere and music.
This port for the 3DS is based on [svkaiser/doom64DS](https://github.com/svkaiser/doom64DS) by Samuel Villarreal, which is built on Doom64EX, his reverse-engineered PC port. The DS port was missing many features like music and saving, which were added in this port.

## Screenshots

![Level 1](/screenshots/lvl1.png) ![Level 13](/screenshots/lvl13.png) ![Level 4 display menu](/screenshots/lvl4_menu.png) ![Level 23 buttons menu](/screenshots/lvl23_menu.png)

## How this was made

This port was created with AI assistance: the code was written by Claude Sonnet/Opus 5.5 (Anthropic) and guided/tested extensively by me.
The code is only syntax-checked in the AI's workspace.
I compile it in WSL and give test results with logs, screenshots and crash dumps.

## Quick Start

1. Download the zip from the latest Release. 
2. Extract the zip archive on your computer. 
3. Copy the `/3ds` folder to the root of your SD card.
4. Optionally copy the doom64.cia file to the `/cias` folder on your SD card.
5. Go into the `/wadgen` folder and run `WadGen.exe` (on Windows) or `WadGen` (on Linux). You need to give it the *US 1.0 version of the Doom 64 N64 ROM in Z64 format*.
6. If on Windows: select the ROM in the file picker dialog and press Open.
7. If on Linux: add the path to the ROM as an argument, like `./WadGen /path/to/rom.z64`
8. Wait for it to extract. If you get an error, check that you are using the correct ROM file (see the Data section of this README).
9. Copy `DOOM64.WAD` and `DOOMSND.SF2` to your SD card in `sdmc:/3ds/doom64`.
10. Run the game from the Homebrew Launcher or install the CIA to play it from the HOME Menu. Enjoy!

## Features

- New 3DS: constant 60 fps with or without stereoscopic 3D
- Old 3DS: mostly 60 fps without 3D, 30-60 fps with 3D (20 in large areas)
- Stereoscopic 3D support
- Gyro aiming
- Touch controls
- Music playback using original SoundFont
- Save Game support
- Additional settings for Controls (Button Remapping) and Display (FPS Limit, Reduced Flashing)
- Bottom screen integration with map, weapon selection and stats

## Data

The game requires two data files generated from your own copy of the *US 1.0 Doom 64 N64 ROM in Z64 format* using the tool included in `wadgen/`. Build instructions can be found in `wadgen/README.md`. The `Content` folder must be located next to the WadGen executable.

- `DOOM64.WAD`: graphics, levels, sound effects, music tracks
- `DOOMSND.SF2`: SoundFont with the instruments of the music

WadGen writes both files next to the program. Without `DOOMSND.SF2` the game runs without music. Copy both files to `sdmc:/3ds/doom64/`.

The required ROM has the following SHA256 checksum: `d3404a7e8ca9d20ba034651932e67aa90c6c475c5f4738f222cd1e3056df935f`.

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
| B | Gyro Aim |
| L / ZL | Run (*Run Mode*: toggle or hold) |
| X | Next weapon |
| Y | Previous weapon |
| Select | Cycle map zoom (whole level / far / medium / near) |
| Touch screen: drag | Turn |
| Touch screen: `1`-`8` | Select weapon |
| Touch screen: `M` | Toggle map |
| Start | Menu |

### Settings

- *Pad Mode* sets what the Circle Pad does when pressing left/right: strafe or turn (for the Old 3DS without C-Stick)
- *Pad Deadzone*: how far the Circle Pad must be pushed before it moves the player (helps against stick drift)
- *Gyro Aim*: turning the console turns the view while the gyro button is held. A toggles it on and off, Left/Right sets the strength. Without a gyro button it's always on.

Fire, use, run, strafe left/right, next/previous weapon, map zoom and the gyro button can be reassigned with *Remap Buttons*:
- up to two buttons per action
- each button can only belong to one action

## Troubleshooting

- No sound at all: dump the DSP firmware to `sdmc:/3ds/dspfirm.cdc` (Rosalina menu: Misc. options > Dump DSP firmware)
- No music: put a valid `DOOMSND.SF2` in `sdmc:/3ds/doom64`
- DOOM64.WAD not found: copy the WAD from wadgen to `sdmc:/3ds/doom64`
- DOOM64.WAD is corrupted: create it again with wadgen and copy it to `sdmc:/3ds/doom64`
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
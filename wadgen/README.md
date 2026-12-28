# WadGen

Creates `DOOM64.WAD` and `DOOMSND.SF2` for the 3DS port from your copy of the **US version of the Doom 64 N64 ROM** (`.z64`, `.n64` or `.v64`).

The files are written next to the program with `WadGen.log` that shows all steps and errors. The program needs the `Content` folder next to it (the build copies it).

## From the 2020 remaster (with the Lost Levels)

Instead of the ROM, select the `DOOM64.WAD` in the remaster's game folder (Steam, GOG, ...), where `Doom64.kpf` and `DOOMSND.DLS` are too.
This adds the Lost Levels (MAP34-MAP39) and the fun level Panic (MAP40).

For testing, you can also use the ROM and add the Lost Levels:

1. Make a folder `remaster` next to WadGen.
2. Copy `DOOM64.WAD` and `Doom64.kpf` from the remaster into it.
3. Run WadGen with the ROM as usual.

## Requirements

`cmake`, `gcc` and `make`. For the Windows build use MinGW-w64, for example
[w64devkit](https://github.com/skeeto/w64devkit/releases) or [MSYS2](https://www.msys2.org/).

## Build on Linux/WSL

In a terminal:

    cd wadgen
    mkdir build && cd build
    cmake ..
    make -j$(nproc)

Run it with the ROM as parameter:

    ./WadGen "/path/to/Doom 64 (USA).z64"

## Cross-compile for Windows on Linux/WSL

Needs `mingw-w64` (`x86_64-w64-mingw32-gcc`) besides the requirements above. In a terminal:

    cd wadgen
    mkdir build_win && cd build_win
    cmake -DCMAKE_TOOLCHAIN_FILE=../mingw-w64.cmake ..
    make -j$(nproc)

`WadGen.exe` and the `Content` folder in `build_win` can be copied to a Windows PC.

## Build on Windows (with the file dialog)

In a w64devkit or MSYS2 MINGW64 terminal:

    cd wadgen
    mkdir build_win && cd build_win
    cmake -G "MinGW Makefiles" ..
    mingw32-make -j$(nproc)

Run `WadGen.exe` and select the ROM in the file dialog. A progress window shows the current status.
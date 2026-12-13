# Cross build of the Windows program (with the file dialog) on Linux/WSL:
#   sudo apt install mingw-w64
#   mkdir build-win && cd build-win
#   cmake -DCMAKE_TOOLCHAIN_FILE=../mingw-w64.cmake ..
#   make
# WadGen.exe needs the Content folder next to it.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)
set(CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
# link the runtime into the exe, so no DLLs are needed
set(CMAKE_EXE_LINKER_FLAGS "-static")

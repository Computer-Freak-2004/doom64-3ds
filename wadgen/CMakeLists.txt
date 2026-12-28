cmake_minimum_required(VERSION 3.10)
project(WadGen C)

# The code is C99 with GNU extensions. Newer compilers (GCC 14 and later) turn old C
# constructs into errors, -fpermissive makes them warnings again.
set(CMAKE_C_STANDARD 99)
set(CMAKE_C_EXTENSIONS ON)

set(WADGEN_SOURCES
	DeflateN64.c
	Files.c
	Kpf.c
	Remaster.c
	Gfx.c
	Level.c
	MD5.c
	Mem.c
	Rom.c
	SndFont.c
	Sound.c
	Sprite.c
	Texture.c
	Wad.c
	WadGen.c
)

if(WIN32)
	# Windows: program with a file dialog and progress window (resources in msvc6/)
	add_executable(WadGen WIN32 ${WADGEN_SOURCES} msvc6/WadGen.rc)
	target_include_directories(WadGen PRIVATE msvc6)
	target_link_libraries(WadGen comctl32 comdlg32)
else()
	# other systems: command line, WadGen <rom>
	add_executable(WadGen ${WADGEN_SOURCES})
	target_link_libraries(WadGen m)
endif()

# The Content folder is copied next to the program, whatever the build folder is called.
# A separate target, so that it is also copied if only the content has changed.
add_custom_target(WadGenContent ALL
	COMMAND ${CMAKE_COMMAND} -E copy_directory
		${CMAKE_CURRENT_SOURCE_DIR}/Content $<TARGET_FILE_DIR:WadGen>/Content)
add_dependencies(WadGenContent WadGen)

target_compile_options(WadGen PRIVATE -w -fpermissive)

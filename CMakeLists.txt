cmake_minimum_required(VERSION 3.20)
project(darkpatch LANGUAGES C CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
	message(FATAL_ERROR "darkpatch must be built for 32-bit x86 (Dark Omen is a 32-bit exe).")
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(DARKPATCH_SOURCES
	src/armytmp.cpp
	src/camera_elevation.cpp
	src/ctl.cpp
	src/detour.cpp
	src/dgvoodoo.cpp
	src/display.cpp
	src/dllmain.cpp
	src/heap_fix.cpp
	src/helpers.cpp
	src/mapboard.cpp
	src/mixed_magic.cpp
	src/modmenu.cpp
	src/multiplayer_scene.cpp
	src/no_cd.cpp
	src/portrait_bk.cpp
	src/skip_intro.cpp
	src/string_table.cpp
	src/util.cpp
	src/whmtg.cpp
	src/xslots.cpp
)

add_library(darkpatch SHARED ${DARKPATCH_SOURCES})

# darkpatch.dll, not libdarkpatch.dll; no import library needed (nothing links against it).
set_target_properties(darkpatch PROPERTIES
	PREFIX ""
	OUTPUT_NAME darkpatch
	CXX_STANDARD 17
	CXX_STANDARD_REQUIRED ON
	CXX_EXTENSIONS ON
)

target_include_directories(darkpatch PRIVATE src)
target_compile_definitions(darkpatch PRIVATE
	WIN32 _WINDOWS _USRDLL DARKPATCH_EXPORTS
	_CRT_SECURE_NO_WARNINGS
	$<$<CONFIG:Debug>:_DEBUG>
	$<$<NOT:$<CONFIG:Debug>>:NDEBUG>
)

# MinHook (externals/minhook), static
add_subdirectory(externals/minhook EXCLUDE_FROM_ALL)

target_link_libraries(darkpatch PRIVATE
	minhook
	kernel32 user32 gdi32 advapi32 shell32 ole32 oleaut32 uuid
)

if(MINGW)
	target_compile_options(darkpatch PRIVATE
		-Wall -Wextra
		-Wno-unused-parameter -Wno-unknown-pragmas -Wno-cast-function-type
		-fno-strict-aliasing   # the code casts game addresses/structs freely
	)
	target_link_options(darkpatch PRIVATE
		# MSVC /MT equivalent: no libgcc/libstdc++/winpthread DLLs next to the game.
		-static -static-libgcc -static-libstdc++
		# Leave game-patching code alone: no stdcall @N name mangling in exports, no auto-export of everything.
		-Wl,--enable-stdcall-fixup
		-Wl,--exclude-all-symbols
		$<$<CONFIG:Release,MinSizeRel>:-s>
	)
elseif(MSVC)
	target_compile_options(darkpatch PRIVATE /W4 /wd4996)
	set_property(TARGET darkpatch PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
	target_link_options(darkpatch PRIVATE /SAFESEH:NO)
endif()

# Install: darkpatch.dll next to DarkOmen.exe (dofix.dll loads it from the exe directory).
# The prefix defaults to the game root from the environment variable DARKOMEN_DIR (read at configure time);
# -DCMAKE_INSTALL_PREFIX=... or cmake --install <dir> --prefix ... override it.
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
	if(DEFINED ENV{DARKOMEN_DIR})
		file(TO_CMAKE_PATH "$ENV{DARKOMEN_DIR}" DARKOMEN_DIR)
		set(CMAKE_INSTALL_PREFIX "${DARKOMEN_DIR}" CACHE PATH "Dark Omen installation (game root)" FORCE)
	else()
		message(WARNING "DARKOMEN_DIR is not set: cmake --install would use ${CMAKE_INSTALL_PREFIX}")
	endif()
endif()

install(FILES $<TARGET_FILE:darkpatch> DESTINATION PRG_ENG)
if(MSVC)
	install(FILES $<TARGET_PDB_FILE:darkpatch> DESTINATION PRG_ENG CONFIGURATIONS Debug RelWithDebInfo OPTIONAL)
endif()

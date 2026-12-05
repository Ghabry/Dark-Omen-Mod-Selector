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
	src/config.cpp
	src/crash_dump.cpp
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
	src/list_scroll.cpp
	src/bmp_padding.cpp
	src/replay_debug.cpp
	src/mouse_wheel.cpp
	src/mp_sync.cpp
	src/multiplayer_scene.cpp
	src/no_cd.cpp
	src/portrait_bk.cpp
	src/skip_intro.cpp
	src/active_pause.cpp
	src/battle_text.cpp
	src/fast_forward.cpp
	src/book_head.cpp
	src/book_stats.cpp
	src/camera_wasd.cpp
	src/skirmish.cpp
	src/spell_draw.cpp
	src/sprite_frames.cpp
	src/replay.cpp
	src/runtime_loop.cpp
	src/string_table.cpp
	src/util.cpp
	src/whmtg.cpp
	src/wide_assets.cpp
	src/xslots.cpp
)

add_library(darkpatch SHARED ${DARKPATCH_SOURCES})

# Name it darkpatch.dll, dofix.dll loads it by that name.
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

add_subdirectory(externals/minhook EXCLUDE_FROM_ALL)

target_link_libraries(darkpatch PRIVATE
	minhook
	kernel32 user32 gdi32 advapi32 shell32 ole32 oleaut32 uuid
)

if(MINGW)
	target_compile_options(darkpatch PRIVATE
		-Wall -Wextra
		-Wno-unused-parameter -Wno-unknown-pragmas -Wno-cast-function-type
		-fno-strict-aliasing # game memory is accessed through arbitrary pointer casts
	)
	target_link_options(darkpatch PRIVATE
		# Link the runtime statically (like MSVC /MT), so no MinGW DLLs have to be shipped.
		-static -static-libgcc -static-libstdc++
		# Export only what is marked dllexport.
		-Wl,--enable-stdcall-fixup
		-Wl,--exclude-all-symbols
		$<$<CONFIG:Release,MinSizeRel>:-s>
	)
elseif(MSVC)
	target_compile_options(darkpatch PRIVATE /W4 /wd4996)
	set_property(TARGET darkpatch PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
	target_link_options(darkpatch PRIVATE /SAFESEH:NO)
endif()

# Installs into PRG_ENG next to DarkOmen.exe. Set DARKOMEN_DIR to the game folder before configuring,
# or pass --prefix to cmake --install.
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

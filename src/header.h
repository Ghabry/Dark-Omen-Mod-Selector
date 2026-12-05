#include <windows.h>

#define HOOK_CALL( dst, src ) *((DWORD*)(((BYTE*)src) + 1)) = (((DWORD)dst) - ((DWORD)src) - 5);
#define WRITE_JMP( dst, src ) *((BYTE*)src) = 0xE9; *((DWORD*)(((BYTE*)src) + 1)) = (((DWORD)dst) - ((DWORD)src) - 5);
#define FUNC( name, address, ret_type, call_convention, args ) ret_type(call_convention * const name)args = (ret_type(call_convention *)args) address;
#define PFNC( name, address, ret_type, call_convention, args ) static ret_type (call_convention *& name)args = *( (ret_type(call_convention **)args)address);
#define DATA( name, type, address ) static type& name = (*((type*)address));

BOOL __stdcall DllEntryPoint_DDraw( HINSTANCE hDll, DWORD dwReason, LPVOID lpvReserved );

void* __cdecl memcpy( void *to, const void *from, size_t count );

extern char g_szInstallDir[ MAX_PATH ];
extern char g_szArmyTmpDir[ MAX_PATH ];

namespace armytmp
{
	void Load();
	void Unload();
}

namespace camera_elevation
{
	void Load();
	void Unload();
}

namespace heap_fix
{
	void Load();
	void Unload();
}

namespace mapboard
{
	void Load();
	void Unload();
}

namespace mixed_magic
{
	void Load();
	void Unload();
}

namespace no_cd
{
	void Load();
	void Unload();
}

namespace display
{
	void Load();
	void Unload();
}

namespace xslots
{
	void Load();
	void Unload();
}

namespace ctl
{
	void Load();
	void Unload();
	void SetDeploymentLimit(int limit);
	void SetBaseDeploymentLimit(int limit);
}

namespace multiplayer_scene
{
	void Load();
	void Unload();
}

namespace dgvoodoo
{
	void Load();
	void Unload();
}

namespace skip_intro
{
	void Load();
	void Unload();
}

namespace deployment_limit
{
	void Load();
	void Unload();
}

namespace active_pause
{
	void Load();
	void Unload();

	// True while the player has paused the battle in a recorded battle
	bool isRecordedPause();
}

namespace camera_wasd
{
	void Load();
	void Unload();
}

namespace game_recording
{
	void Load();
	void Unload();
}

namespace recording_debug
{
	void Load();
	void Unload();
}

namespace fast_forward
{
	void Load();
	void Unload();
}

namespace book_stats
{
	void Load();
	void Unload();
	// The roster page hooks, shared with RosterHeads
	void installHooks();
}

namespace roster_heads
{
	void Load();
	void Unload();
}

namespace book_head
{
	// EnhancedRoster: a 3D head for leaders without a painted picture
	void setFallback(bool on);
	// RosterHeads: a 3D head for every leader that has one
	void setAlways(bool on);
	// After a book page was built: regiment of a regiment page or null, and the regiments of this book
	void showPage(const BYTE* regiment, const BYTE* regiments, int count, bool catalogue);
	// After the book has closed
	void close();
}

namespace mp_sync
{
	// Always on: removes the camera inputs of the simulation in multiplayer battles
	void Load();
}

namespace mouse_wheel
{
	// Always on: the mouse wheel zooms the battle camera
	void Load();
	void onWheel(int delta);
}

namespace list_scroll
{
	// Always on: holding a list's scroll arrow keeps scrolling
	void Load();
}

namespace bmp_padding
{
	// Always on: BMP rows with padding are read correctly
	void Load();
}

namespace spell_draw
{
	// Always on: a wizard's random spell draw can no longer loop forever at battle load
	void Load();
}

namespace sprite_frames
{
	// Always on: a sprite frame past the end of its .spr is reported in trace.txt and drawn as frame 0
	void Load();
}

namespace crash_dump
{
	// Installs the crash handler. Safe to call repeatedly, it reinstalls itself if another module replaced it.
	void Load();
}

// helpers.cpp
char* ReadInFile( const char* szFileName );
DWORD ReadOutWord( char* dst, DWORD dst_size, char* src, DWORD* src_bytes_read );
DWORD ReadOutInteger( char* src, DWORD* src_bytes_read );
void SkipWhiteSpaceAndComments( char*& str );
void __cdecl Log( const char* fmt, ... );

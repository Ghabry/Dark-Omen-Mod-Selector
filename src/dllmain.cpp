#include <windows.h>

//#include "ctl.h"
//#include "darkomen.h"
#include "detour.h"
#include "modmenu.h"
#include "header.h"
#include "config.h"
#include "skirmish.h"
#include "replay.h"

extern "C" __declspec(dllexport) void __cdecl Darkomen(void) {}

typedef int (*drawBitmap_t)(void* handle, int x, int y, int a4, int a5, char* bitmappath);
typedef int (*drawText_t) (void* handle, int x, int y, int a4, int a5, void* font, char* text);
typedef void* (*drawSprite_t)(void* handle, int x, int y, int a4, int a5, void* hMenu, int spriteNum);
typedef char* (*convertPathString_t)(char* input);
typedef int (*Net_ShowMessage_t)(int a1, int a2, char* text);
typedef void (*noarg_t)();

/*drawBitmap_t drawBitmap_orig = (drawBitmap_t)0x485230;
drawText_t drawText_orig = (drawText_t)0x4855A0;
drawSprite_t drawSprite_orig = (drawSprite_t)0x485130;
setTooltip_t setTooltip_orig = (setTooltip_t)0x4863A0;*/
convertPathString_t convertPathString_orig = (convertPathString_t)0x48A010;
Net_ShowMessage_t Net_ShowMessage_orig = (Net_ShowMessage_t)0x423020;

char* convertPathString(char* input) {
	char* result = convertPathString_orig(input);
	OutputDebugString(result);
	return result;
}

void applyHooks()
{
	DWORD oldProt;
	VirtualProtect((void*)0x00401000, 0x000BC000, PAGE_EXECUTE_READWRITE, &oldProt);

	//darkomen::ctl::applyHooksCTL();
	darkomen::detour::init();
	darkomen::modmenu::applyHooks();

	dgvoodoo::Load();
	armytmp::Load();
	camera_elevation::Load();
	heap_fix::Load();
	mixed_magic::Load();
	no_cd::Load();
	//	portrait_bk::Load();
	mapboard::Load();
	//xslots::Load(); Loaded in mod menu
	//	string_table::Load();
	display::Load();
	ctl::Load();
	multiplayer_scene::Load();
	// Replay first: its runtimeLoop wrapper must see state 0x11 before the skirmish wrapper replaces it
	replay::Load();
	skirmish::Load();
	mp_sync::Load(); // after replay::Load, it chains to the replay hooks
	list_scroll::Load();
	bmp_padding::Load();
	spell_draw::Load();
	sprite_frames::Load();
	config::applyPatches(); // optional patches from darkpatch.ini

	//VirtualProtect((void*)0x00401000, 0x000BC000, oldProt, &oldProt);
}
#include <fstream>
BOOL APIENTRY DllMain( HMODULE,
                       DWORD  ul_reason_for_call,
                       LPVOID
					 )
{
    //patchItemcosts();
	if (ul_reason_for_call == DLL_PROCESS_ATTACH)
	{
		SetProcessDPIAware();
		applyHooks();

		// Load dofix by ourselfs (for support of Mod Pack exe files)
		if (!GetModuleHandleA("dofix.dll") && LoadLibraryA("dofix.dll"))
			darkomen::detour::trace("dofix.dll loaded by darkpatch");
	}

    return TRUE;
}

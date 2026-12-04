// Skips the intro movies at startup and goes straight to the title menu.
// The hook is in DO_initialize, so changing the setting only matters at the next start.

#include "header.h"
#include "detour.h"

namespace skip_intro
{
	// DO_initialize stores the first runtimeLoop state here (1 = play eng.tgq)
	const DWORD site = 0x00428A2F;
	const BYTE originalCode[5] = { 0xA3, 0xD0, 0x69, 0x4D, 0x00 };

	void SetInitialState()
	{
		*(DWORD*)0x004D69D0 = 6; // g_RuntimeLoopState = title menu
	}

	void Load()
	{
		if (memcmp((void*)site, originalCode, sizeof(originalCode)) == 0)
			darkomen::detour::hookMid(site, 5, SetInitialState);
		else
			darkomen::detour::trace("Skip intro: unexpected code at 0x428A2F, not hooked");
	}

	void Unload()
	{
		// put the original instruction back, the stub is simply left unused
		if (*(BYTE*)site == 0xE9)
		{
			DWORD oldProt;
			VirtualProtect((void*)site, sizeof(originalCode), PAGE_EXECUTE_READWRITE, &oldProt);
			memcpy((void*)site, originalCode, sizeof(originalCode));
			VirtualProtect((void*)site, sizeof(originalCode), oldProt, &oldProt);
			FlushInstructionCache(GetCurrentProcess(), (void*)site, sizeof(originalCode));
		}
	}
}

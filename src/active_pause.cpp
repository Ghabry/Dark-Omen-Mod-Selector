// Active pause: P or Pause freezes the battle in single player while orders can still be given.
// The orders wait in the regiment queues and are carried out when the battle continues.
// Based on the ActivePause module of the "illidan" darkpatch fork.

#include "header.h"
#include "detour.h"
#include "functions.h"

namespace active_pause
{
	// Battle_ProcessCommands calls Battle_Tick from three places. The game's own pause (Esc) also skips
	// Battle_Tick, but it opens the menu and refuses orders, so these calls are redirected instead.
	const DWORD battleTick = 0x455A50;
	const DWORD tickCalls[] = { 0x455959, 0x45597C, 0x4559B3 };
	const int tickCallCount = sizeof(tickCalls) / sizeof(tickCalls[0]);

	// Render_Frame continues here after drawing the HUD and the chat, the text is drawn on top of both
	const DWORD drawSite = 0x40254E;
	const BYTE drawSiteCode[8] = { 0x33, 0xC0, 0x8B, 0x0D, 0x88, 0x6D, 0x52, 0x00 };

	const int statusCombat = 2;
	BYTE* const g_KeyState = (BYTE*)0x568BD0; // one byte per DirectInput scancode
	const int dikP = 0x19;
	const int dikPause = 0xC5;
	int* const g_NetOffline = (int*)0x4D5E50; // 1 = single player without network or replay log
	int* const g_ScreenBitmap = (int*)0x568AE8;
	int* const g_FontChat = (int*)0x526D9C;

	auto Font_DrawText = reinterpret_cast<void (*)(void* font, void* palette, int unk, void* bitmap, int x, int y, const char* text)>(0x481080);
	using BattleTick_t = int (*)(int status, int arg);

	const char pauseText[] = "PAUSE";

	bool loaded = false;
	bool paused = false;
	bool inCombat = false;
	bool keyWasDown = false;

	void writeCallTarget(DWORD call, DWORD target)
	{
		DWORD oldProt;
		VirtualProtect((void*)(call + 1), 4, PAGE_EXECUTE_READWRITE, &oldProt);
		*(DWORD*)(call + 1) = target - (call + 5);
		VirtualProtect((void*)(call + 1), 4, oldProt, &oldProt);
		FlushInstructionCache(GetCurrentProcess(), (void*)call, 5);
	}

	int battleTickHook(int status, int arg)
	{
		// the game passes the status as a 16-bit value, the upper half of the argument is garbage
		int status16 = (short)status;
		// Pausing a network or logged battle would desynchronise it, and outside combat a pause makes no sense
		inCombat = (status16 == statusCombat && *g_NetOffline == 1);
		if (!inCombat)
			paused = false;
		if (paused)
			return 0;
		return reinterpret_cast<BattleTick_t>(battleTick)(status, arg);
	}

	// Called every frame, so short key presses are not missed between battle ticks
	void drawPause()
	{
		bool keyDown = g_KeyState[dikP] != 0 || g_KeyState[dikPause] != 0;
		if (keyDown && !keyWasDown && inCombat)
		{
			paused = !paused;
			Sound_PlayBankSample(0, 7, 255);
			darkomen::detour::trace("Active pause: %s", paused ? "paused" : "resumed");
		}
		keyWasDown = keyDown;

		if (!paused || !*g_ScreenBitmap || !*g_FontChat)
			return;
		void* font = (void*)*g_FontChat;
		int w = getTextWidth_orig(font, pauseText);
		Font_DrawText(font, nullptr, 0, (void*)*g_ScreenBitmap, 320 - w / 2, 40, pauseText);
	}

	void Load()
	{
		if (loaded)
			return;
		for (DWORD call : tickCalls)
		{
			if (*(BYTE*)call != 0xE8 || call + 5 + *(DWORD*)(call + 1) != battleTick)
			{
				darkomen::detour::trace("Active pause: unexpected code at %08X, not loaded", call);
				return;
			}
		}
		if (memcmp((void*)drawSite, drawSiteCode, sizeof(drawSiteCode)) != 0)
		{
			darkomen::detour::trace("Active pause: unexpected code at %08X, not loaded", drawSite);
			return;
		}
		for (DWORD call : tickCalls)
			writeCallTarget(call, (DWORD)battleTickHook);
		darkomen::detour::hookMid(drawSite, sizeof(drawSiteCode), drawPause);
		paused = false;
		loaded = true;
	}

	void Unload()
	{
		if (!loaded)
			return;
		for (DWORD call : tickCalls)
			writeCallTarget(call, battleTick);
		// put the original instructions back, the stub is left unused
		DWORD oldProt;
		VirtualProtect((void*)drawSite, sizeof(drawSiteCode), PAGE_EXECUTE_READWRITE, &oldProt);
		memcpy((void*)drawSite, drawSiteCode, sizeof(drawSiteCode));
		VirtualProtect((void*)drawSite, sizeof(drawSiteCode), oldProt, &oldProt);
		FlushInstructionCache(GetCurrentProcess(), (void*)drawSite, sizeof(drawSiteCode));
		paused = false;
		loaded = false;
	}
}

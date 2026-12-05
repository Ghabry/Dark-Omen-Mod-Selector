// Active pause: P or Pause freezes the battle in single player while orders can still be given.
// The orders wait in the regiment queues and are carried out when the battle continues.
// Based on the ActivePause module of the "illidan" darkpatch fork.

#include "header.h"
#include "detour.h"
#include "functions.h"
#include "replay.h"
#include "battle_text.h"

namespace active_pause
{
	// Battle_ProcessCommands calls Battle_Tick from three places. The game's own pause (Esc) also skips
	// Battle_Tick, but it opens the menu and refuses orders, so these calls are redirected instead.
	const DWORD battleTick = 0x455A50;
	const DWORD tickCalls[] = { 0x455959, 0x45597C, 0x4559B3 };
	const int tickCallCount = sizeof(tickCalls) / sizeof(tickCalls[0]);

	const int statusCombat = 2;
	BYTE* const g_KeyState = (BYTE*)0x568BD0; // one byte per DirectInput scancode
	const int dikP = 0x19;
	const int dikPause = 0xC5;
	int* const g_NetOffline = (int*)0x4D5E50; // 1 = single player without network or replay log
	int* const g_IsSinglePlayer = (int*)0x526DF0; // also 1 in the local session of a recorded battle
	using BattleTick_t = int (*)(int status, int arg);

	const char pauseText[] = "PAUSE";

	bool loaded = false;
	bool drawerAdded = false;
	bool paused = false;
	bool inCombat = false;
	bool keyWasDown = false;
	bool recorded = false; // the battle is recorded, the pause freezes it the way the overhead map does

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
		// Pausing a network battle or a replay would desynchronise it, and outside combat a pause makes no sense
		recorded = *g_NetOffline != 1 && *g_IsSinglePlayer == 1 && replay::isRecording();
		inCombat = status16 == statusCombat && (*g_NetOffline == 1 || recorded);
		if (!inCombat)
			paused = false;
		if (paused && !recorded)
			return 0;
		return reinterpret_cast<BattleTick_t>(battleTick)(status, arg);
	}

	// Called every frame, so short key presses are not missed between battle ticks
	void drawPause()
	{
		if (!loaded)
			return;
		bool keyDown = g_KeyState[dikP] != 0 || g_KeyState[dikPause] != 0;
		if (keyDown && !keyWasDown && inCombat)
		{
			paused = !paused;
			Sound_PlayBankSample(0, 7, 255);
			darkomen::detour::trace("Active pause: %s", paused ? "paused" : "resumed");
		}
		keyWasDown = keyDown;

		if (paused)
			battle_text::drawCentered(pauseText, battle_text::pauseY);
	}

	bool isRecordedPause()
	{
		return loaded && paused && recorded && inCombat;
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
		if (!drawerAdded)
			drawerAdded = battle_text::addDrawer(drawPause);
		if (!drawerAdded)
		{
			darkomen::detour::trace("Active pause: no key polling without the battle text hook, not loaded");
			return;
		}
		for (DWORD call : tickCalls)
			writeCallTarget(call, (DWORD)battleTickHook);
		paused = false;
		loaded = true;
	}

	void Unload()
	{
		if (!loaded)
			return;
		for (DWORD call : tickCalls)
			writeCallTarget(call, battleTick);
		paused = false;
		loaded = false;
	}
}

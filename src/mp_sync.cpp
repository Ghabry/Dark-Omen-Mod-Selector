// Multiplayer sync fix: removes the two known camera inputs of the battle simulation in multiplayer battles.
//
// Both players run the same lock-step simulation and only exchange orders, so every value the simulation reads
// must be the same on both machines. Two values come from the local camera instead:
//
// 1. Undead Chariot layout. Battle_ProcessCommands stores the camera yaw (Camera_GetYaw512) once per call.
//    Formation_LayoutChariot snaps the slot facing of a chariot to the 8 directions around that yaw, and
//    Unit_FormationTick lays a chariot out again whenever the yaw has changed. Each player turns his own camera,
//    so the chariot models stand at different places and the battles drift apart. In multiplayer the yaw the
//    simulation sees is always 0, so the layout follows the world axes on both machines.
//
// 2. Landed map items. A thrown item (dropped by a regiment) gets flag 2 when it lands. While the flag is set,
//    every regiment walking to the item turns towards it again each tick (Unit_MoveToItemTick). Only the draw
//    callback MapItem_OnSpriteRect clears the flag, so it stays set until the item has been on screen of that
//    player. The flag is set in Projectiles_Tick, before the regiments move, so with the item on screen every
//    regiment sees it for exactly the landing tick. In multiplayer that is now the rule on both machines: the
//    flag is cleared before each tick, and drawing no longer clears it.
//
// Always on in multiplayer battles (g_IsSinglePlayer = 0), with no setting, so both players must use the same
// darkpatch.dll. Single-player battles, skirmishes and recordings are not changed.
//
// The replay module hooks the same two places. Both hooks here chain to whatever was installed before, so this
// module must be loaded after replay::Load.

#include "header.h"
#include "detour.h"
#include <cstring>

namespace mp_sync
{
	using darkomen::detour::trace;

	DATA(g_IsSinglePlayer, int, 0x526DF0);
	DATA(g_CameraYaw512Prev, short, 0x567EA8);
	DATA(g_MapItems, BYTE*, 0x567E2C);
	const int mapItemCount = 30;
	const int mapItemSize = 0x24;
	const WORD mapItemLanded = 2;

	// Battle_ProcessCommands: CALL Camera_GetYaw512, the only camera input of the simulation
	const DWORD yawCall = 0x4556D8;

	// WorldSprites_Tick: MOV [ESP+0x34], MapItem_OnSpriteRect, the rect callback of a map item sprite record
	const DWORD rectCallbackStore = 0x46C167;
	const BYTE rectCallbackStoreCode[4] = { 0xC7, 0x44, 0x24, 0x34 };

	typedef int(__cdecl* Yaw_t)();
	typedef int(__cdecl* RectCallback_t)(int slot, int* rect);
	Yaw_t yawPrev = nullptr;
	RectCallback_t rectPrev = nullptr;

	bool isMultiplayerBattle()
	{
		return g_IsSinglePlayer == 0;
	}

	WORD* mapItemFlags(int slot)
	{
		if (!g_MapItems || slot < 0 || slot >= mapItemCount)
			return nullptr;
		return (WORD*)(g_MapItems + slot * mapItemSize);
	}

	// Called at the start of every Battle_ProcessCommands call, i.e. before each battle tick. Battle_Tick is only
	// called from there, so a landed flag set in one tick is gone before the next one.
	int __cdecl yawHook()
	{
		int yaw = yawPrev();
		if (!isMultiplayerBattle())
			return yaw;
		// The caller has already copied the previous yaw. It may still hold the yaw of an earlier battle on this
		// machine, which would lay out the chariots once more on the first tick on one machine only.
		g_CameraYaw512Prev = 0;
		for (int i = 0; i < mapItemCount; i++)
		{
			WORD* flags = mapItemFlags(i);
			if (flags)
				*flags &= ~mapItemLanded;
		}
		return 0;
	}

	// The callback still copies the screen rect (mouse hover and pick-up use it). In multiplayer the landed flag
	// is put back, so it only depends on the tick.
	int __cdecl rectHook(int slot, int* rect)
	{
		WORD* flags = mapItemFlags(slot);
		WORD landed = flags ? (*flags & mapItemLanded) : 0;
		rectPrev(slot, rect);
		if (flags && isMultiplayerBattle())
			*flags |= landed;
		// MapItem_OnSpriteRect always returns 1, and the replay hook in the chain returns nothing
		return 1;
	}

	void Load()
	{
		BYTE* call = (BYTE*)yawCall;
		BYTE* store = (BYTE*)rectCallbackStore;
		if (call[0] != 0xE8 || memcmp(store, rectCallbackStoreCode, sizeof(rectCallbackStoreCode)) != 0)
		{
			trace("MP sync: unexpected code at %08X or %08X, not loaded", yawCall, rectCallbackStore);
			return;
		}
		DWORD oldProt;
		VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &oldProt);
		yawPrev = (Yaw_t)(yawCall + 5 + *(DWORD*)(call + 1));
		HOOK_CALL(yawHook, yawCall);
		VirtualProtect(call, 5, oldProt, &oldProt);

		DWORD* imm = (DWORD*)(store + 4);
		VirtualProtect(imm, 4, PAGE_EXECUTE_READWRITE, &oldProt);
		rectPrev = (RectCallback_t)*imm;
		*imm = (DWORD)rectHook;
		VirtualProtect(imm, 4, oldProt, &oldProt);

		FlushInstructionCache(GetCurrentProcess(), call, 5);
		FlushInstructionCache(GetCurrentProcess(), imm, 4);
		trace("MP sync: loaded (yaw %08X, item rect %08X)", (DWORD)yawPrev, (DWORD)rectPrev);
	}
}

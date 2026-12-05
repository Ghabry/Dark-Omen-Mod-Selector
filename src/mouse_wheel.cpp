// Always on: the mouse wheel zooms the battle camera like the Up and Down arrow keys, as in the 2026 dofix.
// Camera_Update tests the two arrow keys once per frame. Both tests are extended to "key held or wheel turned".
// When dofix has already replaced these tests with its own wheel zoom, dofix's zoom stays.

#include "header.h"
#include "detour.h"

namespace mouse_wheel
{
	// Camera_Update: MOV AL,[DIK Down state] and MOV AL,[DIK Up state], each followed by CMP AL,1
	const DWORD downKeyTest = 0x430E80;
	const DWORD upKeyTest = 0x430ED4;
	const BYTE downKeyTestCode[5] = { 0xA0, 0xA0, 0x8C, 0x56, 0x00 };
	const BYTE upKeyTestCode[5] = { 0xA0, 0x98, 0x8C, 0x56, 0x00 };

	// A turn that the camera did not use soon after, e.g. while a menu is open, is dropped
	const DWORD maxAgeMs = 200;

	volatile LONG wheelDelta = 0;
	DWORD wheelMs = 0;
	bool checked = false;
	bool active = false;

	void onWheel(int delta)
	{
		if (!active)
			return;
		InterlockedExchangeAdd(&wheelDelta, delta / WHEEL_DELTA != 0 ? delta / WHEEL_DELTA : (delta > 0 ? 1 : -1));
		wheelMs = GetTickCount();
	}

	// Takes one step in the given direction, if the wheel was turned that way
	bool takeStep(int direction)
	{
		LONG delta = wheelDelta;
		if (delta == 0)
			return false;
		if (GetTickCount() - wheelMs > maxAgeMs)
		{
			InterlockedExchange(&wheelDelta, 0);
			return false;
		}
		if ((delta > 0) != (direction > 0))
			return false;
		InterlockedExchangeAdd(&wheelDelta, -direction);
		return true;
	}

	// dofix runs the Down branch for a wheel turned towards the player and the Up branch for one turned away
	void __cdecl downKeyTestHook(darkomen::detour::HookRegs* regs)
	{
		if (takeStep(-1))
			regs->eax = (regs->eax & ~0xFF) | 1;
	}

	void __cdecl upKeyTestHook(darkomen::detour::HookRegs* regs)
	{
		if (takeStep(1))
			regs->eax = (regs->eax & ~0xFF) | 1;
	}

	// Called from the main menu, after dofix has patched the exe
	void Load()
	{
		if (checked)
			return;
		checked = true;
		if (memcmp((void*)downKeyTest, downKeyTestCode, sizeof(downKeyTestCode)) != 0
			|| memcmp((void*)upKeyTest, upKeyTestCode, sizeof(upKeyTestCode)) != 0)
		{
			darkomen::detour::trace("Mouse wheel: camera zoom already patched (dofix), not loaded");
			return;
		}
		darkomen::detour::hookMid(downKeyTest, sizeof(downKeyTestCode), downKeyTestHook);
		darkomen::detour::hookMid(upKeyTest, sizeof(upKeyTestCode), upKeyTestHook);
		darkomen::detour::trace("Mouse wheel: camera zoom loaded");
		active = true;
	}
}

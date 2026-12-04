// WASD camera controls in battle: W/A/S/D pan the camera, Q/E rotate it like the Left/Right arrow keys.
// Keys are DirectInput scancodes, so they go by key position: on an AZERTY keyboard Z/Q/S/D pan and A/E rotate.
// S was the hero strength key and A the auto-deploy key: hero strength moves to R, auto-deploy keeps only its button.
// Ported from the community mod "Dark Omen native WASD camera + tooltip fix".

#include "header.h"
#include "detour.h"

namespace camera_wasd
{
	BYTE* const g_KeyState = (BYTE*)0x568BD0; // one byte per DirectInput scancode
	const int dikQ = 0x10;
	const int dikW = 0x11;
	const int dikE = 0x12;
	const int dikA = 0x1E;
	const int dikS = 0x1F;
	const int dikD = 0x20;
	const int dikLeftCtrl = 0x1D;
	const int dikRightCtrl = 0x9D;
	const int dikLeftAlt = 0x38;
	const int dikRightAlt = 0xB8;

	int* const g_BattleInputActive = (int*)0x4E33EC;
	int* const g_IntroFlybyActive = (int*)0x52693C;
	int* const g_ChatInputActive = (int*)0x54E8CC;
	int* const g_CamRightDragActive = (int*)0x4E3700;
	float* const g_CameraDistance = (float*)0x4E3760;
	float* const g_CamTargetX = (float*)0x4E3720;
	float* const g_CamTargetZ = (float*)0x4E3728;

	// Camera_Update, after the right-button drag pan and before the camera target is clamped to the map
	const DWORD panSite = 0x430AEF;
	const BYTE panSiteCode[5] = { 0xA1, 0xAC, 0x1A, 0x50, 0x00 };
	// Camera_Update reads the Left/Right arrow key states here
	const DWORD rotateLeftSite = 0x430DD9;
	const BYTE rotateLeftCode[5] = { 0xA0, 0x9B, 0x8C, 0x56, 0x00 };
	const DWORD rotateRightSite = 0x430E09;
	const BYTE rotateRightCode[5] = { 0xA0, 0x9D, 0x8C, 0x56, 0x00 };

	// Battle key table: one action index per scancode starting at 0x0C, 0x15 means no action
	BYTE* const keyTable = (BYTE*)0x429FF0;
	const BYTE keyNoAction = 0x15;
	const BYTE keyHeroStrength = 0x05;
	const BYTE keyAutoDeploy = 0x04;
	const int dikR = 0x13;

	const float speed = 1.5f;

	bool hooked = false;
	bool enabled = false;

	bool keyDown(int dik)
	{
		return g_KeyState[dik] != 0;
	}

	void pan(darkomen::detour::HookRegs* regs)
	{
		if (!enabled || !*g_BattleInputActive || *g_IntroFlybyActive || *g_ChatInputActive || *g_CamRightDragActive)
			return;
		// Ctrl and Alt combinations with these keys stay free
		if (keyDown(dikLeftCtrl) || keyDown(dikRightCtrl) || keyDown(dikLeftAlt) || keyDown(dikRightAlt))
			return;

		int forward = (keyDown(dikW) ? 1 : 0) - (keyDown(dikS) ? 1 : 0);
		int right = (keyDown(dikD) ? 1 : 0) - (keyDown(dikA) ? 1 : 0);
		if (forward == 0 && right == 0)
			return;

		// Camera_Update keeps the frame time factor and the sine and cosine of the camera yaw on its stack
		float frame = *(float*)(regs->esp + 0x10);
		float sinYaw = *(float*)(regs->esp + 0x18);
		float cosYaw = *(float*)(regs->esp + 0x1C);
		float distance = *g_CameraDistance;
		if (!(frame > 0.0f) || !(distance > 0.0f) || !(sinYaw >= -1.01f && sinYaw <= 1.01f) || !(cosYaw >= -1.01f && cosYaw <= 1.01f))
			return;
		if (frame > 5.0f)
			frame = 5.0f;
		if (distance > 220.0f)
			distance = 220.0f;

		// The pan speed grows with the zoom distance, like the right-button drag
		float step = speed * 0.03f * frame * distance;
		if (forward != 0 && right != 0)
			step *= 0.70710678f;
		*g_CamTargetX += (forward * sinYaw + right * cosYaw) * step;
		*g_CamTargetZ += (forward * cosYaw - right * sinYaw) * step;
	}

	// The game rotates while the low byte of eax is 1
	void rotateLeft(darkomen::detour::HookRegs* regs)
	{
		if (enabled && (BYTE)regs->eax != 1 && keyDown(dikQ))
			regs->eax = (regs->eax & ~0xFFu) | 1;
	}

	void rotateRight(darkomen::detour::HookRegs* regs)
	{
		if (enabled && (BYTE)regs->eax != 1 && keyDown(dikE))
			regs->eax = (regs->eax & ~0xFFu) | 1;
	}

	void writeKey(int dik, BYTE action)
	{
		BYTE* entry = keyTable + (dik - 0x0C);
		DWORD oldProt;
		VirtualProtect(entry, 1, PAGE_EXECUTE_READWRITE, &oldProt);
		*entry = action;
		VirtualProtect(entry, 1, oldProt, &oldProt);
	}

	void Load()
	{
		if (!hooked)
		{
			if (memcmp((void*)panSite, panSiteCode, 5) != 0 || memcmp((void*)rotateLeftSite, rotateLeftCode, 5) != 0
				|| memcmp((void*)rotateRightSite, rotateRightCode, 5) != 0)
			{
				darkomen::detour::trace("WASD camera: unexpected code in Camera_Update, not loaded");
				return;
			}
			if (keyTable[dikA - 0x0C] != keyAutoDeploy || keyTable[dikS - 0x0C] != keyHeroStrength || keyTable[dikR - 0x0C] != keyNoAction)
			{
				darkomen::detour::trace("WASD camera: unexpected battle key table, not loaded");
				return;
			}
			// the mid hooks cannot be removed again, Unload only clears the enabled flag
			darkomen::detour::hookMid(panSite, 5, pan);
			darkomen::detour::hookMid(rotateLeftSite, 5, rotateLeft);
			darkomen::detour::hookMid(rotateRightSite, 5, rotateRight);
			hooked = true;
		}
		writeKey(dikA, keyNoAction);
		writeKey(dikS, keyNoAction);
		writeKey(dikR, keyHeroStrength);
		enabled = true;
	}

	void Unload()
	{
		if (!enabled)
			return;
		writeKey(dikA, keyAutoDeploy);
		writeKey(dikS, keyHeroStrength);
		writeKey(dikR, keyNoAction);
		enabled = false;
	}
}

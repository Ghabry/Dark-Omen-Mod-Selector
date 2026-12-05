// Holding the left button on the up or down arrow of a list keeps scrolling it, e.g. the long
// army and map lists of the skirmish and multiplayer screens. The game scrolls one row per click only.
// After a short delay the arrow repeats as long as the button is held and the mouse stays on it.

#include "header.h"
#include "detour.h"

namespace list_scroll
{
	typedef int(__cdecl* ScrollArrow_t)(int id, int state, void* list, int down);
	typedef int(__cdecl* ProcessInput_t)(void* scene);
	typedef void*(__cdecl* FindElement_t)(void* scene, int id);

	ScrollArrow_t ListCtrl_OnScrollArrow_orig = (ScrollArrow_t)0x4873C0;
	ProcessInput_t Scene_ProcessInput_orig = (ProcessInput_t)0x483FF0;
	FindElement_t Scene_FindElement = (FindElement_t)0x487610;

	int* const g_MouseX = (int*)0x568A6C;
	int* const g_MouseY = (int*)0x568A70;
	BYTE* const g_MouseButtonsDown = (BYTE*)0x568A76; // bit 1 = left button

	// Scene element fields
	const int offHitLeft = 0x18;    // hit rect left, top, right, bottom, exclusive
	const int offButtonUser1 = 0x48; // the arrow's list

	const DWORD firstRepeatMs = 400;
	const DWORD repeatMs = 50;

	struct Hold
	{
		bool active = false;
		int arrowId = 0;
		void* list = nullptr;
		int down = 0;
		DWORD nextMs = 0;
	};
	Hold hold;
	bool repeating = false;

	int __cdecl scrollArrowHook(int id, int state, void* list, int down)
	{
		if (!repeating)
		{
			hold.active = true;
			hold.arrowId = id;
			hold.list = list;
			hold.down = down;
			hold.nextMs = GetTickCount() + firstRepeatMs;
		}
		return ListCtrl_OnScrollArrow_orig(id, state, list, down);
	}

	bool mouseOn(BYTE* element)
	{
		int* rect = (int*)(element + offHitLeft);
		return *g_MouseX > rect[0] && *g_MouseX < rect[2] && *g_MouseY > rect[1] && *g_MouseY < rect[3];
	}

	void repeatHeldArrow(void* scene)
	{
		if (!hold.active)
			return;
		if (!(*g_MouseButtonsDown & 1))
		{
			hold.active = false;
			return;
		}
		if ((int)(GetTickCount() - hold.nextMs) < 0)
			return;

		// The arrow must still be in this scene and belong to the same list, so a list that was freed
		// in the meantime is never touched
		BYTE* arrow = scene ? (BYTE*)Scene_FindElement(scene, hold.arrowId) : nullptr;
		if (!arrow || *(void**)(arrow + offButtonUser1) != hold.list || !mouseOn(arrow))
			return;

		repeating = true;
		ListCtrl_OnScrollArrow_orig(hold.arrowId, 1, hold.list, hold.down);
		repeating = false;
		hold.nextMs = GetTickCount() + repeatMs;
	}

	int __cdecl processInputHook(void* scene)
	{
		int result = Scene_ProcessInput_orig(scene);
		repeatHeldArrow(scene);
		return result;
	}

	void Load()
	{
		darkomen::detour::hook(ListCtrl_OnScrollArrow_orig, scrollArrowHook, "ListCtrl_OnScrollArrow");
		darkomen::detour::hook(Scene_ProcessInput_orig, processInputHook, "Scene_ProcessInput");
	}
}

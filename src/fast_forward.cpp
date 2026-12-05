// Fast forward in single-player battles: F8 doubles the battle speed up to x16, F7 halves it again.
// Battle_SimStep runs (GetTickCount - g_MindClientLastTickMs) / 66 ticks per frame, offline in Timer_RunTicks
// and in a recorded battle in MindNet_Client_RunTicks. Moving that time back by (speed - 1) times the frame time
// runs about speed times as many ticks per frame. A recorded battle also runs its local Mind server faster,
// so the frames arrive in time. Every tick still runs once and in order, so recordings stay valid.
// Replays have their own speed keys (replay.cpp), multiplayer battles are never changed.

#include "header.h"
#include "detour.h"
#include "replay.h"
#include "runtime_loop.h"
#include "battle_text.h"
#include <cstdio>

namespace fast_forward
{
	DATA(g_RuntimeLoopState, int, 0x4D69D0);
	DATA(g_StartBattleRequest, int, 0x4D69D8);
	DATA(g_IsSinglePlayer, int, 0x526DF0);
	DATA(g_MindServerSpeed, int, 0x4F7598);       // server ticks per elapsed tick, 1 normally
	DATA(g_MindClientLastTickMs, DWORD, 0x4F755C); // GetTickCount of the last tick step, offline and online

	BYTE* const g_KeyState = (BYTE*)0x568BD0; // one byte per DirectInput scancode
	const int dikSlower = 0x41;               // F7
	const int dikFaster = 0x42;               // F8
	const int stateBattle = 0xF;
	const int maxSpeed = 16;

	bool enabled = false;
	bool hooked = false;
	int speed = 1;
	DWORD prevMs = 0;
	bool slowerWasDown = true;
	bool fasterWasDown = true;

	void resetSpeed()
	{
		if (speed != 1)
			g_MindServerSpeed = 1;
		speed = 1;
		prevMs = 0;
		slowerWasDown = true; // a key still held when the next battle starts does not count
		fasterWasDown = true;
	}

	void step()
	{
		bool slower = g_KeyState[dikSlower] != 0;
		bool faster = g_KeyState[dikFaster] != 0;
		int newSpeed = speed;
		if (faster && !fasterWasDown && speed < maxSpeed)
			newSpeed = speed * 2;
		if (slower && !slowerWasDown && speed > 1)
			newSpeed = speed / 2;
		slowerWasDown = slower;
		fasterWasDown = faster;
		if (newSpeed != speed)
		{
			speed = newSpeed;
			char text[48];
			snprintf(text, sizeof(text), "BATTLE SPEED X%d (F7/F8)", speed);
			darkomen::detour::trace("Fast forward: %s", text);
			battle_text::flash(text);
		}
		g_MindServerSpeed = speed;

		DWORD now = GetTickCount();
		if (speed > 1 && prevMs != 0 && g_MindClientLastTickMs != 0)
			g_MindClientLastTickMs -= (DWORD)(speed - 1) * (now - prevMs);
		prevMs = now;
	}

	int runtimeLoopWrapper(runtime_loop::Next next)
	{
		bool inBattle = enabled && g_RuntimeLoopState == stateBattle && g_StartBattleRequest != 0
			&& g_IsSinglePlayer == 1 && !replay::isReplayActive();
		if (inBattle)
			step();
		else if (speed != 1 || prevMs != 0)
			resetSpeed();
		return next();
	}

	void Load()
	{
		if (!hooked)
			hooked = runtime_loop::add(runtimeLoopWrapper);
		resetSpeed();
		enabled = true;
	}

	void Unload()
	{
		enabled = false;
		resetSpeed();
	}
}

// Skips the intro movies at startup and goes straight to the title menu.

#include "header.h"
#include "detour.h"

namespace skip_intro
{
	bool enabled = true;

	void SetInitialState()
	{
		if( enabled )
			*(DWORD*)0x004D69D0 = 6; // g_RuntimeLoopState = title menu
	}

	void Load()
	{
		if( *(BYTE*)0x00428A2F == 0xA3 && *(DWORD*)0x00428A30 == 0x004D69D0 )
			darkomen::detour::hookMid( 0x00428A2F, 5, SetInitialState ); // MOV [g_RuntimeLoopState], EAX
		else
			darkomen::detour::trace( "Skip intro: unexpected code at 0x428A2F, not hooked" );
	}

	void Unload() { enabled = false; }
}

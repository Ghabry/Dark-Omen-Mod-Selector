#pragma once

// runtimeLoop 0x428D30 runs once per frame and switches on g_RuntimeLoopState. Several features need to
// act before or after it, so it is hooked once and the features are chained as wrappers.
namespace runtime_loop
{
	typedef int (__cdecl *Next)();

	// A wrapper calls next() to run the rest of the chain and the game's runtimeLoop, or returns 1
	// without calling it when it handled the frame itself.
	typedef int (*Wrapper)(Next next);

	// Adds a wrapper (at most 4). The first call installs the hook.
	bool add(Wrapper wrapper);
}

#include "runtime_loop.h"
#include "detour.h"

namespace runtime_loop
{
	const int maxWrappers = 4;
	Wrapper wrappers[maxWrappers];
	int count = 0;
	bool hooked = false;
	Next runtimeLoop_orig = (Next)0x428D30;

	// step<I> runs wrapper I with step<I + 1> as its next function, the last step runs the game's loop
	template <int I>
	int __cdecl step()
	{
		if (I < count)
			return wrappers[I](step<I + 1>);
		return runtimeLoop_orig();
	}

	template <>
	int __cdecl step<maxWrappers>()
	{
		return runtimeLoop_orig();
	}

	bool add(Wrapper wrapper)
	{
		if (count >= maxWrappers)
		{
			darkomen::detour::trace("runtimeLoop: too many wrappers");
			return false;
		}
		if (!hooked)
		{
			hooked = darkomen::detour::hook(runtimeLoop_orig, step<0>, "runtimeLoop");
			if (!hooked)
				return false;
		}
		wrappers[count++] = wrapper;
		return true;
	}
}

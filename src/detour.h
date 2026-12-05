#pragma once

#include <windows.h>
#include <cstdio>

namespace darkomen {
namespace detour {
	void hookFunc(void* hookFunc, int addr);

	bool hookFunction(void** orig, void* detour, const char* name);

	template <typename T> struct type_identity { using type = T; };

	template <typename T>
	bool hook(T& orig, typename type_identity<T>::type detour, const char* name)
	{
		return hookFunction(reinterpret_cast<void**>(&orig), reinterpret_cast<void*>(detour), name);
	}

	/** Registers saved by the hookMid stub. Changes are written back to the CPU, except esp. */
	struct HookRegs {
		DWORD eflags;
		DWORD edi, esi, ebp, esp, ebx, edx, ecx, eax;
	};

	typedef void (__cdecl *MidHookFn)();
	typedef void (__cdecl *MidHookRegsFn)(HookRegs* regs);

	/**
	 * Calls `fn` in the middle of a function. The `len` (at least 5) bytes at `addr` are replaced by a jump to a
	 * stub that runs the overwritten instructions, saves all registers, calls `fn` and jumps back.
	 * The overwritten bytes must be complete instructions. A relative call or jump is only supported as the
	 * first instruction.
	 */
	bool hookMid(int addr, int len, MidHookRegsFn fn);
	bool hookMid(int addr, int len, MidHookFn fn);

	void init();
	void trace(const char* fmt, ...);

	// Writes a finished line to trace.txt and flushes it. Uses no heap memory, so it is safe in a crash handler.
	void traceRaw(const char* line);

	/**
	 * Hooks a Win32 API. `orig` is first set to the export from GetProcAddress: &CreateFileA in this DLL is the
	 * address of its own import stub (jmp [__imp_CreateFileA]), and a hook there only catches this DLL's calls.
	 */
	template <typename T>
	bool hookApi(T& orig, typename type_identity<T>::type detour, const char* module, const char* name)
	{
		FARPROC p = GetProcAddress(GetModuleHandleA(module), name);
		if (!p)
		{
			trace("Hooking %s failed: not exported by %s", name, module);
			return false;
		}
		orig = reinterpret_cast<T>(reinterpret_cast<void*>(p));
		return hook(orig, detour, name);
	}

	extern bool traceEnabled;
	extern FILE* traceFile;
	extern char darkomenExePath[MAX_PATH + 1];
}
}

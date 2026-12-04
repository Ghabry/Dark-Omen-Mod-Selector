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

	/** Registers as saved by a hookMid stub (pushfd after pushad). Writes are restored into the CPU, except esp (popad skips it). */
	struct HookRegs {
		DWORD eflags;
		DWORD edi, esi, ebp, esp, ebx, edx, ecx, eax;
	};

	typedef void (__cdecl *MidHookFn)();
	typedef void (__cdecl *MidHookRegsFn)(HookRegs* regs);

	/**
	 * Mid-function hook without inline asm. Overwrites `len` (>= 5) bytes at `addr` with a JMP to a
	 * generated stub:
	 *   <stolen bytes> ; pushad ; pushfd ; push esp ; call fn ; add esp,4 ; popfd ; popad ; jmp addr+len
	 * The stolen bytes must be whole instructions and position-independent, except a leading
	 * CALL/JMP rel32 (E8/E9), which is relocated. Returns false if the stub cannot be allocated.
	 */
	bool hookMid(int addr, int len, MidHookRegsFn fn);
	bool hookMid(int addr, int len, MidHookFn fn);

	void init();
	void trace(const char* fmt, ...);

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

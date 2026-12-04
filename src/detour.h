#pragma once

#include <windows.h>
#include <cstdio>

namespace darkomen {
namespace detour {
	void hookFunc(void* hookFunc, int addr);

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
	void trace(char* fmt, ...);

	extern bool traceEnabled;
	extern FILE* traceFile;
	extern char darkomenExePath[MAX_PATH + 1];
}
}

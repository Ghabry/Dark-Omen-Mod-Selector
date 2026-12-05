#include <cstdarg>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include "detour.h"
#include <MinHook.h>
#include <windows.h>

namespace darkomen {
namespace detour {
	bool traceEnabled = false;
	FILE* traceFile = NULL;
	char darkomenExePath[MAX_PATH + 1] = {0};

	void hookFunc(void* hookFunc, int addr)
	{
		unsigned char cal = 0xE9;
		int hookAddr = (int)hookFunc - addr - 5;
		memcpy((void*)addr, (void*)&cal, 1);
		memcpy((void*)(addr+1), (void*)&hookAddr, 4);
	}

	namespace {
		unsigned char* stubPool = NULL;
		size_t stubPoolUsed = 0;
		const size_t stubPoolSize = 4096;

		unsigned char* allocStub(size_t size)
		{
			if (!stubPool)
			{
				stubPool = (unsigned char*)VirtualAlloc(NULL, stubPoolSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
				if (!stubPool)
					return NULL;
			}
			size = (size + 15) & ~(size_t)15;
			if (stubPoolUsed + size > stubPoolSize)
				return NULL;
			unsigned char* p = stubPool + stubPoolUsed;
			stubPoolUsed += size;
			return p;
		}

		void putRel32(unsigned char*& p, unsigned char opcode, DWORD target)
		{
			*p++ = opcode;
			DWORD rel = target - (DWORD)(p + 4);
			memcpy(p, &rel, 4);
			p += 4;
		}
	}

	bool hookMid(int addr, int len, MidHookRegsFn fn)
	{
		if (len < 5)
			return false;
		unsigned char* stub = allocStub(len + 18);
		if (!stub)
			return false;

		const unsigned char* src = (const unsigned char*)addr;
		unsigned char* p = stub;

		// overwritten instructions; a leading relative call/jmp is adjusted to the new location
		if (src[0] == 0xE8 || src[0] == 0xE9)
		{
			DWORD target;
			memcpy(&target, src + 1, 4);
			target += (DWORD)addr + 5;
			putRel32(p, src[0], target);
			memcpy(p, src + 5, len - 5);
			p += len - 5;
		}
		else
		{
			memcpy(p, src, len);
			p += len;
		}

		*p++ = 0x60;                         // pushad
		*p++ = 0x9C;                         // pushfd
		*p++ = 0x54;                         // push esp  (-> HookRegs*)
		putRel32(p, 0xE8, (DWORD)fn);        // call fn
		*p++ = 0x83; *p++ = 0xC4; *p++ = 0x04; // add esp, 4
		*p++ = 0x9D;                         // popfd
		*p++ = 0x61;                         // popad
		putRel32(p, 0xE9, (DWORD)addr + len); // jmp back
		FlushInstructionCache(GetCurrentProcess(), stub, p - stub);

		// jump from the hooked address to the stub
		DWORD oldProt;
		VirtualProtect((void*)addr, len, PAGE_EXECUTE_READWRITE, &oldProt);
		unsigned char* site = (unsigned char*)addr;
		putRel32(site, 0xE9, (DWORD)stub);
		memset(site, 0x90, len - 5);
		VirtualProtect((void*)addr, len, oldProt, &oldProt);
		FlushInstructionCache(GetCurrentProcess(), (void*)addr, len);
		return true;
	}

	bool hookFunction(void** orig, void* detour, const char* name)
	{
		static bool initialized = false;
		if (!initialized)
		{
			MH_STATUS s = MH_Initialize();
			if (s != MH_OK && s != MH_ERROR_ALREADY_INITIALIZED)
			{
				trace("MinHook init failed: %s", MH_StatusToString(s));
				return false;
			}
			initialized = true;
		}

		void* target = *orig;
		void* trampoline = NULL;
		MH_STATUS s = MH_CreateHook(target, detour, &trampoline);
		if (s == MH_OK)
			s = MH_EnableHook(target);
		if (s != MH_OK)
		{
			trace("Hooking %s at %p failed: %s", name, target, MH_StatusToString(s));
			return false;
		}
		*orig = trampoline;
		return true;
	}

	bool hookMid(int addr, int len, MidHookFn fn)
	{
		// the stub passes HookRegs* and removes it again, a callback without parameters ignores it
		return hookMid(addr, len, (MidHookRegsFn)(void*)fn);
	}

	void init()
	{
		GetModuleFileNameA(NULL, darkomenExePath, MAX_PATH);
		if (strrchr(darkomenExePath, '\\') != NULL)
		{
			strrchr(darkomenExePath, '\\')[0] = '\0';
			std::string file(darkomenExePath);
			file += "\\trace.txt";

			traceFile = fopen(file.c_str(), "w");
			if (traceFile)
			{
				traceEnabled = true;
				trace("Dark Patch 2026-12-04");
			}
		}
	}

	void traceRaw(const char* line)
	{
		if (traceEnabled)
		{
			fputs(line, traceFile);
			fflush(traceFile);
		}
	}

	void trace(const char* fmt, ...)
	{
		if (traceEnabled)
		{
			va_list args;
			va_start(args, fmt);

			char str[512];
			// Get current time
			time_t t = time(NULL);
			struct tm * zeit = gmtime(&t);
			sprintf(str, "[%02d:%02d:%02d] ",
				zeit->tm_hour, zeit->tm_min, zeit->tm_sec);
			std::string out(str);

			// Arguments
			vsprintf(str, fmt, args);
			out += str;

			// Write to file
			out += "\n";
			fprintf(traceFile, "%s", out.c_str());

			if (IsDebuggerPresent()) {
				OutputDebugString(out.c_str());
			}

			va_end(args);
		}
	}
}
}

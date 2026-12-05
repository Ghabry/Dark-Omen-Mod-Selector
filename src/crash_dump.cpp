// Crash handler: writes a minidump into Crashdumps\ next to DarkOmen.exe and a crash line into trace.txt.
// Based on the minidump writer of EasyRPG Player (original author Oleg Starodumov).

#include "header.h"
#include "detour.h"
#include <dbghelp.h>

namespace crash_dump
{
	typedef BOOL(WINAPI* MiniDumpWriteDump_t)(HANDLE process, DWORD processId, HANDLE file, MINIDUMP_TYPE type,
		PMINIDUMP_EXCEPTION_INFORMATION exception, PMINIDUMP_USER_STREAM_INFORMATION userStreams,
		PMINIDUMP_CALLBACK_INFORMATION callback);

	MiniDumpWriteDump_t miniDumpWriteDump = nullptr;
	LPTOP_LEVEL_EXCEPTION_FILTER previousFilter = nullptr;
	char dumpFolder[MAX_PATH];
	bool prepared = false;
	bool underWine = false;
	volatile LONG crashing = 0;

	// The dump is written by a thread started in advance. The crashed thread may hold the heap lock,
	// and writing the dump on it could then deadlock.
	HANDLE requestEvent = NULL;
	HANDLE doneEvent = NULL;
	EXCEPTION_POINTERS* crashPointers = nullptr;
	DWORD crashThreadId = 0;

	// Names the module that contains an address and the offset into it.
	void describeAddress(void* address, char* out, int size)
	{
		HMODULE module = NULL;
		char path[MAX_PATH];
		if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			(LPCSTR)address, &module) && GetModuleFileNameA(module, path, MAX_PATH))
		{
			const char* name = strrchr(path, '\\');
			name = name ? name + 1 : path;
			wsprintfA(out, "%s+0x%X", name, (DWORD)address - (DWORD)module);
		}
		else
		{
			wsprintfA(out, "0x%08X", (DWORD)address);
		}
		out[size - 1] = '\0';
	}

	DWORD WINAPI writerThread(LPVOID)
	{
		while (WaitForSingleObject(requestEvent, INFINITE) == WAIT_OBJECT_0)
		{
			SYSTEMTIME time;
			GetLocalTime(&time);
			char path[MAX_PATH + 64];
			wsprintfA(path, "%s\\DarkOmen_%04d%02d%02d_%02d%02d%02d.dmp", dumpFolder,
				time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond);

			char line[MAX_PATH + 128];
			HANDLE file = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
			if (file != INVALID_HANDLE_VALUE)
			{
				MINIDUMP_EXCEPTION_INFORMATION info;
				info.ThreadId = crashThreadId;
				info.ExceptionPointers = crashPointers;
				info.ClientPointers = FALSE;

				// The heaps and the data sections of every module (xslots tables, dofix and dgVoodoo state), threads
				// and the memory map. Code images and file or GPU mappings are left out.
				DWORD flags = MiniDumpWithDataSegs | MiniDumpWithPrivateReadWriteMemory | MiniDumpWithHandleData |
					MiniDumpWithFullMemoryInfo | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules;

				// Wine ignores these finer flags and writes only the stacks. All memory is the only way to get the heaps there.
				if (underWine)
					flags |= MiniDumpWithFullMemory;

				// Without MiniDumpIgnoreInaccessibleMemory dbghelp aborts the whole dump at the first memory range it
				// cannot read
				DWORD flagsIgnore = flags | 0x02000000; // MiniDumpIgnoreInaccessibleMemory
				BOOL ok = miniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, (MINIDUMP_TYPE)flagsIgnore,
					crashPointers ? &info : NULL, NULL, NULL);
				DWORD error = ok ? 0 : GetLastError();

				// A failed dump falls back to stacks, threads, modules and data sections only, written over the broken file.
				if (!ok)
				{
					SetFilePointer(file, 0, NULL, FILE_BEGIN);
					SetEndOfFile(file);
					ok = miniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file,
						(MINIDUMP_TYPE)(MiniDumpWithDataSegs | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules),
						crashPointers ? &info : NULL, NULL, NULL);
				}
				CloseHandle(file);
				if (ok && error == 0)
					wsprintfA(line, "Crash dump written: %s\n", path);
				else if (ok)
					wsprintfA(line, "Crash dump written without heaps (full dump failed with error 0x%08X): %s\n", error, path);
				else
					wsprintfA(line, "Crash dump failed (error 0x%08X, then 0x%08X): %s\n", error, GetLastError(), path);
			}
			else
			{
				wsprintfA(line, "Crash dump could not be created (error %u): %s\n", GetLastError(), path);
			}
			darkomen::detour::traceRaw(line);
			SetEvent(doneEvent);
		}
		return 0;
	}

	LONG WINAPI crashHandler(EXCEPTION_POINTERS* pointers)
	{
		// A second crash while the first is handled goes straight to the next handler.
		if (InterlockedExchange(&crashing, 1) != 0)
			return previousFilter ? previousFilter(pointers) : EXCEPTION_CONTINUE_SEARCH;

		// The crash line comes first. It uses only stack memory, so it survives a corrupted heap.
		char where[MAX_PATH + 16];
		char line[512];
		EXCEPTION_RECORD* record = pointers ? pointers->ExceptionRecord : NULL;
		CONTEXT* context = pointers ? pointers->ContextRecord : NULL;
		if (record && context)
		{
			describeAddress(record->ExceptionAddress, where, sizeof(where));
			wsprintfA(line, "CRASH: exception 0x%08X at %s", record->ExceptionCode, where);
			darkomen::detour::traceRaw(line);
			if (record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record->NumberParameters >= 2)
			{
				const char* kind = record->ExceptionInformation[0] == 0 ? "read" : (record->ExceptionInformation[0] == 1 ? "write" : "execute");
				wsprintfA(line, ", %s of 0x%08X", kind, (DWORD)record->ExceptionInformation[1]);
				darkomen::detour::traceRaw(line);
			}
			wsprintfA(line, "\n  EAX %08X EBX %08X ECX %08X EDX %08X ESI %08X EDI %08X EBP %08X ESP %08X EIP %08X\n",
				context->Eax, context->Ebx, context->Ecx, context->Edx, context->Esi, context->Edi,
				context->Ebp, context->Esp, context->Eip);
			darkomen::detour::traceRaw(line);

			// The first return addresses on the stack that point into a module, so the game's caller shows up
			// even when the crash is inside a driver or wrapper DLL.
			DWORD* stack = (DWORD*)context->Esp;
			int found = 0;
			for (int i = 0; i < 256 && found < 8; i++)
			{
				DWORD value;
				if (!ReadProcessMemory(GetCurrentProcess(), stack + i, &value, sizeof(value), NULL))
					break;
				HMODULE module = NULL;
				if (value > 0x10000 && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
					GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)value, &module))
				{
					describeAddress((void*)value, where, sizeof(where));
					wsprintfA(line, "  stack +0x%X: %s\n", i * 4, where);
					darkomen::detour::traceRaw(line);
					found++;
				}
			}
		}

		if (miniDumpWriteDump && requestEvent)
		{
			crashPointers = pointers;
			crashThreadId = GetCurrentThreadId();
			SetEvent(requestEvent);
			WaitForSingleObject(doneEvent, 60000);
		}

		return previousFilter ? previousFilter(pointers) : EXCEPTION_CONTINUE_SEARCH;
	}

	// Loads dbghelp and starts the writer thread. Not done in DllMain because of the loader lock.
	void prepare()
	{
		prepared = true;
		HMODULE dbghelp = LoadLibraryA("dbghelp.dll");
		if (dbghelp)
			miniDumpWriteDump = (MiniDumpWriteDump_t)GetProcAddress(dbghelp, "MiniDumpWriteDump");
		if (!miniDumpWriteDump)
		{
			darkomen::detour::trace("Crash dump: MiniDumpWriteDump not available, only the crash line is written");
			return;
		}

		// Only Wine's ntdll exports wine_get_version.
		HMODULE ntdll = GetModuleHandleA("ntdll.dll");
		underWine = ntdll && GetProcAddress(ntdll, "wine_get_version");

		GetModuleFileNameA(NULL, dumpFolder, MAX_PATH);
		char* slash = strrchr(dumpFolder, '\\');
		if (slash)
			*slash = '\0';
		strcat(dumpFolder, "\\Crashdumps");
		CreateDirectoryA(dumpFolder, NULL);

		requestEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
		doneEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
		HANDLE thread = CreateThread(NULL, 0, writerThread, NULL, 0, NULL);
		if (thread)
			CloseHandle(thread);
		else
			requestEvent = NULL;
		darkomen::detour::trace("Crash dump: dumps go to %s (%s)", dumpFolder, underWine ? "Wine, full memory" : "heaps and data sections");
	}

	void Load()
	{
		if (!prepared)
			prepare();

		// dofix, dgVoodoo or the Direct3D wrapper may have installed their own filter since the last call.
		// Theirs is kept and runs after ours.
		LPTOP_LEVEL_EXCEPTION_FILTER previous = SetUnhandledExceptionFilter(crashHandler);
		if (previous != crashHandler)
			previousFilter = previous;
	}
}

// repoint [armytmp] to a folder in the game directory
// somewhere that doesn't require admin rights to write to...
// folder is created if missing

#include "header.h"
#include "stdint.h"
#include "functions.h"
#include <detours.h>

namespace ctl
{
	struct CTLEngineStruct {
		int a;
	};

	typedef struct CTLEngineStruct CTLEngineStruct;

	typedef int16_t(*ctlFunc_t)(CTLEngineStruct* engine);

	ctlFunc_t* CTL_OpcodeTable;

	int16_t* g_CTL_ip;
	int32_t** g_CTL_curFunc;

	auto Battle_ResetState_orig = reinterpret_cast<int (*)()>(0x4714B0);

	int Battle_ResetStateHook() {
		// Reset deployment limit
		uint8_t* limit = (uint8_t*)0x45D999; // isDeployable+0x89: deployment limit immediate
		*limit = 10;

		return Battle_ResetState_orig();
	}

	int16_t f1_opcode_handler(CTLEngineStruct* engine) {
		int16_t opcode = (*g_CTL_curFunc)[*g_CTL_ip + 1];
		int16_t arg = (*g_CTL_curFunc)[*g_CTL_ip + 2];

		switch (opcode)	{
		case 0: // set_deployment_limit
			uint8_t* limit = (uint8_t*)0x45D999;
			*limit = arg;
			break;
		}

		return *g_CTL_ip + 3;
	}

	int16_t f2_opcode_handler(CTLEngineStruct* engine) {
		// To be decided
		return *g_CTL_ip + 1;
	}

	void Load()	{
		CTL_OpcodeTable = (ctlFunc_t*)0x004E7250;
		g_CTL_ip = (int16_t*)0x00504844;
		g_CTL_curFunc = (int32_t**)0x000504824;

		CTL_OpcodeTable[241] = f1_opcode_handler;
		CTL_OpcodeTable[242] = f2_opcode_handler;

		Battle_ResetState_orig = (decltype(Battle_ResetState_orig))DetourFunction((PBYTE)Battle_ResetState_orig, (PBYTE)Battle_ResetStateHook);
	}

	void Unload() {
		
	}
}

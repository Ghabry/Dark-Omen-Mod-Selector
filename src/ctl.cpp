// repoint [armytmp] to a folder in the game directory
// somewhere that doesn't require admin rights to write to...
// folder is created if missing

#include "header.h"
#include "stdint.h"
#include "functions.h"
#include "detour.h"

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

	// Maximum number of regiments a side may have on the field during deployment.
	// The value is a signed byte inside isDeployable, so it cannot exceed 127.
	uint8_t* const deploymentLimit = (uint8_t*)0x45D999;
	uint8_t baseDeploymentLimit = 10;

	void SetDeploymentLimit(int limit)
	{
		DWORD oldProt;
		VirtualProtect(deploymentLimit, 1, PAGE_EXECUTE_READWRITE, &oldProt);
		*deploymentLimit = (uint8_t)limit;
		VirtualProtect(deploymentLimit, 1, oldProt, &oldProt);
	}

	void SetBaseDeploymentLimit(int limit)
	{
		baseDeploymentLimit = (uint8_t)limit;
		SetDeploymentLimit(limit);
	}

	// Every battle starts with the base limit. A mission script can change it for that battle.
	int Battle_ResetStateHook()
	{
		SetDeploymentLimit(baseDeploymentLimit);
		return Battle_ResetState_orig();
	}

	int16_t f1_opcode_handler(CTLEngineStruct* engine) {
		int16_t opcode = (*g_CTL_curFunc)[*g_CTL_ip + 1];
		int16_t arg = (*g_CTL_curFunc)[*g_CTL_ip + 2];

		switch (opcode)	{
		case 0: // set_deployment_limit
			SetDeploymentLimit(arg);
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

		darkomen::detour::hook(Battle_ResetState_orig, Battle_ResetStateHook, "Battle_ResetState");
	}

	void Unload() {
		
	}
}

// Raises the base deployment limit from 10 to 20 regiments per side.
namespace deployment_limit
{
	void Load()
	{
		ctl::SetBaseDeploymentLimit(20);
	}

	void Unload()
	{
		ctl::SetBaseDeploymentLimit(10);
	}
}

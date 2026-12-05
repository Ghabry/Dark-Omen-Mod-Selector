// Skirmish: a multiplayer map against a computer army, started from the Mod Selector.
// The battle runs on the single-player load path. The player army replaces the campaign roster for the
// battle, and the computer army is spawned in place of the map's enemy army on the enemy auto-deploy
// nodes 101-120. Every computer regiment runs the generic AI of SKIRMISH.CTL (ctl/skirmish_ai.txt),
// which is loaded instead of the map's mission script. After the battle the campaign roster is
// restored and the Mod Selector opens again; the single-player post-battle code is skipped.
// Design and addresses: Documentation/Dark Omen/skirmish-ai.md.

#include "header.h"
#include "skirmish.h"
#include "skirmish_ctl.h"
#include "runtime_loop.h"
#include "detour.h"
#include "functions.h"
#include "modmenu.h"
#include "wide_assets.h"
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <unordered_map>

namespace skirmish
{
	using darkomen::detour::trace;

	DATA(g_RuntimeLoopState, int, 0x4D69D0);
	DATA(g_StartBattleRequest, int, 0x4D69D8);
	DATA(g_ReturnToMenu, int, 0x4D69DC);
	DATA(g_SceneQuit, int, 0x4D69B8);
	DATA(g_MenuMusicStarted, int, 0x4D69C4);
	DATA(g_TutorialMode, int, 0x4D697C);
	DATA(g_IsSinglePlayer, int, 0x526DF0);
	DATA(g_BattleName, char*, 0x526DE0);
	DATA(g_BattleBackdropIndex, int, 0x526DD8);
	DATA(g_Army, BYTE*, 0x526D90);
	DATA(g_ArmyRegiments, BYTE*, 0x526E30);
	DATA(g_ArmyRegimentCount, int, 0x526E48);
	DATA(g_CampaignArmyRegs, BYTE*, 0x4D68D8);
	DATA(g_CampaignBattleSeed, int, 0x526DAC);
	DATA(g_NetLog_logsingle, int, 0x4D5E74);
	DATA(g_MySide, int, 0x567E8C);
	DATA(g_BtbNodes, BYTE*, 0x567DAC);
	DATA(g_BtbNodeCount, int, 0x567DB4);
	DATA(g_DefaultFacing_side80, short, 0x567EA6);
	DATA(g_ObjectiveA_done, int, 0x4E5F14); // g_BtbObjectives[1].done: enemy routed or destroyed
	DATA(g_ObjectiveZ_done, int, 0x4E6298); // g_BtbObjectives[26].done: player side gone

	// Multiplayer menu and the armies it keeps after a battle
	DATA(g_MPMenuStartPage, int, 0x526D80);
	DATA(g_MPMyPlayerIndex, int, 0x526DA4);
	DATA(g_MPMenuResult, int, 0x54E748);
	DATA(g_MPBookFromBattle, int, 0x4BF1E8);
	DATA(g_MPArmyRegs_side00, BYTE*, 0x4D68DC);
	DATA(g_MPArmyRegs_side80, BYTE*, 0x4D68E0);
	DATA(g_MPArmyRegCount_side00, int, 0x526E50);
	DATA(g_MPArmyRegCount_side80, int, 0x526E4C);

	BYTE* const g_CampaignArmyHeader = (BYTE*)0x5021D0;
	BYTE* const g_MPArmyHeader_side00 = (BYTE*)0x527020;
	BYTE* const g_MPArmyHeader_side80 = (BYTE*)0x526F60;

	const DWORD armHeaderSize = 0xC0;
	const DWORD armRegimentSize = 0xBC;
	const int maxRegiments = 20;     // deploy nodes 1-20 and 101-120 on every multiplayer map
	const int firstEnemyId = 101;
	const int regimentAlignment = 0x38; // rank_and_file.alignment
	const int aiStartFunction = 0;   // ext 0 of SKIRMISH.CTL
	const BYTE sideEnemy = 0x80;
	const BYTE sideNeutral = 0x40;
	const int statePostBattle = 0x11;
	const int stateOptions = 0xD;
	const int stateTitle = 6;
	const int stateMPMenu = 10;
	const int pageMPDebrief = 0xB;
	const WORD statusTookPart = 0x02;   // set by the write-back for every regiment that was on the field

	// BTB deploy node, 0x18 bytes
	const int nodeSize = 0x18;
	const int nodeRegimentId = 0x08;
	const int nodeParam = 0x0C;
	const int nodeFacing = 0x12;

	FUNC(Scene3D_OpenOnce, 0x422BB0, int, __cdecl, (char* path, int arg));
	FUNC(parseCTL, 0x451C60, int, __cdecl, (void* ctl, char* name));
	FUNC(Battle_SpawnArmyFromBtbHeader, 0x4517D0, void, __cdecl, (int replaceEnemy, int headerString));
	FUNC(Unit_AssignWizardSpells, 0x470D30, void, __cdecl, (void* unit));
	FUNC(Battle_RemoveUnitsOfSide, 0x451850, void, __cdecl, (BYTE side));
	FUNC(realReadArmFile, 0x451670, BYTE*, __cdecl, (const char* path, BYTE** regs));
	FUNC(freeMemory, 0x471490, void, __cdecl, (void* block));
	FUNC(Music_FadeOut, 0x41C670, void, __cdecl, ());
	FUNC(Sound_StopAllVoices, 0x41C640, void, __cdecl, ());
	FUNC(Scene3D_CloseIfOpen, 0x422C10, int, __cdecl, ());
	FUNC(Net_CloseSession, 0x4236A0, void, __cdecl, ());
	FUNC(clearinput, 0x4820B0, void, __cdecl, ());
	FUNC(Army_SpawnRegiments, 0x4518C0, unsigned int, __cdecl, (BYTE* header, BYTE* regs, BYTE side, int firstUid, int keep));
	FUNC(Army_GetRegiments, 0x4283D0, int, __cdecl, (BYTE** regs, int side));
	FUNC(MP_FreeKeptBattleArmies, 0x4284A0, void, __cdecl, ());
	FUNC(multiplayerScene, 0x4029D0, void, __cdecl, (int page));

	// Call sites in the battle start
	const DWORD sceneCall = 0x42959A;   // runtimeLoop state 0xe: Scene3D_OpenOnce("<B>\<B>", 0)
	const DWORD ctlCall = 0x450EB2;     // BTB_LoadBattle: parseCTL(ctl, BTB header string 2)
	const DWORD enemyCall = 0x450FCA;   // BTB_LoadBattle: Battle_SpawnArmyFromBtbHeader(1, 0)
	const DWORD spellsCall = 0x451B61;  // Unit_PlaceAtDeployNode: Unit_AssignWizardSpells(unit)

	// Call sites of the debriefing
	const DWORD regimentsCall = 0x452341;   // Army_FindRegimentById: Army_GetRegiments(&regs, side), only used by the write-back
	const DWORD bookExitEditorCall = 0x405BB9; // MPMenu_Tick page 2, book closed: multiplayerScene(1)
	const DWORD bookExitBattleCall = 0x405BCB; // MPMenu_Tick page 2, book closed after a battle: multiplayerScene(7)

	struct SavedCampaign
	{
		BYTE* army;
		BYTE* armyRegiments;
		BYTE* campaignArmyRegs;
		int regimentCount;
		BYTE header[armHeaderSize];
		int campaignSeed;
		int tutorialMode;
		int isSinglePlayer;
		char* battleName;
		int backdrop;
	};

	SavedCampaign saved;
	BYTE* playerRegs = nullptr;  // block of realReadArmFile, freed after the battle
	bool active = false;         // from start() until the battle has ended
	bool replaying = false;      // active for a replay: the replay restores the campaign and ends the battle
	bool spawningEnemy = false;
	bool hooked = false;
	bool debriefHooked = false;
	bool debriefing = false;     // from the end of the battle until the army book is closed
	BYTE enemyHeader[armHeaderSize];
	BYTE* enemyRegs = nullptr;   // computer army as spawned, kept for the write-back and the debriefing
	int enemyCount = 0;
	Result result = RESULT_NONE;
	char battleName[64];
	char scenePath[MAX_PATH];
	char ctlBase[MAX_PATH];      // parseCTL appends ".CTL"
	char enemyPath[MAX_PATH];

	bool patchCall(DWORD site, void* hook, DWORD expected)
	{
		BYTE* p = (BYTE*)site;
		if (p[0] != 0xE8 || site + 5 + *(DWORD*)(p + 1) != expected)
		{
			trace("Skirmish: unexpected code at %08X, not loaded", site);
			return false;
		}
		DWORD oldProt;
		VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &oldProt);
		HOOK_CALL(hook, site);
		VirtualProtect(p, 5, oldProt, &oldProt);
		FlushInstructionCache(GetCurrentProcess(), p, 5);
		return true;
	}

	bool callTargets(DWORD site, DWORD expected)
	{
		BYTE* p = (BYTE*)site;
		return p[0] == 0xE8 && site + 5 + *(DWORD*)(p + 1) == expected;
	}

	int __cdecl sceneHook(char* path, int arg)
	{
		if (active)
		{
			trace("Skirmish: opening %s", scenePath);
			path = scenePath;
		}
		return Scene3D_OpenOnce(path, arg);
	}

	int __cdecl ctlHook(void* ctl, char* name)
	{
		if (!active)
			return parseCTL(ctl, name);
		int ok = parseCTL(ctl, ctlBase);
		trace("Skirmish: SKIRMISH.CTL %s", ok ? "loaded" : "failed to load");
		return ok;
	}

	// The computer regiments are renumbered 101..n, so each one lands on the enemy auto-deploy node with
	// its id. Those nodes get the AI start function, and a facing of 0 (copied from the campaign map on
	// many nodes) becomes the default facing of the enemy side from objective G.
	void prepareEnemyNodes()
	{
		BYTE* nodes = g_BtbNodes;
		int count = g_BtbNodeCount;
		if (!nodes || count <= 0 || count > 4096)
			return;
		for (int i = 0; i < count; ++i)
		{
			BYTE* node = nodes + i * nodeSize;
			int id = *(int*)(node + nodeRegimentId);
			if (id < firstEnemyId || id >= firstEnemyId + maxRegiments)
				continue;
			*(int*)(node + nodeParam) = aiStartFunction;
			if (*(short*)(node + nodeFacing) == 0)
				*(short*)(node + nodeFacing) = g_DefaultFacing_side80;
		}
	}

	void freeEnemy()
	{
		if (enemyRegs)
			freeMemory(enemyRegs);
		enemyRegs = nullptr;
		enemyCount = 0;
	}

	void __cdecl enemyHook(int replaceEnemy, int headerString)
	{
		if (!active)
		{
			Battle_SpawnArmyFromBtbHeader(replaceEnemy, headerString);
			return;
		}
		if (replaceEnemy)
		{
			Battle_RemoveUnitsOfSide(sideEnemy);
			Battle_RemoveUnitsOfSide(sideNeutral);
		}
		prepareEnemyNodes();
		freeEnemy();
		// As Battle_LoadAndSpawnArm, but the regiment block is kept like a multiplayer battle keeps it,
		// so the write-back has somewhere to go and the debriefing can list the computer army.
		BYTE* regs = nullptr;
		BYTE* header = realReadArmFile(enemyPath, &regs);
		if (!header || !regs)
		{
			trace("Skirmish: cannot read the computer army %s", enemyPath);
			if (regs)
				freeMemory(regs);
			return;
		}
		memcpy(enemyHeader, header, armHeaderSize);
		enemyCount = (int)*(DWORD*)(enemyHeader + 4);
		// Bit 0x02 marks the regiments that fought, the write-back sets it again.
		// The spawn does not read it.
		for (int i = 0; i < enemyCount; ++i)
		{
			BYTE* reg = regs + i * armRegimentSize;
			*(WORD*)reg = (WORD)(*(WORD*)reg & ~statusTookPart);
		}
		enemyRegs = regs;
		spawningEnemy = true;
		Army_SpawnRegiments(enemyHeader, regs, sideEnemy, firstEnemyId, replaceEnemy);
		spawningEnemy = false;
		trace("Skirmish: computer army %s spawned", enemyPath);
	}

	// The single-player write-back looks up every regiment in the player's roster, whatever its side.
	// During a skirmish the computer side goes to the kept computer army instead.
	// In single player the game shows only the standard unit names in battle, never the names given in the
	// army book. A skirmish army comes from the multiplayer army editor, so its own regiments keep their names.
	// Enemy regiments are passed without a name and still get the standard one.
	typedef char* (__cdecl* GetNameInternal_t)(char* customName, short nameId);
	GetNameInternal_t getNameByIdInternal_orig = (GetNameInternal_t)0x4286C0;

	char* __cdecl getNameByIdInternalHook(char* customName, short nameId)
	{
		if (active && customName && customName[0])
			return customName;
		return getNameByIdInternal_orig(customName, nameId);
	}

	int __cdecl regimentsHook(BYTE** regs, int side)
	{
		if (active && enemyRegs && side == sideEnemy)
		{
			*regs = enemyRegs;
			return enemyCount;
		}
		return Army_GetRegiments(regs, side);
	}

	// Closing the army book after a skirmish leaves the multiplayer menu instead of opening the session
	// list, which would start a network search. runtimeLoopWrapper then returns to the Mod Selector.
	void __cdecl bookExitHook(int page)
	{
		if (!debriefing)
		{
			multiplayerScene(page);
			return;
		}
		trace("Skirmish: army book closed, back to the Mod Selector");
		g_MPMenuResult = 1;
	}

	// Single-player enemies get no random spells, only the player's wizards and multiplayer wizards do.
	// While the computer army spawns, its side counts as the player's side for this draw.
	void __cdecl spellsHook(void* unit)
	{
		if (!spawningEnemy)
		{
			Unit_AssignWizardSpells(unit);
			return;
		}
		int mySide = g_MySide;
		g_MySide = sideEnemy;
		Unit_AssignWizardSpells(unit);
		g_MySide = mySide;
	}

	void saveCampaign()
	{
		saved.army = g_Army;
		saved.armyRegiments = g_ArmyRegiments;
		saved.campaignArmyRegs = g_CampaignArmyRegs;
		saved.regimentCount = g_ArmyRegimentCount;
		memcpy(saved.header, g_CampaignArmyHeader, armHeaderSize);
		saved.campaignSeed = g_CampaignBattleSeed;
		saved.tutorialMode = g_TutorialMode;
		saved.isSinglePlayer = g_IsSinglePlayer;
		saved.battleName = g_BattleName;
		saved.backdrop = g_BattleBackdropIndex;
	}

	void restoreCampaign()
	{
		g_Army = saved.army;
		g_ArmyRegiments = saved.armyRegiments;
		g_CampaignArmyRegs = saved.campaignArmyRegs;
		g_ArmyRegimentCount = saved.regimentCount;
		memcpy(g_CampaignArmyHeader, saved.header, armHeaderSize);
		g_CampaignBattleSeed = saved.campaignSeed;
		g_TutorialMode = saved.tutorialMode;
		g_IsSinglePlayer = saved.isSinglePlayer;
		g_BattleName = saved.battleName;
		g_BattleBackdropIndex = saved.backdrop;
		if (playerRegs)
			freeMemory(playerRegs);
		playerRegs = nullptr;
	}

	void showSkirmishScreen()
	{
		darkomen::modmenu::showModMenu = true;
		darkomen::modmenu::modMenuScreen = darkomen::modmenu::SCREEN_SKIRMISH;
		darkomen::modmenu::modMenuState = 0;
		g_RuntimeLoopState = stateOptions;
	}

	// Hands both armies to the multiplayer menu as a multiplayer battle leaves them (MP_KeepBattleArm),
	// with the player as player 0. The menu then runs its own after-battle page: the debriefing, which
	// credits gold and experience, then the army book with SAVE ARMY, the regiment catalogue and the
	// item shop. Nothing in it uses the network until the book is closed, see bookExitHook.
	void startDebrief()
	{
		// Frees the armies of an earlier multiplayer battle. It also clears g_CampaignArmyRegs,
		// which restoreCampaign sets again.
		MP_FreeKeptBattleArmies();
		memcpy(g_MPArmyHeader_side00, g_CampaignArmyHeader, armHeaderSize);
		g_MPArmyRegs_side00 = playerRegs;
		g_MPArmyRegCount_side00 = (int)*(DWORD*)(g_CampaignArmyHeader + 4);
		memcpy(g_MPArmyHeader_side80, enemyHeader, armHeaderSize);
		g_MPArmyRegs_side80 = enemyRegs;
		g_MPArmyRegCount_side80 = enemyCount;
		// The multiplayer menu owns both blocks now
		playerRegs = nullptr;
		enemyRegs = nullptr;
		enemyCount = 0;

		g_MPMyPlayerIndex = 0;
		g_MPMenuStartPage = pageMPDebrief;
		g_RuntimeLoopState = stateMPMenu;
		debriefing = true;
		trace("Skirmish: debriefing");
	}

	// The army book was closed and the multiplayer menu has shut down (it returned to the title menu
	// state). The edited army is only kept if the player saved it in the book.
	void endDebrief()
	{
		debriefing = false;
		MP_FreeKeptBattleArmies();
		g_MPBookFromBattle = 0;
		restoreCampaign();
		g_MenuMusicStarted = 0;
		Input_ClearKeys();
		clearinput();
		showSkirmishScreen();
	}

	// Replaces runtimeLoop state 0x11. The single-player version credits gold and experience to the
	// roster, runs the game-over test and continues the campaign script.
	void finish()
	{
		if (g_ObjectiveA_done == 1)
			result = RESULT_VICTORY;
		else if (g_ObjectiveZ_done == 1)
			result = RESULT_DEFEAT;
		else
			result = RESULT_ENDED;
		trace("Skirmish: battle over, result %d", (int)result);

		// A battle left with Quit has no write-back, so there is nothing to debrief, as in multiplayer.
		bool debrief = debriefHooked && !g_SceneQuit && playerRegs && enemyRegs;

		Music_FadeOut();
		Sound_StopAllVoices();
		Scene3D_CloseIfOpen();
		if (g_NetLog_logsingle)
			Net_CloseSession();
		if (debrief)
			startDebrief();
		freeEnemy();
		restoreCampaign();
		active = false;
		g_SceneQuit = 0;
		g_StartBattleRequest = 0;
		Input_ClearKeys();
		clearinput();
		g_MenuMusicStarted = 0;

		if (!debrief)
			showSkirmishScreen();
	}

	int runtimeLoopWrapper(runtime_loop::Next next)
	{
		if (active && !replaying && g_RuntimeLoopState == statePostBattle)
		{
			finish();
			return 1;
		}
		if (debriefing && g_RuntimeLoopState != stateMPMenu)
		{
			if (g_RuntimeLoopState != stateTitle)
				trace("Skirmish: debriefing left to runtimeLoop state %d", g_RuntimeLoopState);
			endDebrief();
			return 1;
		}
		return next();
	}

	void Load()
	{
		if (hooked)
			return;
		if (!callTargets(sceneCall, (DWORD)Scene3D_OpenOnce) || !callTargets(ctlCall, (DWORD)parseCTL)
			|| !callTargets(enemyCall, (DWORD)Battle_SpawnArmyFromBtbHeader) || !callTargets(spellsCall, (DWORD)Unit_AssignWizardSpells))
		{
			trace("Skirmish: unexpected code in the battle start, not loaded");
			return;
		}
		patchCall(sceneCall, (void*)sceneHook, (DWORD)Scene3D_OpenOnce);
		patchCall(ctlCall, (void*)ctlHook, (DWORD)parseCTL);
		patchCall(enemyCall, (void*)enemyHook, (DWORD)Battle_SpawnArmyFromBtbHeader);
		patchCall(spellsCall, (void*)spellsHook, (DWORD)Unit_AssignWizardSpells);
		if (callTargets(regimentsCall, (DWORD)Army_GetRegiments) && callTargets(bookExitEditorCall, (DWORD)multiplayerScene)
			&& callTargets(bookExitBattleCall, (DWORD)multiplayerScene))
		{
			patchCall(regimentsCall, (void*)regimentsHook, (DWORD)Army_GetRegiments);
			patchCall(bookExitEditorCall, (void*)bookExitHook, (DWORD)multiplayerScene);
			patchCall(bookExitBattleCall, (void*)bookExitHook, (DWORD)multiplayerScene);
			debriefHooked = true;
		}
		else
		{
			trace("Skirmish: unexpected code in the multiplayer menu, no debriefing");
		}
		darkomen::detour::hook(getNameByIdInternal_orig, getNameByIdInternalHook, "getNameById_internal");
		hooked = runtime_loop::add(runtimeLoopWrapper);
	}

	std::string trim(const std::string& s)
	{
		size_t a = s.find_first_not_of(" \t\r\n");
		if (a == std::string::npos)
			return "";
		size_t b = s.find_last_not_of(" \t\r\n");
		return s.substr(a, b - a + 1);
	}

	// One line of any length, without the line end. False at the end of the file.
	bool readLine(FILE* f, std::string& line)
	{
		line.clear();
		char buf[256];
		while (fgets(buf, sizeof(buf), f))
		{
			line += buf;
			if (!line.empty() && line.back() == '\n')
				return true;
		}
		return !line.empty();
	}

	std::vector<MapInfo> listMaps()
	{
		std::vector<MapInfo> maps;
		std::string path = darkomen::modmenu::redirectFileToMod(replacePath_orig("[2PBATTLE]\\battles.eng"));
		FILE* f = fopen(path.c_str(), "rt");
		if (!f)
		{
			trace("Skirmish: cannot open %s", path.c_str());
			return maps;
		}
		std::string battleDir = replacePath_orig("[2PBATTLE]");
		const char* blanks = " \t\r\n";
		std::string text;
		while (readLine(f, text))
		{
			size_t dirStart = text.find_first_not_of(blanks);
			size_t dirEnd = text.find_first_of(blanks, dirStart);
			size_t fileStart = text.find_first_not_of(blanks, dirEnd);
			size_t fileEnd = text.find_first_of(blanks, fileStart);
			if (fileStart == std::string::npos)
				continue;
			MapInfo map;
			map.dir = text.substr(dirStart, dirEnd - dirStart);
			map.file = text.substr(fileStart, fileEnd == std::string::npos ? std::string::npos : fileEnd - fileStart);
			map.name = fileEnd == std::string::npos ? std::string() : trim(text.substr(fileEnd));
			if (map.name.empty())
				map.name = map.file;
			map.playable = map.dir.size() < 32 && map.file.size() < 32;
			if (map.playable)
			{
				std::string btb = darkomen::modmenu::redirectFileToMod(battleDir + "\\" + map.dir + "\\" + map.file + ".btb");
				map.playable = getFileAttributes_orig(btb.c_str()) != INVALID_FILE_ATTRIBUTES;
			}
			if (!map.playable)
				trace("Skirmish: battle \"%s\" (%s\\%s) cannot be started", map.name.c_str(), map.dir.c_str(), map.file.c_str());
			maps.push_back(map);
		}
		fclose(f);
		return maps;
	}

	// Default army names of the exe (g_ArmyDefaultNames 0x4E2B90), indexed by the ARM header word at +16
	const char* const* const g_ArmyDefaultNames = (const char* const*)0x4E2B90;
	const int armyDefaultNameCount = 31;
	const DWORD armMagic = 0x29E;

	int experienceToLevel(int experience)
	{
		if (experience >= 6000)
			return 4;
		if (experience >= 3000)
			return 3;
		return experience >= 1000 ? 2 : 1;
	}

	// Same rules as the multiplayer army list (MPArmies_BuildRaceList 0x427680, ARM_ReadArmyInfo 0x4278A0):
	// armies in directory order, name from the header, else the default name, else "<race> #n" counted per
	// race. Strength = average point value / 8 + level of the average experience - 1, at most 4.
	std::vector<ArmyInfo> listArmies()
	{
		static const char* const raceNames[3] = { "Allied", "Greenskin", "Undead" };
		std::vector<ArmyInfo> armies;
		std::string dir = darkomen::modmenu::redirectToMod(replacePath_orig("[2PARMY]"));
		WIN32_FIND_DATAA findData;
		HANDLE handle = findFirstFile_orig((dir + "\\*.arm").c_str(), &findData);
		if (handle == INVALID_HANDLE_VALUE)
		{
			trace("Skirmish: no armies in %s", dir.c_str());
			return armies;
		}
		int unnamed[3] = { 0, 0, 0 };
		do
		{
			if (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
				continue;
			ArmyInfo army;
			army.path = dir + "\\" + findData.cFileName;
			FILE* f = fopen(army.path.c_str(), "rb");
			if (!f)
				continue;
			BYTE header[armHeaderSize];
			bool ok = fread(header, 1, armHeaderSize, f) == armHeaderSize;
			int count = ok ? *(int*)(header + 4) : 0;
			ok = ok && *(DWORD*)header == armMagic && *(DWORD*)(header + 8) == armRegimentSize && count > 0;
			int pointSum = 0;
			int experienceSum = 0;
			BYTE reg[armRegimentSize];
			for (int i = 0; ok && i < count; ++i)
			{
				ok = fread(reg, 1, armRegimentSize, f) == armRegimentSize;
				pointSum += (signed char)reg[0x4D];      // rank_and_file.point_value
				experienceSum += *(short*)(reg + 0x9C);  // experience
			}
			fclose(f);
			if (!ok)
				continue;
			army.regiments = count;
			army.race = (*(WORD*)(header + 12) & 6) >> 1;
			army.strength = std::min(pointSum / count / 8 + experienceToLevel(experienceSum / count) - 1, 4);

			char name[33] = { 0 };
			memcpy(name, header + 18, 32);
			WORD defaultName = *(WORD*)(header + 16);
			if (name[0])
				army.name = name;
			else if (defaultName > 0 && defaultName < armyDefaultNameCount && g_ArmyDefaultNames[defaultName])
				army.name = g_ArmyDefaultNames[defaultName];
			else
			{
				int race = std::min(army.race, 2);
				army.name = std::string(raceNames[race]) + " #" + std::to_string(++unnamed[race]);
			}
			armies.push_back(army);
		} while (FindNextFileA(handle, &findData));
		FindClose(handle);
		return armies;
	}

	// List row as in the multiplayer lobby: four skulls (font chars 0xB3 full, 0xB2 empty) and the name
	std::string armyListText(const ArmyInfo& army)
	{
		std::string text;
		for (int i = 0; i < 4; ++i)
			text += (char)(i < army.strength ? 0xB3 : 0xB2);
		return text + " " + army.name;
	}

	bool writeCtl()
	{
		char temp[MAX_PATH];
		DWORD len = GetTempPathA(sizeof(temp), temp);
		if (len == 0 || len > 200)
			return false;
		snprintf(ctlBase, sizeof(ctlBase), "%sdarkomen_skirmish", temp);
		std::string file = std::string(ctlBase) + ".CTL";
		FILE* f = fopen(file.c_str(), "wb");
		if (!f)
			return false;
		bool ok = fwrite(skirmishCtl, 1, sizeof(skirmishCtl), f) == sizeof(skirmishCtl);
		fclose(f);
		return ok;
	}

	bool start(const MapInfo& map, const ArmyInfo& player, const ArmyInfo& enemy)
	{
		if (!hooked || active)
			return false;
		if (!writeCtl())
		{
			trace("Skirmish: cannot write SKIRMISH.CTL to the temp folder");
			return false;
		}
		if (enemy.path.size() >= sizeof(enemyPath) || map.dir.size() + map.file.size() + 2 > sizeof(scenePath))
			return false;

		BYTE* regs = nullptr;
		BYTE* header = realReadArmFile(player.path.c_str(), &regs);
		if (!header || !regs || *(DWORD*)(header + 8) != armRegimentSize)
		{
			trace("Skirmish: cannot read %s", player.path.c_str());
			if (regs)
				freeMemory(regs);
			return false;
		}

		saveCampaign();
		memcpy(g_CampaignArmyHeader, header, armHeaderSize);
		int count = std::min((int)*(DWORD*)(header + 4), maxRegiments);
		*(DWORD*)(g_CampaignArmyHeader + 4) = count;
		// Every player regiment needs the deploy node with its id, so the ids become 1..n.
		// Status bit 0x01 puts a regiment into the battle roster, bit 0x40 would keep it out.
		// Bits 5-7 of the alignment are the battle side: Greenskin and Undead armies are stored as Evil (0x80)
		// and would spawn on the enemy side, so they are cleared as the multiplayer spawn does.
		for (int i = 0; i < count; ++i)
		{
			BYTE* reg = regs + i * armRegimentSize;
			*(int*)(reg + 4) = i + 1;
			*(WORD*)reg = (WORD)((*(WORD*)reg | 0x01) & ~0x40);
			reg[regimentAlignment] &= 0x1F;
		}
		playerRegs = regs;
		g_Army = g_CampaignArmyHeader;
		g_ArmyRegiments = regs;
		g_CampaignArmyRegs = regs;
		g_ArmyRegimentCount = count;

		g_TutorialMode = 0;
		g_IsSinglePlayer = 1;
		g_CampaignBattleSeed = (int)(GetTickCount() & 0x7FFFFFFF);
		snprintf(battleName, sizeof(battleName), "%s", map.dir.c_str());
		g_BattleName = battleName;
		g_BattleBackdropIndex = 0;
		snprintf(scenePath, sizeof(scenePath), "%s\\%s", map.dir.c_str(), map.file.c_str());
		snprintf(enemyPath, sizeof(enemyPath), "%s", enemy.path.c_str());
		if (enemy.regiments > maxRegiments)
			trace("Skirmish: computer army has %d regiments, only %d fit on the map", enemy.regiments, maxRegiments);

		active = true;
		result = RESULT_NONE;

		// Same entry as the WHMTG Battle command: runtimeLoop state 0xe
		Music_FadeOut();
		g_MenuMusicStarted = 0;
		g_SceneQuit = 0;
		g_ReturnToMenu = 0;
		g_StartBattleRequest = 1;
		g_RuntimeLoopState = 0xE;
		trace("Skirmish: %s (%s), player %s, computer %s", map.name.c_str(), scenePath, player.path.c_str(), enemyPath);
		return true;
	}

	bool currentBattle(std::string& scene, std::string& enemyArm)
	{
		if (!active || replaying)
			return false;
		scene = scenePath;
		enemyArm = enemyPath;
		return true;
	}

	bool prepareReplay(const char* scene, const unsigned char* enemyArm, size_t size)
	{
		if (!hooked || active || strlen(scene) >= sizeof(scenePath) || !writeCtl())
			return false;
		char temp[MAX_PATH];
		DWORD len = GetTempPathA(sizeof(temp), temp);
		if (len == 0 || len > 200)
			return false;
		snprintf(enemyPath, sizeof(enemyPath), "%sdarkomen_replay_enemy.arm", temp);
		FILE* f = fopen(enemyPath, "wb");
		if (!f)
			return false;
		bool ok = fwrite(enemyArm, 1, size, f) == size;
		fclose(f);
		if (!ok)
			return false;
		snprintf(scenePath, sizeof(scenePath), "%s", scene);
		active = true;
		replaying = true;
		trace("Skirmish: replay on %s", scenePath);
		return true;
	}

	void endReplay()
	{
		if (!replaying)
			return;
		DeleteFileA(enemyPath);
		freeEnemy();
		active = false;
		replaying = false;
	}

	Result lastResult()
	{
		return result;
	}

	bool isActive()
	{
		return active;
	}

	// Uncompressed 8-bit 640x480 BMP as the game ships them
	struct Bitmap8
	{
		std::vector<BYTE> file;
		DWORD bits = 0;
		int height = 0;

		// A 640x480 picture of Graphics\Pictures, the mod's copy first. Not through [PICTURES], which dofix
		// widescreen maps to the 1280x720 pictures.
		bool load(const char* name)
		{
			std::string path = darkomen::modmenu::redirectFileToMod(darkomen::modmenu::darkomenPath + "\\Graphics\\Pictures\\" + name);
			FILE* f = fopen(path.c_str(), "rb");
			if (!f)
				return false;
			fseek(f, 0, SEEK_END);
			long size = ftell(f);
			fseek(f, 0, SEEK_SET);
			if (size > 54 + 1024)
			{
				file.resize(size);
				if (fread(&file[0], 1, size, f) != (size_t)size)
					file.clear();
			}
			fclose(f);
			if (file.empty() || file[0] != 'B' || file[1] != 'M')
				return false;
			bits = *(DWORD*)&file[10];
			int width = *(int*)&file[18];
			height = *(int*)&file[22];
			WORD bitCount = *(WORD*)&file[28];
			DWORD compression = *(DWORD*)&file[30];
			return width == 640 && height == 480 && bitCount == 8 && compression == 0 && bits + 640 * 480 <= file.size();
		}

		// Rows are stored bottom-up
		BYTE* row(int y)
		{
			return &file[bits + (height - 1 - y) * 640];
		}

		void rgb(int index, float* out)
		{
			const BYTE* entry = &file[14 + *(DWORD*)&file[14] + index * 4];
			out[0] = entry[2];
			out[1] = entry[1];
			out[2] = entry[0];
		}
	};

	// The panels of MP_HOST.BMP are copied onto clean stone: the centre of MAPBORD.BMP (plain stone with
	// another palette), colour matched to the MP stone and faded into the MP_HOST frame. The army panel
	// with its race buttons is pasted twice, the battle panel goes where the chat was.
	std::string buildBackdrop()
	{
		Bitmap8 host;
		Bitmap8 stone;
		if (!host.load("mp_host.bmp") || !stone.load("mapbord.bmp"))
		{
			trace("Skirmish: cannot read mp_host.bmp or mapbord.bmp");
			return "";
		}
		const int w = 640;
		const int h = 480;
		const int x0 = 110, x1 = 530, y0 = 62, y1 = 458, fade = 16;

		std::vector<float> hostRgb(w * h * 3);
		std::vector<float> out(w * h * 3);
		for (int y = 0; y < h; ++y)
		{
			BYTE* hostRow = host.row(y);
			for (int x = 0; x < w; ++x)
				host.rgb(hostRow[x], &hostRgb[(y * w + x) * 3]);
		}
		out = hostRgb;

		// Parchment pixels plus 3 pixels of bevel around them
		std::vector<BYTE> panel(w * h, 0);
		std::vector<BYTE> mask(w * h, 0);
		for (int i = 0; i < w * h; ++i)
			panel[i] = hostRgb[i * 3] - hostRgb[i * 3 + 2] > 90.0f;
		for (int y = 0; y < h; ++y)
		{
			for (int x = 0; x < w; ++x)
			{
				if (!panel[y * w + x])
					continue;
				for (int dy = -3; dy <= 3; ++dy)
				{
					for (int dx = -3 + abs(dy); dx <= 3 - abs(dy); ++dx)
					{
						int yy = y + dy, xx = x + dx;
						if (yy >= 0 && yy < h && xx >= 0 && xx < w)
							mask[yy * w + xx] = 1;
					}
				}
			}
		}

		// Colour match: mean of the MP stone in the centre against the mean of the MAPBORD centre
		double hostSum[3] = { 0, 0, 0 };
		double stoneSum[3] = { 0, 0, 0 };
		int hostCount = 0;
		int stoneCount = 0;
		for (int y = y0; y < y1; ++y)
		{
			BYTE* stoneRow = stone.row(y);
			for (int x = x0; x < x1; ++x)
			{
				float c[3];
				stone.rgb(stoneRow[x], c);
				for (int k = 0; k < 3; ++k)
					stoneSum[k] += c[k];
				++stoneCount;
				if (mask[y * w + x])
					continue;
				for (int k = 0; k < 3; ++k)
					hostSum[k] += hostRgb[(y * w + x) * 3 + k];
				++hostCount;
			}
		}
		float gain[3];
		for (int k = 0; k < 3; ++k)
			gain[k] = (hostCount && stoneSum[k] > 0) ? (float)((hostSum[k] / hostCount) / (stoneSum[k] / stoneCount)) : 1.0f;

		for (int y = y0; y < y1; ++y)
		{
			BYTE* stoneRow = stone.row(y);
			for (int x = x0; x < x1; ++x)
			{
				float edge = std::min(std::min(x - x0 + 0.5f, x1 - x - 0.5f), std::min(y - y0 + 0.5f, y1 - y - 0.5f));
				float a = std::min(edge / fade, 1.0f);
				float c[3];
				stone.rgb(stoneRow[x], c);
				float* o = &out[(y * w + x) * 3];
				for (int k = 0; k < 3; ++k)
					o[k] = (1.0f - a) * o[k] + a * std::min(c[k] * gain[k], 255.0f);
			}
		}

		// Panels: source rows -> destination row
		const int bands[3][3] = { { 126, 232, 78 }, { 126, 232, 186 }, { 234, 340, 294 } };
		for (const auto& band : bands)
		{
			for (int sy = band[0]; sy < band[1]; ++sy)
			{
				int dy = band[2] + sy - band[0];
				for (int x = x0; x < x1; ++x)
				{
					if (mask[sy * w + x])
						memcpy(&out[(dy * w + x) * 3], &hostRgb[(sy * w + x) * 3], 3 * sizeof(float));
				}
			}
		}

		// Back to the MP_HOST palette, nearest colour
		float palette[256][3];
		for (int i = 0; i < 256; ++i)
			host.rgb(i, palette[i]);
		std::unordered_map<DWORD, BYTE> nearest;
		for (int y = y0; y < y1; ++y)
		{
			BYTE* hostRow = host.row(y);
			for (int x = x0; x < x1; ++x)
			{
				const float* o = &out[(y * w + x) * 3];
				BYTE r = (BYTE)(o[0] + 0.5f), g = (BYTE)(o[1] + 0.5f), b = (BYTE)(o[2] + 0.5f);
				DWORD key = (r << 16) | (g << 8) | b;
				auto it = nearest.find(key);
				if (it == nearest.end())
				{
					int best = 0;
					float bestDist = 1e30f;
					for (int i = 0; i < 256; ++i)
					{
						float dr = palette[i][0] - r, dg = palette[i][1] - g, db = palette[i][2] - b;
						float dist = dr * dr + dg * dg + db * db;
						if (dist < bestDist)
						{
							bestDist = dist;
							best = i;
						}
					}
					it = nearest.emplace(key, (BYTE)best).first;
				}
				hostRow[x] = it->second;
			}
		}

		char temp[MAX_PATH];
		DWORD len = GetTempPathA(sizeof(temp), temp);
		if (len == 0 || len > 200)
			return "";
		// Widescreen: on the 1280x720 MP_HOST.BMP, centred where dofix moves the screen's elements
		std::vector<BYTE>* result = &host.file;
		std::vector<BYTE> wide;
		if (wide_assets::isWidescreen())
		{
			std::string widePath = darkomen::modmenu::redirectFileToMod(replacePath_orig("[PICTURES]\\mp_host.bmp"));
			if (wide_assets::compositeOnto(widePath, host.file, wide))
				result = &wide;
			else
				trace("Skirmish: cannot composite the backdrop onto %s", widePath.c_str());
		}
		std::string path = std::string(temp) + "darkomen_skirmish.bmp";
		FILE* f = fopen(path.c_str(), "wb");
		if (!f)
			return "";
		bool ok = fwrite(&(*result)[0], 1, result->size(), f) == result->size();
		fclose(f);
		return ok ? path : "";
	}

	namespace mm = darkomen::modmenu;

	// Skirmish screen in the style of the multiplayer host lobby: an army list with race buttons for each
	// side and the battle list, on a backdrop built from mp_host.bmp (buildBackdrop).
	// Element ids: lists 10 (player), 11 (computer), 12 (battle), race buttons 30-32 (player) and
	// 33-35 (computer), FIGHT label 2 / hotspot 3, BACK label 4 / hotspot 5.
	std::vector<MapInfo> skirmishMaps;
	bool skirmishBackdropWide = false;
	std::vector<ArmyInfo> skirmishArmies;
	std::vector<int> skirmishShown[2];   // indices into skirmishArmies of the listed armies of each side
	int skirmishRace[2] = { 0, 1 };      // player Empire, computer Greenskins
	std::string skirmishArmy[2];         // path of the selected army of each side
	int skirmishMap = 0;
	char* skirmishLists[3] = { nullptr, nullptr, nullptr };
	std::string skirmishBackdrop;
	void* bookbutSprite = nullptr;
	void* menubutSprite = nullptr;
	void* hilightSprite = nullptr;

	const __int16 skirmishListIds[3] = { 10, 11, 12 };
	const int skirmishPanelTops[3] = { 87, 195, 303 };

	__int16 raceButtonId(int side, int race)
	{
		return (__int16)(30 + side * 3 + race);
	}

	char* makeListItems(char* old, const std::vector<std::string>& names)
	{
		free(old);
		char* items = (char*)calloc(names.size() + 1, 308);
		for (size_t i = 0; i < names.size(); ++i)
			snprintf(items + i * 308, 51, "%s", names[i].c_str());
		strcpy(items + names.size() * 308, "END OF LIST");
		return items;
	}

	// The screen is rebuilt when a race button changes an army list, so the selections are kept here
	void readSkirmishSelection()
	{
		for (int side = 0; side < 2; ++side)
		{
			int i = Scene_GetListSelection_orig(mm::modMenuHandle, skirmishListIds[side]);
			if (i >= 0 && i < (int)skirmishShown[side].size())
				skirmishArmy[side] = skirmishArmies[skirmishShown[side][i]].path;
		}
		int map = Scene_GetListSelection_orig(mm::modMenuHandle, skirmishListIds[2]);
		if (map >= 0 && map < (int)skirmishMaps.size())
			skirmishMap = map;
	}

	// a1 = id of the race button
	int skirmishRaceClicked(int a1, int, int, int)
	{
		Sound_PlayBankSample(0, 7, 255);
		if (a1 < raceButtonId(0, 0) || a1 > raceButtonId(1, 2))
			return 1;
		readSkirmishSelection();
		skirmishRace[(a1 - 30) / 3] = (a1 - 30) % 3;
		mm::modMenuNext = mm::SCREEN_SKIRMISH;
		mm::modMenuState = 2;
		return 1;
	}

	// a1 = hotspot id: 3 = FIGHT, 5 = BACK
	int skirmishClicked(int a1, int, int, int)
	{
		Sound_PlayBankSample(0, 7, 255);
		if (a1 == 3)
		{
			readSkirmishSelection();
			if (skirmishArmy[0].empty() || skirmishArmy[1].empty() || skirmishMap >= (int)skirmishMaps.size())
				return 1;
			mm::modMenuNext = mm::NEXT_SKIRMISH_START;
		}
		else
		{
			mm::modMenuNext = mm::SCREEN_HUB;
		}
		mm::modMenuState = 2;
		Mouse_SetCursor(9);
		return 1;
	}

	void addSkirmishList(int list, const std::vector<std::string>& names, int index)
	{
		int* font_booksw = *(int**)0x526E28;
		int* font_books = *(int**)0x526D7C;
		int top = skirmishPanelTops[list];
		skirmishLists[list] = makeListItems(skirmishLists[list], names);
		addListCtrl_orig((int)mm::modMenuHandle, 202, top, skirmishListIds[list], 2304, 237, 86, (int)menubutSprite,
			0, 446, top + 2, 446, top + 62, (int)hilightSprite, 0, (int)font_booksw, (int)font_books,
			skirmishLists[list], index);
	}

	void buildScreen()
	{
		int* font = *(int**)0x526E3C; // g_FontMenu
		int* fontSmall = *(int**)0x526D84; // f_mensm.fnt
		if (!bookbutSprite)
			bookbutSprite = openSpriteFile_orig("[BOOKS]\\bookbut.spr");
		if (!menubutSprite)
			menubutSprite = openSpriteFile_orig("[BOOKS]\\Menubut.spr");
		if (!hilightSprite)
			hilightSprite = openSpriteFile_orig("[BOOKS]\\hilight.spr");
		// Built once per display mode (the dofix options can switch widescreen while the game runs)
		bool wide = wide_assets::isWidescreen();
		if (skirmishBackdrop.empty() || wide != skirmishBackdropWide)
		{
			skirmishBackdrop = buildBackdrop();
			skirmishBackdropWide = wide;
		}
		skirmishMaps = listMaps();
		skirmishArmies = listArmies();

		mm::modMenuHandle = createScene_orig(skirmishBackdrop.empty() ? "[PICTURES]\\mp_host.bmp" : skirmishBackdrop.c_str(), 0, 0);
		int w = getTextWidth_orig(font, "SKIRMISH");
		addLabel_orig(mm::modMenuHandle, 320 - w / 2, 40, 0, 0, font, "SKIRMISH");

		const char* titles[3] = { "YOUR ARMY", "COMPUTER ARMY", "SELECT BATTLE" };
		for (int list = 0; list < 3; ++list)
		{
			w = getTextWidth_orig(fontSmall, titles[list]);
			addLabel_orig(mm::modMenuHandle, 320 - w / 2, skirmishPanelTops[list] - 5, (__int16)(20 + list), 0, fontSmall, titles[list]);
		}

		// Army lists, filtered by the race buttons as in the multiplayer lobby
		for (int side = 0; side < 2; ++side)
		{
			std::vector<std::string> names;
			int index = 0;
			skirmishShown[side].clear();
			for (int i = 0; i < (int)skirmishArmies.size(); ++i)
			{
				const ArmyInfo& army = skirmishArmies[i];
				if (army.race != skirmishRace[side] && army.race <= 2)
					continue;
				if (army.path == skirmishArmy[side])
					index = (int)names.size();
				names.push_back(armyListText(army));
				skirmishShown[side].push_back(i);
			}
			skirmishArmy[side] = names.empty() ? "" : skirmishArmies[skirmishShown[side][index]].path;
			addSkirmishList(side, names, index);

			int top = skirmishPanelTops[side];
			for (int race = 0; race < 3; ++race)
			{
				__int16 id = raceButtonId(side, race);
				if (bookbutSprite)
					addSpriteWithEvt_orig(mm::modMenuHandle, 170, top + 2 + 30 * race, id, 0x6900, bookbutSprite, 0x45 + 3 * race, 2, 0,
						skirmishRaceClicked, skirmishRaceClicked, 0, 0, id);
				if (race == skirmishRace[side])
					Scene_SetElementState0(mm::modMenuHandle, id);
				else
					Scene_SetElementState1(mm::modMenuHandle, id);
			}
		}

		std::vector<std::string> mapNames;
		for (const MapInfo& map : skirmishMaps)
			mapNames.push_back(map.name);
		if (skirmishMap >= (int)mapNames.size())
			skirmishMap = 0;
		addSkirmishList(2, mapNames, skirmishMap);

		Result result = lastResult();
		if (result != RESULT_NONE)
		{
			const char* text = (result == RESULT_VICTORY) ? "LAST BATTLE: VICTORY"
				: (result == RESULT_DEFEAT) ? "LAST BATTLE: DEFEAT" : "LAST BATTLE: NO WINNER";
			w = getTextWidth_orig(fontSmall, text);
			addLabel_orig(mm::modMenuHandle, 320 - w / 2, 425, 23, 0, fontSmall, text);
		}

		// FIGHT and BACK as on the multiplayer lobby page
		int height = getFontHeight_orig(font);
		int fightWidth = getTextWidth_orig(font, "FIGHT");
		int backWidth = getTextWidth_orig(font, "BACK");
		int fightPos = (-40 - backWidth - fightWidth) / 2 + 320;
		int backPos = fightPos + fightWidth + 40;
		addLabel_orig(mm::modMenuHandle, fightPos, 470, 2, 0, font, "FIGHT");
		addLabel_orig(mm::modMenuHandle, backPos, 470, 4, 0, font, "BACK");
		addLabelEventHandler_orig(mm::modMenuHandle, fightPos, 470 - height, 3, 12288, fightWidth, height, 2,
			mm::modMenuHovered, skirmishClicked, 0, 0, 2);
		addLabelEventHandler_orig(mm::modMenuHandle, backPos, 470 - height, 5, 12288, backWidth, height, 2,
			mm::modMenuHovered, skirmishClicked, 0, 0, 4);
	}

	bool tickScreen()
	{
		int map = Scene_GetListSelection_orig(mm::modMenuHandle, skirmishListIds[2]);
		bool enabled = map >= 0 && map < (int)skirmishMaps.size() && skirmishMaps[map].playable;
		if (enabled)
		{
			Scene_EnableElement(mm::modMenuHandle, 2);
			Scene_EnableElement(mm::modMenuHandle, 3);
		}
		else
		{
			disableLabel_orig(mm::modMenuHandle, 2);
			disableLabel_orig(mm::modMenuHandle, 3);
		}
		return enabled;
	}

	bool startSelected()
	{
		const ArmyInfo* armies[2] = { nullptr, nullptr };
		for (const ArmyInfo& army : skirmishArmies)
		{
			for (int side = 0; side < 2; ++side)
			{
				if (army.path == skirmishArmy[side])
					armies[side] = &army;
			}
		}
		if (!armies[0] || !armies[1] || skirmishMap >= (int)skirmishMaps.size())
			return false;
		const MapInfo& map = skirmishMaps[skirmishMap];
		if (!map.playable)
			return false;
		return start(map, *armies[0], *armies[1]);
	}
}

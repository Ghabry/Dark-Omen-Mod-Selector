// Battle recording and replay for single-player battles.
//
// Recording (darkpatch.ini GameRecording=1): every campaign and skirmish battle is recorded into one .plr file in
// Replays\ of the game folder, or of the mod folder while a mod is active. The battle runs in a local
// Mind session in record mode, as with the game's logsingle option (which is not used): the Mind server
// writes the frame log (.plg, every command the player gave) beside the .plr. The .plr holds the battle,
// seed, campaign state, the army before the battle and per-tick tracks of the inputs that do not travel as
// commands (camera yaw, overhead view, local status changes) and of the battle RNG state. With
// RecordingDebug=1 it also holds the state of every regiment of both sides every 5 ticks and of every
// soldier every tick. When the session is closed after the battle the frame log is appended to the .plr
// and deleted.
//
// Replay (Mod Selector, REPLAY): restores the recorded army, seed and campaign state, starts the battle
// through runtimeLoop state 0xe and opens the local Mind session in replay mode 2 on the frame log, which
// is copied out of the .plr into the temp folder. The tracks
// are fed back, local commands are dropped, the RNG state is compared every tick and, when recorded, the
// regiment states every 5 ticks (desync check, naming the first regiment and field that differ).
// When the battle ends the REPLAY screen opens again. F8 and F7 change the replay speed, F9 stops the replay.

#include "header.h"
#include "replay.h"
#include "skirmish.h"
#include "runtime_loop.h"
#include "detour.h"
#include "functions.h"
#include "modmenu.h"
#include "battle_text.h"
#include <cstdio>
#include <cstring>
#include <algorithm>

namespace replay
{
	using darkomen::detour::trace;

	DATA(g_RuntimeLoopState, int, 0x4D69D0);
	DATA(g_StartBattleRequest, int, 0x4D69D8);
	DATA(g_ReturnToMenu, int, 0x4D69DC);
	DATA(g_SceneQuit, int, 0x4D69B8);
	DATA(g_MenuMusicStarted, int, 0x4D69C4);
	DATA(g_TutorialMode, int, 0x4D697C);
	DATA(g_IsSinglePlayer, int, 0x526DF0);
	DATA(g_BattleName, char*, 0x526DE0); // set by the WHMTG Battle command
	DATA(g_BattleBackdropIndex, int, 0x526DD8);
	DATA(g_Army, BYTE*, 0x526D90);
	DATA(g_ArmyRegiments, BYTE*, 0x526E30);
	DATA(g_ArmyRegimentCount, int, 0x526E48);
	DATA(g_CampaignArmyRegs, BYTE*, 0x4D68D8);
	DATA(g_CampaignBattleSeed, int, 0x526DAC);
	DATA(g_NetLog_logsingle, int, 0x4D5E74);
	DATA(g_NetOffline, int, 0x4D5E50);
	DATA(g_NetInLobby, int, 0x4D5E58);
	DATA(g_NetBattleRunning, int, 0x4D5E40);
	DATA(g_NetBattleContinues, int, 0x4D5E4C);
	DATA(g_NetCurrentTick, int, 0x4D5E70);
	DATA(g_BattleInputActive, int, 0x4E33EC);
	DATA(g_BattleRandSeed, DWORD, 0x567E4C);
	DATA(g_BattleUnits, BYTE*, 0x567D94);
	DATA(g_BattleUnitCapacity, int, 0x567D98);
	DATA(g_Soldiers, BYTE*, 0x567DA4);
	DATA(g_SoldiersCapacity, int, 0x567DA8);
	DATA(g_MindServerFrame, int, 0x4F7540);
	DATA(g_MindClientLastFrame, int, 0x4F7550);
	DATA(g_MindClientTick, int, 0x4F7554);
	DATA(g_MindSessionOpen, int, 0x4F7560);
	DATA(g_MindUseDirectPlay, int, 0x4F7568);
	DATA(g_MindServerSpeed, int, 0x4F7598);       // server ticks per elapsed tick, 1 normally
	DATA(g_MindClientLastTickMs, DWORD, 0x4F755C); // GetTickCount of the last client tick step

	BYTE* const g_KeyState = (BYTE*)0x568BD0;
	BYTE* const g_CampaignArmyHeader = (BYTE*)0x5021D0;
	DWORD* const g_WHMTG_vars = (DWORD*)0x537FF0;

	const int dikFastForward = 0x42; // F8 is not used by the battle input, the HUD keys or the cheats
	const int dikSlowDown = 0x41;    // F7, also unused by the game
	const int dikAbort = 0x43;       // F9, also unused by the game
	const int maxSpeed = 16;
	const DWORD armHeaderSize = 0xC0;
	const DWORD armRegimentSize = 0xBC;
	const int whmtgVarCount = 24;
	const int noTick = (int)0x80000001;  // never a client tick, they start at -1
	const int msPerTick = 66;            // MindNet_Client_RunTicks steps one tick per 66 ms
	const int unitStateInterval = 5;     // ticks between two regiment state records, one server frame
	const DWORD battleUnitSize = 0x628;
	const DWORD soldierSize = 0x80;
	const int maxSoldiersPerUnit = 32;
	const DWORD plrVersion = 2;          // version 1 files (UNITS track always present) are still read

	FUNC(Camera_GetYaw512, 0x427EC0, int, __cdecl, ());
	FUNC(View_TestFlag, 0x4556B0, int, __cdecl, (int flag));
	FUNC(HUD_InputTick, 0x45BBA0, void, __cdecl, ());
	FUNC(getGameStatus, 0x455640, short, __cdecl, ());
	FUNC(setGameStatus, 0x4555F0, void, __cdecl, (int status));
	FUNC(NetLog_StartSinglePlayerLog, 0x423490, int, __cdecl, (char* plg, char* plh, char* name));
	FUNC(MindNet_OpenLocalSession, 0x49C60F, int, __cdecl, (const char* name));
	FUNC(MindNet_OpenServer, 0x49CB0B, int, __cdecl, (int mode, const char* path));
	FUNC(MindNet_CreateClient, 0x49D03D, int, __cdecl, (const char* name));
	FUNC(MindNet_CloseSession, 0x49C6D8, int, __cdecl, ());
	FUNC(Net_CloseSession, 0x4236A0, void, __cdecl, ());
	FUNC(MindRand_GetSeeds, 0x4A0E20, void, __cdecl, (DWORD* a, DWORD* b));
	FUNC(MindRand_SetSeeds, 0x4A0E05, void, __cdecl, (DWORD a, DWORD b));
	FUNC(Battle_FreeAll, 0x471A50, void, __cdecl, ());
	FUNC(MP_FreeKeptBattleArmies, 0x4284A0, void, __cdecl, ());
	FUNC(HUD_SetSelectedUnit, 0x45B600, void, __cdecl, (void* unit));
	FUNC(HUD_RefreshButtons, 0x45D4B0, void, __cdecl, ());
	FUNC(Battle_RequestExit, 0x42A1C0, void, __cdecl, (int battleOver));
	FUNC(Scene3D_CloseIfOpen, 0x422C10, int, __cdecl, ());
	FUNC(Music_FadeOut, 0x41C670, void, __cdecl, ());
	FUNC(Sound_StopAllVoices, 0x41C640, void, __cdecl, ());
	FUNC(clearinput, 0x4820B0, void, __cdecl, ());

	typedef void (__cdecl *SendGameCommand_t)(void* data, int len);
	typedef int (__cdecl *NoArgs_t)();
	SendGameCommand_t MindNet_SendGameCommand_orig = (SendGameCommand_t)0x49DB52;
	NoArgs_t const Net_OnHistoryFull_orig = (NoArgs_t)0x4242A0;

	// Patch sites
	const DWORD logsingleJump = 0x4295AA;    // runtimeLoop state 0xe: JZ +0x11 over the log start when logsingle = 0
	const DWORD startLogCall = 0x4295B5;     // runtimeLoop state 0xe: CALL NetLog_StartSinglePlayerLog
	const DWORD yawCall = 0x4556D8;          // Battle_ProcessCommands: CALL Camera_GetYaw512
	const DWORD hudTickCall = 0x455904;      // Battle_ProcessCommands: CALL HUD_InputTick
	const DWORD overheadGateCall = 0x455920; // Battle_ProcessCommands: CALL View_TestFlag(0x40)
	const DWORD historyFullImm = 0x4232DF;   // Net_Init: MOV [ESP+0x44], Net_OnHistoryFull

#pragma pack(push, 1)
	// .plr file: PlrHeader, army (armyBytes), tracks up to plgOffset, frame log (plgSize bytes) at the end
	struct PlrHeader
	{
		char magic[4];          // "DOPR"
		DWORD version;          // 1
		DWORD headerSize;       // sizeof(PlrHeader)
		char battle[64];        // WHMTG battle name, e.g. "B1_04"
		char date[32];          // local time "2026-12-03 19:41:05"
		char mod[64];           // mod folder, "" for the original game
		int backdrop;           // g_BattleBackdropIndex
		DWORD seed;             // battle seed, MindRand seed A after the battle load
		int campaignSeedBefore; // g_CampaignBattleSeed before the battle start, -1 = not drawn yet
		DWORD whmtgVars[whmtgVarCount];
		int tutorialMode;
		DWORD regimentCount;
		DWORD armyBytes;        // 0xc0 + regimentCount * 0xbc, follows the header
		DWORD plgOffset;        // file offset of the frame log, 0 while the recording is not finished
		DWORD plgSize;
		int lastTick;           // last recorded tick, as in TRACK_END
		DWORD finalSeed;        // final g_BattleRandSeed, as in TRACK_END
		DWORD skirmishBytes;    // size of the SkirmishBlock after the army, 0 for a campaign battle
		DWORD trackFlags;       // PLR_HAS_UNITS / PLR_HAS_SOLDIERS, version 2 on (version 1 files always have UNITS)
		DWORD reserved[2];
	};

	// Skirmish battles: the multiplayer map and the computer army follow the player army. The CTL is the
	// one built into the DLL.
	struct SkirmishBlock
	{
		char scene[64];         // map scene, e.g. "B1_04\mb1_04"
		DWORD enemyBytes;       // ARM file image of the computer army, follows this block
	};

	struct TrackRec
	{
		int tick;               // g_NetCurrentTick of the Battle_ProcessCommands call
		WORD kind;
		WORD value;
		DWORD data;
	};

	// One regiment in a TRACK_UNITS record, copied from its BattleUnit (Documentation/Dark Omen/battle-unit.md)
	struct UnitState
	{
		WORD uid;               // +0x24 unique_id
		BYTE alignment;         // +0x86 rf.alignment, side in bit 7
		BYTE alive;             // +0x88 rf.active_units
		int posX;               // +0xe0 16.16
		int posY;               // +0xe4 16.16
		WORD facing;            // +0xea 0..511
		WORD flags2;            // +0xc8 movement state
		DWORD flags0;           // +0xc0
		DWORD flags1;           // +0xc4
		short curFunc;          // +0x4a6 CTL function
		short ip;               // +0x4a8 CTL ip
		short retreatCounter;   // +0x58c
		short soldiersRemoved;  // +0x580
	};

	// One soldier in a TRACK_SOLDIERS record, copied from its Soldier record (Documentation/Dark Omen/battle-unit.md)
	struct SoldierState
	{
		WORD uid;               // unique_id of the owner unit
		WORD soldier;           // index in g_Soldiers, stays the same for the soldier's whole life
		BYTE index;             // +0x1f position in the unit's soldier_idx list
		BYTE slot;              // +0x1e formation slot
		WORD facing;            // +0x62 anim.facing
		int posX;               // +0x08 16.16, relative to the unit centre
		int posY;               // +0x0c
		DWORD flags;            // +0x00
		WORD partnerUid;        // unit of the melee partner (+0x48), 0xFFFF without one
		BYTE partnerIndex;      // +0x1f of the partner, 0xFF without one
		BYTE anim;              // +0x68 anim id
		WORD pc;                // +0x6a anim pc
		short speed;            // +0x30
		BYTE damage;            // +0x54, 255 or more is stored as 255
		BYTE actionState;       // +0x5a low byte
		short deathTimer;       // +0x5c
	};
#pragma pack(pop)

	static_assert(sizeof(PlrHeader) == 0x144, "PlrHeader is a file format");
	static_assert(sizeof(UnitState) == 32, "UnitState must stay 32 bytes, it is a file format");
	static_assert(sizeof(SoldierState) == 32, "SoldierState must stay 32 bytes, it is a file format");

	// Map item slots whose "landed" flag was cleared by drawing since the last tick (TRACK_ITEMSEEN)
	const int mapItemCount = 30;
	bool itemSeenPending[mapItemCount];

	// PlrHeader.trackFlags
	const DWORD PLR_HAS_UNITS = 1;     // TRACK_UNITS every 5th tick
	const DWORD PLR_HAS_SOLDIERS = 2;  // TRACK_SOLDIERS every tick

	enum
	{
		TRACK_YAW = 1,       // value = camera yaw sample, written when it changes
		TRACK_OVERHEAD = 2,  // value = 1 while the overhead map pauses the simulation, written on change
		TRACK_SEED = 3,      // data = g_BattleRandSeed at the start of the tick, every tick
		TRACK_STATUS = 4,    // value = game status set by local HUD input in this tick
		TRACK_UNITS = 5,     // value = n, data = n * sizeof(UnitState); n UnitState follow. Every 5th tick, debug recording only.
		TRACK_SOLDIERS = 6,  // value = n, data = n * sizeof(SoldierState); n SoldierState follow. Every tick, debug recording only.
		TRACK_ITEMSEEN = 7,  // value = map item slot whose "landed" flag the drawing cleared before this tick
		TRACK_END = 0xFFFF   // tick = last tick, data = final g_BattleRandSeed
	};

	// Campaign state at the start of the battle, written into the .plr
	struct Snapshot
	{
		bool valid = false;
		std::string battle;
		int backdrop = 0;
		int campaignSeed = 0;
		DWORD vars[whmtgVarCount];
		int tutorialMode = 0;
		std::vector<BYTE> army;
		DWORD regimentCount = 0;
		std::vector<BYTE> skirmish; // SkirmishBlock and computer army, empty for a campaign battle
	};

	struct Recorder
	{
		bool active = false;
		bool session = false;  // our log session is open and must be closed after the battle
		bool merge = false;    // tracks closed, the frame log is appended once the session is closed
		bool debug = false;    // UNITS and SOLDIERS tracks are written
		HANDLE file = INVALID_HANDLE_VALUE;
		std::string base;
		PlrHeader header;
		std::vector<TrackRec> buffer;
		int lastYaw = -1;
		int lastOverhead = 0;
		int lastTick = 0;
	};

	struct Player
	{
		bool pending = false;   // startReplay done, waiting for the log start of state 0xe
		bool inReplay = false;  // campaign state swapped, from startReplay to finishReplay
		bool session = false;   // replay session open, the tracks are fed
		bool desync = false;
		bool endShown = false;
		int desyncTick = 0;
		std::string plgPath;
		bool tempPlg = false;   // plgPath is our copy in the temp folder, deleted after the replay
		std::string battle;
		PlrHeader header;
		std::vector<TrackRec> yaw, overhead, seed, status, itemSeen;
		std::vector<TrackRec> units;     // TRACK_UNITS headers, data = offset into unitStates
		std::vector<UnitState> unitStates;
		size_t nextUnits = 0;
		bool unitDesync = false;
		size_t nextYaw = 0, nextOverhead = 0, nextSeed = 0, nextStatus = 0, nextItemSeen = 0;
		int endTick = 0;
		DWORD endSeed = 0;
		int speed = 1;
		DWORD prevMs = 0;
		bool keyWasDown = false;
		bool slowKeyWasDown = false;
		bool abortKeyWasDown = false;
		bool battleFrozen = false; // a recorded pause or overhead map freezes the battle
	};

	struct SavedCampaign
	{
		BYTE* army;
		BYTE* armyRegiments;
		BYTE* campaignArmyRegs;
		int regimentCount;
		BYTE header[armHeaderSize];
		int campaignSeed;
		DWORD vars[whmtgVarCount];
		int tutorialMode;
		int isSinglePlayer;
		char* battleName;
		int backdrop;
		BYTE* replayRegs;   // our GlobalAlloc block
	};

	Snapshot snapshot;
	Recorder recorder;
	Player player;
	SavedCampaign saved;
	char battleName[64];
	bool recordingEnabled = false;
	bool recordingDebug = false;
	bool loaded = false;
	std::string lastResult;  // shown on the REPLAY screen

	bool patchCall(DWORD site, void* hook, DWORD expected)
	{
		BYTE* p = (BYTE*)site;
		if (p[0] != 0xE8 || site + 5 + *(DWORD*)(p + 1) != expected)
		{
			trace("Replay: unexpected code at %08X, hook skipped", site);
			return false;
		}
		HOOK_CALL(hook, site);
		return true;
	}

	// Replays\ in the game folder, or in the mod folder while a mod is active. Our file calls bypass the
	// mod redirection of the CreateFileA hook, so the mod folder is chosen here.
	std::string replayDir()
	{
		namespace mm = darkomen::modmenu;
		if (mm::darkomenPath.empty())
			return std::string();
		return mm::redirectToMod(mm::darkomenPath + "\\Replays");
	}

	std::string sanitize(const char* s)
	{
		std::string out;
		for (; s && *s; ++s)
		{
			char c = *s;
			bool keep = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-';
			out += keep ? c : '_';
		}
		return out.empty() ? std::string("battle") : out;
	}

	HANDLE openRead(const std::string& path)
	{
		return createFile_orig(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	}

	bool readAll(const std::string& path, std::vector<BYTE>& out)
	{
		HANDLE h = openRead(path);
		if (h == INVALID_HANDLE_VALUE)
			return false;
		DWORD size = GetFileSize(h, NULL);
		DWORD got = 0;
		bool ok = false;
		if (size != INVALID_FILE_SIZE)
		{
			out.resize(size);
			ok = size == 0 || (ReadFile(h, &out[0], size, &got, NULL) && got == size);
		}
		CloseHandle(h);
		return ok;
	}

	// Battle chat line. Outside a running net battle the message would go to the multiplayer lobby list.
	void message(const char* text)
	{
		trace("Replay: %s", text);
		battle_text::flash(text);
	}

	// Recording

	// Called in runtimeLoop state 0xe before the battle load: the campaign state the battle starts from
	void takeSnapshot()
	{
		snapshot.valid = true;
		snapshot.battle = g_BattleName ? g_BattleName : "";
		snapshot.backdrop = g_BattleBackdropIndex;
		snapshot.campaignSeed = g_CampaignBattleSeed;
		memcpy(snapshot.vars, g_WHMTG_vars, sizeof(snapshot.vars));
		snapshot.tutorialMode = g_TutorialMode;
		snapshot.regimentCount = g_ArmyRegimentCount > 0 ? (DWORD)g_ArmyRegimentCount : 0;
		snapshot.army.assign(armHeaderSize + snapshot.regimentCount * armRegimentSize, 0);
		if (g_Army)
			memcpy(&snapshot.army[0], g_Army, armHeaderSize);
		if (g_ArmyRegiments && snapshot.regimentCount)
			memcpy(&snapshot.army[armHeaderSize], g_ArmyRegiments, snapshot.regimentCount * armRegimentSize);

		snapshot.skirmish.clear();
		std::string scene, enemyPath;
		std::vector<BYTE> enemy;
		if (skirmish::currentBattle(scene, enemyPath))
		{
			if (readAll(enemyPath, enemy) && enemy.size() >= armHeaderSize && scene.size() < 64)
			{
				SkirmishBlock b;
				memset(&b, 0, sizeof(b));
				strcpy(b.scene, scene.c_str());
				b.enemyBytes = (DWORD)enemy.size();
				snapshot.skirmish.resize(sizeof(b) + enemy.size());
				memcpy(&snapshot.skirmish[0], &b, sizeof(b));
				memcpy(&snapshot.skirmish[sizeof(b)], &enemy[0], enemy.size());
			}
			else
			{
				trace("Replay: cannot read the computer army %s, skirmish not recorded", enemyPath.c_str());
				snapshot.valid = false;
			}
		}
	}

	void flushTracks()
	{
		if (recorder.file == INVALID_HANDLE_VALUE || recorder.buffer.empty())
			return;
		DWORD written = 0;
		WriteFile(recorder.file, &recorder.buffer[0], (DWORD)(recorder.buffer.size() * sizeof(TrackRec)), &written, NULL);
		recorder.buffer.clear();
	}

	void addTrack(int tick, WORD kind, WORD value, DWORD data)
	{
		TrackRec r;
		r.tick = tick;
		r.kind = kind;
		r.value = value;
		r.data = data;
		recorder.buffer.push_back(r);
		if (tick != noTick)
			recorder.lastTick = tick;
		if (recorder.buffer.size() >= 256)
			flushTracks();
	}

	// Every used BattleUnit slot, both sides and furniture, in slot order
	void collectUnits(std::vector<UnitState>& out)
	{
		out.clear();
		BYTE* units = g_BattleUnits;
		if (!units)
			return;
		for (int i = 0; i < g_BattleUnitCapacity; ++i)
		{
			const BYTE* u = units + i * battleUnitSize;
			DWORD flags0 = *(const DWORD*)(u + 0xC0);
			if (!(flags0 & 1))
				continue;
			UnitState st;
			st.uid = (WORD)*(const DWORD*)(u + 0x24);
			st.alignment = u[0x86];
			st.alive = u[0x88];
			st.posX = *(const int*)(u + 0xE0);
			st.posY = *(const int*)(u + 0xE4);
			st.facing = *(const WORD*)(u + 0xEA);
			st.flags2 = *(const WORD*)(u + 0xC8);
			st.flags0 = flags0;
			st.flags1 = *(const DWORD*)(u + 0xC4);
			st.curFunc = *(const short*)(u + 0x4A6);
			st.ip = *(const short*)(u + 0x4A8);
			st.retreatCounter = *(const short*)(u + 0x58C);
			st.soldiersRemoved = *(const short*)(u + 0x580);
			out.push_back(st);
		}
	}

	// The unit records are written straight after the buffered tracks, so the file stays in tick order
	void addUnitsTrack(int tick)
	{
		static std::vector<UnitState> units;
		collectUnits(units);
		addTrack(tick, TRACK_UNITS, (WORD)units.size(), (DWORD)(units.size() * sizeof(UnitState)));
		flushTracks();
		if (!units.empty())
		{
			DWORD written = 0;
			WriteFile(recorder.file, &units[0], (DWORD)(units.size() * sizeof(UnitState)), &written, NULL);
		}
	}

	// Unique id of the unit in a BattleUnit slot, 0xFFFF for a slot out of range
	WORD unitUid(int slot)
	{
		if (!g_BattleUnits || slot < 0 || slot >= g_BattleUnitCapacity)
			return 0xFFFF;
		return (WORD)*(const DWORD*)(g_BattleUnits + slot * battleUnitSize + 0x24);
	}

	// The soldiers in the soldier_idx list of every used BattleUnit slot, in slot order, then list order
	void collectSoldiers(std::vector<SoldierState>& out)
	{
		out.clear();
		BYTE* units = g_BattleUnits;
		BYTE* soldiers = g_Soldiers;
		if (!units || !soldiers)
			return;
		for (int i = 0; i < g_BattleUnitCapacity; ++i)
		{
			const BYTE* u = units + i * battleUnitSize;
			if (!(*(const DWORD*)(u + 0xC0) & 1))
				continue;
			int count = u[0x88];
			if (count > maxSoldiersPerUnit)
				count = maxSoldiersPerUnit;
			const short* list = (const short*)(u + 0x518);
			for (int k = 0; k < count; ++k)
			{
				int idx = list[k];
				if (idx < 0 || idx >= g_SoldiersCapacity)
					continue;
				const BYTE* s = soldiers + idx * soldierSize;
				SoldierState st;
				st.uid = (WORD)*(const DWORD*)(u + 0x24);
				st.soldier = (WORD)idx;
				st.index = s[0x1F];
				st.slot = s[0x1E];
				st.facing = *(const WORD*)(s + 0x62);
				st.posX = *(const int*)(s + 0x08);
				st.posY = *(const int*)(s + 0x0C);
				st.flags = *(const DWORD*)s;
				st.partnerUid = 0xFFFF;
				st.partnerIndex = 0xFF;
				const BYTE* partner = *(const BYTE* const*)(s + 0x48);
				DWORD end = (DWORD)g_SoldiersCapacity * soldierSize;
				if (partner >= soldiers && (DWORD)(partner - soldiers) < end && (DWORD)(partner - soldiers) % soldierSize == 0)
				{
					st.partnerUid = unitUid(*(const short*)(partner + 0x3E));
					st.partnerIndex = partner[0x1F];
				}
				st.anim = (BYTE)*(const short*)(s + 0x68);
				st.pc = *(const WORD*)(s + 0x6A);
				st.speed = *(const short*)(s + 0x30);
				short damage = *(const short*)(s + 0x54);
				st.damage = (BYTE)(damage < 0 ? 0 : damage > 255 ? 255 : damage);
				st.actionState = s[0x5A];
				st.deathTimer = *(const short*)(s + 0x5C);
				out.push_back(st);
			}
		}
	}

	void addSoldiersTrack(int tick)
	{
		static std::vector<SoldierState> soldiers;
		collectSoldiers(soldiers);
		addTrack(tick, TRACK_SOLDIERS, (WORD)soldiers.size(), (DWORD)(soldiers.size() * sizeof(SoldierState)));
		flushTracks();
		if (!soldiers.empty())
		{
			DWORD written = 0;
			WriteFile(recorder.file, &soldiers[0], (DWORD)(soldiers.size() * sizeof(SoldierState)), &written, NULL);
		}
	}

	bool beginRecording(const std::string& base, DWORD seed)
	{
		std::string path = base + ".plr";
		recorder.file = createFile_orig(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
		if (recorder.file == INVALID_HANDLE_VALUE)
		{
			trace("Replay: cannot create %s", path.c_str());
			return false;
		}

		SYSTEMTIME st;
		GetLocalTime(&st);
		PlrHeader h;
		memset(&h, 0, sizeof(h));
		memcpy(h.magic, "DOPR", 4);
		h.version = plrVersion;
		h.headerSize = sizeof(PlrHeader);
		strncpy(h.battle, snapshot.battle.c_str(), sizeof(h.battle) - 1);
		snprintf(h.date, sizeof(h.date), "%04d-%02d-%02d %02d:%02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
		strncpy(h.mod, darkomen::modmenu::currentMod.c_str(), sizeof(h.mod) - 1);
		h.backdrop = snapshot.backdrop;
		h.seed = seed;
		h.campaignSeedBefore = snapshot.campaignSeed;
		memcpy(h.whmtgVars, snapshot.vars, sizeof(h.whmtgVars));
		h.tutorialMode = snapshot.tutorialMode;
		h.regimentCount = snapshot.regimentCount;
		h.armyBytes = (DWORD)snapshot.army.size();
		h.skirmishBytes = (DWORD)snapshot.skirmish.size();
		h.trackFlags = recordingDebug ? PLR_HAS_UNITS | PLR_HAS_SOLDIERS : 0;

		DWORD written = 0;
		WriteFile(recorder.file, &h, sizeof(h), &written, NULL);
		WriteFile(recorder.file, &snapshot.army[0], h.armyBytes, &written, NULL);
		if (h.skirmishBytes)
			WriteFile(recorder.file, &snapshot.skirmish[0], h.skirmishBytes, &written, NULL);

		recorder.active = true;
		recorder.merge = false;
		recorder.debug = recordingDebug;
		recorder.base = base;
		recorder.header = h;
		recorder.buffer.clear();
		recorder.lastYaw = -1;
		recorder.lastOverhead = 0;
		recorder.lastTick = 0;
		memset(itemSeenPending, 0, sizeof(itemSeenPending));
		trace("Replay: recording %s (battle %s, seed %08X, %u regiments%s)", base.c_str(), h.battle, seed, h.regimentCount,
			recorder.debug ? ", debug tracks" : "");
		return true;
	}

	void endRecording()
	{
		if (!recorder.active)
			return;
		addTrack(recorder.lastTick, TRACK_END, 0, g_BattleRandSeed);
		flushTracks();
		CloseHandle(recorder.file);
		recorder.file = INVALID_HANDLE_VALUE;
		recorder.active = false;
		recorder.merge = true;
		recorder.header.lastTick = recorder.lastTick;
		recorder.header.finalSeed = g_BattleRandSeed;
		snapshot.valid = false;
		trace("Replay: tracks closed, last tick %d, final seed %08X", recorder.lastTick, g_BattleRandSeed);
	}

	// Appends the frame log to the .plr and deletes it. Only after MindNet_CloseServer, which writes the
	// rest of the frame history and closes the log. Without a frame log the files stay as they are and the
	// recording is listed as not finished.
	void mergeRecording()
	{
		recorder.merge = false;
		std::string plgPath = recorder.base + ".plg";
		std::vector<BYTE> plg;
		if (!readAll(plgPath, plg) || plg.empty())
		{
			trace("Replay: %s missing or empty, recording not finished", plgPath.c_str());
			return;
		}
		std::string path = recorder.base + ".plr";
		HANDLE h = createFile_orig(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
		if (h == INVALID_HANDLE_VALUE)
		{
			trace("Replay: cannot open %s to add the frame log", path.c_str());
			return;
		}
		DWORD end = SetFilePointer(h, 0, NULL, FILE_END);
		DWORD written = 0;
		bool ok = end != INVALID_SET_FILE_POINTER && WriteFile(h, &plg[0], (DWORD)plg.size(), &written, NULL) && written == plg.size();
		if (ok)
		{
			recorder.header.plgOffset = end;
			recorder.header.plgSize = (DWORD)plg.size();
			ok = SetFilePointer(h, 0, NULL, FILE_BEGIN) == 0 && WriteFile(h, &recorder.header, sizeof(PlrHeader), &written, NULL)
				&& written == sizeof(PlrHeader);
		}
		if (!ok)
		{
			// Cut off a partly written frame log, the .plg stays
			SetFilePointer(h, end, NULL, FILE_BEGIN);
			SetEndOfFile(h);
		}
		CloseHandle(h);
		if (ok)
			deleteFile_orig(plgPath.c_str());
		trace("Replay: %s %s", path.c_str(), ok ? "finished" : "not finished, frame log kept beside it");
	}

	// Same as NetLog_StartSinglePlayerLog without its .plh file. mode 1 writes the frame log, 2 reads it.
	bool openLocalSession(int mode, const char* plgPath)
	{
		if (!MindNet_OpenLocalSession("Single Player"))
			return false;
		if (!MindNet_OpenServer(mode, plgPath) || !MindNet_CreateClient("Single Player"))
		{
			MindNet_CloseSession();
			return false;
		}
		g_NetOffline = 0;
		g_NetInLobby = 0;
		g_NetBattleRunning = 1;
		g_NetCurrentTick = noTick; // the first client tick is not skipped as a repeated tick
		return true;
	}

	int openReplaySession();

	// Replaces the NetLog_StartSinglePlayerLog call of runtimeLoop state 0xe, after the battle load.
	// The logsingle test in front of the call is removed: this hook decides.
	int __cdecl startLogHook(char* plg, char* plh, char* name)
	{
		if (player.pending)
		{
			player.pending = false;
			return openReplaySession();
		}
		if (!recordingEnabled)
			return g_NetLog_logsingle ? NetLog_StartSinglePlayerLog(plg, plh, name) : 0;

		if (!snapshot.valid)
		{
			trace("Replay: no snapshot before the battle, using the army after the load");
			takeSnapshot();
			if (!snapshot.valid)
				return g_NetLog_logsingle ? NetLog_StartSinglePlayerLog(plg, plh, name) : 0;
		}

		// The battle was loaded offline before this call, so Battle_InitRandSeed took
		// g_CampaignBattleSeed and copied it into MindRand seed A
		DWORD seedA = 0, seedB = 0;
		MindRand_GetSeeds(&seedA, &seedB);

		SYSTEMTIME st;
		GetLocalTime(&st);
		char stamp[32];
		snprintf(stamp, sizeof(stamp), "%04d%02d%02d_%02d%02d%02d_", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
		std::string dir = replayDir();
		std::string base = dir + "\\" + stamp + sanitize(snapshot.battle.c_str());
		std::string plgPath = base + ".plg";

		if (dir.empty() || plgPath.size() >= MAX_PATH
			|| (!CreateDirectoryA(dir.c_str(), NULL) && GetLastError() != ERROR_ALREADY_EXISTS))
		{
			trace("Replay: Replays folder unusable (%s), battle not recorded", dir.c_str());
			return 0;
		}
		if (!openLocalSession(1, plgPath.c_str()))
		{
			trace("Replay: cannot open the local session, battle not recorded");
			return 0;
		}
		recorder.session = true;
		beginRecording(base, seedA);
		return 1;
	}

	// Net_OnHistoryFull (Mind callback 16) resets the frames and the log when fewer than 2 players are in
	// the session, which is always the case in the local single-player session. Then the battle tick
	// restarts every 540 frames (about 3 minutes) and the log only keeps the last part.
	int __cdecl historyFullHook()
	{
		if (g_MindSessionOpen && g_MindUseDirectPlay == 0)
			return 1; // local session: mode 1 appends 270 frames to the log, mode 2 drops the oldest
		return Net_OnHistoryFull_orig();
	}

	// Replay

	void loadTracks(const BYTE* p, size_t n)
	{
		player.yaw.clear();
		player.overhead.clear();
		player.seed.clear();
		player.status.clear();
		player.itemSeen.clear();
		player.units.clear();
		player.unitStates.clear();
		player.endTick = 0;
		player.endSeed = 0;
		for (size_t off = 0; off + sizeof(TrackRec) <= n; off += sizeof(TrackRec))
		{
			TrackRec r;
			memcpy(&r, p + off, sizeof(r));
			switch (r.kind)
			{
				case TRACK_YAW:
					player.yaw.push_back(r);
					break;
				case TRACK_OVERHEAD:
					player.overhead.push_back(r);
					break;
				case TRACK_SEED:
					player.seed.push_back(r);
					break;
				case TRACK_STATUS:
					player.status.push_back(r);
					break;
				case TRACK_ITEMSEEN:
					player.itemSeen.push_back(r);
					break;
				case TRACK_UNITS:
				{
					size_t bytes = (size_t)r.value * sizeof(UnitState);
					if (r.data != bytes || off + sizeof(TrackRec) + bytes > n)
						return; // truncated file: the rest cannot be parsed
					r.data = (DWORD)player.unitStates.size();
					player.units.push_back(r);
					player.unitStates.resize(player.unitStates.size() + r.value);
					if (bytes)
						memcpy(&player.unitStates[r.data], p + off + sizeof(TrackRec), bytes);
					off += bytes;
					break;
				}
				case TRACK_SOLDIERS:
				{
					// Only read by the simulator tools, skipped here
					size_t bytes = (size_t)r.value * sizeof(SoldierState);
					if (r.data != bytes || off + sizeof(TrackRec) + bytes > n)
						return;
					off += bytes;
					break;
				}
				case TRACK_END:
					player.endTick = r.tick;
					player.endSeed = r.data;
					break;
			}
		}
		player.nextYaw = player.nextOverhead = player.nextSeed = player.nextStatus = player.nextUnits = player.nextItemSeen = 0;
	}

	// The last record with tick <= t, records are in tick order
	const TrackRec* lastAtOrBefore(const std::vector<TrackRec>& v, size_t& i, int t)
	{
		while (i + 1 < v.size() && v[i + 1].tick <= t)
			++i;
		if (v.empty() || v[i].tick > t)
			return nullptr;
		return &v[i];
	}

	void saveCampaign()
	{
		saved.army = g_Army;
		saved.armyRegiments = g_ArmyRegiments;
		saved.campaignArmyRegs = g_CampaignArmyRegs;
		saved.regimentCount = g_ArmyRegimentCount;
		memcpy(saved.header, g_CampaignArmyHeader, armHeaderSize);
		saved.campaignSeed = g_CampaignBattleSeed;
		memcpy(saved.vars, g_WHMTG_vars, sizeof(saved.vars));
		saved.tutorialMode = g_TutorialMode;
		saved.isSinglePlayer = g_IsSinglePlayer;
		saved.battleName = g_BattleName;
		saved.backdrop = g_BattleBackdropIndex;
		saved.replayRegs = nullptr;
	}

	void restoreCampaign()
	{
		g_Army = saved.army;
		g_ArmyRegiments = saved.armyRegiments;
		g_CampaignArmyRegs = saved.campaignArmyRegs;
		g_ArmyRegimentCount = saved.regimentCount;
		memcpy(g_CampaignArmyHeader, saved.header, armHeaderSize);
		g_CampaignBattleSeed = saved.campaignSeed;
		memcpy(g_WHMTG_vars, saved.vars, sizeof(saved.vars));
		g_TutorialMode = saved.tutorialMode;
		g_IsSinglePlayer = saved.isSinglePlayer;
		g_BattleName = saved.battleName;
		g_BattleBackdropIndex = saved.backdrop;
		if (saved.replayRegs)
			GlobalFree(saved.replayRegs);
		saved.replayRegs = nullptr;
	}

	bool startReplay(const RecordingInfo& rec)
	{
		if (player.inReplay || recorder.active || skirmish::isActive())
			return false;

		std::vector<BYTE> data;
		if (!readAll(rec.base + ".plr", data) || data.size() < sizeof(PlrHeader))
		{
			trace("Replay: cannot read %s.plr", rec.base.c_str());
			return false;
		}
		PlrHeader h;
		memcpy(&h, &data[0], sizeof(h));
		size_t skirmishOffset = h.headerSize + h.armyBytes;
		size_t trackOffset = skirmishOffset + h.skirmishBytes;
		size_t trackEnd = h.plgSize ? h.plgOffset : data.size();
		if (memcmp(h.magic, "DOPR", 4) != 0 || h.version < 1 || h.version > plrVersion || h.headerSize != sizeof(PlrHeader) || h.regimentCount > 64
			|| h.armyBytes != armHeaderSize + h.regimentCount * armRegimentSize || data.size() < trackOffset
			|| trackEnd < trackOffset || (h.plgSize && (size_t)h.plgOffset + h.plgSize > data.size()))
		{
			trace("Replay: %s.plr has a bad header", rec.base.c_str());
			return false;
		}
		SkirmishBlock sk;
		memset(&sk, 0, sizeof(sk));
		if (h.skirmishBytes)
		{
			memcpy(&sk, &data[skirmishOffset], h.skirmishBytes < sizeof(sk) ? h.skirmishBytes : sizeof(sk));
			sk.scene[sizeof(sk.scene) - 1] = '\0';
			if (h.skirmishBytes < sizeof(sk) || h.skirmishBytes - sizeof(sk) != sk.enemyBytes || sk.enemyBytes < armHeaderSize)
			{
				trace("Replay: %s.plr has a bad skirmish block", rec.base.c_str());
				return false;
			}
		}

		// The Mind server reads the frame log from a file of its own: a copy in the temp folder, or the
		// .plg beside a recording that was not finished
		std::string plg = rec.base + ".plg";
		bool tempPlg = false;
		if (h.plgSize)
		{
			char tempDir[MAX_PATH];
			DWORD n = GetTempPathA(MAX_PATH, tempDir);
			plg = std::string(tempDir, n < MAX_PATH ? n : 0) + "darkomen_replay.plg";
			HANDLE f = createFile_orig(plg.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
			DWORD written = 0;
			bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, &data[h.plgOffset], h.plgSize, &written, NULL) && written == h.plgSize;
			if (f != INVALID_HANDLE_VALUE)
				CloseHandle(f);
			if (!ok)
			{
				trace("Replay: cannot write %s", plg.c_str());
				return false;
			}
			tempPlg = true;
		}
		else if (getFileAttributes_orig(plg.c_str()) == INVALID_FILE_ATTRIBUTES)
		{
			trace("Replay: %s has no frame log", rec.base.c_str());
			return false;
		}

		const BYTE* army = &data[h.headerSize];
		loadTracks(&data[0] + trackOffset, trackEnd - trackOffset);
		h.battle[sizeof(h.battle) - 1] = '\0';
		h.mod[sizeof(h.mod) - 1] = '\0';
		if (h.version == 1)
			h.trackFlags = PLR_HAS_UNITS;
		if (player.units.empty())
			trace("Replay: no regiment states in the recording, only the RNG state is checked");
		if (darkomen::modmenu::currentMod != h.mod)
			trace("Replay: recorded with mod \"%s\", current mod \"%s\": expect a desync", h.mod, darkomen::modmenu::currentMod.c_str());

		DWORD regBytes = h.regimentCount * armRegimentSize;
		BYTE* regs = (BYTE*)GlobalAlloc(GPTR, regBytes ? regBytes : armRegimentSize);
		if (!regs)
			return false;
		if (h.skirmishBytes && !skirmish::prepareReplay(sk.scene, &data[skirmishOffset + sizeof(sk)], sk.enemyBytes))
		{
			trace("Replay: cannot set up the skirmish on %s", sk.scene);
			GlobalFree(regs);
			return false;
		}
		saveCampaign();
		if (regBytes)
			memcpy(regs, army + armHeaderSize, regBytes);
		saved.replayRegs = regs;
		memcpy(g_CampaignArmyHeader, army, armHeaderSize);
		g_CampaignArmyRegs = regs;
		g_ArmyRegiments = regs;
		g_Army = g_CampaignArmyHeader;
		g_ArmyRegimentCount = (int)h.regimentCount;

		// Battle_InitRandSeed takes g_CampaignBattleSeed when the battle loads offline, the MindRand seed
		// covers a load with an open session
		g_CampaignBattleSeed = (int)h.seed;
		MindRand_SetSeeds(h.seed, 0);
		memcpy(g_WHMTG_vars, h.whmtgVars, sizeof(h.whmtgVars)); // var_07 to var_09 are boss flags read by CTL
		g_TutorialMode = h.tutorialMode;
		g_IsSinglePlayer = 1;
		snprintf(battleName, sizeof(battleName), "%s", h.battle);
		g_BattleName = battleName;
		g_BattleBackdropIndex = h.backdrop;

		player.header = h;
		player.plgPath = plg;
		player.tempPlg = tempPlg;
		player.battle = battleName;
		player.desync = false;
		player.unitDesync = false;
		player.desyncTick = 0;
		player.endShown = false;
		player.session = false;
		player.inReplay = true;
		player.pending = true;

		// Same entry as the WHMTG Battle command: runtimeLoop state 0xe
		Music_FadeOut();
		g_MenuMusicStarted = 0;
		g_SceneQuit = 0;
		g_ReturnToMenu = 0;
		g_StartBattleRequest = 1;
		g_RuntimeLoopState = 0xE;
		trace("Replay: starting %s (battle %s, seed %08X, %u yaw / %u overhead / %u status / %u seed / %u units records, end tick %d)",
			rec.fileName.c_str(), battleName, h.seed, (unsigned)player.yaw.size(), (unsigned)player.overhead.size(),
			(unsigned)player.status.size(), (unsigned)player.seed.size(), (unsigned)player.units.size(), player.endTick);
		return true;
	}

	int openReplaySession()
	{
		if (!openLocalSession(2, player.plgPath.c_str()))
		{
			message("REPLAY FAILED: CANNOT OPEN THE FRAME LOG");
			return 0;
		}
		player.session = true;
		player.speed = 1;
		player.prevMs = 0;
		player.keyWasDown = true; // F7, F8 or F9 still held from the menu does not count
		player.slowKeyWasDown = true;
		player.abortKeyWasDown = true;
		player.battleFrozen = false;

		char text[96];
		snprintf(text, sizeof(text), "REPLAY %s %.16s", player.battle.c_str(), player.header.date);
		message(text);
		return 1;
	}

	// Leaves the battle as command 5 (quit) does inside a tick. Only called from runtimeLoop state 0xf,
	// outside the battle tick. Local commands are dropped in a replay, so command 5 never arrives.
	void abortReplayBattle()
	{
		if (getGameStatus() != 0)
		{
			setGameStatus(0);
			HUD_SetSelectedUnit(nullptr);
			HUD_RefreshButtons();
			Battle_FreeAll();
			MP_FreeKeptBattleArmies();
		}
		Battle_RequestExit(0);       // g_StartBattleRequest = 0, runtimeLoop goes to state 0x11
		g_NetBattleContinues = 0;    // Battle_SimStep does not render the freed battle
		g_NetBattleRunning = 0;
		g_BattleInputActive = 0;
		trace("Replay: aborted by the player");
	}

	// Replaces runtimeLoop state 0x11 (and the net error state 0xb) for a replay: no write-back into the
	// roster, no seed update, no campaign script. The REPLAY screen opens again.
	void finishReplay()
	{
		if (player.session)
		{
			bool ended = player.endTick && g_SceneQuit == 0;
			bool match = g_BattleRandSeed == player.endSeed;
			if (ended)
				trace("Replay: final RNG state %08X, recorded %08X: %s", g_BattleRandSeed, player.endSeed, match ? "match" : "mismatch");
			trace("Replay: finished, %s", player.desync ? "desync" : "no desync detected");
			char text[64];
			if (player.desync)
				snprintf(text, sizeof(text), "LAST REPLAY: DESYNC AT TICK %d", player.desyncTick);
			else if (ended)
				snprintf(text, sizeof(text), "LAST REPLAY: %s", match ? "NO DESYNC" : "DESYNC AT THE END");
			else
				snprintf(text, sizeof(text), "LAST REPLAY: STOPPED");
			lastResult = text;
		}
		else
		{
			lastResult = "LAST REPLAY: FAILED";
		}
		Music_FadeOut();
		Sound_StopAllVoices();
		Scene3D_CloseIfOpen();
		Net_CloseSession();
		if (player.tempPlg)
			deleteFile_orig(player.plgPath.c_str());
		player.tempPlg = false;
		skirmish::endReplay();
		restoreCampaign();
		g_SceneQuit = 0;
		g_StartBattleRequest = 0;
		Input_ClearKeys();
		clearinput();
		g_MenuMusicStarted = 0;
		g_MindServerSpeed = 1;
		player.speed = 1;
		player.session = false;
		player.inReplay = false;
		player.pending = false;

		darkomen::modmenu::showModMenu = true;
		darkomen::modmenu::modMenuScreen = darkomen::modmenu::SCREEN_REPLAY;
		darkomen::modmenu::modMenuState = 0;
		g_RuntimeLoopState = 0xD; // options state, shows the Mod Selector
	}

	// Fast forward: F8 doubles the speed up to x16, F7 halves it down to x1. The server reads the .plg g_MindServerSpeed times faster
	// (the Mind library's own speed factor), and the time of the last client step is moved back by
	// (speed - 1) times the real frame time, so MindNet_Client_RunTicks runs about speed times as many ticks
	// per frame. Every tick still runs once and in order with its recorded frame, so the tracks and the
	// RNG check work as at x1. Rendering stays at one picture per frame.
	// F9 stops the replay. It sets g_SceneQuit as Esc and Quit do, so the result reads STOPPED.
	bool abortKeyPressed()
	{
		bool down = g_KeyState[dikAbort] != 0;
		bool pressed = down && !player.abortKeyWasDown;
		player.abortKeyWasDown = down;
		return pressed;
	}

	void fastForwardStep()
	{
		bool faster = g_KeyState[dikFastForward] != 0;
		bool slower = g_KeyState[dikSlowDown] != 0;
		int speed = player.speed;
		if (faster && !player.keyWasDown && speed < maxSpeed)
			speed *= 2;
		if (slower && !player.slowKeyWasDown && speed > 1)
			speed /= 2;
		player.keyWasDown = faster;
		player.slowKeyWasDown = slower;
		if (speed != player.speed)
		{
			player.speed = speed;
			char text[48];
			snprintf(text, sizeof(text), "REPLAY SPEED X%d (F7/F8)", player.speed);
			message(text);
		}
		g_MindServerSpeed = player.speed;

		DWORD now = GetTickCount();
		if (player.speed > 1 && player.prevMs != 0 && g_MindClientLastTickMs != 0)
			g_MindClientLastTickMs -= (DWORD)(player.speed - 1) * (now - player.prevMs);
		player.prevMs = now;
	}

	// At the end of the file MindNet_Replay_ReadFrame stops the server (frame -2), and the client stops
	// at the last frame + 4
	void checkReplayEnd()
	{
		if (player.endShown || !player.session)
			return;
		if (g_MindServerFrame == -2 && g_MindClientTick >= g_MindClientLastFrame + 4)
		{
			player.endShown = true;
			message("END OF RECORDING - PRESS ESC AND QUIT");
		}
	}

	// Bits that follow the camera or the HUD and differ between recording and replay without a desync:
	// flags0 SOLDIERS_DRAWN 0x40000 and SHOW_WAYPOINTS 0x2000000, flags1 HUD_DIRTY 0x400 and
	// FRUSTUM_PER_SOLDIER 0x100000. Also flags1 CAST_ORDER_PENDING 0x40: HUD_OnLeftButton sets it at the
	// click on a spell, before the cast order travels through the log, and Magic_PayCost clears it. And
	// flags0 HERO_BUTTON_PRESSED 0x40000000: the Hero button sets it, Unit_HeroGaugeTick counts the presses
	// and posts order 0xd, which is in the log.
	const DWORD flags0ViewBits = 0x40000 | 0x2000000 | 0x40000000;
	const DWORD flags1ViewBits = 0x400 | 0x100000 | 0x40;

	// Deployment drags are local HUD code: Deploy_DragUnit takes the regiment out of the reserve (flags1
	// RESERVE_LIFTED) and moves it on the map with the mouse. Only the drop is a command (order 4,
	// Deploy_PlaceUnit), so a replay sees the regiment in the reserve or at its last placed position until
	// then. The player's own regiments are therefore not compared before the battle starts (game status 2).
	const DWORD flags1ReserveLifted = 0x80000;
	const short statusBattle = 2;

	const char* unitStateDiff(const UnitState& a, const UnitState& b)
	{
		if (a.alignment != b.alignment) return "SIDE";
		if (a.alive != b.alive) return "MODELS";
		if (a.soldiersRemoved != b.soldiersRemoved) return "LOSSES";
		if (a.posX != b.posX || a.posY != b.posY) return "POSITION";
		if (a.facing != b.facing) return "FACING";
		if ((a.flags0 ^ b.flags0) & ~flags0ViewBits) return "FLAGS0";
		if ((a.flags1 ^ b.flags1) & ~flags1ViewBits) return "FLAGS1";
		if (a.flags2 != b.flags2) return "MOVE STATE";
		if (a.curFunc != b.curFunc || a.ip != b.ip) return "CTL";
		if (a.retreatCounter != b.retreatCounter) return "RETREAT";
		return nullptr;
	}

	// Compares the regiments with the TRACK_UNITS record of this tick and reports the first difference
	void compareUnits(int tick)
	{
		const TrackRec* r = lastAtOrBefore(player.units, player.nextUnits, tick);
		if (!r || r->tick != tick)
			return;
		static std::vector<UnitState> now;
		collectUnits(now);
		const UnitState* rec = r->value ? &player.unitStates[r->data] : nullptr;
		char text[96];
		text[0] = '\0';
		size_t n = std::min(now.size(), (size_t)r->value);
		for (size_t i = 0; i < n && !text[0]; ++i)
		{
			if (now[i].uid == rec[i].uid && ((now[i].flags1 | rec[i].flags1) & flags1ReserveLifted))
				continue;
			if (now[i].uid == rec[i].uid && !(rec[i].alignment & 0xE0) && getGameStatus() != statusBattle)
				continue;
			const char* field = now[i].uid != rec[i].uid ? "SLOT" : unitStateDiff(now[i], rec[i]);
			if (field)
			{
				snprintf(text, sizeof(text), "REPLAY DESYNC AT TICK %d: %s REGIMENT %u %s", tick,
					(rec[i].alignment & 0x80) ? "SIDE 80" : "SIDE 00", rec[i].uid, field);
				trace("Replay: unit %u at tick %d: recorded pos %d,%d facing %u models %u flags %08X/%08X/%04X ctl %d:%d, now pos %d,%d facing %u models %u flags %08X/%08X/%04X ctl %d:%d",
					rec[i].uid, tick, rec[i].posX >> 16, rec[i].posY >> 16, rec[i].facing, rec[i].alive, rec[i].flags0, rec[i].flags1, rec[i].flags2, rec[i].curFunc, rec[i].ip,
					now[i].posX >> 16, now[i].posY >> 16, now[i].facing, now[i].alive, now[i].flags0, now[i].flags1, now[i].flags2, now[i].curFunc, now[i].ip);
			}
		}
		if (!text[0] && now.size() != r->value)
			snprintf(text, sizeof(text), "REPLAY DESYNC AT TICK %d: %u REGIMENTS, RECORDED %u", tick, (unsigned)now.size(), (unsigned)r->value);
		if (!text[0])
			return;
		player.unitDesync = true;
		if (!player.desync)
		{
			player.desync = true;
			player.desyncTick = tick;
		}
		message(text);
	}

	// A thrown or dropped map item keeps its "landed" flag 2 until it is drawn: the draw callback
	// MapItem_OnSpriteRect clears it. While the flag is set, a regiment walking to the item re-aims at it every
	// tick (Unit_MoveToItemTick), so the battle depends on what the camera showed. The recording notes when the
	// drawing cleared the flag, and the replay clears it at the same tick instead of when it draws the item.
	const int mapItemSize = 0x24;
	DATA(g_MapItems, BYTE*, 0x567E2C);
	typedef void(__cdecl* MapItemOnSpriteRect_t)(int slot, int* rect);
	MapItemOnSpriteRect_t MapItem_OnSpriteRect_orig = (MapItemOnSpriteRect_t)0x471250;
	WORD* mapItemFlags(int slot)
	{
		if (!g_MapItems || slot < 0 || slot >= mapItemCount)
			return nullptr;
		return (WORD*)(g_MapItems + slot * mapItemSize);
	}

	void __cdecl mapItemOnSpriteRectHook(int slot, int* rect)
	{
		WORD* flags = mapItemFlags(slot);
		WORD before = flags ? *flags : 0;
		MapItem_OnSpriteRect_orig(slot, rect);
		if (!flags || !(before & 2) || (*flags & 2))
			return;
		if (recorder.active)
			itemSeenPending[slot] = true;
		else if (player.session)
			*flags |= 2; // the replay clears it at the recorded tick
	}

	// Called at the start of every tick, before the simulation runs
	void itemSeenTick(int tick)
	{
		if (recorder.active)
		{
			for (int i = 0; i < mapItemCount; i++)
			{
				if (itemSeenPending[i])
				{
					addTrack(tick, TRACK_ITEMSEEN, (WORD)i, 0);
					itemSeenPending[i] = false;
				}
			}
		}
		else if (player.session)
		{
			while (player.nextItemSeen < player.itemSeen.size() && player.itemSeen[player.nextItemSeen].tick < tick)
				++player.nextItemSeen;
			while (player.nextItemSeen < player.itemSeen.size() && player.itemSeen[player.nextItemSeen].tick == tick)
			{
				WORD* flags = mapItemFlags(player.itemSeen[player.nextItemSeen].value);
				if (flags)
					*flags &= ~2;
				++player.nextItemSeen;
			}
		}
	}

	// Per-tick hooks in Battle_ProcessCommands

	// The camera yaw is the only camera input of the simulation (Undead Chariot formation)
	int __cdecl yawHook()
	{
		int yaw = Camera_GetYaw512();
		int tick = g_NetCurrentTick;
		if (tick != noTick)
			itemSeenTick(tick);
		if (recorder.active)
		{
			addTrack(tick, TRACK_SEED, 0, g_BattleRandSeed);
			if (recorder.debug && tick >= 0 && tick % unitStateInterval == 0)
				addUnitsTrack(tick);
			if (recorder.debug && tick != noTick)
				addSoldiersTrack(tick);
			if (yaw != recorder.lastYaw)
			{
				addTrack(tick, TRACK_YAW, (WORD)yaw, 0);
				recorder.lastYaw = yaw;
			}
		}
		else if (player.session)
		{
			const TrackRec* s = lastAtOrBefore(player.seed, player.nextSeed, tick);
			if (s && s->tick == tick && s->data != g_BattleRandSeed && !player.desync)
			{
				player.desync = true;
				player.desyncTick = tick;
				char text[64];
				snprintf(text, sizeof(text), "REPLAY DESYNC AT TICK %d", tick);
				message(text);
				trace("Replay: RNG state %08X, recorded %08X", g_BattleRandSeed, s->data);
			}
			if (!player.unitDesync)
				compareUnits(tick);
			const TrackRec* y = lastAtOrBefore(player.yaw, player.nextYaw, tick);
			if (y)
				yaw = y->value;
		}
		return yaw;
	}

	// Battle_ProcessCommands skips the battle tick while the overhead map is open, in single player only.
	// The active pause of a recorded battle uses the same check, so it is recorded and replayed like the overhead map.
	int __cdecl overheadGateHook(int flag)
	{
		int v = View_TestFlag(flag);
		int tick = g_NetCurrentTick;
		if (recorder.active)
		{
			if (active_pause::isRecordedPause())
				v = flag;
			int open = v ? 1 : 0;
			if (open != recorder.lastOverhead)
			{
				addTrack(tick, TRACK_OVERHEAD, (WORD)open, 0);
				recorder.lastOverhead = open;
			}
		}
		else if (player.session)
		{
			const TrackRec* g = lastAtOrBefore(player.overhead, player.nextOverhead, tick);
			v = (g && g->value) ? flag : 0;
			player.battleFrozen = v != 0;
		}
		return v;
	}

	// Game status changes made by local HUD input: Start battle sets status 5 before command 1 arrives
	void __cdecl hudInputTickHook()
	{
		short before = getGameStatus();
		HUD_InputTick();
		short after = getGameStatus();
		int tick = g_NetCurrentTick;
		if (recorder.active)
		{
			if (after != before)
				addTrack(tick, TRACK_STATUS, (WORD)after, (DWORD)(WORD)before);
		}
		else if (player.session)
		{
			// the viewer's input must not change the battle
			if (after != before)
				setGameStatus(before);
			while (player.nextStatus < player.status.size() && player.status[player.nextStatus].tick < tick)
				++player.nextStatus;
			while (player.nextStatus < player.status.size() && player.status[player.nextStatus].tick == tick)
			{
				setGameStatus((short)player.status[player.nextStatus].value);
				++player.nextStatus;
			}
		}
	}

	// In a replay the server (mode 2) has no list of pending command blocks, and a 0x94 packet would make
	// MindList_Push dereference NULL. All local commands are dropped.
	void __cdecl sendGameCommandHook(void* data, int len)
	{
		if (player.session)
			return;
		MindNet_SendGameCommand_orig(data, len);
	}

	int runtimeLoopWrapper(runtime_loop::Next next)
	{
		int state = g_RuntimeLoopState;
		if (player.inReplay && !player.pending)
		{
			if (state == 0x11 || state == 0xB)
			{
				finishReplay();
				return 1;
			}
			if (state == 0xF)
			{
				// With a failed session the battle runs offline and command 5 works as usual
				if (player.session && g_StartBattleRequest != 0 && abortKeyPressed())
				{
					g_SceneQuit = 1;
					message("REPLAY STOPPED (F9)");
				}
				if (player.session && g_SceneQuit == 1 && g_StartBattleRequest != 0)
					abortReplayBattle();
				if (player.session && g_StartBattleRequest != 0)
					fastForwardStep();
				checkReplayEnd();
			}
		}
		else if (state == 0xE && !player.inReplay && recordingEnabled)
		{
			takeSnapshot();
		}

		int r = next();

		if (recorder.active && g_RuntimeLoopState != 0xF)
			endRecording();
		// The game closes its log session in state 0x11 only when logsingle is set
		if (recorder.session && state == 0x11)
		{
			if (!g_NetLog_logsingle)
				Net_CloseSession();
			recorder.session = false;
		}
		// Also after the net error screen, which closes the session itself
		if (!g_MindSessionOpen)
		{
			recorder.session = false;
			if (recorder.merge)
				mergeRecording();
		}
		return r;
	}

	std::vector<RecordingInfo> listRecordings()
	{
		std::vector<RecordingInfo> out;
		std::string dir = replayDir();
		if (dir.empty())
			return out;
		WIN32_FIND_DATAA fd;
		HANDLE f = findFirstFile_orig((dir + "\\*.plr").c_str(), &fd);
		if (f == INVALID_HANDLE_VALUE)
			return out;
		do
		{
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
				continue;
			std::string name = fd.cFileName;
			RecordingInfo ri;
			ri.fileName = name.substr(0, name.size() - 4);
			ri.base = dir + "\\" + ri.fileName;
			ri.lastTick = 0;
			ri.skirmish = false;
			HANDLE h = openRead(ri.base + ".plr");
			if (h == INVALID_HANDLE_VALUE)
				continue;
			PlrHeader hd;
			DWORD got = 0;
			if (ReadFile(h, &hd, sizeof(hd), &got, NULL) && got == sizeof(hd) && memcmp(hd.magic, "DOPR", 4) == 0 && hd.version >= 1 && hd.version <= plrVersion)
			{
				if (hd.plgSize)
					ri.lastTick = (unsigned)(hd.lastTick > 0 ? hd.lastTick : 0);
				hd.battle[sizeof(hd.battle) - 1] = '\0';
				hd.date[sizeof(hd.date) - 1] = '\0';
				hd.mod[sizeof(hd.mod) - 1] = '\0';
				ri.battle = hd.battle;
				ri.skirmish = hd.skirmishBytes != 0;
				ri.date = hd.date;
				ri.mod = hd.mod;
				ri.hasPlg = hd.plgSize != 0 || getFileAttributes_orig((ri.base + ".plg").c_str()) != INVALID_FILE_ATTRIBUTES;
				out.push_back(ri);
			}
			CloseHandle(h);
		} while (FindNextFileA(f, &fd));
		FindClose(f);
		std::sort(out.begin(), out.end(), [](const RecordingInfo& a, const RecordingInfo& b) { return a.fileName > b.fileName; });
		return out;
	}

	void setRecordingEnabled(bool on)
	{
		recordingEnabled = on;
	}

	void setRecordingDebug(bool on)
	{
		recordingDebug = on;
	}

	bool isReplayActive()
	{
		return player.inReplay;
	}

	bool isRecording()
	{
		return recorder.active;
	}

	bool isReplayPaused()
	{
		return player.session && player.battleFrozen;
	}

	// A recorded pause shows PAUSE as in the recorded battle, whether or not ActivePause is on
	void drawReplayPause()
	{
		if (isReplayPaused())
			battle_text::drawCentered("PAUSE", battle_text::pauseY);
	}

	void Load()
	{
		if (loaded)
			return;
		BYTE* jz = (BYTE*)logsingleJump;
		if (jz[0] != 0x74 || jz[1] != 0x11 || !patchCall(startLogCall, (void*)startLogHook, 0x423490))
		{
			trace("Replay: runtimeLoop does not match, recording and replay disabled");
			return;
		}
		jz[0] = 0x90;
		jz[1] = 0x90;
		patchCall(yawCall, (void*)yawHook, 0x427EC0);
		patchCall(hudTickCall, (void*)hudInputTickHook, 0x45BBA0);
		patchCall(overheadGateCall, (void*)overheadGateHook, 0x4556B0);
		if (*(DWORD*)historyFullImm == (DWORD)Net_OnHistoryFull_orig)
			*(DWORD*)historyFullImm = (DWORD)historyFullHook;
		else
			trace("Replay: Net_Init callback table does not match, history-full fix skipped");
		runtime_loop::add(runtimeLoopWrapper);
		battle_text::addDrawer(drawReplayPause);
		darkomen::detour::hook(MindNet_SendGameCommand_orig, sendGameCommandHook, "MindNet_SendGameCommand");
		darkomen::detour::hook(MapItem_OnSpriteRect_orig, mapItemOnSpriteRectHook, "MapItem_OnSpriteRect");
		loaded = true;
	}

	// REPLAY screen: the recordings in the SELECT MOD list layout, PLAY / BACK

	namespace mm = darkomen::modmenu;

	std::vector<RecordingInfo> recordings;
	char* listItems = nullptr;
	int selection = 0;

	// a1 = hotspot id: 3 = PLAY, 5 = BACK
	int screenClicked(int a1, int, int, int)
	{
		Sound_PlayBankSample(0, 7, 255);
		if (a1 == 3)
		{
			int i = Scene_GetListSelection_orig(mm::modMenuHandle, 10);
			if (i < 0 || i >= (int)recordings.size() || !recordings[i].hasPlg)
				return 1;
			selection = i;
			mm::modMenuNext = mm::NEXT_REPLAY_START;
		}
		else
		{
			mm::modMenuNext = mm::SCREEN_HUB;
		}
		mm::modMenuState = 2;
		Mouse_SetCursor(9);
		return 1;
	}

	// List line: date, battle, duration, then * = recorded with another mod, ? = not finished (no end
	// record, e.g. after a crash), ! = frame log missing (cannot be played)
	void buildScreen()
	{
		recordings = listRecordings();
		free(listItems);
		listItems = (char*)calloc(recordings.size() + 1, 308);
		for (size_t i = 0; i < recordings.size(); ++i)
		{
			const RecordingInfo& r = recordings[i];
			unsigned seconds = r.lastTick * msPerTick / 1000;
			snprintf(listItems + i * 308, 51, "%.16s %s%s %u:%02u%s%s%s", r.date.c_str(), r.skirmish ? "SK " : "", r.battle.c_str(), seconds / 60, seconds % 60,
				r.mod != mm::currentMod ? " *" : "", r.lastTick == 0 ? " ?" : "", r.hasPlg ? "" : " !");
		}
		strcpy(listItems + recordings.size() * 308, "END OF LIST");
		if (selection >= (int)recordings.size())
			selection = 0;
		mm::buildListScreen("REPLAY", "PLAY", "BACK", screenClicked, listItems, selection);

		if (!lastResult.empty())
		{
			int* fontSmall = *(int**)0x526D84; // f_mensm.fnt
			int w = getTextWidth_orig(fontSmall, lastResult.c_str());
			addLabel_orig(mm::modMenuHandle, 320 - w / 2, 395, 6, 0, fontSmall, lastResult.c_str());
		}
	}

	bool startSelected()
	{
		if (selection >= (int)recordings.size())
			return false;
		return startReplay(recordings[selection]);
	}
}

namespace game_recording
{
	void Load()
	{
		replay::setRecordingEnabled(true);
	}

	void Unload()
	{
		replay::setRecordingEnabled(false);
	}
}

namespace recording_debug
{
	void Load()
	{
		replay::setRecordingDebug(true);
	}

	void Unload()
	{
		replay::setRecordingDebug(false);
	}
}

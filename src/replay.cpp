// Battle recording and replay for single-player battles.
//
// Recording (darkpatch.ini GameRecording=1): every campaign battle is logged through the game's own
// single-player net log (local Mind session, frame log .plg and army file .plh) into
// [ARMYTMP]\replays\<date>_<battle>, plus our .rpx: battle, seed, campaign state, the army before the
// battle and per-tick tracks of the inputs that do not travel as commands (camera yaw, overhead view,
// local status changes) and of the battle RNG state. The game's logsingle option is not used.
//
// Replay (Mod Selector, REPLAY): restores the recorded army, seed and campaign state, starts the battle
// through runtimeLoop state 0xe and opens the local Mind session in replay mode 2 on the .plg. The tracks
// are fed back, local commands are dropped and the RNG state is compared every tick (desync check).
// When the battle ends the REPLAY screen opens again. F8 cycles the replay speed.
//
// Design, file formats and test plan: aidocs/REPLAY.md. Background: Documentation/Dark Omen/mp-battle.md
// ("Net log and replay"). Not tested in game yet.

#include "header.h"
#include "replay.h"
#include "skirmish.h"
#include "runtime_loop.h"
#include "detour.h"
#include "functions.h"
#include "modmenu.h"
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
	const int maxSpeed = 16;
	const DWORD armHeaderSize = 0xC0;
	const DWORD armRegimentSize = 0xBC;
	const int whmtgVarCount = 24;
	const int noTick = (int)0x80000001;  // never a client tick, they start at -1
	const int colorSystem = 0x4BF394;    // the second argument the game passes to Net_ShowMessage
	const int msPerTick = 66;            // MindNet_Client_RunTicks steps one tick per 66 ms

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
	FUNC(Net_ShowMessage, 0x423020, void, __cdecl, (int player, int color, const char* text));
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
	struct RpxHeader
	{
		char magic[4];          // "DORP"
		DWORD version;          // 1
		DWORD headerSize;       // sizeof(RpxHeader)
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
		DWORD plhSeed;          // the seed written into the .plg header, same source
		DWORD reserved[7];
	};

	struct TrackRec
	{
		int tick;               // g_NetCurrentTick of the Battle_ProcessCommands call
		WORD kind;
		WORD value;
		DWORD data;
	};
#pragma pack(pop)

	enum
	{
		TRACK_YAW = 1,       // value = camera yaw sample, written when it changes
		TRACK_OVERHEAD = 2,  // value = 1 while the overhead map pauses the simulation, written on change
		TRACK_SEED = 3,      // data = g_BattleRandSeed at the start of the tick, every tick
		TRACK_STATUS = 4,    // value = game status set by local HUD input in this tick
		TRACK_END = 0xFFFF   // tick = last tick, data = final g_BattleRandSeed
	};

	// Campaign state at the start of the battle, written into the .rpx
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
	};

	struct Recorder
	{
		bool active = false;
		bool session = false;  // our log session is open and must be closed after the battle
		HANDLE file = INVALID_HANDLE_VALUE;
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
		std::string battle;
		RpxHeader header;
		std::vector<TrackRec> yaw, overhead, seed, status;
		size_t nextYaw = 0, nextOverhead = 0, nextSeed = 0, nextStatus = 0;
		int endTick = 0;
		DWORD endSeed = 0;
		int speed = 1;
		DWORD prevMs = 0;
		bool keyWasDown = false;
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

	std::string replayDir()
	{
		char* p = replacePath_orig("[ARMYTMP]\\replays");
		return p ? std::string(p) : std::string();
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
		if (g_NetBattleRunning)
			Net_ShowMessage(1, colorSystem, text);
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

	bool beginRecording(const std::string& base, DWORD seed)
	{
		std::string path = base + ".rpx";
		recorder.file = createFile_orig(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
		if (recorder.file == INVALID_HANDLE_VALUE)
		{
			trace("Replay: cannot create %s", path.c_str());
			return false;
		}

		SYSTEMTIME st;
		GetLocalTime(&st);
		RpxHeader h;
		memset(&h, 0, sizeof(h));
		memcpy(h.magic, "DORP", 4);
		h.version = 1;
		h.headerSize = sizeof(RpxHeader);
		strncpy(h.battle, snapshot.battle.c_str(), sizeof(h.battle) - 1);
		snprintf(h.date, sizeof(h.date), "%04d-%02d-%02d %02d:%02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
		strncpy(h.mod, darkomen::modmenu::currentMod.c_str(), sizeof(h.mod) - 1);
		h.backdrop = snapshot.backdrop;
		h.seed = seed;
		h.plhSeed = seed;
		h.campaignSeedBefore = snapshot.campaignSeed;
		memcpy(h.whmtgVars, snapshot.vars, sizeof(h.whmtgVars));
		h.tutorialMode = snapshot.tutorialMode;
		h.regimentCount = snapshot.regimentCount;
		h.armyBytes = (DWORD)snapshot.army.size();

		DWORD written = 0;
		WriteFile(recorder.file, &h, sizeof(h), &written, NULL);
		WriteFile(recorder.file, &snapshot.army[0], h.armyBytes, &written, NULL);

		recorder.active = true;
		recorder.buffer.clear();
		recorder.lastYaw = -1;
		recorder.lastOverhead = 0;
		recorder.lastTick = 0;
		trace("Replay: recording %s (battle %s, seed %08X, %u regiments)", base.c_str(), h.battle, seed, h.regimentCount);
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
		snapshot.valid = false;
		trace("Replay: recording closed, last tick %d, final seed %08X", recorder.lastTick, g_BattleRandSeed);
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
		// Skirmish battles cannot be replayed: the replay would load the campaign map and army
		if (!recordingEnabled || skirmish::isActive())
			return g_NetLog_logsingle ? NetLog_StartSinglePlayerLog(plg, plh, name) : 0;

		if (!snapshot.valid)
		{
			trace("Replay: no snapshot before the battle, using the army after the load");
			takeSnapshot();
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
		std::string plhPath = base + ".plh";

		// NetLog_StartSinglePlayerLog copies both paths into 0x100-byte buffers without a length check
		if (dir.empty() || plgPath.size() >= 0x100 || plhPath.size() >= 0x100
			|| (!CreateDirectoryA(dir.c_str(), NULL) && GetLastError() != ERROR_ALREADY_EXISTS))
		{
			trace("Replay: replays folder unusable (%s), battle not recorded", dir.c_str());
			return 0;
		}
		int r = NetLog_StartSinglePlayerLog((char*)plgPath.c_str(), (char*)plhPath.c_str(), name);
		if (!r)
		{
			trace("Replay: NetLog_StartSinglePlayerLog failed");
			return 0;
		}
		recorder.session = true;
		g_NetCurrentTick = noTick; // the first client tick is not skipped as a repeated tick
		beginRecording(base, seedA);
		return r;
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
				case TRACK_END:
					player.endTick = r.tick;
					player.endSeed = r.data;
					break;
			}
		}
		player.nextYaw = player.nextOverhead = player.nextSeed = player.nextStatus = 0;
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
		if (!readAll(rec.base + ".rpx", data) || data.size() < sizeof(RpxHeader))
		{
			trace("Replay: cannot read %s.rpx", rec.base.c_str());
			return false;
		}
		RpxHeader h;
		memcpy(&h, &data[0], sizeof(h));
		if (memcmp(h.magic, "DORP", 4) != 0 || h.version != 1 || h.headerSize != sizeof(RpxHeader) || h.regimentCount > 64
			|| h.armyBytes != armHeaderSize + h.regimentCount * armRegimentSize || data.size() < h.headerSize + h.armyBytes)
		{
			trace("Replay: %s.rpx has a bad header", rec.base.c_str());
			return false;
		}
		std::string plg = rec.base + ".plg";
		if (getFileAttributes_orig(plg.c_str()) == INVALID_FILE_ATTRIBUTES)
		{
			trace("Replay: %s missing", plg.c_str());
			return false;
		}

		const BYTE* army = &data[h.headerSize];
		size_t trackOffset = h.headerSize + h.armyBytes;
		loadTracks(&data[0] + trackOffset, data.size() - trackOffset);
		h.battle[sizeof(h.battle) - 1] = '\0';
		h.mod[sizeof(h.mod) - 1] = '\0';
		if (darkomen::modmenu::currentMod != h.mod)
			trace("Replay: recorded with mod \"%s\", current mod \"%s\": expect a desync", h.mod, darkomen::modmenu::currentMod.c_str());

		DWORD regBytes = h.regimentCount * armRegimentSize;
		BYTE* regs = (BYTE*)GlobalAlloc(GPTR, regBytes ? regBytes : armRegimentSize);
		if (!regs)
			return false;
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
		player.battle = battleName;
		player.desync = false;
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
		trace("Replay: starting %s (battle %s, seed %08X, %u yaw / %u overhead / %u status / %u seed records, end tick %d)",
			rec.fileName.c_str(), battleName, h.seed, (unsigned)player.yaw.size(), (unsigned)player.overhead.size(),
			(unsigned)player.status.size(), (unsigned)player.seed.size(), player.endTick);
		return true;
	}

	// NetLog_StartSinglePlayerLog with MindNet_OpenServer mode 2 (read the .plg) instead of mode 1
	int openReplaySession()
	{
		if (!MindNet_OpenLocalSession("Single Player"))
		{
			message("REPLAY FAILED: NO LOCAL SESSION");
			return 0;
		}
		if (!MindNet_OpenServer(2, player.plgPath.c_str()) || !MindNet_CreateClient("Single Player"))
		{
			MindNet_CloseSession();
			message("REPLAY FAILED: CANNOT OPEN THE FRAME LOG");
			return 0;
		}
		g_NetOffline = 0;
		g_NetInLobby = 0;
		g_NetBattleRunning = 1;
		g_NetCurrentTick = noTick;
		player.session = true;
		player.speed = 1;
		player.prevMs = 0;
		player.keyWasDown = true; // F8 still held from the menu does not count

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

	// Fast forward: F8 cycles x1, x2, x4, x8, x16. The server reads the .plg g_MindServerSpeed times faster
	// (the Mind library's own speed factor), and the time of the last client step is moved back by
	// (speed - 1) times the real frame time, so MindNet_Client_RunTicks runs about speed times as many ticks
	// per frame. Every tick still runs once and in order with its recorded frame, so the tracks and the
	// RNG check work as at x1. Rendering stays at one picture per frame.
	void fastForwardStep()
	{
		bool down = g_KeyState[dikFastForward] != 0;
		if (down && !player.keyWasDown)
		{
			player.speed = player.speed >= maxSpeed ? 1 : player.speed * 2;
			char text[48];
			snprintf(text, sizeof(text), "REPLAY SPEED X%d (F8)", player.speed);
			message(text);
		}
		player.keyWasDown = down;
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

	// Per-tick hooks in Battle_ProcessCommands

	// The camera yaw is the only camera input of the simulation (Undead Chariot formation)
	int __cdecl yawHook()
	{
		int yaw = Camera_GetYaw512();
		int tick = g_NetCurrentTick;
		if (recorder.active)
		{
			addTrack(tick, TRACK_SEED, 0, g_BattleRandSeed);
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
			const TrackRec* y = lastAtOrBefore(player.yaw, player.nextYaw, tick);
			if (y)
				yaw = y->value;
		}
		return yaw;
	}

	// The simulation gate "overhead map closed or multiplayer": the overhead map pauses a single-player battle
	int __cdecl overheadGateHook(int flag)
	{
		int v = View_TestFlag(flag);
		int tick = g_NetCurrentTick;
		if (recorder.active)
		{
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
				if (player.session && g_SceneQuit == 1 && g_StartBattleRequest != 0)
					abortReplayBattle();
				if (player.session && g_StartBattleRequest != 0)
					fastForwardStep();
				checkReplayEnd();
			}
		}
		else if (state == 0xE && !player.inReplay && recordingEnabled && !skirmish::isActive())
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
		return r;
	}

	std::vector<RecordingInfo> listRecordings()
	{
		std::vector<RecordingInfo> out;
		std::string dir = replayDir();
		if (dir.empty())
			return out;
		WIN32_FIND_DATAA fd;
		HANDLE f = findFirstFile_orig((dir + "\\*.rpx").c_str(), &fd);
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
			HANDLE h = openRead(ri.base + ".rpx");
			if (h == INVALID_HANDLE_VALUE)
				continue;
			RpxHeader hd;
			DWORD got = 0;
			if (ReadFile(h, &hd, sizeof(hd), &got, NULL) && got == sizeof(hd) && memcmp(hd.magic, "DORP", 4) == 0)
			{
				TrackRec last;
				if (SetFilePointer(h, -(LONG)sizeof(TrackRec), NULL, FILE_END) != INVALID_SET_FILE_POINTER
					&& ReadFile(h, &last, sizeof(last), &got, NULL) && got == sizeof(last) && last.kind == TRACK_END)
					ri.lastTick = (unsigned)(last.tick > 0 ? last.tick : 0);
				hd.battle[sizeof(hd.battle) - 1] = '\0';
				hd.date[sizeof(hd.date) - 1] = '\0';
				hd.mod[sizeof(hd.mod) - 1] = '\0';
				ri.battle = hd.battle;
				ri.date = hd.date;
				ri.mod = hd.mod;
				ri.hasPlg = getFileAttributes_orig((ri.base + ".plg").c_str()) != INVALID_FILE_ATTRIBUTES;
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

	bool isReplayActive()
	{
		return player.inReplay;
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
		darkomen::detour::hook(MindNet_SendGameCommand_orig, sendGameCommandHook, "MindNet_SendGameCommand");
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
			snprintf(listItems + i * 308, 51, "%.16s %s %u:%02u%s%s%s", r.date.c_str(), r.battle.c_str(), seconds / 60, seconds % 60,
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

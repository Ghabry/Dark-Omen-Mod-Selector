// Shared between replay.cpp (recording and replay) and replay_debug.cpp (the RecordingDebug=1 extensions):
// the .plr format, the recorder and player state and the track writer.

#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace replay
{
	const DWORD armHeaderSize = 0xC0;
	const DWORD armRegimentSize = 0xBC;
	const int whmtgVarCount = 24;
	const int noTick = (int)0x80000001;  // never a client tick, they start at -1
	const int msPerTick = 66;            // MindNet_Client_RunTicks steps one tick per 66 ms
	const int unitStateInterval = 5;     // ticks between two regiment state records, one server frame
	const DWORD battleUnitSize = 0x628;
	const DWORD soldierSize = 0x80;
	const int maxSoldiersPerUnit = 32;
	const DWORD plrVersion = 3;          // version 3: TRACE track. Versions 1 and 2 are still read.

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
		DWORD trackFlags;       // PLR_HAS_UNITS / PLR_HAS_SOLDIERS / PLR_HAS_TRACE, version 2 on (version 1 files always have UNITS)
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


	// PlrHeader.trackFlags
	const DWORD PLR_HAS_UNITS = 1;     // TRACK_UNITS every 5th tick
	const DWORD PLR_HAS_SOLDIERS = 2;  // TRACK_SOLDIERS every tick
	const DWORD PLR_HAS_TRACE = 4;     // TRACK_TRACE records, version 3 on

	enum
	{
		TRACK_YAW = 1,       // value = camera yaw sample, written when it changes
		TRACK_OVERHEAD = 2,  // value = 1 while the overhead map pauses the simulation, written on change
		TRACK_SEED = 3,      // data = g_BattleRandSeed at the start of the tick, every tick
		TRACK_STATUS = 4,    // value = game status set by local HUD input in this tick
		TRACK_UNITS = 5,     // value = n, data = n * sizeof(UnitState); n UnitState follow. Every 5th tick, debug recording only.
		TRACK_SOLDIERS = 6,  // value = n, data = n * sizeof(SoldierState); n SoldierState follow. Every tick, debug recording only.
		TRACK_ITEMSEEN = 7,  // value = map item slot whose "landed" flag the drawing cleared before this tick
		TRACK_TRACE = 8,     // value = event type (replay_debug.cpp), data = n * 4; n int32 values follow. Debug recording only.
		TRACK_END = 0xFFFF   // tick = last tick, data = final g_BattleRandSeed
	};

	struct Recorder
	{
		bool active = false;
		bool session = false;  // our log session is open and must be closed after the battle
		bool merge = false;    // tracks closed, the frame log is appended once the session is closed
		bool debug = false;    // UNITS, SOLDIERS and TRACE tracks are written
		bool rewrite = false;  // a replay writes a new debug recording <name>_debug.plr (RecordingDebug=1)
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

	extern Recorder recorder;
	extern Player player;
	extern bool recordingDebug;

	// replay.cpp
	void flushTracks();
	void addTrack(int tick, WORD kind, WORD value, DWORD data);
	bool readAll(const std::string& path, std::vector<BYTE>& out);
	void message(const char* text);
	const TrackRec* lastAtOrBefore(const std::vector<TrackRec>& v, size_t& i, int t);

	// replay_debug.cpp
	void addUnitsTrack(int tick);
	void addSoldiersTrack(int tick);
	void addTraceTrack(WORD type, const int* values, int count);
	void beginRewrite(const std::string& base, const PlrHeader& source, const BYTE* blocks, DWORD blockBytes);
	void endRewrite(bool keep);
	void compareUnits(int tick);
}

namespace sight_trace
{
	// With RecordingDebug=1: sighting and movement events of the battle, written into the .plr as TRACE track records
	typedef void (*Sink)(WORD type, const int* values, int count);
	void begin(Sink sink);
	void end();
}

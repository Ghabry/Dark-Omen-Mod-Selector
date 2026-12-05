// The RecordingDebug=1 extensions of the battle recording (replay.cpp):
// - the debug tracks UNITS (every regiment every 5 ticks), SOLDIERS (every soldier every tick) and TRACE (sight_trace below);
// - the regiment comparison of a replay against the recorded UNITS track (desync check);
// - a replay writes the battle again as a new debug recording, <name>_debug.plr;
// - the RecordingDebug setting.

#include "header.h"
#include "replay.h"
#include "replay_internal.h"
#include "detour.h"
#include "functions.h"
#include <cstdio>
#include <cstring>
#include <algorithm>

namespace replay
{
	using darkomen::detour::trace;

	DATA(g_NetCurrentTick, int, 0x4D5E70);
	DATA(g_BattleRandSeed, DWORD, 0x567E4C);
	DATA(g_BattleUnits, BYTE*, 0x567D94);
	DATA(g_BattleUnitCapacity, int, 0x567D98);
	DATA(g_Soldiers, BYTE*, 0x567DA4);
	DATA(g_SoldiersCapacity, int, 0x567DA8);

	FUNC(getGameStatus, 0x455640, short, __cdecl, ());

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

	// One sight_trace event as a TRACK_TRACE record, written straight after the buffered tracks like the unit records
	void addTraceTrack(WORD type, const int* values, int count)
	{
		if ((!recorder.active && !recorder.rewrite) || recorder.file == INVALID_HANDLE_VALUE)
			return;
		addTrack(g_NetCurrentTick, TRACK_TRACE, type, (DWORD)(count * sizeof(int)));
		flushTracks();
		DWORD written = 0;
		WriteFile(recorder.file, values, (DWORD)(count * sizeof(int)), &written, NULL);
	}

	// A replay with RecordingDebug=1 writes the battle again as a new debug recording, <name>_debug.plr: the same
	// header, army and frame log, the replayed input tracks and the debug tracks (UNITS, SOLDIERS, TRACE). The replay
	// recomputes the battle exactly, so an old recording gets the debug tracks it would have had. A recording that
	// is already a _debug one is not written again.
	void beginRewrite(const std::string& base, const PlrHeader& source, const BYTE* blocks, DWORD blockBytes)
	{
		std::string path = base + ".plr";
		recorder.file = createFile_orig(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
		if (recorder.file == INVALID_HANDLE_VALUE)
		{
			trace("Replay: cannot create %s, no debug recording", path.c_str());
			return;
		}
		PlrHeader h = source;
		h.version = plrVersion;
		h.plgOffset = 0;
		h.plgSize = 0;
		h.lastTick = 0;
		h.finalSeed = 0;
		h.trackFlags = PLR_HAS_UNITS | PLR_HAS_SOLDIERS | PLR_HAS_TRACE;
		DWORD written = 0;
		WriteFile(recorder.file, &h, sizeof(h), &written, NULL);
		WriteFile(recorder.file, blocks, blockBytes, &written, NULL);
		recorder.rewrite = true;
		recorder.debug = true;
		recorder.base = base;
		recorder.header = h;
		recorder.buffer.clear();
		recorder.lastYaw = -1;
		recorder.lastOverhead = 0;
		recorder.lastTick = 0;
		sight_trace::begin(addTraceTrack);
		trace("Replay: writing the debug recording %s", path.c_str());
	}

	// keep: the replay reached the recorded end without a desync. Otherwise the new file is deleted.
	void endRewrite(bool keep)
	{
		if (!recorder.rewrite)
			return;
		sight_trace::end();
		addTrack(recorder.lastTick, TRACK_END, 0, g_BattleRandSeed);
		flushTracks();
		recorder.header.lastTick = recorder.lastTick;
		recorder.header.finalSeed = g_BattleRandSeed;
		std::string path = recorder.base + ".plr";
		std::vector<BYTE> plg;
		bool ok = keep && readAll(player.plgPath, plg) && !plg.empty();
		if (ok)
		{
			DWORD end = SetFilePointer(recorder.file, 0, NULL, FILE_END);
			DWORD written = 0;
			ok = end != INVALID_SET_FILE_POINTER && WriteFile(recorder.file, &plg[0], (DWORD)plg.size(), &written, NULL)
				&& written == plg.size();
			if (ok)
			{
				recorder.header.plgOffset = end;
				recorder.header.plgSize = (DWORD)plg.size();
				ok = SetFilePointer(recorder.file, 0, NULL, FILE_BEGIN) == 0
					&& WriteFile(recorder.file, &recorder.header, sizeof(PlrHeader), &written, NULL) && written == sizeof(PlrHeader);
			}
		}
		CloseHandle(recorder.file);
		recorder.file = INVALID_HANDLE_VALUE;
		recorder.rewrite = false;
		recorder.debug = false;
		if (ok)
		{
			trace("Replay: debug recording %s written", path.c_str());
		}
		else
		{
			deleteFile_orig(path.c_str());
			trace("Replay: debug recording %s deleted (replay %s)", path.c_str(), keep ? "frame log not written" : "stopped or desynced");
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

// Sighting and movement trace for debug recordings (RecordingDebug=1): every time a unit scans for enemies, is sighted,
// has its sighting refreshed or goes into cover, every line-of-sight check, every planned path and the obstacle checks
// of routing units. The events go into the .plr as TRACE track records, also when a replay writes a new debug .plr.
// Values of each event: combat clock, unique id of the unit, unique id of the observer, then the event's own values.
// A "los" event (Unit_HasLineOfSight) adds the cone argument, the result, the results of the terrain ray, the cone and
// occlusion test and the sight region test (-2 = not reached), then the eye point and the target point (x, y, z).

namespace sight_trace
{
	using darkomen::detour::HookRegs;

	DATA(g_NetCurrentTick, int, 0x4D5E70);
	DATA(g_CombatClock, int, 0x567E80);

	// mov [esi+0x514],ecx in 0x47f780, which sends E(28) and E(29): a unit in cover is sighted. esi = the unit, ebx = the observer.
	const int revealSite = 0x47F7E7;
	// mov [ebx+0x514],eax in the AI scan (0x47f7f0): the sighting of a visible unit is refreshed. ebx = the unit, esi = the observer.
	const int refreshSite = 0x47F8DB;
	// mov eax,[esi+0xc0] in Battle_Tick right before flags0 |= 0x80000: esi = the unit that goes into cover.
	const int hideSite = 0x455B32;
	const int siteLength = 6;

	// The scan of one observer over all enemy units, from the AI queries 10 and 13 (CTL_AIQuery 0x47c6d0)
	typedef int(__cdecl* UpdateSightings_t)(DWORD observer);
	UpdateSightings_t Unit_UpdateEnemySightings_orig = (UpdateSightings_t)0x47F7F0;

	// Unit_HasLineOfSight(observer, target, cone). Rejects hidden reserves (flags1 0x800) and flags0 2 first.
	typedef int(__cdecl* LineOfSight_t)(DWORD observer, DWORD target, int cone);
	LineOfSight_t Unit_HasLineOfSight_orig = (LineOfSight_t)0x47FA10;
	// Inside it, after each test. The frame base is esp there: target point at +8, eye point at +0x14, x, y, z each.
	const int terrainSite = 0x47FA9C; // add esp,0xc; cmp eax,-1 after the terrain ray 0x427bb0
	const int coneSite = 0x47FAB0;    // add esp,0xc; cmp eax,1 after the cone and occlusion test 0x47fae0
	const int regionSite = 0x47FACC;  // add esp,0xc; pop edi; pop esi after the sight region test 0x475e90
	const int regionSiteLength = 5;

	struct LosStages
	{
		int terrain, cone, region;
		int target[3], eye[3];
	};
	LosStages stages;

	// Unit_PlanPath(unit, x, y, append): plans the waypoint list to (x, y)
	typedef short(__cdecl* PlanPath_t)(BYTE* unit, int x, int y, int append);
	PlanPath_t Unit_PlanPath_orig = (PlanPath_t)0x457A90;
	// Unit_CheckObstacleAheadObj(unit, object, arg): the steering check against one map object, non-zero = steer around it
	typedef int(__cdecl* CheckObstacle_t)(BYTE* unit, BYTE* object, int arg);
	CheckObstacle_t Unit_CheckObstacleAheadObj_orig = (CheckObstacle_t)0x458150;

	DATA(g_BattleUnits, BYTE*, 0x567D94);
	DATA(g_MapObjects, BYTE*, 0x567DB8);
	const int battleUnitSize = 0x628;
	const int mapObjectSize = 0x24;
	const int maxWaypoints = 64;
	const int steerTraceRange = 400; // routing units: only objects this close are written

	bool hooked = false;
	Sink sink = nullptr; // writes TRACK_TRACE records into the .plr

	// Event types, the value of a TRACK_TRACE record
	enum
	{
		EV_SCAN = 1,
		EV_REVEAL = 2,
		EV_REFRESH = 3,
		EV_HIDE = 4,
		EV_PATH = 5,
		EV_LOS = 6,
		EV_STEER = 7,
	};
	const int maxValues = 3 + 7 + 2 * maxWaypoints;

	int uidOf(DWORD unit)
	{
		return unit ? (int)*(WORD*)(unit + 0x24) : -1;
	}

	bool active()
	{
		return sink != nullptr;
	}

	// values: combat clock, unit uid, observer uid, then the event's own values
	void emit(int type, const int* values, int n)
	{
		if (sink)
			sink((WORD)type, values, n);
	}

	void emitSight(int type, DWORD unit, DWORD observer, int clock)
	{
		int values[3] = { clock, uidOf(unit), uidOf(observer) };
		emit(type, values, 3);
	}

	void __cdecl onReveal(HookRegs* regs)
	{
		emitSight(EV_REVEAL, regs->esi, regs->ebx, (int)regs->ecx);
	}

	void __cdecl onRefresh(HookRegs* regs)
	{
		emitSight(EV_REFRESH, regs->ebx, regs->esi, (int)regs->eax);
	}

	void __cdecl onHide(HookRegs* regs)
	{
		emitSight(EV_HIDE, regs->esi, 0, g_CombatClock);
	}

	int __cdecl onScan(DWORD observer)
	{
		if (active())
			emitSight(EV_SCAN, 0, observer, g_CombatClock);
		return Unit_UpdateEnemySightings_orig(observer);
	}

	void __cdecl onTerrain(HookRegs* regs)
	{
		stages.terrain = (int)regs->eax;
		const int* frame = (const int*)regs->esp;
		for (int i = 0; i < 3; ++i)
		{
			stages.target[i] = frame[2 + i];
			stages.eye[i] = frame[5 + i];
		}
	}

	void __cdecl onCone(HookRegs* regs)
	{
		stages.cone = (int)regs->eax;
	}

	void __cdecl onRegion(HookRegs* regs)
	{
		stages.region = (int)regs->eax;
	}

	int __cdecl onLineOfSight(DWORD observer, DWORD target, int cone)
	{
		if (!active())
			return Unit_HasLineOfSight_orig(observer, target, cone);
		memset(&stages, 0, sizeof(stages));
		stages.terrain = stages.cone = stages.region = -2;
		int result = Unit_HasLineOfSight_orig(observer, target, cone);
		int values[] = { g_CombatClock, uidOf(target), uidOf(observer), cone, result, stages.terrain, stages.cone, stages.region,
			stages.eye[0], stages.eye[1], stages.eye[2], stages.target[0], stages.target[1], stages.target[2] };
		emit(EV_LOS, values, sizeof(values) / sizeof(values[0]));
		return result;
	}

	short field16(const BYTE* p, int offset)
	{
		return *(const short*)(p + offset);
	}

	BYTE* mapObjectOf(const BYTE* unit)
	{
		return g_MapObjects + *(const WORD*)(unit + 0x558) * mapObjectSize;
	}

	// Unit, append flag, goal, the unit's map-object centre, result, waypoint count, then x, y per waypoint
	short __cdecl onPlanPath(BYTE* unit, int x, int y, int append)
	{
		short result = Unit_PlanPath_orig(unit, x, y, append);
		if (!active())
			return result;
		BYTE* own = mapObjectOf(unit);
		int count = field16(unit, 0x3F8);
		if (count > maxWaypoints)
			count = maxWaypoints;
		int values[maxValues] = { g_CombatClock, uidOf((DWORD)unit), -1, append, (short)x, (short)y, field16(own, 6), field16(own, 8),
			result, count };
		int n = 10;
		for (int i = 0; i < count; ++i)
		{
			const BYTE* wp = unit + 0xF8 + i * 0xC;
			values[n++] = field16(wp, 2);
			values[n++] = field16(wp, 4);
		}
		emit(EV_PATH, values, n);
		return result;
	}

	// Routing units only (flags2 0x100), objects within steerTraceRange: unit, owner of the object (-1 = no regiment),
	// result, object index, x, y, radius, flags, own map object x, y, radius, facing, wp_bearing, detour_heading and
	// flags2 before the check, detour_heading after it
	int __cdecl onCheckObstacle(BYTE* unit, BYTE* object, int arg)
	{
		if (!active() || !(*(WORD*)(unit + 0xC8) & 0x100))
			return Unit_CheckObstacleAheadObj_orig(unit, object, arg);
		BYTE* own = mapObjectOf(unit);
		int dx = field16(object, 6) - field16(own, 6);
		int dy = field16(object, 8) - field16(own, 8);
		if (dx * dx + dy * dy > steerTraceRange * steerTraceRange)
			return Unit_CheckObstacleAheadObj_orig(unit, object, arg);
		short detourBefore = field16(unit, 0x404);
		WORD flags2 = *(WORD*)(unit + 0xC8);
		int result = Unit_CheckObstacleAheadObj_orig(unit, object, arg);
		WORD objFlags = *(WORD*)(object + 2);
		int owner = (objFlags & 0x78) ? uidOf((DWORD)(g_BattleUnits + (WORD)field16(object, 0x14) * battleUnitSize)) : -1;
		int values[] = { g_CombatClock, uidOf((DWORD)unit), owner, result, field16(object, 0), field16(object, 6), field16(object, 8),
			field16(object, 4), objFlags, field16(own, 6), field16(own, 8), field16(own, 4), field16(unit, 0xEA),
			field16(unit, 0x3FA), detourBefore, flags2, field16(unit, 0x404) };
		emit(EV_STEER, values, sizeof(values) / sizeof(values[0]));
		return result;
	}

	void Load()
	{
		if (hooked)
			return;
		hooked = true;
		darkomen::detour::hookMid(revealSite, siteLength, onReveal);
		darkomen::detour::hookMid(refreshSite, siteLength, onRefresh);
		darkomen::detour::hookMid(hideSite, siteLength, onHide);
		darkomen::detour::hook(Unit_UpdateEnemySightings_orig, onScan, "Unit_UpdateEnemySightings");
		darkomen::detour::hookMid(terrainSite, siteLength, onTerrain);
		darkomen::detour::hookMid(coneSite, siteLength, onCone);
		darkomen::detour::hookMid(regionSite, regionSiteLength, onRegion);
		darkomen::detour::hook(Unit_HasLineOfSight_orig, onLineOfSight, "Unit_HasLineOfSight");
		darkomen::detour::hook(Unit_PlanPath_orig, onPlanPath, "Unit_PlanPath");
		darkomen::detour::hook(Unit_CheckObstacleAheadObj_orig, onCheckObstacle, "Unit_CheckObstacleAheadObj");
	}

	void begin(Sink recordSink)
	{
		end();
		Load();
		sink = recordSink;
	}

	void end()
	{
		sink = nullptr;
	}
}

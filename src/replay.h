#pragma once

// Battle recording (darkpatch.ini GameRecording) and the REPLAY screen of the Mod Selector.

#include <windows.h>
#include <string>
#include <vector>

namespace replay
{
	struct RecordingInfo
	{
		std::string base;      // full path without extension, <game or mod folder>\Replays\<name>
		std::string fileName;  // <name>
		std::string battle;    // WHMTG battle name, e.g. "B1_04"
		std::string date;      // "2026-12-03 19:41:05"
		std::string mod;       // mod folder active when recorded, "" for the original game
		unsigned int lastTick; // last recorded battle tick, 0 when the recording was not finished
		bool hasPlg;           // the frame log is in the .plr, or beside it when not finished
		bool skirmish;         // recorded in a skirmish (map and computer army are in the .plr)
	};

	// Installs the hooks. They record nothing until setRecordingEnabled(true).
	void Load();

	void setRecordingEnabled(bool on);

	// darkpatch.ini RecordingDebug: new recordings also get the regiment and soldier tracks
	void setRecordingDebug(bool on);

	// All recordings in the Replays folder of the game or the active mod, newest first
	std::vector<RecordingInfo> listRecordings();

	// Sets up the recorded battle and switches runtimeLoop to the battle start (state 0xe).
	// Returns false, with nothing changed, if the recording cannot be read.
	bool startReplay(const RecordingInfo& rec);

	// True from startReplay until the replay has ended
	bool isReplayActive();

	// True while a battle is being recorded
	bool isRecording();

	// True while a recorded active pause or overhead map freezes the battle in a replay
	bool isReplayPaused();

	// Mod Selector screen SCREEN_REPLAY: the list of recordings with PLAY and BACK
	void buildScreen();

	// Starts the recording chosen on the screen, false if it cannot be played
	bool startSelected();
}

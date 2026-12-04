#pragma once

#include <string>
#include <vector>

// Skirmish: a multiplayer map against a computer army that is driven by a generic CTL script.
namespace skirmish
{
	struct MapInfo
	{
		std::string dir;   // battle folder, e.g. "B1_04"
		std::string file;  // multiplayer map in that folder, e.g. "mb1_04"
		std::string name;  // e.g. "The road to Bogenhafen"
		bool playable;     // names short enough and <dir>\<file>.btb exists; other lines are listed but cannot start
	};

	struct ArmyInfo
	{
		std::string path;  // full path of the .ARM file
		std::string name;  // army name, or the file name for unnamed armies
		int race;          // 0 Empire, 1 Greenskins, 2 Undead, 3 any (listed for every race)
		int regiments;
		int strength;      // 0-4 skulls in the list
	};

	enum Result
	{
		RESULT_NONE,
		RESULT_VICTORY,
		RESULT_DEFEAT,
		RESULT_ENDED
	};

	// Installs the hooks, they do nothing until a skirmish is started
	void Load();

	// The multiplayer maps from [2PBATTLE]\battles.eng
	std::vector<MapInfo> listMaps();

	// All armies in [2PARMY], including the ones saved in the multiplayer army screen
	std::vector<ArmyInfo> listArmies();

	// Mod Selector screen SCREEN_SKIRMISH in the style of the multiplayer host lobby
	void buildScreen();

	// Runs every frame of the screen: FIGHT is disabled while the selected battle cannot be started.
	// Returns true when FIGHT is enabled.
	bool tickScreen();

	// Starts the battle chosen on the screen, false if the selection is incomplete
	bool startSelected();

	// Swaps in the player army and switches runtimeLoop to the battle start.
	// Returns false, with nothing changed, if an army cannot be read.
	bool start(const MapInfo& map, const ArmyInfo& player, const ArmyInfo& enemy);

	// Outcome of the last skirmish
	Result lastResult();

	// True from start() until the battle has ended
	bool isActive();

	// Recording: the map scene ("B1_04\\mb1_04") and the computer army file of the running skirmish.
	// False outside a skirmish.
	bool currentBattle(std::string& scene, std::string& enemyArm);

	// Replay: the next battle load runs as a skirmish on this map scene with this computer army (an ARM
	// file image). The player army, seed and campaign state are the caller's, and so is the end of the
	// battle: endReplay() switches the skirmish hooks off again.
	bool prepareReplay(const char* scene, const unsigned char* enemyArm, size_t size);
	void endReplay();

	// Writes the backdrop of the skirmish screen to the temp folder and returns its path, "" on failure.
	// It is MP_HOST.BMP rearranged: two army panels with race buttons and the battle panel, no opponent
	// bar and no chat.
	std::string buildBackdrop();
}

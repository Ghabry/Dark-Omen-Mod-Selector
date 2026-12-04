#pragma once

#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <vector>
#include "functions.h"

namespace darkomen {
namespace modmenu {

	/**
	 * The mod menu hooks the option menu.
	 * When this flag is set the mod menu is loaded instead of the option
	 * menu.
	 */
	extern bool showModMenu;

	//FILE* a = fopen("!blub.txt", "w");

	extern bool modHookFailed;

	extern int modMenuState;

	/** Screens of the Mod Selector, NEXT_MAINMENU leaves it */
	enum {
		SCREEN_HUB = 0,      // SELECT MOD / SETTINGS / SKIRMISH / REPLAY / EXIT
		SCREEN_MODS = 1,
		SCREEN_SETTINGS = 2,
		SCREEN_SKIRMISH = 3,
		SCREEN_REPLAY = 4,
		NEXT_MAINMENU = -2,
		NEXT_SKIRMISH_START = -3,
		NEXT_REPLAY_START = -4
	};
	extern int modMenuScreen;
	extern int modMenuNext;
	extern void* modMenuHandle;
	extern char* modList;

	extern std::string darkomenPath;
	extern std::string darkomenExePath;
	extern std::string darkomenModPath;
	extern std::string currentMod;

	extern int lastHover;

	struct undoStruct;
	extern std::vector<undoStruct> undoData;
	extern bool engrelPatched;
	extern bool whmtgPatched;

	int selectModClicked(int, int, int, int);

	void hookMainMenuInitImpl();

	void hookMainMenuInitImpl2();

	/**
	 * Fills the List Control of the Mod Menu Scene with items
	 */
	int updateModList();

	/**
	 * Event handler for button hovering in the Mod Menu Scene
	 */
	int modMenuHovered(int a1, int a2, int a3, int id);

	/**
	 * Event handler for the buttons in the Mod Menu Scene
	 */
	int modMenuClicked(int a1, int a2, int a3, int a4);

	/**
	 * Event handler for the items of the Mod Selector hub
	 */
	int hubClicked(int a1, int a2, int a3, int a4);

	/**
	 * Event handlers of the Settings screen
	 */
	int settingsClicked(int a1, int a2, int a3, int a4);
	int settingsToggleClicked(int a1, int a2, int a3, int a4);

	void buildHub();
	void buildSettings();
	void buildModList();

	/**
	 * Screen with a title, the list control (id 10) and two buttons: labels 2/4, hotspots 3/5
	 */
	void buildListScreen(const char* title, const char* left, const char* right, eventFunc_t onClick, const char* list, int index);

	/**
	 * Implements the Mod Selector (hub, mod list, settings)
	 */
	int modMenu();

	/**
	 * Reads darkpatch.ini [ModSelector] LastMod and sets currentMod to the name of the mod if the
	 * entry is valid.
	 */
	void updateCurrentMod();

	HANDLE WINAPI MyCreateFileA(
		LPCSTR lpFileName,
		DWORD dwDesiredAccess,
		DWORD dwShareMode,
		LPSECURITY_ATTRIBUTES lpSecurityAttributes,
		DWORD dwCreationDisposition,
		DWORD dwFlagsAndAttributes,
		HANDLE hTemplateFile
		);

	HANDLE WINAPI MyFindFirstFileA(
		LPCSTR lpFileName,
		LPWIN32_FIND_DATA lpFindFileData
	);

	BOOL WINAPI MyDeleteFileA(
		LPCTSTR lpFileName
	);

	BOOL WINAPI MyCopyFileA(
		LPCTSTR lpExistingFileName,
		LPCTSTR lpNewFileName,
		BOOL    bFailIfExists
	);

	BOOL WINAPI MySetFileAttributes(
		LPCTSTR lpFileName,
		DWORD   dwFileAttributes
	);

	DWORD WINAPI MyGetFileAttributes(
		LPCTSTR lpFileName
	);

	BOOL WINAPI MySetCurrentDirectory(
		LPCTSTR lpPathName
		);

	LRESULT CALLBACK MyWindowProc(
		HWND   hwnd,
		UINT   uMsg,
		WPARAM wParam,
		LPARAM lParam
	);

	/**
	 * Hooked version of replacePath.
	 * The original converts stuff like [2PARM] to the path equivalent.
	 * The hook modifies the path for savegames and 2parm.
	 */
	//char* replacePath(char* path);

	/**
	 * Applies all hooks to Dark Omen
	 */
	void applyHooks();

	void patchEngRel();

	void undoChanges();

	void loadWHMTG();

	void loadXSlots();

	std::string getCurrentModPath();

	bool isInDarkOmenPath(const std::string& path);
	std::string toModPath(const std::string& path);

	// Returns the mod's copy of a folder or file in the game folder while a mod is loaded
	std::string redirectToMod(const std::string& path);

	std::string redirectFileToMod(const std::string& path);
}
}

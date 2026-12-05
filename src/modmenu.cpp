#include "modmenu.h"
#include "detour.h"
#include "functions.h"
#include "util.h"
#include "import_script.h"
#include "header.h"
#include "config.h"
#include "skirmish.h"
#include "replay.h"
#include "wide_assets.h"

namespace darkomen {
namespace modmenu {
	struct undoStruct {
		int addr;
		char value;
	};

	bool showModMenu = false;

	bool modHookFailed = true;

	int modMenuState = 0;
	int modMenuScreen = SCREEN_HUB;
	int modMenuNext = SCREEN_HUB;
	void* modMenuHandle = 0;
	char* modList = 0;

	// Path to the Dark Omen directory
	std::string darkomenPath = "";
	// Path to the Dark Omen exe
	std::string darkomenExePath = "";
	// Path to the Mods directory
	std::string darkomenModPath = "";
	// Name of the current mod directory
	std::string currentMod = "";

	int lastHover = -1;
	// set by modMenuHovered, see g_MainMenuHoverSeen in mainMenu
	bool hoverSeen = false;

	// Modified bytes via patched EngRel
	std::vector<undoStruct> undoData;
	// EngRel was patched using a modified Prg.exe
	bool engrelPatched = false;
	// WHMTG script was loaded from whmtg.txt
	bool whmtgPatched = false;
	// XSlots was loaded from xslots.txt
	bool xslotsPatched = false;

	BYTE* const optionStateCallSite = (BYTE*)0x429474;
	int (*optionStateCall_prev)() = nullptr;

	int optionStateCall()
	{
		if (showModMenu)
			return modMenu();
		return optionStateCall_prev();
	}

	void hookOptionStateCall()
	{
		if (optionStateCallSite[0] != 0xE8)
		{
			detour::trace("Options state: no CALL at 0x429474, not hooked");
			return;
		}
		DWORD target = (DWORD)(optionStateCallSite + 5) + *(DWORD*)(optionStateCallSite + 1);
		if (target == (DWORD)optionStateCall)
			return;
		optionStateCall_prev = reinterpret_cast<int (*)()>(target);
		DWORD oldProt;
		VirtualProtect(optionStateCallSite, 5, PAGE_EXECUTE_READWRITE, &oldProt);
		HOOK_CALL(optionStateCall, optionStateCallSite);
		VirtualProtect(optionStateCallSite, 5, oldProt, &oldProt);
		FlushInstructionCache(GetCurrentProcess(), optionStateCallSite, 5);
		detour::trace("Options state: hooked, previous target %08X%s", target,
			target == 0x4140D0 ? " (optionMenu)" : " (other patch, e.g. dofix options hub)");
	}

	int selectModClicked(int, int, int, int)
	{
		showModMenu = 1;
		*(DWORD*)0x4D6F98 = 3; // g_MainMenuResult = 3 (Option Menu)
		Sound_PlayBankSample(0, 7, 255);
		Mouse_SetCursor(9);
		//fprintf(a, "selectModClicked\n");
		return 1;
	}

	// Adds the MOD SELECTOR item to the main menu
	void hookMainMenuInitImpl() {
		//fprintf(a, "testHook MainMenu geth\n");
		int* scene = *(int**)0x5022A0; // g_MainMenuScene
		int* font = *(int**)0x526E3C; // g_FontMenu
		int width = getTextWidth_orig(font, "MOD SELECTOR");
		int height = getFontHeight_orig(font);
		detour::trace("Main Menu: Adding Mod Selector item");
		addLabel_orig(scene, 320 - width / 2, 385, 12, 0, font, "MOD SELECTOR");
		// Always clickable because Settings works without a Mods folder
		addLabelEventHandler_orig(scene, 320 - width / 2, 390 - height, 13, 12288, width, height, 2, mainMenuTextFieldHovered_orig, selectModClicked, 0, 0, 12);
		hookOptionStateCall(); // not in DllMain: dofix.dll patches the exe after it
		crash_dump::Load();
		mouse_wheel::Load(); // after dofix has patched the exe
		config::applyPatches(); // picks up changes made in Settings
		if (modHookFailed)
		{
			detour::trace("Main Menu: Mods folder missing, only Settings is available");
		}
		else
		{
			patchEngRel();
			loadWHMTG();
			loadXSlots();
		}
	}

	// Sets the font for MOD SELECTOR
	void hookMainMenuInitImpl2() {
		//fprintf(a, "testHook MainMenu2 geth\n");
		int* scene = *(int**)0x5022A0; // g_MainMenuScene
		int* font = *(int**)0x526E3C; // g_FontMenu
		Scene_SetLabelFont(scene, 12, font);
	}

	int updateModList()
	{
		// Mod list data structure seems to be:
		// Every element has size 308
		// Metadata can be stored at elementpos + 53 (here: mod folder name)

		free(modList);
		modList = 0;
		WIN32_FIND_DATA findData;
		std::string searchPath(darkomenModPath);
		searchPath += "\\*";
		HANDLE handle = findFirstFile_orig(searchPath.c_str(), &findData);
		int dircount = 0;
		bool first = true;
		if (handle != INVALID_HANDLE_VALUE)
		{
			while (first || FindNextFile(handle, &findData))
			{
				first = false;
				if (findData.cFileName[0] != '.' && (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
				{
					++dircount;
				}
			}
			FindClose(handle);
		}

		detour::trace("Mod Menu: %d mod folders found", dircount);

		if (dircount == 0)
		{
			modList = (char*)calloc(2, 308);
			strcpy(modList, "Original Game");
			strcpy(modList + 308, "END OF LIST");
			return 0;
		}

		modList = (char*)calloc(dircount + 2, 308);
		strcpy(modList, "Original Game");

		handle = findFirstFile_orig(searchPath.c_str(), &findData);
		int i = 1;
		int index = 0;
		first = true;
		if (handle != INVALID_HANDLE_VALUE)
		{
			while (first || FindNextFile(handle, &findData))
			{
				first = false;
				if (findData.cFileName[0] != '.' && (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
				{
					std::string modfile(darkomenModPath + "\\");
					modfile += findData.cFileName;
					detour::trace("Checking Mod: %s", findData.cFileName);
					modfile += "\\Mod.ini";
					std::ifstream file(modfile);
					if (file.fail())
					{
						detour::trace("ERROR: Can't access %s", modfile.c_str());
						continue;
					}

					file.getline(modList + i * 308, 51);
					if (modList[i * 308] == '\0')
					{
						detour::trace("ERROR: First line of %s is empty", modfile.c_str());
						continue;
					}

					if (!strcmp(findData.cFileName, currentMod.c_str()))
					{
						index = i;
					}

					detour::trace("Mod is valid");
					snprintf(modList + i * 308 + 53, 253, "%s", findData.cFileName);
					file.close();
					++i;
				}
			}
			FindClose(handle);
		}
		strcpy(modList + i * 308, "END OF LIST");
		return index;
	}

	// Event handler when any menu item is hovered in the Mod Menu
	// No idea how that works, but other scenes do it the same way ;)
	int modMenuHovered(int, int, int, int id)
	{
		int* font = *(int**)0x526D70; // g_FontMenuHilite
		Scene_SetLabelFont(modMenuHandle, id, font);
		hoverSeen = true;
		if (id != lastHover)
		{
			lastHover = id;
			Sound_PlayBankSample(0, 5, 128);
		}
		return 1;
	}

	// Event handler when any menu item in the Mod Menu is clicked
	int modMenuClicked(int a1, int, int, int)
	{
		modMenuState = 2;
		// Unknown purpose, other scenes do it the same way :P
		Sound_PlayBankSample(0, 7, 255);
		Mouse_SetCursor(9);

		// LOAD returns to the main menu, which applies the mod. EXIT returns to the hub.
		modMenuNext = (a1 == 3) ? NEXT_MAINMENU : SCREEN_HUB;

		if (a1 == 3) // Load button
		{
			// Selected item in the mod menu
			int selectedIndex = Scene_GetListSelection_orig(modMenuHandle, 10);
			// First one is a special case to roll back to the original game
			if (selectedIndex <= 0)
			{
				detour::trace("Switching to: Original game");
				currentMod = "";
			}
			else
			{
				detour::trace("Switching to: %s", (modList + selectedIndex * 308 + 53));
				// The list is some very strange data structure ;)
				char buffer[MAX_PATH + 1] = { 0 };
				strncpy(buffer, (modList + selectedIndex * 308 + 53), MAX_PATH);
				currentMod = buffer;
			}
			config::setString("ModSelector", "LastMod", currentMod);
			undoChanges();
		}

		return 1;
	}


	// a1 = hotspot id
	int hubClicked(int a1, int, int, int)
	{
		Sound_PlayBankSample(0, 7, 255);
		modMenuNext = (a1 == 3) ? SCREEN_MODS : (a1 == 5) ? SCREEN_SETTINGS : (a1 == 7) ? SCREEN_SKIRMISH : (a1 == 9) ? SCREEN_REPLAY : NEXT_MAINMENU;
		modMenuState = 2;
		Mouse_SetCursor(9);
		return 1;
	}

	void buildHub()
	{
		int* font = *(int**)0x526E3C; // g_FontMenu
		modMenuHandle = createScene_orig("[PICTURES]\\OPTMULTI.BMP", 0, 0);
		int height = getFontHeight_orig(font);

		int w = getTextWidth_orig(font, "MOD SELECTOR");
		addLabel_orig(modMenuHandle, 320 - w / 2, 43, 0, 0, font, "MOD SELECTOR");

		// labels 2/4/6/8/10, hotspots 3/5/7/9/11
		const char* items[5] = { "SELECT MOD", "SETTINGS", "SKIRMISH", "REPLAY", "EXIT" };
		// spacing of the multiplayer menu, the block centred between the title and the bottom edge
		const int ys[5] = { 170, 220, 270, 320, 370 };
		for (int i = 0; i < 5; ++i)
		{
			__int16 id = (__int16)(2 + 2 * i);
			w = getTextWidth_orig(font, items[i]);
			addLabel_orig(modMenuHandle, 320 - w / 2, ys[i], id, 0, font, items[i]);
			if (id == 2 && modHookFailed) // SELECT MOD needs the Mods folder
			{
				disableLabel_orig(modMenuHandle, id);
				continue;
			}
			addLabelEventHandler_orig(modMenuHandle, 320 - w / 2, ys[i] - height, id + 1, 12288, w, height, 2,
				modMenuHovered, hubClicked, 0, 0, id);
		}
	}

	// Each setting is shown like "Pop-up help" in the game options: an X button and a check button from
	// opbutton.spr, of which one is selected (element state 0).
	struct SettingsRow
	{
		const char* key;     // darkpatch.ini [Patch]
		const char* label;
		const char* tooltipOff;
		const char* tooltipOn;
	};

	const SettingsRow settingsRows[] = {
		{ "DeploymentLimit", "INCREASE DEPLOYMENT LIMIT", "Up to 10 regiments on the battlefield", "Up to 20 regiments on the battlefield" },
		{ "ActivePause", "ACTIVE PAUSE", "No pause key in battle", "P or Pause freezes the battle, orders can still be given" },
		{ "FastForward", "FAST FORWARD", "Battles run at normal speed", "In single-player battles: F8 faster (up to x16), F7 slower" },
		{ "WasdCamera", "WASD CAMERA CONTROLS", "Camera only with the mouse and arrow keys", "W/A/S/D pan and Q/E rotate, hero strength moves to R" },
		{ "GameRecording", "GAME RECORDING", "Battles are not recorded", "Battles are recorded for REPLAY. In a replay: F8 faster, F7 slower, F9 stop" },
		{ "EnhancedRoster", "ENHANCED UNIT ROSTER", "The roster as in the original game", "Improve the roster (Displays stats and sprite)" },
		{ "RosterHeads", "3D HEADS IN ROSTER", "The painted leader pictures", "The leaders' 3D heads instead of the painted pictures" },
	};

	__int16 settingsLabelId(int row) { return (__int16)(10 + 3 * row); }
	__int16 settingsOffId(int row) { return (__int16)(11 + 3 * row); }
	__int16 settingsOnId(int row) { return (__int16)(12 + 3 * row); }

	void* opbuttonSprite = nullptr;

	// The game only shows tooltips while "Pop-up help" is on in the options.
	// The settings screen turns them on while it is open and restores the option afterwards.
	int* const g_TooltipsEnabled = (int*)0x526D8C;
	int savedTooltipsEnabled = -1;

	void syncSettingsRow(int row, bool on)
	{
		if (on)
		{
			Scene_SetElementState0(modMenuHandle, settingsOnId(row));
			Scene_SetElementState1(modMenuHandle, settingsOffId(row));
		}
		else
		{
			Scene_SetElementState1(modMenuHandle, settingsOnId(row));
			Scene_SetElementState0(modMenuHandle, settingsOffId(row));
		}
	}

	// a1 = element id of the clicked button. The patch itself is (un)loaded when the main menu is built.
	int settingsToggleClicked(int a1, int, int, int)
	{
		Sound_PlayBankSample(0, 7, 255);
		for (int row = 0; row < (int)(sizeof(settingsRows) / sizeof(settingsRows[0])); ++row)
		{
			if (a1 != settingsOffId(row) && a1 != settingsOnId(row))
				continue;
			bool on = (a1 == settingsOnId(row));
			config::setPatch(settingsRows[row].key, on);
			// set both buttons, clicking the selected button would otherwise deselect it
			syncSettingsRow(row, on);
			detour::trace("Settings: %s = %d", settingsRows[row].key, on ? 1 : 0);
		}
		return 1;
	}

	int settingsClicked(int, int, int, int)
	{
		Sound_PlayBankSample(0, 7, 255);
		modMenuNext = SCREEN_HUB;
		modMenuState = 2;
		Mouse_SetCursor(9);
		return 1;
	}

	void buildSettings()
	{
		int* font = *(int**)0x526E3C; // g_FontMenu
		if (!opbuttonSprite)
			opbuttonSprite = openSpriteFile_orig("[BOOKS]\\opbutton.spr");
		int* fontSmall = *(int**)0x526D84; // f_mensm.fnt
		modMenuHandle = createScene_orig("[PICTURES]\\OPTMULTI.BMP", 0, 0);
		savedTooltipsEnabled = *g_TooltipsEnabled;
		*g_TooltipsEnabled = 1;
		int height = getFontHeight_orig(font);
		int heightSmall = getFontHeight_orig(fontSmall);

		int w = getTextWidth_orig(font, "SETTINGS");
		addLabel_orig(modMenuHandle, 320 - w / 2, 43, 0, 0, font, "SETTINGS");

		// the buttons are about 32 px high and placed by their top edge, centre them on the text
		for (int row = 0; row < (int)(sizeof(settingsRows) / sizeof(settingsRows[0])); ++row)
		{
			const SettingsRow& r = settingsRows[row];
			int rowY = 100 + 38 * row; // text baseline
			int buttonY = rowY - heightSmall / 2 - 16;
			addLabel_orig(modMenuHandle, 130, rowY, settingsLabelId(row), 0, fontSmall, r.label);
			if (!opbuttonSprite)
				continue;
			addSpriteWithEvt_orig(modMenuHandle, 445, buttonY, settingsOffId(row), 0x6900, opbuttonSprite, 0x45, 2, 0,
				settingsToggleClicked, settingsToggleClicked, 0, 0, 0);
			setTooltip_orig(modMenuHandle, settingsOffId(row), r.tooltipOff);
			addSpriteWithEvt_orig(modMenuHandle, 483, buttonY, settingsOnId(row), 0x6900, opbuttonSprite, 0x42, 2, 0,
				settingsToggleClicked, settingsToggleClicked, 0, 0, 0);
			setTooltip_orig(modMenuHandle, settingsOnId(row), r.tooltipOn);
			syncSettingsRow(row, config::getPatch(r.key));
		}

		w = getTextWidth_orig(font, "EXIT");
		addLabel_orig(modMenuHandle, 320 - w / 2, 425, 2, 0, font, "EXIT");
		addLabelEventHandler_orig(modMenuHandle, 320 - w / 2, 425 - height, 3, 12288, w, height, 2,
			modMenuHovered, settingsClicked, 0, 0, 2);
	}


	// List screen in the style of the multiplayer map selection: title, list (id 10) with 308-byte items
	// ending in "END OF LIST", two buttons at the bottom (labels 2/4, hotspots 3/5).
	void buildListScreen(const char* title, const char* left, const char* right, eventFunc_t onClick, const char* list, int index)
	{
		int* font = *(int**)0x526E3C; // g_FontMenu
		int* font_booksw = *(int**)0x526E28;
		int* font_books = *(int**)0x526D7C;
		*(int*)0x527288 = (int)openSpriteFile_orig("[BOOKS]\\Menubut.spr");
		*(int*)0x527238 = (int)openSpriteFile_orig("[BOOKS]\\hilight.spr");
		void* menubut_spr = *(int**)0x527288;
		void* hilight_spr = *(int**)0x527238;
		modMenuHandle = createScene_orig("[PICTURES]\\LOADGAME.BMP", 0, 0);
		int width = getTextWidth_orig(font, title);
		int height = getFontHeight_orig(font);
		addLabel_orig(modMenuHandle, 320 - width / 2, 43, 0, 0, font, title);
		int leftWidth = getTextWidth_orig(font, left);
		int rightWidth = getTextWidth_orig(font, right);
		int leftPos = (-40 - rightWidth - leftWidth) / 2 + 320;
		int rightPos = leftPos + leftWidth + 40;
		addLabel_orig(modMenuHandle, leftPos, 455, 2, 0, font, left);
		addLabel_orig(modMenuHandle, rightPos, 455, 4, 0, font, right);
		addLabelEventHandler_orig(modMenuHandle, leftPos, 455 - height, 3, 12288,
			leftWidth, height, 2, modMenuHovered, onClick, 0, 0, 2);
		addLabelEventHandler_orig(modMenuHandle, rightPos, 455 - height, 5, 12288,
			rightWidth, height, 2, modMenuHovered, onClick, 0, 0, 4);
		addListCtrl_orig((int)modMenuHandle, 174, 83, 10, 2304, 293, 270, (int)menubut_spr,
			0, 473, 86, 473, 328, (int)hilight_spr, 0, (int)font_booksw, (int)font_books,
			list, index);
	}

	void buildModList()
	{
		int index = updateModList();
		buildListScreen("SELECT MOD", "LOAD", "EXIT", modMenuClicked, modList, index);
	}

	BYTE* const g_MouseButtonsDown = (BYTE*)0x568A76; // bit 1 = left button held
	bool waitForRelease = false;

	// Runs instead of the options screen while showModMenu is set.
	// modMenuState: 0 = build the current screen, 1 = run it, 2 = close it and continue with modMenuNext.
	int modMenu()
	{
		if (!showModMenu)
		{
			return optionMenu_orig();
		}

		if (modMenuState == 0)
		{
			detour::trace("Loading Mod Selector screen %d", modMenuScreen);
			if (modMenuScreen == SCREEN_MODS) buildModList();
			else if (modMenuScreen == SCREEN_SETTINGS) buildSettings();
			else if (modMenuScreen == SCREEN_SKIRMISH) skirmish::buildScreen();
			else if (modMenuScreen == SCREEN_REPLAY) replay::buildScreen();
			else buildHub();
			modMenuState = 1;
			Mouse_SetCursor(0);
			Input_ClearKeys();
			// The button that opened this screen is usually still down. A list selects the row under
			// the cursor while the button is held, so input waits until it is released.
			waitForRelease = true;
		}
		else if (modMenuState == 1)
		{
			// clear the hover highlight, modMenuHovered sets it again
			int* font = *(int**)0x526E3C; // g_FontMenu
			hoverSeen = false;
			if (waitForRelease && !(*g_MouseButtonsDown & 1))
				waitForRelease = false;
			if (!waitForRelease)
				Scene_ProcessInput((int)modMenuHandle);
			// nothing hovered: play the hover sound again when the cursor comes back
			if (!hoverSeen)
				lastHover = -1;
			Scene_Draw((int)modMenuHandle);
			Scene_Present((int)modMenuHandle);
			if (modMenuScreen == SCREEN_HUB)
			{
				if (!modHookFailed)
					Scene_SetLabelFont(modMenuHandle, 2, font); // SELECT MOD (stays grey when disabled)
				Scene_SetLabelFont(modMenuHandle, 4, font); // SETTINGS
				Scene_SetLabelFont(modMenuHandle, 6, font); // SKIRMISH
				Scene_SetLabelFont(modMenuHandle, 8, font); // REPLAY
				Scene_SetLabelFont(modMenuHandle, 10, font); // EXIT
			}
			else if (modMenuScreen == SCREEN_SETTINGS)
			{
				Scene_SetLabelFont(modMenuHandle, 2, font); // EXIT
			}
			else if (modMenuScreen == SCREEN_SKIRMISH)
			{
				if (skirmish::tickScreen())
					Scene_SetLabelFont(modMenuHandle, 2, font); // FIGHT (stays grey when disabled)
				Scene_SetLabelFont(modMenuHandle, 4, font); // BACK
			}
			else
			{
				Scene_SetLabelFont(modMenuHandle, 2, font); // LOAD / BACK
				Scene_SetLabelFont(modMenuHandle, 4, font); // EXIT / NEXT / START
			}
		}
		else
		{
			modMenuState = 0;
			freeScene_orig(modMenuHandle);
			modMenuHandle = 0;
			lastHover = -1;
			if (savedTooltipsEnabled != -1)
			{
				*g_TooltipsEnabled = savedTooltipsEnabled;
				savedTooltipsEnabled = -1;
			}
			int next = modMenuNext;
			modMenuNext = SCREEN_HUB;

			// The battle starts from runtimeLoop state 0xe, which skirmish::start has set. -1 keeps it.
			if (next == NEXT_SKIRMISH_START)
			{
				if (skirmish::startSelected())
				{
					showModMenu = false;
					modMenuScreen = SCREEN_HUB;
					detour::trace("Unloading Mod Selector (skirmish starts)");
					return -1;
				}
				next = SCREEN_SKIRMISH;
			}
			if (next == NEXT_REPLAY_START)
			{
				if (replay::startSelected())
				{
					showModMenu = false;
					modMenuScreen = SCREEN_HUB;
					detour::trace("Unloading Mod Selector (replay starts)");
					return -1;
				}
				next = SCREEN_REPLAY;
			}

			if (next == NEXT_MAINMENU)
			{
				showModMenu = false;
				modMenuScreen = SCREEN_HUB;
				detour::trace("Unloading Mod Selector (returning to Main Menu)");
				return 8;
			}
			modMenuScreen = next;
		}
		return -1;
	}

	void updateCurrentMod()
	{
		currentMod = config::getString("ModSelector", "LastMod");

		if (!currentMod.empty())
		{
			std::string modPath = getCurrentModPath();
			if (modPath.empty() || getFileAttributes_orig(modPath.c_str()) == INVALID_FILE_ATTRIBUTES)
			{
				detour::trace("Mod was invalid, reverting to original game");
				currentMod = "";
			}
		}
	}

	HANDLE WINAPI MyCreateFileA(
		LPCSTR lpFileName,
		DWORD dwDesiredAccess,
		DWORD dwShareMode,
		LPSECURITY_ATTRIBUTES lpSecurityAttributes,
		DWORD dwCreationDisposition,
		DWORD dwFlagsAndAttributes,
		HANDLE hTemplateFile
		)
	{

		if (modHookFailed || currentMod.empty())
		{
			// No mod loaded
			return createFile_orig(lpFileName, dwDesiredAccess, dwShareMode,
				lpSecurityAttributes, dwCreationDisposition, dwFlagsAndAttributes,
				hTemplateFile);
		}

		char fileName[MAX_PATH + 1];
		GetFullPathName(lpFileName, MAX_PATH + 1, fileName, NULL);

		detour::trace("CreateFile: %s", fileName);

		std::string newPath = toModPath(fileName);

		if (newPath.empty())
		{
			// File not in dark omen path
			return createFile_orig(lpFileName, dwDesiredAccess, dwShareMode,
				lpSecurityAttributes, dwCreationDisposition, dwFlagsAndAttributes,
				hTemplateFile);
		}

		HANDLE handle = createFile_orig(newPath.c_str(), dwDesiredAccess, dwShareMode,
			lpSecurityAttributes, dwCreationDisposition, dwFlagsAndAttributes,
			hTemplateFile);
		if (handle == INVALID_HANDLE_VALUE)
		{
			// dofix widescreen: a file of a Wide* folder that the mod only has in the normal folder
			handle = wide_assets::open(fileName, newPath, dwDesiredAccess, dwShareMode, lpSecurityAttributes,
				dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
			if (handle != INVALID_HANDLE_VALUE)
				return handle;

			// The file does not exist in the mod directory, open the original
			// file instead
			return createFile_orig(lpFileName, dwDesiredAccess, dwShareMode,
				lpSecurityAttributes, dwCreationDisposition, dwFlagsAndAttributes,
				hTemplateFile);
		}

		detour::trace("Redirected to: %s", newPath.c_str());
		return handle;
	}

	HANDLE WINAPI MyFindFirstFileA(
		LPCSTR lpFileName,
		LPWIN32_FIND_DATA lpFindFileData
		)
	{
		if (modHookFailed || currentMod.empty())
		{
			// No mod loaded
			return findFirstFile_orig(lpFileName, lpFindFileData);
		}

		char fileName[MAX_PATH + 1];
		GetFullPathName(lpFileName, MAX_PATH + 1, fileName, NULL);

		detour::trace("FindFirstFile: %s", fileName);

		std::string newPath = toModPath(fileName);
		if (newPath.empty())
		{
			// File not in dark omen path
			return findFirstFile_orig(lpFileName, lpFindFileData);
		}

		std::string originalPath = toLowerCase(fileName);

		// Savegame and 2parm are always redirected
		// This way only mod armies and mod savegames are displayed

		// This redirection is only done for FindFirstFile because this
		// is the API used to scan 2parm and Savegame

		std::string dopath_lc = toLowerCase(darkomenPath);
		// Redirect the Savegame path
		std::string savePath(dopath_lc);
		savePath += "\\savegame";

		if (startsWith(originalPath, savePath)) {
			std::string modsavePath(getCurrentModPath() + "\\SaveGame");

			// Create directory if missing
			if (getFileAttributes_orig(modsavePath.c_str()) == INVALID_FILE_ATTRIBUTES)
			{
				detour::trace("Creating save directory: %s", modsavePath.c_str());
				if (!CreateDirectoryA(modsavePath.c_str(), NULL)) {
					detour::trace("ERROR: Directory creation failed");
				}
			}

			detour::trace("Redirected to: %s", newPath.c_str());
			return findFirstFile_orig(newPath.c_str(), lpFindFileData);
		}

		// Redirect 2parm
		std::string _2parm(dopath_lc);
		std::string gamedata = _2parm + "\\gamedata";
		_2parm += "\\gamedata\\2parm";

		if (startsWith(originalPath, _2parm)) {
			std::string modgamedata(getCurrentModPath() + "\\GameData");
			std::string mod2parm(getCurrentModPath() + "\\GameData\\2parm");

			// Create directory if missing
			if (getFileAttributes_orig(mod2parm.c_str()) == INVALID_FILE_ATTRIBUTES)
			{
				if (getFileAttributes_orig(modgamedata.c_str()) == INVALID_FILE_ATTRIBUTES) {
					detour::trace("Creating GameData directory: %s", modgamedata.c_str());
					if (!CreateDirectoryA(modgamedata.c_str(), NULL)) {
						detour::trace("ERROR: Directory creation failed");
					}
				}
				detour::trace("Creating 2parm directory: %s", mod2parm.c_str());
				if (!CreateDirectoryA(mod2parm.c_str(), NULL)) {
					detour::trace("ERROR: Directory creation failed");
				}
			}

			detour::trace("Redirected to: %s", newPath.c_str());
			return findFirstFile_orig(newPath.c_str(), lpFindFileData);
		}

		if (getFileAttributes_orig(newPath.c_str()) == INVALID_FILE_ATTRIBUTES)
		{
			// Not in mod directory, use original path
			return findFirstFile_orig(lpFileName, lpFindFileData);
		}

		detour::trace("Redirected to: %s", newPath.c_str());

		return findFirstFile_orig(newPath.c_str(), lpFindFileData);
	}

	BOOL WINAPI MyDeleteFileA(
		LPCTSTR lpFileName
		)
	{
		if (modHookFailed || currentMod.empty())
		{
			// No mod loaded
			return deleteFile_orig(lpFileName);
		}

		char fileName[MAX_PATH + 1];
		GetFullPathName(lpFileName, MAX_PATH + 1, fileName, NULL);

		detour::trace("DeleteFile: %s", fileName);

		std::string newPath = toModPath(fileName);

		if (newPath.empty())
		{
			// File not in dark omen path
			return deleteFile_orig(lpFileName);
		}

		if (getFileAttributes_orig(newPath.c_str()) == INVALID_FILE_ATTRIBUTES)
		{
			// Redirected file does not exist, delete original file instead
			return deleteFile_orig(lpFileName);
		}

		// Delete redirected file
		detour::trace("Redirected to: %s", newPath.c_str());

		return deleteFile_orig(newPath.c_str());
	}

	BOOL WINAPI MyCopyFileA(LPCTSTR lpExistingFileName, LPCTSTR lpNewFileName, BOOL bFailIfExists)
	{
		if (modHookFailed || currentMod.empty())
		{
			// No mod loaded
			return copyFile_orig(lpExistingFileName, lpNewFileName, bFailIfExists);
		}

		char fileNameExisting[MAX_PATH + 1];
		char fileNameNew[MAX_PATH + 1];
		GetFullPathName(lpExistingFileName, MAX_PATH + 1, fileNameExisting, NULL);
		GetFullPathName(lpNewFileName, MAX_PATH + 1, fileNameNew, NULL);
		bool redirectExisting = true;
		bool redirectNew = true;

		detour::trace("CopyFile: %s to %s", fileNameExisting, fileNameNew);

		std::string newPathExisting = toModPath(fileNameExisting);
		std::string newPathNew = toModPath(fileNameNew);

		if (newPathExisting.empty() && newPathNew.empty())
		{
			// Source and target not in dark omen path
			return copyFile_orig(lpExistingFileName, lpNewFileName, bFailIfExists);
		}

		if (newPathExisting.empty()) {
			// Source file not in dark omen path
			redirectExisting = false;
			newPathExisting = fileNameExisting;
		}

		if (newPathNew.empty()) {
			// Target file not in dark omen path
			redirectNew = false;
			newPathNew = fileNameNew;
		}

		if (redirectExisting && getFileAttributes_orig(newPathExisting.c_str()) == INVALID_FILE_ATTRIBUTES) {
			// File being copied exists in dark omen path but not in mod path -> use non-redirected name
			newPathExisting = lpExistingFileName;
		}

		if (redirectNew) {
			// New file is in Dark omen directory and being redirected
			// Try creating target directory

			std::string newPathNewDirectory = getPathOfFile(newPathNew);
			if (getFileAttributes_orig(newPathNewDirectory.c_str()) == INVALID_FILE_ATTRIBUTES) {
				detour::trace("Creating directory: %s", newPathNewDirectory.c_str());
				if (!CreateDirectoryA(newPathNewDirectory.c_str(), NULL)) {
					detour::trace("ERROR: Directory creation failed");
				}
			}
		}

		// When the source file exists in the mod directory it will be copied, otherwise the original
		// When the target file should be copied to the Dark Omen directory it points now to the mod dir

		// Copy File
		detour::trace("Redirected to: %s -> %s", newPathExisting.c_str(), newPathNew.c_str());

		return copyFile_orig(newPathExisting.c_str(), newPathNew.c_str(), bFailIfExists);
	}

	BOOL WINAPI MySetFileAttributes(LPCTSTR lpFileName, DWORD dwFileAttributes)
	{
		if (modHookFailed || currentMod.empty())
		{
			// No mod loaded
			return setFileAttributes_orig(lpFileName, dwFileAttributes);
		}

		char fileName[MAX_PATH + 1];
		GetFullPathName(lpFileName, MAX_PATH + 1, fileName, NULL);

		detour::trace("SetFileAttributes: %s", fileName);

		std::string newPath = toModPath(fileName);

		if (newPath.empty())
		{
			// File not in dark omen path
			return setFileAttributes_orig(lpFileName, dwFileAttributes);
		}

		if (getFileAttributes_orig(newPath.c_str()) == INVALID_FILE_ATTRIBUTES)
		{
			// Redirected file does not exist, use original file
			return setFileAttributes_orig(lpFileName, dwFileAttributes);
		}

		// Delete redirected file
		detour::trace("Redirected to: %s", newPath.c_str());

		return setFileAttributes_orig(newPath.c_str(), dwFileAttributes);
	}

	DWORD WINAPI MyGetFileAttributes(LPCTSTR lpFileName)
	{
		if (modHookFailed || currentMod.empty())
		{
			// No mod loaded
			return getFileAttributes_orig(lpFileName);
		}

		char fileName[MAX_PATH + 1];
		GetFullPathName(lpFileName, MAX_PATH + 1, fileName, NULL);

		detour::trace("GetFileAttributes: %s", fileName);

		std::string newPath = toModPath(fileName);

		if (newPath.empty())
		{
			// File not in dark omen path
			return getFileAttributes_orig(lpFileName);
		}

		DWORD result = getFileAttributes_orig(newPath.c_str());
		if (result == INVALID_FILE_ATTRIBUTES)
		{
			// Redirected file does not exist, use original file
			return getFileAttributes_orig(lpFileName);
		}

		detour::trace("Redirected to: %s", newPath.c_str());

		return result;
	}

	BOOL WINAPI MySetCurrentDirectory(LPCTSTR lpPathName)
	{
		if (modHookFailed || currentMod.empty()) {
			// No mod loaded
			return setCurrentDirectory_orig(lpPathName);
		}

		char fileName[MAX_PATH + 1];
		GetFullPathName(lpPathName, MAX_PATH + 1, fileName, NULL);

		detour::trace("SetCurrentDirectory: %s", fileName);

		std::string newPath = toModPath(fileName);

		if (newPath.empty())
		{
			// File not in dark omen path
			return setCurrentDirectory_orig(lpPathName);
		}

		// Logic different to other hooks
		// Only redirect when the original path does not exist
		// When it exists SetCurrentDirectory will succeed and CreateFile redirection is possible
		if (getFileAttributes_orig(fileName) == INVALID_FILE_ATTRIBUTES)	{
			if (getFileAttributes_orig(newPath.c_str()) == INVALID_FILE_ATTRIBUTES)
			{
				// Redirected file does not exist, use original file
				return setCurrentDirectory_orig(lpPathName);
			}

			// Original folder does not exist, mod folder does -> redirect is safe
			detour::trace("Redirected to: %s", newPath.c_str());
			return setCurrentDirectory_orig(newPath.c_str());
		}

		detour::trace("Not redirected: Original folder exists");

		return setCurrentDirectory_orig(lpPathName);
	}

	LRESULT CALLBACK MyWindowProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
	{
		// Work around a crash when loosing focus
		if (uMsg == WM_ACTIVATEAPP) {
			detour::trace("WindowProc: Filtering WM_ACTIVEAPP");
			return 0;
		}
		if (uMsg == WM_MOUSEWHEEL)
			mouse_wheel::onWheel(GET_WHEEL_DELTA_WPARAM(wParam));

		return windowProc_orig(hwnd, uMsg, wParam, lParam);
	}
	void applyHooks()
	{
		//detour::hookFunc(hookOptionMenuInit, 0x414BD7);
		//detour::hookFunc(hookOptionMenuInit2, 0x414C96);
		//*(DWORD*)0x414BD2 = 480; // Exit Pos Option Menu
		detour::trace("Modifying Main Menu");
		// Rearrage menu items
		*(DWORD*)0x42C1E9 = 250-25; // New Campaign
		*(DWORD*)0x42C208 = 250-25;

		*(DWORD*)0x42C25D = 290-25; // Load
		*(DWORD*)0x42C289 = 290-25;

		*(DWORD*)0x42C2F1 = 330-25; // Multiplayer
		*(DWORD*)0x42C30E = 330-25;

		*(DWORD*)0x42C368 = 370-25; // Tutorial
		*(DWORD*)0x42C385 = 370-25;

		*(DWORD*)0x42C3DF = 410+15; // Options
		*(DWORD*)0x42C3FC = 410+15;

		*(DWORD*)0x42C455 = 450+15; // Quit
		*(DWORD*)0x42C472 = 450+15;

		detour::hookMid(0x42C42F, 5, hookMainMenuInitImpl);   // adds the MOD SELECTOR item
		detour::hookMid(0x42C5A8, 10, hookMainMenuInitImpl2); // sets its font every frame

		// Hook Option Menu and show Mod Menu instead
		detour::trace("Hooking Option Menu");
		detour::hook(optionMenu_orig, modMenu, "optionMenu");

		//detour::hook(replacePath_orig, replacePath, "replacePath");

		detour::trace("Hooking CreateFile");
		detour::hookApi(createFile_orig, MyCreateFileA, "kernel32.dll", "CreateFileA");

		detour::trace("Hooking FindFirstFile");
		detour::hookApi(findFirstFile_orig, MyFindFirstFileA, "kernel32.dll", "FindFirstFileA");

		detour::trace("Hooking DeleteFile");
		detour::hookApi(deleteFile_orig, MyDeleteFileA, "kernel32.dll", "DeleteFileA");

		detour::trace("Hooking CopyFile");
		detour::hookApi(copyFile_orig, MyCopyFileA, "kernel32.dll", "CopyFileA");

		detour::trace("Hooking SetFileAttributes");
		detour::hookApi(setFileAttributes_orig, MySetFileAttributes, "kernel32.dll", "SetFileAttributesA");

		detour::trace("Hooking GetFileAttributes");
		detour::hookApi(getFileAttributes_orig, MyGetFileAttributes, "kernel32.dll", "GetFileAttributesA");

		detour::trace("Hooking SetCurrentDirectory");
		detour::hookApi(setCurrentDirectory_orig, MySetCurrentDirectory, "kernel32.dll", "SetCurrentDirectoryA");

		detour::trace("Hooking WindowProc");
		detour::hook(windowProc_orig, MyWindowProc, "doWindowProc");

		char buffer[MAX_PATH + 1] = { 0 };
		GetModuleFileNameA(NULL, buffer, MAX_PATH);
		darkomenExePath = buffer;

		detour::trace("GetModuleFilename: %s", darkomenExePath.c_str());

		// Go up twice (first is in exe directory, next in DO directory)
		std::string doPath = getPathOfFile(getPathOfFile(darkomenExePath));
		if (doPath != "")
		{
			// Set up everything
			darkomenPath = doPath;
			detour::trace("Dark Omen path: %s", darkomenPath.c_str());
			darkomenPath = doPath;
			darkomenModPath = darkomenPath + "\\Mods";
			detour::trace("Mod folder path: %s", darkomenModPath.c_str());
			if (getFileAttributes_orig(darkomenModPath.c_str()) != INVALID_FILE_ATTRIBUTES)
			{
				// Yeah!
				detour::trace("Mods folder found");
				detour::trace("Initialization was successful");
				modHookFailed = false;
			}
			updateCurrentMod();
			patchEngRel();
			loadWHMTG();
			loadXSlots();
		}
		if (modHookFailed)
		{
			detour::trace("ERROR: Mods folder not found!");
			detour::trace("Initialization was NOT successful");
		}
	}

	// Patches the data segment of EngRel based on a patched EngRel in Prg dir
	void patchEngRel()
	{
		if (modHookFailed || engrelPatched)
		{
			return;
		}

		std::string modEngRelPath = getCurrentModPath();
		if (modEngRelPath.empty())
		{
			return;
		}

		// Path to modded EngRel patches are applied from
		modEngRelPath += "\\Prg\\EngRel.exe";

		FILE* modIn = openFile(modEngRelPath, "r");
		if (!modIn)
		{
			detour::trace("No EngRel found at %s. No patches applied.", modEngRelPath.c_str());
			return;
		}

		FILE* realIn = openFile(darkomenExePath, "r");
		if (!realIn)
		{
			detour::trace("ERROR: Couldn't access EngRel at %s. PLEASE REPORT THIS!", darkomenExePath.c_str());
			return;
		}

		detour::trace("Found EngRel at %s", modEngRelPath.c_str());

		// Read the data segment
		// BD000 -> 4BF000
		// FF3FF -> 5013FF
		fseek(modIn, 0xbd000, SEEK_SET);
		fseek(realIn, 0xbd000, SEEK_SET);

		const int dataseg_size = 271359;
		char modData[dataseg_size];
		char origData[dataseg_size];

		fread(modData, 1, dataseg_size, modIn);
		fread(origData, 1, dataseg_size, realIn);

		fclose(modIn);
		fclose(realIn);

		undoStruct undoStr;
		for (int i = 0; i < dataseg_size; ++i)
		{
			if (modData[i] != origData[i])
			{
				undoStr.addr = i;
				undoStr.value = origData[i];
				undoData.push_back(undoStr);
				char* data = (char*)(0x4BF000 + i);
				*data = modData[i];
			}
		}

		detour::trace("EngRel has been patched (%d changes applied)", undoData.size());

		engrelPatched = true;
	}

	// Revert EngRel changes
	void undoChanges()
	{
		if (whmtgPatched) {
			detour::trace("WHMTG: Unloading script");
			UnloadScript();
			whmtgPatched = false;
		}

		if (xslotsPatched) {
			detour::trace("XSlots: Unloading");
			xslots::Unload();
			xslotsPatched = false;
		}

		if (!engrelPatched) {
			return;
		}

		detour::trace("Reverting EngRel to original version");

		for (size_t i = 0; i < undoData.size(); ++i)
		{
			char* addr = (char*)(0x4BF000 + undoData[i].addr);
			char val = undoData[i].value;
			*addr = val;
		}

		detour::trace("%d changes have been reverted", undoData.size());

		undoData.clear();
		engrelPatched = false;
	}

	void loadWHMTG() {
		if (whmtgPatched) {
			return;
		}

		if (currentMod.empty()) {
			return;
		}

		std::string whmtg = getCurrentModPath() + "\\whmtg.txt";

		if (getFileAttributes_orig(whmtg.c_str()) == INVALID_FILE_ATTRIBUTES)
		{
			detour::trace("No whmtg.txt found at %s. No script loaded.", whmtg.c_str());
			return;
		}

		if (ImportScript(whmtg.c_str())) {
			whmtgPatched = true;
			detour::trace("WHMTG script loaded.");
		}
		else {
			detour::trace("ERROR: WHMTG script loading failed.");
		}
	}

	void loadXSlots() {
		if (xslotsPatched) {
			return;
		}

		if (currentMod.empty()) {
			return;
		}

		std::string whmtg = getCurrentModPath() + "\\PRG_ENG\\xslots.txt";

		if (getFileAttributes_orig(whmtg.c_str()) == INVALID_FILE_ATTRIBUTES) {
			detour::trace("No xslots.txt found at %s. No script loaded.", whmtg.c_str());
			return;
		}

		detour::trace("Loading XSlots.");

		// Error checking would be nice
		xslots::Load();
		xslotsPatched = true;
	}

	// Get path of currently enabled mod
	std::string getCurrentModPath()
	{
		if (currentMod.empty())
		{
			detour::trace("Current Mod: None (Original Game)");
			return "";
		}

		std::string modPath = darkomenModPath;
		modPath += "\\" + currentMod;

		//detour::trace("Current Mod: %s", currentMod.c_str());
		//detour::trace("Current Mod Path: %s", modPath.c_str());

		return modPath;
	}

	bool isInDarkOmenPath(const std::string& path) {
		std::string p = toLowerCase(path);
		std::string dopath = toLowerCase(darkomenPath);
		return startsWith(p, dopath);
	}

	std::string toModPath(const std::string& path) {
		if (!isInDarkOmenPath(path)) {
			return "";
		}

		size_t dopath_size = darkomenPath.size();

		std::string subdir = path.substr(dopath_size);

		return getCurrentModPath() + subdir;
	}

	std::string redirectToMod(const std::string& path)
	{
		if (modHookFailed || currentMod.empty())
			return path;
		char fullPath[MAX_PATH + 1];
		DWORD len = GetFullPathNameA(path.c_str(), sizeof(fullPath), fullPath, NULL);
		if (len == 0 || len > MAX_PATH)
			return path;
		std::string modPath = toModPath(fullPath);
		return modPath.empty() ? path : modPath;
	}

	std::string redirectFileToMod(const std::string& path)
	{
		std::string modPath = redirectToMod(path);
		if (modPath != path && getFileAttributes_orig(modPath.c_str()) != INVALID_FILE_ATTRIBUTES)
		{
			detour::trace("Redirected to: %s", modPath.c_str());
			return modPath;
		}
		return path;
	}
}
}

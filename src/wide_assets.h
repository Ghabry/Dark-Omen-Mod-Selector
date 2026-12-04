#pragma once

#include <windows.h>
#include <string>
#include <vector>

// dofix widescreen (DisplayMode 1) maps [BOOKS], [PICTURES] and [MAPS] to Graphics\WideBooks, WidePictures
// and WideMaps. Mods only ship the 640x480 folders, so their art would not show in widescreen. When the
// game opens a file of a wide folder that the mod does not have, the mod's file of the normal folder is
// used instead. A BMP that is larger in the wide folder becomes a composite: the game's wide picture with
// the mod's picture centred on it, where dofix also centres the menus (320, 120 for 640x480 in 1280x720).
namespace wide_assets
{
	// gamePath: full path of the file in the game folder. modPath: the same file in the mod folder, which
	// does not exist. Returns the opened replacement, or INVALID_HANDLE_VALUE when the file is not in a
	// wide folder, the mod has no normal version of it, or the composite cannot be made.
	HANDLE open(const std::string& gamePath, const std::string& modPath, DWORD access, DWORD share,
		LPSECURITY_ATTRIBUTES security, DWORD disposition, DWORD flags, HANDLE templateFile);

	// The BMP at widePath with the BMP legacyFile centred on it, in the format of the wide BMP
	bool compositeOnto(const std::string& widePath, const std::vector<unsigned char>& legacyFile, std::vector<unsigned char>& out);

	// True while dofix widescreen maps [PICTURES] to Graphics\WidePictures
	bool isWidescreen();
}

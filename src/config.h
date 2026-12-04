#pragma once

#include <string>

// darkpatch.ini next to DarkOmen.exe
namespace config {
	/** Full path of darkpatch.ini (exe folder) */
	const std::string& iniPath();

	/** Reads a [Patch] key. A missing key is added with its default, so the file lists every patch. */
	bool getPatch(const char* key, bool defaultValue);

	/** Writes [Patch] key = 1 / 0 */
	void setPatch(const char* key, bool on);

	/** Reads a string key, "" when missing */
	std::string getString(const char* section, const char* key);

	/** Writes a string key */
	void setString(const char* section, const char* key, const std::string& value);

	/** Reads a [Patch] key, the default comes from the patch table */
	bool getPatch(const char* key);

	/**
	 * Loads or unloads the patches to match darkpatch.ini.
	 * Runs at startup and whenever the main menu is built, so changes made in Settings apply there.
	 */
	void applyPatches();
}

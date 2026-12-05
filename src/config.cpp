#include "config.h"
#include "header.h"
#include "detour.h"
#include <windows.h>
#include <cstdlib>
#include <cstring>

namespace config {
	const std::string& iniPath()
	{
		static std::string path;
		if (path.empty())
		{
			char buf[MAX_PATH + 1] = { 0 };
			GetModuleFileNameA(NULL, buf, MAX_PATH);
			char* slash = strrchr(buf, '\\');
			if (slash)
				slash[1] = '\0';
			else
				buf[0] = '\0';
			path = std::string(buf) + "darkpatch.ini";
		}
		return path;
	}

	bool getPatch(const char* key, bool defaultValue)
	{
		char buf[16];
		GetPrivateProfileStringA("Patch", key, "", buf, sizeof(buf), iniPath().c_str());
		if (buf[0] == '\0')
		{
			setPatch(key, defaultValue);
			return defaultValue;
		}
		return atoi(buf) != 0;
	}

	void setPatch(const char* key, bool on)
	{
		WritePrivateProfileStringA("Patch", key, on ? "1" : "0", iniPath().c_str());
	}

	std::string getString(const char* section, const char* key)
	{
		char buf[MAX_PATH + 1];
		GetPrivateProfileStringA(section, key, "", buf, sizeof(buf), iniPath().c_str());
		return buf;
	}

	void setString(const char* section, const char* key, const std::string& value)
	{
		WritePrivateProfileStringA(section, key, value.c_str(), iniPath().c_str());
	}

	// Optional patches switched by darkpatch.ini [Patch]
	struct Patch
	{
		const char* key;
		bool defaultOn;
		void (*load)();
		void (*unload)();
		bool loaded;
	};

	Patch patches[] = {
		{ "SkipIntro", false, skip_intro::Load, skip_intro::Unload, false },
		{ "DeploymentLimit", false, deployment_limit::Load, deployment_limit::Unload, false },
		{ "ActivePause", false, active_pause::Load, active_pause::Unload, false },
		{ "FastForward", false, fast_forward::Load, fast_forward::Unload, false },
		{ "WasdCamera", false, camera_wasd::Load, camera_wasd::Unload, false },
		{ "GameRecording", false, game_recording::Load, game_recording::Unload, false },
		{ "RecordingDebug", false, recording_debug::Load, recording_debug::Unload, false },
		{ "EnhancedRoster", false, book_stats::Load, book_stats::Unload, false },
		{ "RosterHeads", false, roster_heads::Load, roster_heads::Unload, false },
	};

	bool getPatch(const char* key)
	{
		for (const Patch& p : patches)
		{
			if (!strcmp(p.key, key))
				return getPatch(key, p.defaultOn);
		}
		return getPatch(key, false);
	}

	void applyPatches()
	{
		for (Patch& p : patches)
		{
			bool on = getPatch(p.key, p.defaultOn);
			if (on == p.loaded)
				continue;
			darkomen::detour::trace("Patch %s: %s", p.key, on ? "load" : "unload");
			if (on) p.load();
			else p.unload();
			p.loaded = on;
		}
	}
}

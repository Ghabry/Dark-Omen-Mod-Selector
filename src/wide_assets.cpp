#include "wide_assets.h"
#include "detour.h"
#include "functions.h"
#include "util.h"
#include "modmenu.h"
#include <vector>
#include <unordered_map>
#include <cstring>

namespace wide_assets
{
	using darkomen::detour::trace;

	struct Folder
	{
		const char* wide;    // lower case, as in the full path
		const char* normal;  // the same folder in the mod
		const char* tag;     // prefix of the cached composites
	};

	const Folder folders[3] = {
		{ "\\graphics\\widebooks\\", "\\Graphics\\Books\\", "Books" },
		{ "\\graphics\\widepictures\\", "\\Graphics\\Pictures\\", "Pictures" },
		{ "\\graphics\\widemaps\\", "\\Graphics\\Maps\\", "Maps" },
	};

	// An uncompressed BMP with 8 or 24 bits per pixel
	struct Bitmap
	{
		std::vector<BYTE> file;
		int width = 0;
		int height = 0;
		int bpp = 0;
		bool bottomUp = true;
		DWORD bits = 0;
		int stride = 0;
		const BYTE* palette = nullptr; // BGRA entries
		int paletteCount = 0;

		bool parse()
		{
			if (file.size() < 54 || file[0] != 'B' || file[1] != 'M')
				return false;
			bits = *(DWORD*)&file[10];
			DWORD infoSize = *(DWORD*)&file[14];
			width = *(int*)&file[18];
			int h = *(int*)&file[22];
			bpp = *(WORD*)&file[28];
			DWORD compression = *(DWORD*)&file[30];
			DWORD used = *(DWORD*)&file[46];
			if (infoSize < 40 || compression != 0 || (bpp != 8 && bpp != 24) || width <= 0 || h == 0)
				return false;
			bottomUp = h > 0;
			height = h > 0 ? h : -h;
			stride = (width * bpp / 8 + 3) & ~3;
			if (bpp == 8)
			{
				paletteCount = used ? (int)used : 256;
				if (paletteCount > 256 || 14 + infoSize + paletteCount * 4 > bits)
					return false;
				palette = &file[14 + infoSize];
			}
			return bits + (size_t)stride * height <= file.size();
		}

		BYTE* row(int y)
		{
			return &file[bits + (size_t)stride * (bottomUp ? height - 1 - y : y)];
		}

		// 0x00RRGGBB
		DWORD color(int x, int y)
		{
			const BYTE* p = row(y);
			if (bpp == 24)
				return (p[x * 3 + 2] << 16) | (p[x * 3 + 1] << 8) | p[x * 3];
			int i = p[x];
			if (i >= paletteCount)
				return 0;
			const BYTE* c = palette + i * 4;
			return (c[2] << 16) | (c[1] << 8) | c[0];
		}
	};

	bool readFile(const std::string& path, std::vector<BYTE>& out)
	{
		HANDLE h = createFile_orig(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
		if (h == INVALID_HANDLE_VALUE)
			return false;
		DWORD size = GetFileSize(h, NULL);
		DWORD got = 0;
		bool ok = size != INVALID_FILE_SIZE && size > 0;
		if (ok)
		{
			out.resize(size);
			ok = ReadFile(h, &out[0], size, &got, NULL) && got == size;
		}
		CloseHandle(h);
		return ok;
	}

	bool lastWrite(const std::string& path, FILETIME& time)
	{
		WIN32_FILE_ATTRIBUTE_DATA data;
		if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &data))
			return false;
		time = data.ftLastWriteTime;
		return true;
	}

	// Nearest palette entry by squared RGB distance
	BYTE nearestIndex(const Bitmap& bmp, DWORD rgb)
	{
		int r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
		int best = 0;
		int bestDistance = 0x7FFFFFFF;
		for (int i = 0; i < bmp.paletteCount; ++i)
		{
			const BYTE* c = bmp.palette + i * 4;
			int dr = c[2] - r, dg = c[1] - g, db = c[0] - b;
			int d = dr * dr + dg * dg + db * db;
			if (d < bestDistance)
			{
				bestDistance = d;
				best = i;
			}
		}
		return (BYTE)best;
	}

	// The wide picture with the mod picture centred on it, in the format of the wide picture
	bool composite(Bitmap& wide, Bitmap& legacy)
	{
		int left = (wide.width - legacy.width) / 2;
		int top = (wide.height - legacy.height) / 2;
		bool samePalette = wide.bpp == 8 && legacy.bpp == 8 && wide.paletteCount == legacy.paletteCount
			&& memcmp(wide.palette, legacy.palette, wide.paletteCount * 4) == 0;
		std::unordered_map<DWORD, BYTE> indices;
		for (int y = 0; y < legacy.height; ++y)
		{
			BYTE* out = wide.row(top + y);
			for (int x = 0; x < legacy.width; ++x)
			{
				if (wide.bpp == 24)
				{
					DWORD c = legacy.color(x, y);
					BYTE* p = out + (left + x) * 3;
					p[0] = (BYTE)c;
					p[1] = (BYTE)(c >> 8);
					p[2] = (BYTE)(c >> 16);
				}
				else if (samePalette)
				{
					out[left + x] = legacy.row(y)[x];
				}
				else
				{
					DWORD c = legacy.color(x, y);
					auto it = indices.find(c);
					if (it == indices.end())
						it = indices.emplace(c, nearestIndex(wide, c)).first;
					out[left + x] = it->second;
				}
			}
		}
		return true;
	}

	bool compositeOnto(const std::string& widePath, const std::vector<BYTE>& legacyFile, std::vector<BYTE>& out)
	{
		Bitmap wide, legacy;
		legacy.file = legacyFile;
		if (!readFile(widePath, wide.file) || !wide.parse() || !legacy.parse() || legacy.width > wide.width || legacy.height > wide.height)
			return false;
		composite(wide, legacy);
		out.swap(wide.file);
		return true;
	}

	bool isWidescreen()
	{
		return toLowerCase(replacePath_orig("[PICTURES]")).find("widepictures") != std::string::npos;
	}

	// Composite of a wide BMP, written to the temp folder and reused while it is newer than both sources.
	// Returns the path of the file to open: the composite, the mod file when it already has the wide size,
	// or "" to use the game's wide file.
	// cacheName: unique per mod folder and file, e.g. "Pictures_MAINMENU.BMP"
	std::string compositePath(const std::string& gamePath, const std::string& legacyPath, const std::string& cacheName)
	{
		char temp[MAX_PATH];
		DWORD len = GetTempPathA(sizeof(temp), temp);
		if (len == 0 || len > 200)
			return "";
		std::string dir = std::string(temp) + "darkomen_wide";
		std::string cache = dir + "\\" + darkomen::modmenu::currentMod + "_" + cacheName;
		for (size_t i = dir.size() + 1; i < cache.size(); ++i)
		{
			if (strchr("\\/:*?\"<>|", cache[i]))
				cache[i] = '_';
		}

		FILETIME cacheTime, gameTime, legacyTime;
		if (lastWrite(cache, cacheTime) && lastWrite(gamePath, gameTime) && lastWrite(legacyPath, legacyTime)
			&& CompareFileTime(&cacheTime, &gameTime) >= 0 && CompareFileTime(&cacheTime, &legacyTime) >= 0)
			return cache;

		Bitmap wide, legacy;
		if (!readFile(gamePath, wide.file) || !readFile(legacyPath, legacy.file) || !wide.parse() || !legacy.parse())
		{
			trace("Wide assets: %s or %s is not a plain 8 or 24 bit BMP, mod picture not used", gamePath.c_str(), legacyPath.c_str());
			return "";
		}
		if (legacy.width >= wide.width && legacy.height >= wide.height)
			return legacyPath;
		if (legacy.width > wide.width || legacy.height > wide.height)
		{
			trace("Wide assets: %s (%dx%d) does not fit into %dx%d, mod picture not used", legacyPath.c_str(),
				legacy.width, legacy.height, wide.width, wide.height);
			return "";
		}
		composite(wide, legacy);

		CreateDirectoryA(dir.c_str(), NULL);
		HANDLE h = createFile_orig(cache.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
		DWORD written = 0;
		bool ok = h != INVALID_HANDLE_VALUE && WriteFile(h, &wide.file[0], (DWORD)wide.file.size(), &written, NULL)
			&& written == wide.file.size();
		if (h != INVALID_HANDLE_VALUE)
			CloseHandle(h);
		if (!ok)
		{
			trace("Wide assets: cannot write %s", cache.c_str());
			return "";
		}
		trace("Wide assets: %s composited onto %s", legacyPath.c_str(), gamePath.c_str());
		return cache;
	}

	HANDLE open(const std::string& gamePath, const std::string& modPath, DWORD access, DWORD share,
		LPSECURITY_ATTRIBUTES security, DWORD disposition, DWORD flags, HANDLE templateFile)
	{
		// Only reading existing files: anything the game writes stays where it is
		if ((access & GENERIC_WRITE) || disposition != OPEN_EXISTING)
			return INVALID_HANDLE_VALUE;
		std::string game = toLowerCase(gamePath);
		std::string modDir = darkomen::modmenu::getCurrentModPath();
		if (modDir.empty() || game.size() <= darkomen::modmenu::darkomenPath.size() || modPath.size() <= modDir.size())
			return INVALID_HANDLE_VALUE;
		std::string sub = game.substr(darkomen::modmenu::darkomenPath.size());
		for (const Folder& folder : folders)
		{
			if (!startsWith(sub, folder.wide))
				continue;
			std::string name = gamePath.substr(darkomen::modmenu::darkomenPath.size() + strlen(folder.wide));
			std::string legacyPath = modDir + folder.normal + name;
			if (getFileAttributes_orig(legacyPath.c_str()) == INVALID_FILE_ATTRIBUTES)
				return INVALID_HANDLE_VALUE;

			std::string path = legacyPath;
			std::string lower = toLowerCase(name);
			if (lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".bmp") == 0)
			{
				// MAPBORD.BMP frames the 1280x720 overhead view: the wide version is a different picture,
				// not the 640x480 one with borders, so the game's stays
				if (lower == "mapbord.bmp")
					return INVALID_HANDLE_VALUE;

				// A picture only the mod has, e.g. the book picture of an x-slot unit. There is no wide version
				// to composite onto, so the mod's own file is used.
				if (getFileAttributes_orig(gamePath.c_str()) == INVALID_FILE_ATTRIBUTES)
				{
					HANDLE h = createFile_orig(legacyPath.c_str(), access, share, security, disposition, flags, templateFile);
					if (h != INVALID_HANDLE_VALUE)
						trace("Redirected to: %s (no wide version in the game)", legacyPath.c_str());
					return h;
				}

				path = compositePath(gamePath, legacyPath, std::string(folder.tag) + "_" + name);
				if (path.empty())
					return INVALID_HANDLE_VALUE;
			}
			HANDLE h = createFile_orig(path.c_str(), access, share, security, disposition, flags, templateFile);
			if (h != INVALID_HANDLE_VALUE)
				trace("Redirected to: %s", path.c_str());
			return h;
		}
		return INVALID_HANDLE_VALUE;
	}
}

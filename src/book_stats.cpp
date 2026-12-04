// Regiment stats in the book: shows the attributes M WS BS S T W I A Ld of the rank and file on the
// left page of the troop roster regiment pages (campaign and multiplayer army editor) and of the
// multiplayer regiment catalogue, centred under the regiment name.
// The values are the ones the regiment fights with: the army file values plus the experience level bonus
// that the game adds when the regiment is placed on the battlefield.

#include "header.h"
#include "detour.h"
#include "functions.h"
#include <cstdio>
#include <cstring>

namespace book_stats
{
	using BuildPage_t = void (*)(unsigned int page);
	BuildPage_t Book_BuildPage_orig = reinterpret_cast<BuildPage_t>(0x40ABA0);
	BuildPage_t Catbook_BuildPage_orig = reinterpret_cast<BuildPage_t>(0x409620);
	auto DO_addLabel = reinterpret_cast<void* (*)(void* scene, int x, int y, __int16 id, int flags, void* font, const char* text)>(0x4855A0);
	auto SceneElem_SetTooltip = reinterpret_cast<void (*)(void* element, const char* text)>(0x4863A0);

	void** const g_BookScene = (void**)0x538C0C;
	unsigned int* const g_BookPageCount = (unsigned int*)0x539D88;
	int* const g_BookPages = (int*)0x539090; // 4 ints per page: type, regiment index, ...
	BYTE** const g_ArmyRegiments = (BYTE**)0x526E30;
	int* const g_ArmyRegimentCount = (int*)0x526E48;
	BYTE** const g_MPCatalogueRegiments = (BYTE**)0x53A14C;
	int* const g_MPCatalogueCount = (int*)0x53A264;
	char** const g_UnitNames = (char**)0x4E2640;
	void** const g_FontBooks = (void**)0x526D7C;  // f_books.fnt, the description text of the right page
	void** const g_BookTitleFont = (void**)0x538BEC; // f_title.fnt, the regiment name

	const int pageTypeRegiment = 1;
	const int regimentSize = 0xBC;
	const int unitNameCount = 79;

	// Regiment fields (army file layout)
	const int offCustomName = 0x16;
	const int offNameId = 0x36;
	const int offStats = 0x40; // 9 bytes, rank and file
	const int offMissile = 0x4E;
	const int offExperience = 0x9C;

	const char* const headers[9] = { "M", "WS", "BS", "S", "T", "W", "I", "A", "Ld" };
	const char* const tooltips[9] = { "Movement", "Weapon Skill", "Ballistic Skill", "Strength", "Toughness",
		"Wounds", "Initiative", "Attack", "Leadership" };

	// The name is a centred text box 240 pixels wide whose first line starts at the box top
	const int nameBoxWidth = 240;
	const int nameMaxLines = 3; // box height 100 / line height 32

	// Rows in f_books: header baseline, value baseline 13 below. The header starts 20 pixels below the
	// baseline of the last name line, which keeps it clear of the descenders of the gothic font.
	const int headerGap = 20;
	const int valueOffset = 13;
	const int columnPitch = 22;

	// Catalogue: the money bag (top 382) and the gold amount sit below the name. If a three line name
	// leaves no room, the row goes right of the gold amount instead, in narrower columns.
	const int catalogueLowestValueY = 380;
	const int catalogueFallbackX = 165;
	const int catalogueFallbackPitch = 17;
	const int catalogueFallbackHeaderY = 390;

	bool installed = false;
	bool enabled = false;

	// Same line breaking as the game's centred text box: words keep their trailing space and a line
	// breaks when the next word would make it wider than the box.
	int countNameLines(void* font, const char* text)
	{
		int lines = 0;
		int lineWidth = 0;
		const char* p = text;
		while (*p)
		{
			char word[256];
			int n = 0;
			while (p[n] && n < (int)sizeof(word) - 1)
			{
				word[n] = p[n];
				++n;
				if (p[n - 1] == ' ')
					break;
			}
			word[n] = '\0';
			p += n;
			int w = getTextWidth_orig(font, word);
			if (nameBoxWidth < lineWidth + w)
			{
				++lines;
				lineWidth = 0;
			}
			lineWidth += w;
		}
		if (text[0])
			++lines;
		return lines < nameMaxLines ? lines : nameMaxLines;
	}

	// Rank and file stats plus the level bonus of improveAttributes: level 2 +1 BS for missile troops,
	// else +1 WS, level 3 +1 S and +1 Ld, level 4 +1 T.
	void readStats(const BYTE* regiment, int stats[9])
	{
		for (int i = 0; i < 9; ++i)
			stats[i] = regiment[offStats + i];
		short experience = *(const short*)(regiment + offExperience);
		if (experience >= 1000)
		{
			if (regiment[offMissile] != 0)
				stats[2] += 1;
			else
				stats[1] += 1;
		}
		if (experience >= 3000)
		{
			stats[3] += 1;
			stats[8] += 1;
		}
		if (experience >= 6000)
			stats[4] += 1;
	}

	void addCentredLabel(void* scene, void* font, int centreX, int y, const char* text, const char* tooltip)
	{
		int w = getTextWidth_orig(font, text);
		void* label = DO_addLabel(scene, centreX - w / 2, y, -1, 0, font, text);
		if (label && tooltip)
			SceneElem_SetTooltip(label, tooltip);
	}

	void drawStats(const BYTE* regiment, int firstCentreX, int pitch, int headerY)
	{
		void* scene = *g_BookScene;
		void* font = *g_FontBooks;
		int stats[9];
		readStats(regiment, stats);
		for (int i = 0; i < 9; ++i)
		{
			char value[8];
			snprintf(value, sizeof(value), "%d", stats[i]);
			int x = firstCentreX + i * pitch;
			addCentredLabel(scene, font, x, headerY, headers[i], tooltips[i]);
			addCentredLabel(scene, font, x, headerY + valueOffset, value, tooltips[i]);
		}
	}

	// Returns the regiment index of a regiment page, or -1
	int regimentOfPage(unsigned int page)
	{
		if (page >= *g_BookPageCount || page >= 200)
			return -1;
		if (g_BookPages[page * 4] != pageTypeRegiment)
			return -1;
		return g_BookPages[page * 4 + 1];
	}

	const char* unitName(const BYTE* regiment)
	{
		int id = *(const short*)(regiment + offNameId);
		if (id < 0 || id >= unitNameCount || !g_UnitNames[id])
			return "";
		return g_UnitNames[id];
	}

	bool ready()
	{
		return enabled && *g_BookScene && *g_FontBooks && *g_BookTitleFont;
	}

	// Troop roster, regiment page: name box at (40, 300)
	void bookBuildPageHook(unsigned int page)
	{
		Book_BuildPage_orig(page);
		if (!ready())
			return;
		int index = regimentOfPage(page);
		if (index < 0 || index >= *g_ArmyRegimentCount || !*g_ArmyRegiments)
			return;
		const BYTE* regiment = *g_ArmyRegiments + index * regimentSize;
		const char* name = (const char*)regiment + offCustomName;
		if (!name[0])
			name = unitName(regiment);
		int lines = countNameLines(*g_BookTitleFont, name);
		int lastBaseline = 300 + lines * getFontHeight_orig(*g_BookTitleFont);
		drawStats(regiment, 160 - 4 * columnPitch, columnPitch, lastBaseline + headerGap);
	}

	// Multiplayer regiment catalogue: name box at (60, 280), gold amount below it
	void catbookBuildPageHook(unsigned int page)
	{
		Catbook_BuildPage_orig(page);
		if (!ready())
			return;
		int index = regimentOfPage(page);
		if (index < 0 || index >= *g_MPCatalogueCount || !*g_MPCatalogueRegiments)
			return;
		const BYTE* regiment = *g_MPCatalogueRegiments + index * regimentSize;
		int lines = countNameLines(*g_BookTitleFont, unitName(regiment));
		int headerY = 280 + lines * getFontHeight_orig(*g_BookTitleFont) + headerGap;
		if (headerY + valueOffset <= catalogueLowestValueY)
			drawStats(regiment, 180 - 4 * columnPitch, columnPitch, headerY);
		else
			drawStats(regiment, catalogueFallbackX, catalogueFallbackPitch, catalogueFallbackHeaderY);
	}

	void Load()
	{
		if (!installed)
		{
			darkomen::detour::hook(Book_BuildPage_orig, bookBuildPageHook, "Book_BuildPage");
			darkomen::detour::hook(Catbook_BuildPage_orig, catbookBuildPageHook, "Catbook_BuildPage");
			installed = true;
		}
		enabled = true;
	}

	// The hooks stay installed and only call the original pages while the setting is off
	void Unload()
	{
		enabled = false;
	}
}

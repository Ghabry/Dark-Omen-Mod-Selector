// Regiment stats in the book: shows the attributes M WS BS S T W I A Ld of the rank and file on the
// left page of the troop roster regiment pages (campaign and multiplayer army editor) and of the
// multiplayer regiment catalogue, centred under the regiment name.
// The values are the ones the regiment fights with: the army file values plus the experience level bonus
// that the game adds when the regiment is placed on the battlefield.
// Right of the stats row the page shows the battle sprite of the rank and file, standing as at the start
// of a battle. Artillery shows its machine (the leader model) next to a crewman.
// On the right page the leader's live 3D head covers the painted leader picture (book_head.cpp).

#include "header.h"
#include "detour.h"
#include "functions.h"
#include <cstdio>

namespace book_stats
{
	// Sprite file as loaded by openSpriteFile
	struct SprFileHeader
	{
		char id[4];
		DWORD fileSize;
		DWORD headerSize;
		DWORD frameDataOffset;
		DWORD colourTableOffset;
		DWORD colourTableEntries;
		DWORD paletteCount;
		DWORD frameCount;
	};

	struct SprFrameHeader
	{
		BYTE type;
		BYTE compression;
		WORD colourCount;
		short x;
		short y;
		WORD width;
		WORD height;
		DWORD dataOffset;
		DWORD compressedSize;
		DWORD uncompressedSize;
		DWORD colourOffset;
		DWORD padding;
	};

	struct Sprite
	{
		char magic[4];
		SprFileHeader* file;
		SprFrameHeader* frames;
		BYTE* pixels;
		DWORD* colours;
	};

	using BuildPage_t = void (*)(unsigned int page);
	using Run_t = int (*)();
	BuildPage_t Book_BuildPage_orig = reinterpret_cast<BuildPage_t>(0x40ABA0);
	BuildPage_t Catbook_BuildPage_orig = reinterpret_cast<BuildPage_t>(0x409620);
	Run_t Book_Run_orig = reinterpret_cast<Run_t>(0x408620);
	Run_t Catbook_Run_orig = reinterpret_cast<Run_t>(0x4090C0);
	auto DO_addLabel = reinterpret_cast<void* (*)(void* scene, int x, int y, __int16 id, int flags, void* font, const char* text)>(0x4855A0);
	auto SceneElem_SetTooltip = reinterpret_cast<void (*)(void* element, const char* text)>(0x4863A0);
	auto addSprite = reinterpret_cast<void* (*)(void* scene, int x, int y, __int16 id, int flags, Sprite* sprite, unsigned int frame)>(0x485130);
	auto openSprite = reinterpret_cast<Sprite* (*)(const char* path)>(0x4821C0);
	auto Sprite_Free = reinterpret_cast<void (*)(Sprite* sprite)>(0x482350);
	auto rgb = reinterpret_cast<DWORD (*)(DWORD colour)>(0x489800); // 0xRRGGBB to the display format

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

	// Sprite types and animation scripts. Both tables are read through the pointers the game code uses,
	// because the x-slots patch moves them when a mod adds units.
	DWORD* const spriteTableRef = (DWORD*)0x42B705; // address of the table's first handle field (+0x28)
	const DWORD spriteTableOriginal = 0x4CEB50;
	const int spriteSlotSize = 0x2C;
	const int spriteNameOffset = 4;
	const int spriteNameSize = 0x20;
	short** const animIndexRef = (short**)0x47FE01;
	DWORD* const g_AnimScriptPtrs = (DWORD*)0x4EB358;
	const int animScriptPtrCount = 588;
	const int animStand = 1;

	const int pageTypeRegiment = 1;
	const int regimentSize = 0xBC;
	const int unitNameCount = 79;

	// Regiment fields (army file layout)
	const int offRankSprite = 0x14;
	const int offCustomName = 0x16;
	const int offNameId = 0x36;
	const int offStats = 0x40; // 9 bytes, rank and file
	const int offMissile = 0x4E;
	const int offLeaderSprite = 0x54;
	const int offExperience = 0x9C;

	const char* const headers[9] = { "M", "WS", "BS", "S", "T", "W", "I", "A", "Ld" };
	const char* const tooltips[9] = { "Movement", "Weapon Skill", "Ballistic Skill", "Strength", "Toughness",
		"Wounds", "Initiative", "Attack", "Leadership" };

	// The name is a centred text box 240 pixels wide whose first line starts at the box top
	const int nameBoxWidth = 240;
	const int nameMaxLines = 3; // box height 100 / line height 32
	const int nameDescent = 4;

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

	// Battle sprite: 3/4 front view, the figure turned to the left towards the stats.
	// Direction 4 of 8 faces the camera, 8 of 16 for the 16 direction machines.
	const int viewDirection8 = 5;
	const int viewDirection16 = 10;
	const int figureGap = 3;
	const int spriteGap = 4; // between the stats row, the name and the sprite
	const int spriteBottomBelowValues = 2;
	const DWORD shadowKey = 0x00FFFF; // cyan marks the shadow in battle sprites
	const DWORD shadowColour = 0x5A4628;

	struct PageGeometry
	{
		int centreX;
		int boxTop;
		int left;
		int right;
		int bottom;
	};

	const PageGeometry bookPage = { 160, 300, 20, 308, 452 };
	const PageGeometry cataloguePage = { 180, 280, 28, 312, 432 };

	struct Figure
	{
		Sprite* sprite;
		unsigned int frame;
		int x;
		int y;
		int width;
		int height;
	};

	const int maxFigures = 2;
	Sprite* loadedSprites[maxFigures] = {};

	bool installed = false;
	bool enabled = false;

	// Same line breaking as the game's centred text box: words keep their trailing space and a line
	// breaks when the next word would make it wider than the box. Returns the number of lines and
	// the width of each line.
	int measureNameLines(void* font, const char* text, int widths[nameMaxLines])
	{
		for (int i = 0; i < nameMaxLines; ++i)
			widths[i] = 0;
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
				if (lines < nameMaxLines)
					widths[lines] = lineWidth;
				++lines;
				lineWidth = 0;
			}
			lineWidth += w;
		}
		if (text[0])
		{
			if (lines < nameMaxLines)
				widths[lines] = lineWidth;
			++lines;
		}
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

	// Number of words of an animation script instruction, 0 for an unknown op
	int instructionLength(const short* words)
	{
		static const unsigned char argumentCount[71] = {
			0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 0, 0, 1, 0, 1, 1, 0, 0,
			0, 1, 0, 0, 2, 0, 1, 0, 0, 0, 2, 2, 1, 1, 1, 1, 1, 3, 1, 3,
			3, 1, 1, 1, 6, 1, 0, 0, 3, 0, 1, 0, 4, 1, 1, 0, 1, 0, 0, 0,
			0, 3, 0, 3, 0, 1, 0, 0, 0, 0, 0 };
		int op = words[0];
		if (op < 0 || op > 70)
			return 0;
		if (op == 12)
			return words[1] + 2;
		if (op == 47)
			return (words[1] == 3 || words[1] == 8) ? 3 : 2;
		return argumentCount[op] + 1;
	}

	// Runs the stand animation of a sprite type up to its first frame, as the battle does when a
	// regiment is placed. Returns the frame base, the step and the number of directions per step.
	bool findStandFrame(int type, int& base, int& step, int& directions)
	{
		const short* index = *animIndexRef;
		int slot = index[type];
		if (slot < 0 || slot + animStand >= animScriptPtrCount)
			return false;
		const short* words = (const short*)g_AnimScriptPtrs[slot + animStand];
		if (!words)
			return false;
		DWORD soldierFlags = 0;
		DWORD highFlags = 0;
		base = 0;
		int pc = 0;
		while (pc < 64)
		{
			short op = words[pc];
			if (op < 0 || (op == 12 && words[pc + 1] > 0 && words[pc + 2] < 0))
			{
				step = op < 0 ? ~op : ~words[pc + 2];
				if (soldierFlags & 0x100)
					directions = 1;
				else if (highFlags & 0x800000)
					directions = 16;
				else
					directions = 8;
				return true;
			}
			if (op == 2)
				soldierFlags |= (WORD)words[pc + 1];
			else if (op == 3)
				soldierFlags &= ~(DWORD)(WORD)words[pc + 1];
			else if (op == 4)
				highFlags |= (DWORD)(WORD)words[pc + 1] << 16;
			else if (op == 5)
				highFlags &= ~((DWORD)(WORD)words[pc + 1] << 16);
			else if (op == 9)
				base = words[pc + 1];
			else if (op == 1 || op == 18 || op == 19 || op == 20 || op == 22 || op == 24 || op == 25 || op == 70)
				return false;
			int length = instructionLength(words + pc);
			if (length <= 0)
				return false;
			pc += length;
		}
		return false;
	}

	bool isUnitSpriteType(int type)
	{
		if (type >= 1 && type <= 95)
			return true;
		bool moved = *spriteTableRef - 0x28 != spriteTableOriginal;
		return moved && type >= 260 && type <= 459;
	}

	// The shadow pixels are cyan, which the 3D renderer draws translucent and the 2D book would draw
	// as solid cyan. They become a dark brown checker pattern that lets every other pixel of the page show.
	void convertShadow(Sprite* sprite, const SprFrameHeader& frame)
	{
		DWORD key = rgb(shadowKey);
		DWORD colour = rgb(shadowColour);
		DWORD first = frame.colourOffset;
		DWORD entries = sprite->file->colourTableEntries;
		bool isShadow[256] = {};
		bool found = false;
		for (DWORD i = 1; i < frame.colourCount && i < 256 && first + i < entries; ++i)
		{
			if (sprite->colours[first + i] == key)
			{
				isShadow[i] = true;
				sprite->colours[first + i] = colour;
				found = true;
			}
		}
		DWORD pixelBytes = sprite->file->fileSize - sprite->file->frameDataOffset;
		DWORD size = (DWORD)frame.width * frame.height;
		if (!found || frame.compression != 0 || frame.dataOffset + size > pixelBytes)
			return;
		BYTE* p = sprite->pixels + frame.dataOffset;
		for (int y = 0; y < frame.height; ++y)
		{
			for (int x = 0; x < frame.width; ++x)
			{
				BYTE& index = p[y * frame.width + x];
				if (isShadow[index] && ((x + y) & 1))
					index = 0;
			}
		}
	}

	// Loads the sprite file of a sprite type and picks its standing frame
	bool loadFigure(int type, bool front, Figure& figure)
	{
		if (!isUnitSpriteType(type))
		{
			darkomen::detour::trace("Book stats: sprite type %d is not a unit sprite", type);
			return false;
		}
		int base = 0;
		int step = 0;
		int directions = 8;
		if (!findStandFrame(type, base, step, directions))
		{
			darkomen::detour::trace("Book stats: sprite type %d has no stand animation", type);
			return false;
		}
		unsigned int frameIndex;
		if (directions == 1)
			frameIndex = base + step;
		else
			{
			int direction = directions == 16 ? viewDirection16 : viewDirection8;
			if (front)
				direction = directions / 2;
			frameIndex = base + step * directions + direction;
		}

		const char* slot = (const char*)(*spriteTableRef - 0x28) + type * spriteSlotSize;
		char path[64];
		snprintf(path, sizeof(path), "[SPRITES]\\%.*s.spr", spriteNameSize - 1, slot + spriteNameOffset);
		Sprite* sprite = openSprite(path);
		if (!sprite)
		{
			darkomen::detour::trace("Book stats: cannot load %s", path);
			return false;
		}
		if (frameIndex >= sprite->file->frameCount)
		{
			darkomen::detour::trace("Book stats: %s has no frame %u", path, frameIndex);
			Sprite_Free(sprite);
			return false;
		}
		const SprFrameHeader& frame = sprite->frames[frameIndex];
		if (frame.type == 5 || frame.width == 0 || frame.height == 0)
		{
			darkomen::detour::trace("Book stats: frame %u of %s is empty", frameIndex, path);
			Sprite_Free(sprite);
			return false;
		}
		convertShadow(sprite, frame);
		figure.sprite = sprite;
		figure.frame = frameIndex;
		figure.x = frame.x;
		figure.y = frame.y;
		figure.width = frame.width;
		figure.height = frame.height;
		return true;
	}

	void releaseSprites()
	{
		for (int i = 0; i < maxFigures; ++i)
		{
			if (loadedSprites[i])
			{
				Sprite_Free(loadedSprites[i]);
				loadedSprites[i] = nullptr;
			}
		}
	}

	// The rank and file, and for artillery the machine (a 16 direction leader model) in front of it
	int loadFigures(const BYTE* regiment, bool front, Figure figures[maxFigures])
	{
		int count = 0;
		int rankType = *(const short*)(regiment + offRankSprite);
		int leaderType = *(const short*)(regiment + offLeaderSprite);
		Figure figure;
		int base = 0;
		int step = 0;
		int directions = 0;
		bool machine = leaderType != rankType && isUnitSpriteType(leaderType)
			&& findStandFrame(leaderType, base, step, directions) && directions == 16;
		if (machine && loadFigure(leaderType, front, figure))
			figures[count++] = figure;
		if (loadFigure(rankType, front, figure))
			figures[count++] = figure;
		for (int i = 0; i < count; ++i)
			loadedSprites[i] = figures[i].sprite;
		return count;
	}

	int figuresWidth(const Figure* figures, int count)
	{
		int width = 0;
		for (int i = 0; i < count; ++i)
			width += figures[i].width + (i ? figureGap : 0);
		return width;
	}

	// Places the figures right of the stats row, clear of the row and of the name lines beside them.
	// They stand on the value line, or lower when a long name line is in the way of a tall sprite.
	// A wide sprite moves the row left as far as the page allows.
	bool placeFigures(const Figure* figures, int count, const PageGeometry& page, int lines, const int* lineWidths,
		int& bottom, int& shift, int& start)
	{
		int rowLeft = page.centreX - 4 * columnPitch - columnPitch / 2;
		int rowRight = page.centreX + 4 * columnPitch + columnPitch / 2;
		int lineHeight = getFontHeight_orig(*g_BookTitleFont);
		int width = figuresWidth(figures, count);
		int height = 0;
		for (int i = 0; i < count; ++i)
			height = figures[i].height > height ? figures[i].height : height;
		shift = rowRight + spriteGap + width - page.right;
		if (shift < 0)
			shift = 0;
		if (rowLeft - shift < page.left)
			return false;
		for (; bottom <= page.bottom; ++bottom)
		{
			int top = bottom - height;
			int nameRight = 0;
			for (int i = 0; i < lines; ++i)
			{
				int lineTop = page.boxTop + i * lineHeight;
				int lineBottom = lineTop + lineHeight + nameDescent;
				int right = page.centreX + lineWidths[i] / 2;
				if (lineBottom > top && lineTop < bottom && right > nameRight)
					nameRight = right;
			}
			if (nameRight + spriteGap + width <= page.right)
			{
				int left = rowRight - shift > nameRight ? rowRight - shift : nameRight;
				left += spriteGap;
				start = left + (page.right - left - width) / 2;
				return true;
			}
		}
		return false;
	}

	// Draws the stats row and the battle sprite right of it. If the sprite does not fit in the 3/4 view,
	// the narrower front view is tried, then the machine alone without its crewman, then no sprite.
	void drawStatsAndFigures(const BYTE* regiment, const PageGeometry& page, int lines, const int* lineWidths, int headerY)
	{
		Figure figures[maxFigures];
		int valueBottom = headerY + valueOffset + spriteBottomBelowValues;
		int bottom = valueBottom;
		int count = 0;
		int shift = 0;
		int start = 0;
		bool placed = false;
		for (int attempt = 0; attempt < 4 && !placed; ++attempt)
		{
			bool front = (attempt & 1) != 0;
			int keep = attempt < 2 ? maxFigures : 1;
			releaseSprites();
			count = loadFigures(regiment, front, figures);
			if (count == 0 || (attempt >= 2 && count < 2))
				break;
			while (count > keep)
			{
				--count;
				Sprite_Free(figures[count].sprite);
				loadedSprites[count] = nullptr;
			}
			bottom = valueBottom;
			placed = placeFigures(figures, count, page, lines, lineWidths, bottom, shift, start);
		}
		if (!placed)
		{
			if (count > 0)
				darkomen::detour::trace("Book stats: no room for the battle sprite");
			releaseSprites();
			count = 0;
			shift = 0;
		}
		drawStats(regiment, page.centreX - 4 * columnPitch - shift, columnPitch, headerY);
		int x = start;
		for (int i = 0; i < count; ++i)
		{
			const Figure& f = figures[i];
			addSprite(*g_BookScene, x - f.x, bottom - f.y - f.height, -1, 0, f.sprite, f.frame);
			x += f.width + figureGap;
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
		// The original clears all page elements unless the page is out of range, so the sprites
		// of the previous page are no longer drawn.
		if (page > *g_BookPageCount)
			return;
		releaseSprites();
		int index = regimentOfPage(page);
		bool valid = index >= 0 && index < *g_ArmyRegimentCount && *g_ArmyRegiments;
		const BYTE* regiment = valid ? *g_ArmyRegiments + index * regimentSize : nullptr;
		book_head::showPage(regiment, *g_ArmyRegiments, *g_ArmyRegimentCount, false);
		if (!regiment || !ready())
			return;
		const char* name = (const char*)regiment + offCustomName;
		if (!name[0])
			name = unitName(regiment);
		int widths[nameMaxLines];
		int lines = measureNameLines(*g_BookTitleFont, name, widths);
		int headerY = bookPage.boxTop + lines * getFontHeight_orig(*g_BookTitleFont) + headerGap;
		drawStatsAndFigures(regiment, bookPage, lines, widths, headerY);
	}

	// Multiplayer regiment catalogue: name box at (60, 280), gold amount below it
	void catbookBuildPageHook(unsigned int page)
	{
		Catbook_BuildPage_orig(page);
		if (page > *g_BookPageCount)
			return;
		releaseSprites();
		int index = regimentOfPage(page);
		bool valid = index >= 0 && index < *g_MPCatalogueCount && *g_MPCatalogueRegiments;
		const BYTE* regiment = valid ? *g_MPCatalogueRegiments + index * regimentSize : nullptr;
		book_head::showPage(regiment, *g_MPCatalogueRegiments, *g_MPCatalogueCount, true);
		if (!regiment || !ready())
			return;
		int widths[nameMaxLines];
		int lines = measureNameLines(*g_BookTitleFont, unitName(regiment), widths);
		int headerY = cataloguePage.boxTop + lines * getFontHeight_orig(*g_BookTitleFont) + headerGap;
		if (headerY + valueOffset <= catalogueLowestValueY)
			drawStatsAndFigures(regiment, cataloguePage, lines, widths, headerY);
		else
			drawStats(regiment, catalogueFallbackX, catalogueFallbackPitch, catalogueFallbackHeaderY);
	}

	// The book frees its scene when it closes. The sprites and the 3D head go with it.
	int bookRunHook()
	{
		int result = Book_Run_orig();
		if (!*g_BookScene)
		{
			releaseSprites();
			book_head::close();
		}
		return result;
	}

	int catbookRunHook()
	{
		int result = Catbook_Run_orig();
		if (!*g_BookScene)
		{
			releaseSprites();
			book_head::close();
		}
		return result;
	}

	// The page hooks also serve the 3D heads, which have their own setting
	void installHooks()
	{
		if (!installed)
		{
			darkomen::detour::hook(Book_BuildPage_orig, bookBuildPageHook, "Book_BuildPage");
			darkomen::detour::hook(Catbook_BuildPage_orig, catbookBuildPageHook, "Catbook_BuildPage");
			darkomen::detour::hook(Book_Run_orig, bookRunHook, "Book_Run");
			darkomen::detour::hook(Catbook_Run_orig, catbookRunHook, "Catbook_Run");
			installed = true;
		}
	}

	void Load()
	{
		installHooks();
		book_head::setFallback(true);
		enabled = true;
	}

	// The hooks stay installed and only call the original pages while the setting is off
	void Unload()
	{
		enabled = false;
		book_head::setFallback(false);
	}
}

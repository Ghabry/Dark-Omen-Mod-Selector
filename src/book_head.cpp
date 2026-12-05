// Live talking head in the book: on a regiment page of the troop roster (campaign and multiplayer army
// editor) and of the multiplayer regiment catalogue, a leader without a painted face picture, e.g. a mod
// regiment whose picture file is missing, shows the leader's 3D head instead, the same model that talks in
// the meeting scenes. It blinks and moves in its idle loop. Leaders with a picture keep the picture.
//
// The game draws heads only while its 3D scene is open. The meeting point opens it for its talking heads
// and closes it before the meeting buttons wait for a choice, so the book always runs without it. The
// book opens it here the same way the meeting does, with one head window over the face picture and the
// heads of every leader that can be shown in this book, when the first page with a head is shown.
// It stays open until the book closes, and page turns only swap the shown head.
// Each frame the book page is then copied to the screen and presented the way the meeting point does it,
// with the head drawn on top. If the 3D scene cannot be opened, the painted picture stays.

#include "header.h"
#include "detour.h"
#include "functions.h"
#include <cstring>

namespace book_head
{
	FUNC(Scene3D_Init, 0x401950, void, __cdecl, (void* window, const char* battleName, int multiplayer, int battle, void* headSetup));
	FUNC(Scene3D_Shutdown, 0x4025D0, void, __cdecl, ());
	FUNC(Render_Frame, 0x402080, void, __cdecl, ());
	FUNC(Heads_Update, 0x420490, void, __cdecl, ());
	FUNC(Head_Load, 0x41EEB0, int, __cdecl, (unsigned int speaker, int x, int y, int variant, int keepPose));
	FUNC(Head_Play, 0x41EFF0, int, __cdecl, (unsigned int speaker, int x, int y, int sequence, const char* speech, int speechArg, int flags));
	FUNC(Head_Unload, 0x41F4F0, int, __cdecl, (int speaker));
	FUNC(SpriteType_GetHandle, 0x418540, unsigned int, __cdecl, (int type));
	FUNC(Bitmap_Blit, 0x4881D0, void, __cdecl, (void* source, void* target, int align, int x, int y));
	FUNC(Bitmap_BlitRect, 0x488610, void, __cdecl, (void* source, int sourceX, int sourceY, int width, int height, void* target, int x, int y));
	FUNC(Bitmap_CopyDirtyRects, 0x488F10, void, __cdecl, (void* source, void* target, void* rects));
	FUNC(Bitmap_ResetDirtyRects, 0x488EA0, void, __cdecl, (void* bitmap));

	using Present_t = void (__cdecl*)(void* scene);
	using DrawFrame_t = void (__cdecl*)();
	Present_t Scene_Present_orig = reinterpret_cast<Present_t>(0x484C40);
	DrawFrame_t Heads_DrawFrameSprites_orig = reinterpret_cast<DrawFrame_t>(0x4105A0);

	void** const g_MainWindow = (void**)0x526DCC;
	int* const g_Scene3DReady = (int*)0x4BF038;
	void** const g_BookScene = (void**)0x538C0C;
	void** const g_DrawTarget = (void**)0x568A88;   // the page is drawn here
	void** const g_ScreenBitmap = (void**)0x568AE8; // and copied here to be presented
	int* const g_TooltipShown = (int*)0x526D88;
	void** const g_TooltipBitmap = (void**)0x526DD4;
	int* const g_TooltipWidth = (int*)0x526D98;
	int* const g_TooltipX = (int*)0x526DE4;
	int* const g_TooltipY = (int*)0x526DE8;
	const int tooltipHeight = 14;
	const int sceneBackgroundOffset = 0x18;

	// Size of a meeting head window, read by the 3D scene set-up
	int* const g_MeetingHeadWidth = (int*)0x4BF118;
	int* const g_MeetingHeadHeight = (int*)0x4BF11C;

	// Screen size: 640 x 480, or 1280 x 720 with dofix widescreen, which centres every menu page
	int* const g_ScreenWidth = (int*)0x4E33D8;
	int* const g_ScreenHeight = (int*)0x4E33DC;

	// Some graphics cards make the game snap head windows to a 32 pixel grid and shrink them.
	// The window would then cover the page's top row, so the painted picture stays there.
	int* const g_CardSnapsWindows = (int*)0x5014D0;
	int* const g_CardSnapOff = (int*)0x502AE0;
	int* const g_SnapWindows = (int*)0x502AAC;

	// Highest speaker number + 1 that the head loader accepts (x-slots raises it)
	const BYTE* const headLimitByte = (const BYTE*)0x41EE08;

	// The sprite type table, moved by x-slots when a mod adds units and portraits
	const DWORD* const spriteTableRef = (const DWORD*)0x42B705;
	const DWORD spriteTableOriginal = 0x4CEB50;

	// Background of the head window: Empire meeting backdrop, first entry of the game's backdrop table
	void* const backdropEntry = (void*)0x4C1A90;

	const int regimentSize = 0xBC;
	const int offStatus = 0x00;
	const int statusActive = 0x01;
	const int statusWounded = 0x20; // the meeting shows the wounded face for such a regiment
	const int offLeaderHead = 0x92;
	const int offBookProfile = 0xB8;

	// The book reads the leader pictures through this table pointer. xslots moves it to its longer table.
	char*** const leaderPictureTableRef = (char***)0x40BD24;
	char** const originalLeaderPictures = (char**)0x4C0A80;
	const unsigned int originalPictureCount = 80;
	const unsigned int xslotsPictureCount = 180;
	const int playLoop = 8;
	const int idleSequence = 0;

	// The head window replaces the leader picture (72 x 104 at 490, 60 in the roster, 475, 65 in the
	// catalogue). It has the shape of a meeting window (110 x 148) and covers the picture with a few pixels
	// to spare, between the armour row above and the leader name below.
	const int headWidth = 84;
	const int headHeight = 113;
	const int rosterHeadX = 484;
	const int rosterHeadY = 54;
	const int catalogueHeadX = 469;
	const int catalogueHeadY = 59;

	struct HeadSlotSetup
	{
		int slotCount;
		int slotXY[8];
		int headCount;
		int heads[70]; // speaker and window per head
		void* backdropEntry;
		int redraw;
		void* backdropTexture;
		void* backdropMesh;
		BYTE slots[4][0x4C];
	};
	static_assert(sizeof(HeadSlotSetup) == 0x280, "HeadSlotSetup size");
	const int maxHeads = 35;

	HeadSlotSetup setup;
	bool installed = false;
	bool fallback = false; // EnhancedRoster: a head for leaders without a painted picture
	bool always = false;   // RosterHeads: a head for every leader that has one
	bool open = false;   // our 3D scene is open
	bool tried = false;  // opening was tried in this book visit
	int shownSpeaker = -1;
	int shownVariant = 0;

	// HEADS.DB index of a regiment's leader, or -1 if it has no head
	int speakerOf(const BYTE* regiment)
	{
		int type = *(const short*)(regiment + offLeaderHead);
		bool moved = *spriteTableRef - 0x28 != spriteTableOriginal;
		bool portrait = (type >= 96 && type <= 178) || (moved && type >= 560 && type <= 659);
		if (!portrait)
			return -1;
		unsigned int speaker = SpriteType_GetHandle(type) & 0xFF;
		int limit = *headLimitByte;
		if (limit != 0x3F && limit != 0x7F)
			limit = 0x3F;
		if ((int)speaker >= limit)
			return -1;
		return (int)speaker;
	}

	// True if the regiment's painted leader picture can be loaded. The file is opened the way the book opens it,
	// so the mod folder counts and so does a mod's 4:3 picture that stands in for a missing widescreen one.
	bool hasLeaderPicture(const BYTE* regiment)
	{
		unsigned int profile = *(const DWORD*)(regiment + offBookProfile);
		char** table = *leaderPictureTableRef;
		unsigned int size = table == originalLeaderPictures ? originalPictureCount : xslotsPictureCount;
		if (profile >= size || !table[profile])
			return false;
		const char* path = replacePath_orig(table[profile]);
		if (!path)
			return false;
		HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
		if (file == INVALID_HANDLE_VALUE)
			return false;
		CloseHandle(file);
		return true;
	}

	// Every leader head that a page of this book can show
	int collectSpeakers(const BYTE* regiments, int count, bool onlyActive, int* speakers)
	{
		int found = 0;
		for (int i = 0; i < count && found < maxHeads; ++i)
		{
			const BYTE* regiment = regiments + i * regimentSize;
			if (onlyActive && !(regiment[offStatus] & statusActive))
				continue;
			if (!always && hasLeaderPicture(regiment))
				continue;
			int speaker = speakerOf(regiment);
			if (speaker < 0)
				continue;
			bool known = false;
			for (int j = 0; j < found; ++j)
				known = known || speakers[j] == speaker;
			if (!known)
				speakers[found++] = speaker;
		}
		return found;
	}

	bool openHeads(const BYTE* regiments, int count, bool catalogue)
	{
		tried = true;
		if (*g_Scene3DReady)
		{
			darkomen::detour::trace("Book head: the 3D scene is already open, the painted picture stays");
			return false;
		}
		if ((*g_CardSnapsWindows && !*g_CardSnapOff) || *g_SnapWindows)
		{
			darkomen::detour::trace("Book head: this graphics card snaps head windows, the painted picture stays");
			return false;
		}
		int speakers[maxHeads];
		int found = collectSpeakers(regiments, count, !catalogue, speakers);
		if (found == 0)
			return false;

		memset(&setup, 0, sizeof(setup));
		setup.slotCount = 1;
		setup.slotXY[0] = (catalogue ? catalogueHeadX : rosterHeadX) + (*g_ScreenWidth - 640) / 2;
		setup.slotXY[1] = (catalogue ? catalogueHeadY : rosterHeadY) + (*g_ScreenHeight - 480) / 2;
		setup.headCount = found;
		for (int i = 0; i < found; ++i)
		{
			setup.heads[i * 2] = speakers[i];
			setup.heads[i * 2 + 1] = 0;
		}
		setup.backdropEntry = backdropEntry;

		int width = *g_MeetingHeadWidth;
		int height = *g_MeetingHeadHeight;
		*g_MeetingHeadWidth = headWidth;
		*g_MeetingHeadHeight = headHeight;
		Scene3D_Init(*g_MainWindow, nullptr, 0, 0, &setup);
		*g_MeetingHeadWidth = width;
		*g_MeetingHeadHeight = height;

		if (!*g_Scene3DReady)
		{
			darkomen::detour::trace("Book head: the 3D scene did not open");
			return false;
		}
		open = true;
		shownSpeaker = -1;
		darkomen::detour::trace("Book head: 3D scene opened with %d heads", found);
		return true;
	}

	void hideHead()
	{
		if (open && shownSpeaker >= 0)
			Head_Unload(shownSpeaker);
		shownSpeaker = -1;
	}

	// Called after a page was built. regiment is the regiment of a regiment page, or null.
	void showPage(const BYTE* regiment, const BYTE* regiments, int count, bool catalogue)
	{
		if (!fallback && !always)
			return;
		int speaker = regiment && (always || !hasLeaderPicture(regiment)) ? speakerOf(regiment) : -1;
		if (speaker < 0)
		{
			hideHead();
			return;
		}
		if (!open && (tried || !openHeads(regiments, count, catalogue)))
			return;
		int variant = (!catalogue && (regiment[offStatus] & statusWounded)) ? 1 : 0;
		if (speaker == shownSpeaker && variant == shownVariant)
			return;
		hideHead();
		// The same calls as the meeting's SpeakNoWait: show the head and start its idle loop
		if (Head_Load(speaker, 0, 0, variant, 1) != 1)
		{
			darkomen::detour::trace("Book head: head %d is not loaded", speaker);
			return;
		}
		Head_Play(speaker, 0, 0, idleSequence, (const char*)-1, -1, playLoop);
		shownSpeaker = speaker;
		shownVariant = variant;
	}

	// Called when the book has closed (its scene is freed)
	void close()
	{
		if (open)
		{
			open = false;
			shownSpeaker = -1;
			Scene3D_Shutdown();
			darkomen::detour::trace("Book head: 3D scene closed");
		}
		tried = false;
	}

	// Book frame while the head is open. Instead of copying only the changed areas and flipping, the whole
	// page goes to the screen, the heads are drawn over it and the frame is presented, as on the meeting
	// point. The rest is the game's own clean-up of the changed areas.
	void __cdecl presentHook(void* scene)
	{
		if (!open || !*g_Scene3DReady || !scene || scene != *g_BookScene)
		{
			Scene_Present_orig(scene);
			return;
		}
		void* draw = *g_DrawTarget;
		void* screen = *g_ScreenBitmap;
		void* background = *(void**)((BYTE*)scene + sceneBackgroundOffset);
		if (*g_TooltipShown == 1)
			Bitmap_BlitRect(*g_TooltipBitmap, 0, 0, *g_TooltipWidth, tooltipHeight, draw, *g_TooltipX, *g_TooltipY);
		Bitmap_Blit(draw, screen, 1, 0, 0);
		Heads_Update();
		Render_Frame();
		Bitmap_CopyDirtyRects(background, draw, draw);
		Bitmap_CopyDirtyRects(background, screen, draw);
		Bitmap_ResetDirtyRects(draw);
	}

	// The meeting frame around a head (bigframe.spr) is made for the larger meeting window, so the book
	// head goes without it.
	void __cdecl drawFrameHook()
	{
		if (open)
			return;
		Heads_DrawFrameSprites_orig();
	}

	void install()
	{
		if (!installed)
		{
			darkomen::detour::hook(Scene_Present_orig, presentHook, "Scene_Present");
			darkomen::detour::hook(Heads_DrawFrameSprites_orig, drawFrameHook, "Heads_DrawFrameSprites");
			installed = true;
		}
	}

	// The hooks stay installed and do nothing while no book head is open
	void setFallback(bool on)
	{
		if (on)
			install();
		fallback = on;
		if (!fallback && !always)
			close();
	}

	void setAlways(bool on)
	{
		if (on)
			install();
		always = on;
		if (!fallback && !always)
			close();
	}
}

// Setting RosterHeads: every leader with a 3D head shows it in the roster instead of the painted picture
namespace roster_heads
{
	void Load()
	{
		book_stats::installHooks();
		book_head::setAlways(true);
	}

	void Unload()
	{
		book_head::setAlways(false);
	}
}

#include "header.h"
#include "battle_text.h"
#include "detour.h"
#include "functions.h"
#include <cstring>

namespace battle_text
{
	// Render_Frame continues here after drawing the HUD and the chat, the text is drawn on top of both
	const DWORD drawSite = 0x40254E;
	const BYTE drawSiteCode[8] = { 0x33, 0xC0, 0x8B, 0x0D, 0x88, 0x6D, 0x52, 0x00 };

	int* const g_ScreenBitmap = (int*)0x568AE8;
	int* const g_FontChat = (int*)0x526D9C;
	const int bitmapWidthOffset = 0x28; // Bitmap.width
	auto Font_DrawText = reinterpret_cast<void (*)(void* font, void* palette, int unk, void* bitmap, int x, int y, const char* text)>(0x481080);

	const int maxDrawers = 4;
	Drawer drawers[maxDrawers];
	int drawerCount = 0;
	bool hooked = false;

	const DWORD flashMs = 2000;
	const int flashY = pauseY + 20; // below the PAUSE text
	char flashText[64];
	DWORD flashUntil = 0;

	void drawCentered(const char* text, int y)
	{
		if (!*g_ScreenBitmap || !*g_FontChat)
			return;
		BYTE* screen = (BYTE*)*g_ScreenBitmap;
		int screenWidth = *(int*)(screen + bitmapWidthOffset);
		if (screenWidth <= 0)
			screenWidth = 640;
		void* font = (void*)*g_FontChat;
		int w = getTextWidth_orig(font, text);
		Font_DrawText(font, nullptr, 0, screen, screenWidth / 2 - w / 2, y, text);
	}

	void flash(const char* text)
	{
		strncpy(flashText, text, sizeof(flashText) - 1);
		flashText[sizeof(flashText) - 1] = '\0';
		flashUntil = GetTickCount() + flashMs;
	}

	void drawFrame()
	{
		for (int i = 0; i < drawerCount; i++)
			drawers[i]();
		if (flashUntil != 0)
		{
			if ((int)(flashUntil - GetTickCount()) > 0)
				drawCentered(flashText, flashY);
			else
				flashUntil = 0;
		}
	}

	bool addDrawer(Drawer drawer)
	{
		if (!hooked)
		{
			if (memcmp((void*)drawSite, drawSiteCode, sizeof(drawSiteCode)) != 0)
			{
				darkomen::detour::trace("Battle text: unexpected code at %08X, no text over the battle", drawSite);
				return false;
			}
			hooked = darkomen::detour::hookMid(drawSite, sizeof(drawSiteCode), drawFrame);
			if (!hooked)
				return false;
		}
		if (drawer)
		{
			if (drawerCount >= maxDrawers)
				return false;
			drawers[drawerCount++] = drawer;
		}
		return true;
	}
}

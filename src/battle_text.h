#pragma once

// Text drawn over the battle view, on top of the HUD and the chat. Render_Frame is hooked once for all features.
namespace battle_text
{
	typedef void (*Drawer)();

	// Height of the PAUSE text, below the "Deploy your troops" banner and the Start battle button
	const int pauseY = 90;

	// Adds a function that runs every rendered battle frame (at most 4). The first call installs the hook.
	bool addDrawer(Drawer drawer);

	// Draws a line centred on the screen, also in widescreen mode. Only valid inside a drawer.
	void drawCentered(const char* text, int y);

	// Shows a short message below the pause text for two seconds, e.g. the battle speed
	void flash(const char* text);
}

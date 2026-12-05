// Catches sprite frames past the end of their .spr and names the culprit in trace.txt.
// Sprites_BuildWorldList (0x42B6A0) looks the frame of every soldier and world sprite up in the loaded sprite's
// frame table without checking it against the frame count. An animation script that asks for more frames than
// the .spr has (a mod sprite that borrows the scripts of a type with more frames) reads a junk image pointer
// and crashes at 0x42B84F. The hook checks the frame right after the game computed it, writes one line per
// sprite type and frame, shows the same over the battle view for modders, and draws frame 0 instead so the
// battle goes on.

#include "header.h"
#include "detour.h"
#include "battle_text.h"

namespace sprite_frames
{
	// At 0x42B836 the frame index is in ecx and the loaded sprite in ebx. The overwritten instruction is
	// mov eax, [0x5027D8] (5 bytes), which leaves both alone.
	const int hookAddress = 0x42B836;
	const int hookLength = 5;

	// Loaded sprite (object type 0x19, made by SpriteType_Load 0x448500).
	const int offSpriteFrameCount = 0x08;

	// Render record (SpriteRec, 0x2C bytes). Sprites_BuildWorldList keeps the current one at [esp + 0x10].
	const int offLocalRecord = 0x10;
	const int offRecSprite = 0x00;
	const int offRecFrameBase = 0x02;
	const int offRecFrameStep = 0x04;
	const int offRecFacing = 0x06;
	const int offRecFlags = 0x14;

	// Sprites_BuildWorldList reads the handle field (+0x28) of the sprite type table through this displacement.
	// xslots points it at its bigger table, so reading it back finds the table in use, with or without xslots.
	const DWORD* const spriteTableHandleRef = (const DWORD*)0x42B705;
	const DWORD spriteTableOriginalHandle = 0x4CEB78;
	const int spriteTypeSize = 0x2C;
	const int offSpriteTypeHandle = 0x28;
	const int offSpriteTypeName = 0x04;
	const int originalTypeCount = 256;
	const int xslotsTypeCount = 660;

	// Each sprite type and frame goes into the trace once, so a looping animation does not flood it. On screen
	// it comes back when it was last shown a minute ago or more, so a modder sees it again in the next battle.
	struct Report
	{
		DWORD key;
		DWORD shownAt;
	};
	const int maxReported = 64;
	Report reported[maxReported];
	int reportedCount = 0;
	const DWORD reshowMs = 60000;

	// Report of this key, or a new one. Null when the table is full.
	Report* findReport(DWORD key, bool* isNew)
	{
		*isNew = false;
		for (int i = 0; i < reportedCount; i++)
		{
			if (reported[i].key == key)
				return &reported[i];
		}
		if (reportedCount >= maxReported)
			return nullptr;
		*isNew = true;
		reported[reportedCount].key = key;
		reported[reportedCount].shownAt = 0;
		return &reported[reportedCount++];
	}

	const char* spriteTypeName(int type, char* out, int size)
	{
		DWORD handleField = *spriteTableHandleRef;
		int typeCount = handleField == spriteTableOriginalHandle ? originalTypeCount : xslotsTypeCount;
		out[0] = '\0';
		if (type >= 0 && type < typeCount)
		{
			const char* name = (const char*)(handleField - offSpriteTypeHandle + type * spriteTypeSize + offSpriteTypeName);
			lstrcpynA(out, name, size);
		}
		return out;
	}

	void __cdecl checkFrame(darkomen::detour::HookRegs* regs)
	{
		const BYTE* sprite = (const BYTE*)regs->ebx;
		int frame = (int)regs->ecx;
		int frameCount = *(const int*)(sprite + offSpriteFrameCount);
		if (frame >= 0 && frame < frameCount)
			return;

		const BYTE* rec = *(const BYTE* const*)(regs->esp + offLocalRecord);
		int type = *(const short*)(rec + offRecSprite);
		if (type < 0)
			type = -type;
		bool isNew;
		Report* report = findReport(((DWORD)type << 16) | (frame & 0xFFFF), &isNew);
		char name[0x21];
		spriteTypeName(type, name, sizeof(name));
		if (isNew)
		{
			darkomen::detour::trace("Sprite frame out of range: sprite type %d \"%s\" has %d frames, the animation asks for frame %d "
				"(base %d, step %d, facing %d, record flags 0x%X). Frame 0 is drawn instead.",
				type, name, frameCount, frame,
				*(const short*)(rec + offRecFrameBase), *(const short*)(rec + offRecFrameStep),
				*(const short*)(rec + offRecFacing), *(const DWORD*)(rec + offRecFlags));
		}
		DWORD now = GetTickCount();
		if (report && (report->shownAt == 0 || now - report->shownAt >= reshowMs))
		{
			report->shownAt = now ? now : 1;
			char text[96];
			wsprintfA(text, "Sprite %s (type %d)\nwants frame %d, .spr has %d frames", name, type, frame, frameCount);
			battle_text::notice(text);
		}

		// Frame 0 exists in every loaded sprite. A sprite without frames cannot be saved and crashes as before.
		if (frameCount > 0)
			regs->ecx = 0;
	}

	void Load()
	{
		if (!darkomen::detour::hookMid(hookAddress, hookLength, checkFrame))
			darkomen::detour::trace("Sprite frame check: hook at 0x%X failed", hookAddress);
	}
}

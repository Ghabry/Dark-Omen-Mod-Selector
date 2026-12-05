// The game reads the rows of an 8 or 24 bit BMP back to back and ignores the padding that fills each row
// to a multiple of 4 bytes. The original pictures all have widths without padding, but a mod picture with
// another width comes out sheared, e.g. the 186 pixel wide Dwarf Thunderers picture of Dark Omen 2.
// Image_LoadIntoBitmap reads the pixel data into a buffer and walks it with a read position. Per row it reads
// the visible pixels and then skips the clipped rest of the row, and before the first row it skips to the
// first visible pixel. Those skips go through two small functions, one per bit depth, and the padding is
// added to them here.

#include "header.h"
#include "detour.h"

namespace bmp_padding
{
	struct ImageInfo
	{
		char format; // 2 BMP 8 bit, 3 BMP 24 bit
		char pad[3];
		int width;
		int height;
	};

	typedef int(__cdecl* GetInfo_t)(const char* path, ImageInfo* info);
	typedef void(__cdecl* Skip_t)(int pixels);

	GetInfo_t Image_GetInfo_orig = (GetInfo_t)0x486C00;
	Skip_t Bmp8_SkipPixels_orig = (Skip_t)0x487220;
	Skip_t Bmp24_SkipPixels_orig = (Skip_t)0x487290;

	int* const g_ImgBufPos = (int*)0x504E30;

	// Return addresses of the skip calls in Image_LoadIntoBitmap
	const DWORD bmp8FirstSkip = 0x48688A;
	const DWORD bmp8RowSkip = 0x4868A8;
	const DWORD bmp24FirstSkip = 0x486989;
	const DWORD bmp24RowSkip = 0x4869BE;

	// Width of the last picture Image_GetInfo looked at. Image_LoadIntoBitmap calls it right before it reads the pixels.
	int width = 0;

	int __cdecl getInfoHook(const char* path, ImageInfo* info)
	{
		int result = Image_GetInfo_orig(path, info);
		width = result == 1 && info ? info->width : 0;
		return result;
	}

	// Padding bytes after each row, from the skip of pixels before the first visible one: whole rows and a rest
	int padding(DWORD caller, DWORD firstSkip, DWORD rowSkip, int pixels, int rowBytes)
	{
		int pad = (4 - rowBytes % 4) % 4;
		if (pad == 0 || width <= 0)
			return 0;
		if (caller == rowSkip)
			return pad;
		if (caller == firstSkip)
			return pixels / width * pad;
		return 0;
	}

	void __cdecl bmp8SkipHook(int pixels)
	{
		DWORD caller = (DWORD)__builtin_return_address(0);
		Bmp8_SkipPixels_orig(pixels);
		*g_ImgBufPos += padding(caller, bmp8FirstSkip, bmp8RowSkip, pixels, width);
	}

	void __cdecl bmp24SkipHook(int pixels)
	{
		DWORD caller = (DWORD)__builtin_return_address(0);
		Bmp24_SkipPixels_orig(pixels);
		*g_ImgBufPos += padding(caller, bmp24FirstSkip, bmp24RowSkip, pixels, width * 3);
	}

	void Load()
	{
		darkomen::detour::hook(Image_GetInfo_orig, getInfoHook, "Image_GetInfo");
		darkomen::detour::hook(Bmp8_SkipPixels_orig, bmp8SkipHook, "Bmp8_SkipPixels");
		darkomen::detour::hook(Bmp24_SkipPixels_orig, bmp24SkipHook, "Bmp24_SkipPixels");
	}
}

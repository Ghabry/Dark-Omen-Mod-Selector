#pragma once

#include <windows.h>

// Pointers to Win32 APIs and DarkOmen.exe functions.
// Hooking a function replaces its *_orig pointer with the trampoline to the original code.

typedef int (*eventFunc_t)(int arg1, int arg2, int arg3, int arg4);

// Win32 APIs hooked by the mod menu
inline auto createFile_orig = &CreateFileA;
inline auto findFirstFile_orig = &FindFirstFileA;
inline auto deleteFile_orig = &DeleteFileA;
inline auto copyFile_orig = &CopyFileA;
inline auto getFileAttributes_orig = &GetFileAttributesA;
inline auto setFileAttributes_orig = &SetFileAttributesA;
inline auto setCurrentDirectory_orig = &SetCurrentDirectoryA;

// DarkOmen.exe
inline auto windowProc_orig = reinterpret_cast<LRESULT (CALLBACK*)(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)>(0x42E440); // doWindowProc
/** Adds a label to the Dark Omen Gui */
inline auto addLabel_orig = reinterpret_cast<void (*)(void* scene, int x, int y, __int16 id, int unk, void* font, const char* text)>(0x4855A0); // DO_addLabel
/** Assigns a label to a Dark Omen Gui Element */
inline auto setTooltip_orig = reinterpret_cast<void (*)(void* scene, __int16 id, const char* tooltip)>(0x486300);
inline auto Scene_SetLabelFont = reinterpret_cast<void (*)(void* scene, int id, void* font)>(0x487640);
inline auto Sound_PlayBankSample = reinterpret_cast<void (*)(int a1, int a2, int a3)>(0x41C320);
inline auto getTextWidth_orig = reinterpret_cast<int (*)(void* font, const char* text)>(0x481930);
inline auto getFontHeight_orig = reinterpret_cast<int (*)(void* font)>(0x4819D0);
inline auto addLabelEventHandler_orig = reinterpret_cast<void (*)(void* scene, int x, int y, __int16 id_plus1, int unk_12288, int width, int height, int unk_val2, eventFunc_t onHover, eventFunc_t onClick, int unk2, int unk3, int id)>(0x484E60); // DO_addLabelEvtHandler
inline auto mainMenuTextFieldHovered_orig = reinterpret_cast<eventFunc_t>(0x42C750);
inline auto optionMenu_orig = reinterpret_cast<int (*)()>(0x4140D0);
inline auto createScene_orig = reinterpret_cast<void* (*)(const char* picture, int x, int y)>(0x483A80);
inline auto openSpriteFile_orig = reinterpret_cast<void* (*)(const char* file)>(0x4821C0);
inline auto addListCtrl_orig = reinterpret_cast<void (*)(int a1, int a2, int a3, __int16 a4, int a5, int a6, int a7, int a8, int a9, int a10, int a11, int a12, int a13, int a14, int a15, int a16, int a17, const char* str, int a19)>(0x485CE0);
inline auto replacePath_orig = reinterpret_cast<char* (*)(const char* path)>(0x48A010);
inline auto disableLabel_orig = reinterpret_cast<void (*)(void* scene, __int16 id)>(0x4878F0);
inline auto Scene_EnableElement = reinterpret_cast<void (*)(void* scene, __int16 id)>(0x487980);
inline auto Scene_GetListSelection_orig = reinterpret_cast<int (*)(void* scene, __int16 id)>(0x4878A0);
/** Sprite button with click callbacks; flags 0x6900 = toggle + left/right click + pressed frame (options screen) */
inline auto addSpriteWithEvt_orig = reinterpret_cast<void* (*)(void* scene, int x, int y, __int16 id, int flags, void* sprite, unsigned int frame, int pressedFrameOffset, int unk9, eventFunc_t onClickLeft, eventFunc_t onClickRight, int unk12, int unk13, int unk14)>(0x484CE0); // addSpriteWithEvt
/** State 0 = pressed/selected frame (frame + offset), state 1 = normal frame */
inline auto Scene_SetElementState0 = reinterpret_cast<void (*)(void* scene, __int16 id)>(0x4879E0);
inline auto Scene_SetElementState1 = reinterpret_cast<void (*)(void* scene, __int16 id)>(0x487A10);
inline auto freeScene_orig = reinterpret_cast<void (*)(void* scene)>(0x483D40);

inline auto Mouse_SetCursor = reinterpret_cast<int (*)(int a)>(0x418020);
inline auto Input_ClearKeys = reinterpret_cast<int (*)()>(0x4820A0);

inline auto Scene_ProcessInput = reinterpret_cast<int (*)(int a)>(0x483FF0);
inline auto Scene_Draw = reinterpret_cast<int (*)(int a)>(0x484860);
inline auto Scene_Present = reinterpret_cast<int (*)(int a)>(0x484C40);

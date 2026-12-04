#pragma once

#include <windows.h>

typedef int (*eventFunc_t)(int arg1, int arg2, int arg3, int arg4);
typedef void (*addLabel_t)(void* scene, int x, int y, __int16 id, int unk, void* font, const char* text);
typedef void (*addLabelEventHandler_t)(void* scene, int x, int y, __int16 id_plus1, int unk_12288, int width, int height, int unk_val2, eventFunc_t onHover, eventFunc_t onClick, int unk2, int unk3, int id);
typedef void (*addListCtrl_t)(int a1, int a2, int a3, __int16 a4, int a5, int a6, int a7, int a8, int a9, int a10, int a11, int a12, int a13, int a14, int a15, int a16, int a17, const char* str, int a19);
typedef void (*setTooltip_t)(void* scene, __int16 id, const char* tooltip);
typedef void (*Scene_SetLabelFont_t)(void* scene, int id, void* font);
typedef void (*Sound_PlayBankSample_t)(int a1, int a2, int a3);
typedef int (*getTextWidth_t)(void* font, const char* text);
typedef int (*getFontHeight_t)(void* font);
typedef int (*noarg_int_t)();
typedef int (*intarg_int_t)(int a);
typedef void* (*createScene_t)(char* picture, int x, int y);
typedef void* (*openSpriteFile_t)(char* file);
typedef char* (*replacePath_t)(char* path);
typedef void (*disableLabel_t)(void* scene, __int16 id);
typedef int (*Scene_GetListSelection_t)(void* scene, __int16 id);
typedef void (*freeScene_t)(void* scene);
typedef HANDLE (WINAPI *createFile_t)(
	__in      LPCSTR lpFileName,
	__in      DWORD dwDesiredAccess,
	__in      DWORD dwShareMode,
	__in_opt  LPSECURITY_ATTRIBUTES lpSecurityAttributes,
	__in      DWORD dwCreationDisposition,
	__in      DWORD dwFlagsAndAttributes,
	__in_opt  HANDLE hTemplateFile
	);
typedef HANDLE (WINAPI *findFirstFile_t)(
	__in   LPCSTR lpFileName,
	__out  LPWIN32_FIND_DATA lpFindFileData
	);
typedef BOOL (WINAPI* deleteFile_t)(
	__in  LPCSTR lpFileName
	);

typedef BOOL (WINAPI* copyFile_t)(
	_In_ LPCTSTR lpExistingFileName,
	_In_ LPCTSTR lpNewFileName,
	_In_ BOOL    bFailIfExists
	);

typedef BOOL (WINAPI* setFileAttributes_t)(
	_In_ LPCTSTR lpFileName,
	_In_ DWORD   dwFileAttributes
	);

typedef DWORD (WINAPI* getFileAttributes_t)(
	_In_ LPCTSTR lpFileName
	);

typedef BOOL (WINAPI* setCurrentDirectory_t)(
	_In_ LPCTSTR lpPathName
	);

typedef LRESULT (CALLBACK* windowProc_t)(
	_In_ HWND   hwnd,
	_In_ UINT   uMsg,
	_In_ WPARAM wParam,
	_In_ LPARAM lParam
	);

/** CreateFileA */
extern createFile_t createFile_orig;
extern findFirstFile_t findFirstFile_orig;
extern deleteFile_t deleteFile_orig;
extern copyFile_t copyFile_orig;
extern getFileAttributes_t getFileAttributes_orig;
extern setFileAttributes_t setFileAttributes_orig;
extern setCurrentDirectory_t setCurrentDirectory_orig;
extern windowProc_t windowProc_orig; // doWindowProc

/**	Adds a label to the Dark Omen Gui */
extern addLabel_t addLabel_orig; // DO_addLabel
/** Assigns a label to a Dark Omen Gui Element */
extern setTooltip_t setTooltip_orig;
extern Scene_SetLabelFont_t Scene_SetLabelFont;
extern Sound_PlayBankSample_t Sound_PlayBankSample;
extern getTextWidth_t getTextWidth_orig;
extern getFontHeight_t getFontHeight_orig;
extern addLabelEventHandler_t addLabelEventHandler_orig; // DO_addLabelEvtHandler
extern eventFunc_t mainMenuTextFieldHovered_orig;
extern noarg_int_t optionMenu_orig;
extern createScene_t createScene_orig;
extern openSpriteFile_t openSpriteFile_orig;
extern addListCtrl_t addListCtrl_orig;
extern replacePath_t replacePath_orig;
extern disableLabel_t disableLabel_orig;
extern Scene_GetListSelection_t Scene_GetListSelection_orig;
extern freeScene_t freeScene_orig;

extern intarg_int_t Mouse_SetCursor;
extern noarg_int_t Input_ClearKeys;

extern intarg_int_t Scene_ProcessInput;
extern intarg_int_t Scene_Draw;
extern intarg_int_t Scene_Present;

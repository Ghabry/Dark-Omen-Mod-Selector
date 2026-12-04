#include "header.h"

/* 
increment the reference count of spell sprites and magic books just before loading them
which should allow a spellcaster to have any spell from any school of magic, without crashing 
it should be safe to inc refs because at the end of the battle all refs are zero'd 

note: mixed_magic and xslots hooks need to play nice together...
*/

namespace mixed_magic
{
	void __cdecl IncSplSprRefs_Sprites_LoadTable()
	{
		FUNC( SpriteType_AddRef, 0x004184D0, DWORD, __cdecl, ( DWORD index ) );
		FUNC( Sprites_LoadTable, 0x0042B510, void, __cdecl, ( ) );

		SpriteType_AddRef( 5 ); // SPL_ITEM
		SpriteType_AddRef( 6 ); // SPL_BRI
		SpriteType_AddRef( 7 ); // SPL_BRI // Ice?
		SpriteType_AddRef( 8 ); // SPL_BRI // Waaargh?
		SpriteType_AddRef( 9 ); // SPL_DARK
		Sprites_LoadTable();
	}

	void IncBookRefs_Furniture_LoadModels( DWORD arg1, DWORD arg2 )
	{
		FUNC( Furniture_AddRef, 0x0041B6A0, DWORD, __cdecl, ( DWORD index ) );
		FUNC( Furniture_LoadModels, 0x00408280, void, __cdecl, ( DWORD, DWORD ) );

		//Furniture_AddRef( 2 ) // MT_ItemMagicMesh // used?
		Furniture_AddRef( 3 ); // Bright
		Furniture_AddRef( 4 ); // Ice
		Furniture_AddRef( 5 ); // Green ( waaargh )
		Furniture_AddRef( 6 ); // Dark
	    Furniture_LoadModels( arg1, arg2 );
	}

	void Load(){
		HOOK_CALL( &IncSplSprRefs_Sprites_LoadTable, 0x00451021 );
		HOOK_CALL( &IncBookRefs_Furniture_LoadModels, 0x00401CDC );
		HOOK_CALL( &IncBookRefs_Furniture_LoadModels, 0x00401E73 );
	}

	void Unload() {
		HOOK_CALL( 0x0042B510, 0x00451021 ); // BTB_LoadBattle: call Sprites_LoadTable
		HOOK_CALL( 0x00408280, 0x00401CDC ); // Scene3D_Init: call Furniture_LoadModels
		HOOK_CALL( 0x00408280, 0x00401E73 ); // Scene3D_Init: call Furniture_LoadModels
	}
}
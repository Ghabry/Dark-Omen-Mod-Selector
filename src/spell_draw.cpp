// A wizard can no longer hang the game on the loading screen while it draws its random spells.
// The game rerolls a spell until it finds one of the wanted cost that the wizard does not have yet, with no
// limit. A wizard whose army file already gives it every spell of that cost (for example a Waaagh wizard
// carrying Gaze of Mork and Ere We Go, the only Waaagh spells costing 2) never gets out of that loop.
// This replacement rolls exactly like the game, so seeds, replays and multiplayer stay in step. Only when
// the limit is reached it takes the first spell of the pool the wizard lacks, whatever its cost, without
// rolling again. If the wizard already has every spell of the pool, it gets none.

#include "header.h"
#include "detour.h"

namespace spell_draw
{
	typedef int(__cdecl* AddRandomSpell_t)(void* unit, int school, int level, int cost);
	typedef int(__cdecl* BattleRand_t)(int channel);
	typedef void*(__cdecl* GetItemIfEquipped_t)(int itemId, void* unit, int* slot, int flagMask);
	typedef int(__cdecl* AddSpell_t)(void* unit, int itemId);

	AddRandomSpell_t addNewRandomSpell_orig = (AddRandomSpell_t)0x470CC0;
	BattleRand_t Battle_Rand = (BattleRand_t)0x4713B0;
	GetItemIfEquipped_t getItemIfEquipped = (GetItemIfEquipped_t)0x470780;
	AddSpell_t addSpell = (AddSpell_t)0x470E70;

	// Spell pools per school and level, 16 spell ids each.
	const int* const g_RandomSpellPools = (const int*)0x4E63D8;
	const int poolSize = 16;

	// Item definitions, 40 bytes each, the magic point cost at byte 12.
	const BYTE* const g_ItemDefs = (const BYTE*)0x4E4F90;
	const int itemDefSize = 0x28;
	const int offItemCost = 0x0C;

	const int offUnitName = 0x04;

	// A wanted spell that exists in the pool comes up within a few hundred rolls at worst.
	const int maxRolls = 10000;

	bool hasSpell(void* unit, int itemId)
	{
		return getItemIfEquipped(itemId, unit, nullptr, 0) != nullptr;
	}

	int spellCost(int itemId)
	{
		return *(const int*)(g_ItemDefs + itemId * itemDefSize + offItemCost);
	}

	int __cdecl addRandomSpellHook(void* unit, int school, int level, int cost)
	{
		const int* pool = g_RandomSpellPools + (school * 4 + level) * poolSize;

		for (int roll = 0; roll < maxRolls; roll++)
		{
			int itemId = pool[Battle_Rand(0) & (poolSize - 1)];
			if (hasSpell(unit, itemId))
				continue;
			if (cost != 0 && spellCost(itemId) != cost)
				continue;
			return addSpell(unit, itemId);
		}

		const char* name = (const char*)unit + offUnitName;
		for (int i = 0; i < poolSize; i++)
		{
			if (!hasSpell(unit, pool[i]))
			{
				darkomen::detour::trace("Spell draw: %.32s has no spell of cost %d left, gets spell %d instead", name, cost, pool[i]);
				return addSpell(unit, pool[i]);
			}
		}
		darkomen::detour::trace("Spell draw: %.32s already has every spell of its pool, gets none", name);
		return 0;
	}

	void Load()
	{
		darkomen::detour::hook(addNewRandomSpell_orig, addRandomSpellHook, "addNewRandomSpell");
	}
}

#include "achievements.h"
#include "items.h"
#include "state.h"

#define TOAST_TICKS 60.0f /* GuiAchievement shows each for three seconds */

/* Name, the achievement needed first (-1 for none) and the icon. Parents as in AchievementList; blaze rods follow diamonds, there being no Nether portal. */
static const struct { const char *name; s8 parent; u16 icon; } list[ACH_COUNT] = {
	[ACH_OPEN_INVENTORY] = { "Taking Inventory", -1, ITEM_BOOK },
	[ACH_MINE_WOOD] = { "Getting Wood", ACH_OPEN_INVENTORY, BLOCK_LOG },
	[ACH_WORKBENCH] = { "Benchmarking", ACH_MINE_WOOD, BLOCK_CRAFTING_TABLE },
	[ACH_PICKAXE] = { "Time to Mine!", ACH_WORKBENCH, ITEM_WOODEN_PICKAXE },
	[ACH_FURNACE] = { "Hot Topic", ACH_PICKAXE, BLOCK_FURNACE },
	[ACH_IRON] = { "Acquire Hardware", ACH_FURNACE, ITEM_IRON_INGOT },
	[ACH_HOE] = { "Time to Farm!", ACH_WORKBENCH, ITEM_WOODEN_HOE },
	[ACH_BREAD] = { "Bake Bread", ACH_HOE, ITEM_BREAD },
	[ACH_BETTER_PICKAXE] = { "Getting an Upgrade", ACH_PICKAXE, ITEM_STONE_PICKAXE },
	[ACH_COOK_FISH] = { "Delicious Fish", ACH_FURNACE, ITEM_COOKED_COD },
	[ACH_SWORD] = { "Time to Strike!", ACH_WORKBENCH, ITEM_WOODEN_SWORD },
	[ACH_KILL_ENEMY] = { "Monster Hunter", ACH_SWORD, ITEM_BONE },
	[ACH_KILL_COW] = { "Cow Tipper", ACH_SWORD, ITEM_LEATHER },
	[ACH_FLY_PIG] = { "When Pigs Fly", ACH_KILL_COW, ITEM_SADDLE },
	[ACH_SNIPE] = { "Sniper Duel", ACH_KILL_ENEMY, ITEM_BOW },
	[ACH_DIAMONDS] = { "DIAMONDS!", ACH_IRON, ITEM_DIAMOND },
	[ACH_BLAZE_ROD] = { "Into Fire", ACH_DIAMONDS, ITEM_BLAZE_ROD },
	[ACH_POTION] = { "Local Brewery", ACH_BLAZE_ROD, ITEM_POTION },
	[ACH_ENCHANTMENTS] = { "Enchanter", ACH_DIAMONDS, BLOCK_ENCHANTING_TABLE },
	[ACH_OVERKILL] = { "Overkill", ACH_ENCHANTMENTS, ITEM_DIAMOND_SWORD },
	[ACH_BOOKCASE] = { "Librarian", ACH_ENCHANTMENTS, BLOCK_BOOKSHELF },
	[ACH_BREED_COW] = { "Repopulation", ACH_KILL_COW, ITEM_WHEAT }
};

static u32 earned;
static u8 queue[ACH_COUNT];
static int queued;
static f32 shown;

void achievements_reset(void)
{
	earned = 0;
	queued = 0;
	shown = 0.0f;
}

void achievement_unlock(int id)
{
	if (!survival_active || (earned >> id) & 1u || (list[id].parent >= 0 && !((earned >> list[id].parent) & 1u))) return;
	earned |= 1u << id;
	if (queued < ACH_COUNT) queue[queued++] = (u8)id;
}

/* EntityPlayer's crafting hooks (ItemStack.onCrafting): pickaxes, hoes and swords of any make count, a better pickaxe only past wood. */
void achievement_crafted(int item)
{
	int tool = is_block_item(item) ? 0 : item_def(item)->tool;
	if (item == BLOCK_CRAFTING_TABLE) achievement_unlock(ACH_WORKBENCH);
	if (item == BLOCK_FURNACE) achievement_unlock(ACH_FURNACE);
	if (item == BLOCK_ENCHANTING_TABLE) achievement_unlock(ACH_ENCHANTMENTS);
	if (item == BLOCK_BOOKSHELF) achievement_unlock(ACH_BOOKCASE);
	if (item == ITEM_BREAD) achievement_unlock(ACH_BREAD);
	if (tool == TOOL_PICKAXE) {
		achievement_unlock(ACH_PICKAXE);
		if (item != ITEM_WOODEN_PICKAXE) achievement_unlock(ACH_BETTER_PICKAXE);
	}
	if (tool == TOOL_HOE) achievement_unlock(ACH_HOE);
	if (tool == TOOL_SWORD) achievement_unlock(ACH_SWORD);
}

void achievement_smelted(int item)
{
	if (item == ITEM_IRON_INGOT) achievement_unlock(ACH_IRON);
	if (item == ITEM_COOKED_COD || item == ITEM_COOKED_SALMON) achievement_unlock(ACH_COOK_FISH);
}

void achievement_picked_up(int item)
{
	if (item == BLOCK_LOG || (item >= BLOCK_BIRCH_LOG && item <= BLOCK_DARK_OAK_LOG)) achievement_unlock(ACH_MINE_WOOD);
	if (item == ITEM_LEATHER) achievement_unlock(ACH_KILL_COW);
	if (item == ITEM_DIAMOND) achievement_unlock(ACH_DIAMONDS);
	if (item == ITEM_BLAZE_ROD) achievement_unlock(ACH_BLAZE_ROD);
}

void achievements_update(f32 ticks)
{
	int i;
	if (!queued) return;
	shown += ticks;
	if (shown < TOAST_TICKS) return;
	shown = 0.0f;
	for (i = 1; i < queued; ++i) queue[i - 1] = queue[i];
	--queued;
}

u32 achievements_save(void)
{
	return earned;
}

void achievements_load(u32 bits)
{
	earned = bits;
}

int achievement_toast(const char **name, int *icon, f32 *progress)
{
	if (!queued) return 0;
	*name = list[queue[0]].name;
	*icon = list[queue[0]].icon;
	*progress = shown / TOAST_TICKS;
	return 1;
}

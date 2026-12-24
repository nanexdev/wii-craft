#include "achievements.h"
#include "items.h"
#include "state.h"

#define TOAST_TICKS 60.0f /* GuiAchievement shows each for three seconds */

/* Name, the achievement needed first (-1 for none) and the icon. Parents as in AchievementList. */
static const struct { const char *name; s8 parent; u16 icon; s8 col, row; const char *about; } list[ACH_COUNT] = {
	[ACH_OPEN_INVENTORY] = { "Taking Inventory", -1, ITEM_BOOK, 0, 0, "Open your inventory" },
	[ACH_MINE_WOOD] = { "Getting Wood", ACH_OPEN_INVENTORY, BLOCK_LOG, 2, 1, "Knock a log out of a tree" },
	[ACH_WORKBENCH] = { "Benchmarking", ACH_MINE_WOOD, BLOCK_CRAFTING_TABLE, 4, -1, "Make a crafting table" },
	[ACH_PICKAXE] = { "Time to Mine!", ACH_WORKBENCH, ITEM_WOODEN_PICKAXE, 4, 2, "Make a pickaxe" },
	[ACH_FURNACE] = { "Hot Topic", ACH_PICKAXE, BLOCK_FURNACE, 3, 4, "Make a furnace" },
	[ACH_IRON] = { "Acquire Hardware", ACH_FURNACE, ITEM_IRON_INGOT, 1, 4, "Smelt iron" },
	[ACH_HOE] = { "Time to Farm!", ACH_WORKBENCH, ITEM_WOODEN_HOE, 2, -3, "Make a hoe" },
	[ACH_BREAD] = { "Bake Bread", ACH_HOE, ITEM_BREAD, -1, -3, "Bake bread from wheat" },
	[ACH_BETTER_PICKAXE] = { "Getting an Upgrade", ACH_PICKAXE, ITEM_STONE_PICKAXE, 6, 2, "Make a pickaxe better than wood" },
	[ACH_COOK_FISH] = { "Delicious Fish", ACH_FURNACE, ITEM_COOKED_COD, 2, 6, "Catch a fish and cook it" },
	[ACH_SWORD] = { "Time to Strike!", ACH_WORKBENCH, ITEM_WOODEN_SWORD, 6, -1, "Make a sword" },
	[ACH_KILL_ENEMY] = { "Monster Hunter", ACH_SWORD, ITEM_BONE, 8, -1, "Kill a monster" },
	[ACH_KILL_COW] = { "Cow Tipper", ACH_SWORD, ITEM_LEATHER, 7, -3, "Get leather" },
	[ACH_FLY_PIG] = { "When Pigs Fly", ACH_KILL_COW, ITEM_SADDLE, 9, -3, "Ride a pig over a drop" },
	[ACH_SNIPE] = { "Sniper Duel", ACH_KILL_ENEMY, ITEM_BOW, 7, 0, "Shoot a skeleton from 50 blocks" },
	[ACH_DIAMONDS] = { "DIAMONDS!", ACH_IRON, ITEM_DIAMOND, -1, 5, "Get a diamond" },
	[ACH_BLAZE_ROD] = { "Into Fire", ACH_PORTAL, ITEM_BLAZE_ROD, 0, 9, "Relieve a Blaze of its rod" },
	[ACH_POTION] = { "Local Brewery", ACH_BLAZE_ROD, ITEM_POTION, 2, 8, "Brew a potion" },
	[ACH_ENCHANTMENTS] = { "Enchanter", ACH_DIAMONDS, BLOCK_ENCHANTING_TABLE, -4, 4, "Make an enchanting table" },
	[ACH_OVERKILL] = { "Overkill", ACH_ENCHANTMENTS, ITEM_DIAMOND_SWORD, -4, 1, "Hit for eight hearts at once" },
	[ACH_BOOKCASE] = { "Librarian", ACH_ENCHANTMENTS, BLOCK_BOOKSHELF, -3, 6, "Make a bookshelf" },
	[ACH_BREED_COW] = { "Repopulation", ACH_KILL_COW, ITEM_WHEAT, 7, -5, "Breed two cows" },
	[ACH_BAKE_CAKE] = { "The Lie", ACH_HOE, ITEM_CAKE, 0, -5, "Make a cake" },
	[ACH_ON_A_RAIL] = { "On A Rail", ACH_IRON, ITEM_MINECART, 2, 3, "Ride a minecart 1 km from the start" },
	[ACH_SPAWN_WITHER] = { "The Beginning?", ACH_DIAMONDS, ITEM_SKULL_WITHER, -1, 8, "Bring the Wither" },
	[ACH_KILL_WITHER] = { "The Beginning.", ACH_SPAWN_WITHER, ITEM_NETHER_STAR, -3, 9, "Kill the Wither" },
	[ACH_PORTAL] = { "We Need to Go Deeper", ACH_DIAMONDS, BLOCK_OBSIDIAN, -1, 7, "Build a portal to the Nether" },
	[ACH_GHAST] = { "Return to Sender", ACH_PORTAL, ITEM_GHAST_TEAR, -4, 8, "Destroy a Ghast with a fireball" },
	[ACH_THE_END] = { "The End?", ACH_BLAZE_ROD, ITEM_ENDER_EYE, 3, 10, "Locate the End" },
	[ACH_THE_END2] = { "The End.", ACH_THE_END, BLOCK_DRAGON_EGG, 4, 13, "Defeat the Ender Dragon" }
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
	if (item == ITEM_CAKE) achievement_unlock(ACH_BAKE_CAKE);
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

int achievement_earned(int id)
{
	return (int)((earned >> id) & 1u);
}

void achievement_info(int id, const char **name, const char **about, int *icon, int *col, int *row, int *parent)
{
	*name = list[id].name;
	*about = list[id].about;
	*icon = list[id].icon;
	*col = list[id].col;
	*row = list[id].row;
	*parent = list[id].parent;
}

#pragma once
#include "common.h"

/* The 1.7.10 achievements that can be earned here (AchievementList), each needing the one before it. Kept per world as a bit each. */
enum {
	ACH_OPEN_INVENTORY, ACH_MINE_WOOD, ACH_WORKBENCH, ACH_PICKAXE, ACH_FURNACE, ACH_IRON, ACH_HOE, ACH_BREAD, ACH_BETTER_PICKAXE, ACH_COOK_FISH,
	ACH_SWORD, ACH_KILL_ENEMY, ACH_KILL_COW, ACH_FLY_PIG, ACH_SNIPE, ACH_DIAMONDS, ACH_BLAZE_ROD, ACH_POTION, ACH_ENCHANTMENTS, ACH_OVERKILL,
	ACH_BOOKCASE, ACH_BREED_COW, ACH_BAKE_CAKE, ACH_ON_A_RAIL, ACH_SPAWN_WITHER, ACH_KILL_WITHER, ACH_PORTAL, ACH_GHAST, ACH_THE_END, ACH_THE_END2, ACH_COUNT /* saved as bits: new ones go at the end */
};

void achievement_unlock(int id);
int achievement_earned(int id);
/* Its title and what it asks, its icon, its place on the screen in AchievementList's columns and rows, and the one needed first or -1. */
void achievement_info(int id, const char **name, const char **about, int *icon, int *col, int *row, int *parent);
void achievement_crafted(int item);
void achievement_smelted(int item);
void achievement_picked_up(int item);
void achievements_reset(void);
void achievements_update(f32 ticks);
u32 achievements_save(void);
void achievements_load(u32 bits);
/* The toast on screen: its name, icon item and how far through its three seconds it is (0 to 1). Returns 0 when there is none. */
int achievement_toast(const char **name, int *icon, f32 *progress);

#pragma once
#include "common.h"

/* Crafting: recipe_find reads a w by h grid (row major) and gives the result. recipe_take uses up one of each ingredient. */
int recipe_find(const ItemStack *grid, int w, int h, ItemStack *out);
void recipe_take(ItemStack *grid, int count);
/* Furnace: what an item smelts into, with the experience in hundredths. */
int smelt_lookup(int item, int *out_item, int *out_count, int *xp);
/* Ticks an item burns in a furnace, 0 if it is no fuel. */
int item_fuel_time(int item);
/* Uses an item has left, and its total. Zero total for items that do not wear. */
int stack_durability(int item);
/* Display name of an item or block built from its enumerator name: IRON_PICKAXE gives Iron Pickaxe. */
void item_display_name(int id, char *out, int size);

#pragma once
#include "common.h"

/* The book over an enchanting table, TileEntityEnchantmentTable and RenderEnchantmentTable. */
void enchant_table_register(int x, int y, int z); /* the mesher tells of every table it meets */
void enchant_tables_update(f32 ticks);
void enchant_tables_draw(void);

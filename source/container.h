#pragma once
#include "common.h"
#include "blockdata.h"

/* Container screens: the survival inventory with its 2x2 grid and armour slots, the crafting table, the furnace and the chest. Slot positions are vanilla's, in texels from the panel's top left corner. */
enum { UI_NONE, UI_INVENTORY, UI_TABLE, UI_FURNACE, UI_CHEST };
enum { UT_NORMAL, UT_GRID, UT_OUT_CRAFT, UT_OUT_FURNACE, UT_ARMOR, UT_FUEL, UT_INPUT };
enum { A_MAIN, A_HOTBAR, A_STORE, A_ARMOR, A_OUT, A_GRID };

#define UI_MAX_SLOTS 70
typedef struct {
	ItemStack *stack;
	s16 x, y;
	u8 type, arg, area;
} UiSlot;

extern int container_kind;
extern UiSlot ui_slots[UI_MAX_SLOTS];
extern int ui_slot_count, ui_cursor;
extern ItemStack craft_out;

void container_open(int kind, TileEntity *tile);
void container_close(void);
void container_input(const InputState *in);
TileEntity *container_tile(void);

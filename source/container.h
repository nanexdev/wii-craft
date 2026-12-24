#pragma once
#include "common.h"
#include "blockdata.h"
#include "trade.h"

/* Container screens: the survival inventory with its 2x2 grid and armour slots, the crafting table, the furnace, the chest, the enchanting table, the anvil, the brewing stand, the horse and the creative lists. Slot positions are vanilla's, in texels from the panel's top left corner. */
enum { UI_NONE, UI_INVENTORY, UI_TABLE, UI_FURNACE, UI_CHEST, UI_SIGN, UI_ENCHANT, UI_ANVIL, UI_BREWING, UI_HORSE, UI_DISPENSER, UI_HOPPER, UI_TRADE, UI_BOOK, UI_BEACON, UI_CREATIVE };
enum { UT_NORMAL, UT_GRID, UT_OUT_CRAFT, UT_OUT_FURNACE, UT_ARMOR, UT_FUEL, UT_INPUT, UT_OPTION, UT_ENCHANT, UT_ANVIL, UT_OUT_ANVIL, UT_BOTTLE, UT_INGREDIENT, UT_NAME, UT_SADDLE, UT_HORSE_ARMOR, UT_OUT_TRADE, UT_ARROW, UT_PAYMENT, UT_LIST, UT_TAB, UT_SEARCH, UT_DESTROY };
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
extern int enchant_offer[3]; /* level of each of the table's three offers, 0 for none */
extern u32 enchant_words; /* seeds the runes on them */
extern int anvil_cost; /* levels the anvil asks, 0 when there is nothing to do */

void container_open(int kind, TileEntity *tile);
void container_open_at(int kind, int x, int y, int z); /* the enchanting table and the anvil need their place */
void container_close(void);
/* The saddle and armour of a tamed horse. */
int container_horse_index(void); /* the mob whose screen is open */
void container_open_horse(int mob_index);
void container_input(const InputState *in);
int container_typing(void);
/* Trading with the villager of that number. */
void container_open_trade(int id, int profession);
/* The offer shown, its place among them and whether it is used up; NULL when the screen is not the villager's. */
int container_trading_with(int id); /* its trade screen is open */
const Offer *container_offer(int *index, int *count, int *spent);
const char *container_trade_title(void);
/* The anvil's name field, and the same while the keyboard is typing into it, else NULL. */
const char *anvil_name_field(void);
const char *anvil_renaming(void);
TileEntity *container_tile(void);
/* The beacon screen's buttons, the arg of its UT_OPTION places: the five powers, regeneration, the primary again at level two, done and cancel. */
enum { BEACON_REGEN = 5, BEACON_AGAIN, BEACON_DONE, BEACON_CANCEL };
void container_beacon_choice(int *primary, int *secondary); /* effects picked but not yet paid for */
int container_beacon_button(int button); /* 0 when it cannot be pressed now */

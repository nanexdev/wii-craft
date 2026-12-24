#include "books.h"
#include "progress.h"
#include "redstone.h"
#include "achievements.h"
#include "keyboard.h"
#include "input.h"
#include "names.h"
#include "container.h"
#include "creative.h"
#include "beacon.h"
#include "effects.h"
#include "chest.h"
#include "blockdata.h"
#include "brewing.h"
#include "mesh.h"
#include "world.h"
#include "world_edit.h"
#include "lighting.h"
#include <ogc/lwp_watchdog.h>
#include "enchant.h"
#include "signs.h"
#include "blocks.h"
#include "survival.h"
#include "gameplay.h"
#include "items.h"
#include "mobs.h"
#include "recipes.h"
#include "sound.h"
#include "state.h"
#include <string.h>

int container_kind;
UiSlot ui_slots[UI_MAX_SLOTS];
int ui_slot_count, ui_cursor;
ItemStack craft_out;

static TileEntity *ui_tile;
static ItemStack craft_grid[9];
static int craft_w;
/* What lies on the enchanting table or the anvil; it goes back to the player when the screen closes. The anvil's third is its result. */
static ItemStack work[3], no_stack;
static int horse_index;
static int at_x, at_y, at_z, anvil_used, anvil_broke;
static u32 offer_key;
/* The anvil's name field: it takes the name of whatever is put in the first place. */
static char anvil_name[ITEM_NAME_CHARS + 1];
static ItemStack named_for;
static int renaming;
int enchant_offer[3], anvil_cost;
u32 enchant_words;

const char *anvil_renaming(void)
{
	return renaming ? anvil_name : NULL;
}

const char *anvil_name_field(void)
{
	return anvil_name;
}

TileEntity *container_tile(void)
{
	return ui_tile;
}

static void add_slot(ItemStack *stack, int x, int y, int type, int arg, int area)
{
	UiSlot *s = &ui_slots[ui_slot_count++];
	s->stack = stack; s->x = (s16)x; s->y = (s16)y; s->type = (u8)type; s->arg = (u8)arg; s->area = (u8)area;
}

static void clear_stack(ItemStack *s)
{
	memset(s, 0, sizeof *s);
}

static int shelf(int x, int y, int z)
{
	return block_at(x, y, z) == BLOCK_BOOKSHELF;
}

/* ContainerEnchantment.onCraftMatrixChanged: bookshelves two blocks out count when the cells between are empty, at the table's height and one above. */
static int count_shelves(int x, int y, int z)
{
	int dx, dz, n = 0;
	for (dz = -1; dz <= 1; ++dz)
		for (dx = -1; dx <= 1; ++dx) {
			if ((!dx && !dz) || block_at(x + dx, y, z + dz) != BLOCK_AIR || block_at(x + dx, y + 1, z + dz) != BLOCK_AIR) continue;
			n += shelf(x + dx * 2, y, z + dz * 2) + shelf(x + dx * 2, y + 1, z + dz * 2);
			if (dx && dz) n += shelf(x + dx * 2, y, z + dz) + shelf(x + dx * 2, y + 1, z + dz) + shelf(x + dx, y, z + dz * 2) + shelf(x + dx, y + 1, z + dz * 2);
		}
	return n;
}

/* The offers of the enchanting table and the result of the anvil, after anything on them moved. */
static void work_refresh(void)
{
	if (container_kind == UI_ENCHANT) {
		u32 key = work[0].count ? (u32)work[0].item << 16 | (u32)ench_count(&work[0]) << 8 | 1u : 0u;
		int i, shelves;
		if (key == offer_key) return;
		offer_key = key;
		memset(enchant_offer, 0, sizeof enchant_offer);
		if (!work[0].count || ench_count(&work[0])) return;
		shelves = count_shelves(at_x, at_y, at_z);
		for (i = 0; i < 3; ++i) enchant_offer[i] = ench_table_level(work[0].item, i, shelves);
		enchant_words = (u32)gettime();
	} else if (container_kind == UI_ANVIL) {
		ItemStack now = work[0];
		now.count = now.count != 0; /* taking some of the stack leaves the name as typed */
		if (memcmp(&now, &named_for, sizeof now)) {
			named_for = now;
			anvil_name[0] = 0;
			if (now.count) stack_display_name(&work[0], anvil_name, sizeof anvil_name);
		}
		clear_stack(&work[2]);
		if (!anvil_result(&work[0], &work[1], anvil_name, &work[2], &anvil_cost, &anvil_used)) anvil_cost = 0;
		/* too dear for anyone: the screen says so */
		if (anvil_cost >= 40 && survival_active) clear_stack(&work[2]);
	}
}

static void enchant_choose(int i)
{
	int cost = enchant_offer[i];
	if (!cost || !work[0].count || (survival_active && player_level() < cost)) return;
	if (!ench_apply_table(&work[0], cost)) return;
	if (survival_active) player_take_levels(cost);
	sound_play_orb();
}

static int anvil_can_take(void)
{
	return work[2].count && (!survival_active || player_level() >= anvil_cost);
}

/* The result leaves the anvil: the levels and the material are paid, and the anvil may take a knock. */
static void anvil_take(ItemStack *into)
{
	*into = work[2];
	if (survival_active) player_take_levels(anvil_cost);
	clear_stack(&work[0]);
	work[1].count = (u8)(work[1].count > anvil_used ? work[1].count - anvil_used : 0);
	if (!work[1].count) clear_stack(&work[1]);
	sound_play_anvil(0);
	/* ContainerRepair's output slot: 12 in 100 a damage stage, and the third breaks it */
	if (survival_active && (u32)gettime() % 100u < 12u) {
		int stage = bdata_get(at_x, at_y, at_z) + 1;
		if (stage > 2) {
			set_block(at_x, at_y, at_z, BLOCK_AIR);
			sound_play_anvil(1);
			anvil_broke = 1;
		} else {
			bdata_set(at_x, at_y, at_z, (u8)stage);
			mark_neighbourhood_dirty(at_x, at_z);
		}
	}
	work_refresh();
}

static Trader *trader;
static int offer_at;

static int pays(const ItemStack *given, const ItemStack *asked)
{
	return !asked->count ? !given->count : given->count && given->item == asked->item && given->count >= asked->count;
}

/* InventoryMerchant.resetRecipeAndSlots: the offer shown is tried, and from the first any offer the payment meets; the payment may sit in either place */
static int trade_match(int *swapped)
{
	int i, k;
	if (!trader) return -1;
	for (i = offer_at; i < trader->count; ++i) {
		const Offer *o = &trader->offers[i];
		for (k = 0; k < 2; ++k)
			if (o->uses < o->limit && pays(&work[k], &o->buy) && pays(&work[k ^ 1], &o->extra)) {
				*swapped = k;
				return i;
			}
		if (offer_at) break;
	}
	return -1;
}

static u32 trade_paid; /* what lay in the two payment slots when the villager last looked */
static void trade_refresh(void)
{
	int swapped, i = trade_match(&swapped);
	u32 paid = (u32)(work[0].item * 131 + work[0].count) * 8191u + (u32)(work[1].item * 131 + work[1].count);
	if (i < 0) clear_stack(&work[2]);
	else work[2] = trader->offers[i].sell;
	if (paid != trade_paid) mobs_villager_answers(trader->id, i >= 0, 0);
	trade_paid = paid;
}

/* One trade: the payment goes and the offer counts a use. */
static void trade_take(ItemStack *out)
{
	int swapped, i = trade_match(&swapped), k;
	clear_stack(out);
	if (i < 0) return;
	*out = trader->offers[i].sell;
	for (k = 0; k < 2; ++k) {
		ItemStack *given = &work[k ^ swapped];
		int cost = k ? trader->offers[i].extra.count : trader->offers[i].buy.count;
		if (!cost) continue;
		given->count = (u8)(given->count - cost);
		if (!given->count) clear_stack(given);
	}
	mobs_villager_answers(trader->id, 1, 1);
	trader_used(trader, i);
	trade_refresh();
}

void container_open_trade(int id, int profession)
{
	trader = trader_open(id, profession);
	if (!trader) return;
	offer_at = 0;
	container_open(UI_TRADE, NULL);
	trade_paid = 0;
}

int container_trading_with(int id)
{
	return container_kind == UI_TRADE && trader && id && trader->id == id;
}

const Offer *container_offer(int *index, int *count, int *spent)
{
	if (container_kind != UI_TRADE || !trader || offer_at >= trader->count) return NULL;
	*index = offer_at;
	*count = trader->count;
	*spent = trader->offers[offer_at].uses >= trader->offers[offer_at].limit;
	return &trader->offers[offer_at];
}

const char *container_trade_title(void)
{
	static const char *const names[5] = { "Farmer", "Librarian", "Priest", "Blacksmith", "Butcher" };
	return trader ? names[trader->profession] : "";
}

static void craft_refresh(void)
{
	if (!craft_w || !recipe_find(craft_grid, craft_w, craft_w, &craft_out)) clear_stack(&craft_out);
}

/* The player's 27 grid slots and the hotbar, at the vanilla rows for a panel whose grid starts at grid_y. */
static int pick_primary, pick_secondary;

void container_beacon_choice(int *primary, int *secondary)
{
	*primary = pick_primary;
	*secondary = pick_secondary;
}

int container_beacon_button(int button)
{
	int levels = ui_tile ? ui_tile->cook : 0;
	if (button < BEACON_REGEN) return levels >= beacon_power_level[button];
	if (button == BEACON_REGEN) return levels >= 4;
	if (button == BEACON_AGAIN) return levels >= 4 && pick_primary;
	if (button == BEACON_DONE) return ui_tile && ui_tile->slots[0].count && pick_primary;
	return 1;
}

/* the screen is wider than the others: its inventory starts 28 further in */
static void add_beacon_slots(void)
{
	int r, c;
	add_slot(&ui_tile->slots[0], 136, 110, UT_PAYMENT, 0, A_STORE);
	for (r = 0; r < 3; ++r) {
		int count = r < 2 ? 2 : 1;
		for (c = 0; c < count; ++c) add_slot(&no_stack, 76 + c * 24 - (count * 22 + (count - 1) * 2) / 2 + 3, 25 + r * 25, UT_OPTION, r * 2 + c, A_OUT);
	}
	add_slot(&no_stack, 147, 50, UT_OPTION, BEACON_REGEN, A_OUT);
	add_slot(&no_stack, 171, 50, UT_OPTION, BEACON_AGAIN, A_OUT);
	add_slot(&no_stack, 167, 110, UT_OPTION, BEACON_DONE, A_OUT);
	add_slot(&no_stack, 193, 110, UT_OPTION, BEACON_CANCEL, A_OUT);
	for (r = 0; r < 3; ++r)
		for (c = 0; c < 9; ++c) add_slot(&inventory[HOTBAR_SLOTS + r * 9 + c], 36 + c * 18, 137 + r * 18, UT_NORMAL, 0, A_MAIN);
	for (c = 0; c < 9; ++c) add_slot(&inventory[c], 36 + c * 18, 195, UT_NORMAL, 0, A_HOTBAR);
}

static void add_inventory(int grid_y)
{
	int r, c;
	for (r = 0; r < 3; ++r)
		for (c = 0; c < 9; ++c) add_slot(&inventory[HOTBAR_SLOTS + r * 9 + c], 8 + c * 18, grid_y + r * 18, UT_NORMAL, 0, A_MAIN);
	for (c = 0; c < 9; ++c) add_slot(&inventory[c], 8 + c * 18, grid_y + 58, UT_NORMAL, 0, A_HOTBAR);
}

/* GuiContainerCreative: the list with the hotbar under it, or the player's own things with a place that destroys. The tabs are places for the cursor. */
static void add_creative_slots(void)
{
	int r, c;
	if (creative_tab == CT_INVENTORY) {
		for (r = 0; r < 4; ++r) add_slot(&armor[r], 9 + r / 2 * 54, 6 + r % 2 * 27, UT_ARMOR, r + 1, A_ARMOR);
		for (r = 0; r < 3; ++r)
			for (c = 0; c < 9; ++c) add_slot(&inventory[HOTBAR_SLOTS + r * 9 + c], 9 + c * 18, 54 + r * 18, UT_NORMAL, 0, A_MAIN);
		add_slot(&no_stack, 173, 112, UT_DESTROY, 0, A_OUT);
	} else {
		for (r = 0; r < CREATIVE_ROWS; ++r)
			for (c = 0; c < CREATIVE_COLUMNS; ++c) add_slot(&creative_page[r * CREATIVE_COLUMNS + c], 9 + c * 18, 18 + r * 18, UT_LIST, r, A_OUT);
		if (creative_tab == CT_SEARCH) add_slot(&no_stack, 118, 4, UT_SEARCH, 0, A_OUT);
	}
	for (c = 0; c < 9; ++c) add_slot(&inventory[c], 9 + c * 18, 112, UT_NORMAL, 0, A_HOTBAR);
	for (c = 0; c < CREATIVE_TAB_COUNT; ++c) add_slot(&no_stack, c % 6 == 5 ? 173 : 6 + c % 6 * 29, c < 6 ? -19 : 139, UT_TAB, c, A_OUT);
}

static void build_layout(void)
{
	int r, c;
	ui_slot_count = 0;
	craft_w = 0;
	if (container_kind == UI_INVENTORY) {
		craft_w = 2;
		for (r = 0; r < 4; ++r) add_slot(&armor[r], 8, 8 + r * 18, UT_ARMOR, r + 1, A_ARMOR);
		for (r = 0; r < 2; ++r)
			for (c = 0; c < 2; ++c) add_slot(&craft_grid[r * 2 + c], 88 + c * 18, 26 + r * 18, UT_GRID, 0, A_GRID);
		add_slot(&craft_out, 144, 36, UT_OUT_CRAFT, 0, A_OUT);
		add_inventory(84);
	} else if (container_kind == UI_TABLE) {
		craft_w = 3;
		for (r = 0; r < 3; ++r)
			for (c = 0; c < 3; ++c) add_slot(&craft_grid[r * 3 + c], 30 + c * 18, 17 + r * 18, UT_GRID, 0, A_GRID);
		add_slot(&craft_out, 124, 35, UT_OUT_CRAFT, 0, A_OUT);
		add_inventory(84);
	} else if (container_kind == UI_FURNACE) {
		add_slot(&ui_tile->slots[0], 56, 17, UT_INPUT, 0, A_STORE);
		add_slot(&ui_tile->slots[1], 56, 53, UT_FUEL, 0, A_STORE);
		add_slot(&ui_tile->slots[2], 116, 35, UT_OUT_FURNACE, 0, A_OUT);
		add_inventory(84);
	} else if (container_kind == UI_CHEST) {
		for (r = 0; r < 3; ++r)
			for (c = 0; c < 9; ++c) add_slot(&ui_tile->slots[r * 9 + c], 8 + c * 18, 18 + r * 18, UT_NORMAL, 0, A_STORE);
		add_inventory(85);
	} else if (container_kind == UI_DISPENSER) {
		for (r = 0; r < 3; ++r)
			for (c = 0; c < 3; ++c) add_slot(&ui_tile->slots[r * 3 + c], 62 + c * 18, 17 + r * 18, UT_NORMAL, 0, A_STORE);
		add_inventory(84);
	} else if (container_kind == UI_BEACON) {
		add_beacon_slots();
	} else if (container_kind == UI_CREATIVE) {
		add_creative_slots();
	} else if (container_kind == UI_HOPPER) {
		for (c = 0; c < 5; ++c) add_slot(&ui_tile->slots[c], 44 + c * 18, 20, UT_NORMAL, 0, A_STORE);
		add_inventory(51);
	} else if (container_kind == UI_ENCHANT) {
		add_slot(&work[0], 25, 47, UT_ENCHANT, 0, A_STORE);
		/* the three offers are places for the cursor, not slots */
		for (r = 0; r < 3; ++r) add_slot(&no_stack, 106, 15 + r * 19, UT_OPTION, r, A_OUT);
		add_inventory(84);
	} else if (container_kind == UI_ANVIL) {
		add_slot(&work[0], 27, 47, UT_ANVIL, 0, A_STORE);
		add_slot(&work[1], 76, 47, UT_ANVIL, 0, A_STORE);
		add_slot(&work[2], 134, 47, UT_OUT_ANVIL, 0, A_OUT);
		add_slot(&no_stack, 62, 20, UT_NAME, 0, A_OUT); /* the name field, a place for the cursor */
		add_inventory(84);
	} else if (container_kind == UI_BREWING) {
		for (c = 0; c < 3; ++c) add_slot(&ui_tile->slots[c], 56 + c * 23, c == 1 ? 53 : 46, UT_BOTTLE, 0, A_STORE);
		add_slot(&ui_tile->slots[BREW_INGREDIENT], 79, 17, UT_INGREDIENT, 0, A_STORE);
		add_inventory(84);
	} else if (container_kind == UI_TRADE) {
		add_slot(&work[0], 36, 53, UT_NORMAL, 0, A_STORE);
		add_slot(&work[1], 62, 53, UT_NORMAL, 0, A_STORE);
		add_slot(&work[2], 120, 53, UT_OUT_TRADE, 0, A_OUT);
		/* the arrows that turn through the offers */
		add_slot(&no_stack, 16, 24, UT_ARROW, 0, A_OUT);
		add_slot(&no_stack, 146, 24, UT_ARROW, 1, A_OUT);
		add_inventory(84);
		trade_refresh();
	} else if (container_kind == UI_HORSE) {
		add_slot(&work[0], 8, 18, UT_SADDLE, 0, A_STORE);
		if (mobs_horse_type(horse_index) == HORSE_HORSE) add_slot(&work[1], 8, 36, UT_HORSE_ARMOR, 0, A_STORE);
		if (mobs_pack_slots(horse_index)) {
			ItemStack *chest = mobs_pack_slots(horse_index);
			for (r = 0; r < 3; ++r)
				for (c = 0; c < 5; ++c) add_slot(&chest[r * 5 + c], 80 + c * 18, 18 + r * 18, UT_NORMAL, 0, A_STORE);
		}
		add_inventory(84);
	}
	craft_refresh();
}

void container_open(int kind, TileEntity *tile)
{
	container_kind = kind;
	ui_tile = tile;
	inventory_open = 1;
	if (kind == UI_BEACON && tile) {
		pick_primary = tile->burn;
		pick_secondary = tile->burn_max;
	}
	if (kind == UI_CREATIVE) creative_select(creative_tab);
	build_layout();
	/* the cursor starts on the selected hotbar slot */
	for (ui_cursor = 0; ui_cursor < ui_slot_count; ++ui_cursor)
		if (ui_slots[ui_cursor].stack == &inventory[hotbar_selection]) break;
	if (ui_cursor >= ui_slot_count || (kind == UI_CREATIVE && creative_tab != CT_INVENTORY)) ui_cursor = 0;
	if (kind == UI_CHEST) {
		sound_play_chest(1);
		if (tile) chest_lid_set(tile->x, tile->y, tile->z, 1);
	}
}

void container_open_at(int kind, int x, int y, int z)
{
	at_x = x; at_y = y; at_z = z;
	offer_key = 0;
	anvil_cost = 0;
	anvil_broke = 0;
	renaming = 0;
	memset(&named_for, 0, sizeof named_for);
	anvil_name[0] = 0;
	memset(enchant_offer, 0, sizeof enchant_offer);
	container_open(kind, NULL);
}

/* Puts the grid and the held stack back in the inventory, or on the ground. */
/* The horse's slots are only a view of what it wears: it is read on opening and written back after every input. */
static int horse_gear_load(void)
{
	int saddle, armour;
	clear_stack(&work[0]);
	clear_stack(&work[1]);
	if (!mobs_horse_gear(horse_index, &saddle, &armour)) return 0;
	if (saddle) {
		work[0].item = (u16)saddle;
		work[0].count = 1;
	}
	if (armour) {
		work[1].item = (u16)armour;
		work[1].count = 1;
	}
	return 1;
}

void container_open_horse(int mob_index)
{
	horse_index = mob_index;
	if (!horse_gear_load()) return;
	container_open(UI_HORSE, NULL);
}

int container_horse_index(void)
{
	return horse_index;
}

void container_close(void)
{
	int i;
	if (container_kind == UI_HORSE) {
		clear_stack(&work[0]);
		clear_stack(&work[1]);
	}
	for (i = 0; i < 9; ++i) {
		int left;
		if (!craft_grid[i].count) continue;
		left = inventory_give_stack(&craft_grid[i]);
		if (left > 0) {
			craft_grid[i].count = (u8)left;
			drop_stack(&craft_grid[i]);
		}
		clear_stack(&craft_grid[i]);
	}
	clear_stack(&craft_out);
	for (i = 0; i < 2; ++i) {
		int left;
		if (!work[i].count) continue;
		left = inventory_give_stack(&work[i]);
		if (left > 0) {
			work[i].count = (u8)left;
			drop_stack(&work[i]);
		}
		clear_stack(&work[i]);
	}
	clear_stack(&work[2]);
	renaming = 0;
	if (container_kind == UI_CHEST) {
		sound_play_chest(0);
		if (ui_tile) chest_lid_set(ui_tile->x, ui_tile->y, ui_tile->z, 0);
	}
	if (container_kind == UI_SIGN) sign_edit_close();
	if (container_kind == UI_BOOK) book_close();
	/* a comparator reads what was put in or taken out */
	if (ui_tile) redstone_notify(ui_tile->x, ui_tile->y, ui_tile->z);
	container_kind = UI_NONE;
	ui_tile = NULL;
}

static int accepts(const UiSlot *s, int item)
{
	switch (s->type) {
	case UT_OUT_CRAFT: case UT_OUT_FURNACE: case UT_OUT_ANVIL: case UT_OPTION: case UT_NAME: case UT_OUT_TRADE: case UT_ARROW:
	case UT_LIST: case UT_TAB: case UT_SEARCH: case UT_DESTROY: return 0;
	case UT_BOTTLE: return item == ITEM_POTION || item == ITEM_SPLASH_POTION || item == ITEM_GLASS_BOTTLE;
	case UT_INGREDIENT: return brew_ingredient(item);
	case UT_SADDLE: return item == ITEM_SADDLE;
	case UT_HORSE_ARMOR: return item == ITEM_IRON_HORSE_ARMOR || item == ITEM_GOLD_HORSE_ARMOR || item == ITEM_DIAMOND_HORSE_ARMOR;
	case UT_PAYMENT: return beacon_payment(item);
	case UT_ARMOR: return item == BLOCK_PUMPKIN ? s->arg == 1 : !is_block_item(item) && item_def(item)->armor_slot == s->arg; /* a pumpkin goes on the head */
	case UT_FUEL: return item_fuel_time(item) > 0;
	case UT_INPUT: { int a, b, c; return smelt_lookup(item, &a, &b, &c); }
	default: return 1;
	}
}

/* The enchanting table and each bottle place hold one. */
static int slot_max(const UiSlot *s, int item)
{
	return s->type == UT_ENCHANT || s->type == UT_BOTTLE || s->type == UT_SADDLE || s->type == UT_HORSE_ARMOR || s->type == UT_ARMOR || s->type == UT_PAYMENT ? 1 : item_stack_max(item);
}

static int can_merge(const ItemStack *a, const ItemStack *b)
{
	return a->item == b->item && a->wear == b->wear && a->name == b->name && a->tag == b->tag && item_stack_max(a->item) > 1 && !ench_count(a) && !ench_count(b);
}

/* Taking smelted items out pays the experience they earned, in whole points with the fraction as a chance, at the player's feet as SlotFurnace.onCrafting does. before is the stack's size, taken how many left it. */
static void furnace_xp(int taken, int before)
{
	int share;
	if (!ui_tile || ui_tile->type != TILE_FURNACE || !ui_tile->xp || taken <= 0 || before <= 0) return;
	share = taken >= before ? ui_tile->xp : ui_tile->xp * taken / before;
	ui_tile->xp = (u16)(ui_tile->xp - share);
	spawn_entity_xp(player_x, player_y - PLAYER_EYE_HEIGHT + 0.5f, player_z, xp_round(share));
}

/* Takes a crafting result onto the held stack: the grid loses one of each ingredient. */
static void take_craft(void)
{
	if (!craft_out.count) return;
	if (!held_stack.count) {
		held_stack = craft_out;
	} else if (can_merge(&held_stack, &craft_out) && held_stack.count + craft_out.count <= item_stack_max(held_stack.item)) {
		held_stack.count = (u8)(held_stack.count + craft_out.count);
	} else {
		return;
	}
	achievement_crafted(craft_out.item);
	stat_item(craft_out.item, BY_CRAFTED, craft_out.count);
	recipe_take(craft_grid, craft_w * craft_w);
	craft_refresh();
}

/* GuiBeacon.actionPerformed: a pick waits until it is paid for with one ingot or gem */
static void beacon_press(int button)
{
	if (!container_beacon_button(button)) return;
	sound_play_click();
	if (button < BEACON_REGEN) {
		if (pick_secondary == pick_primary) pick_secondary = beacon_powers[button];
		pick_primary = beacon_powers[button];
	} else if (button == BEACON_REGEN) pick_secondary = FX_REGEN;
	else if (button == BEACON_AGAIN) pick_secondary = pick_primary;
	else if (button == BEACON_DONE) {
		ui_tile->burn = (u16)pick_primary;
		ui_tile->burn_max = (u16)pick_secondary;
		if (!--ui_tile->slots[0].count) clear_stack(&ui_tile->slots[0]);
		close_inventory();
	} else close_inventory();
}

/* Another tab: the cursor stays where it is on the screen, or goes to the nearest place the new tab has. */
static void open_tab(int tab)
{
	const int x = ui_slots[ui_cursor].x, y = ui_slots[ui_cursor].y;
	int i, best = 1 << 30;
	creative_select(tab);
	build_layout();
	for (i = 0; i < ui_slot_count; ++i) {
		const int dx = ui_slots[i].x - x, dy = ui_slots[i].y - y, away = dx * dx + dy * dy;
		if (away < best) { best = away; ui_cursor = i; }
	}
}

static void hold_full(const ItemStack *st)
{
	held_stack = *st;
	held_stack.count = (u8)item_stack_max(st->item);
}

/* GuiContainerCreative.handleMouseClick on a cell of the list: a click takes one, the same again adds one or takes one off, and anything else held is put away.
 * X takes nothing with an empty hand: in play it steps to the next item, and the full stack it used to give here came unasked. Z is the one button for a stack. */
static void list_click(const ItemStack *st, int button)
{
	if (held_stack.count) {
		const int same = st->count && held_stack.item == st->item && held_stack.wear == st->wear && held_stack.tag == st->tag && !memcmp(held_stack.ench, st->ench, sizeof st->ench);
		if (!same || (button && held_stack.count == 1)) clear_stack(&held_stack);
		else if (button) --held_stack.count;
		else if (held_stack.count < item_stack_max(held_stack.item)) ++held_stack.count;
	} else if (!button) held_stack = *st;
	selected_block = hand_block();
}

static void start_search(void)
{
	keyboard_open(creative_search, 1, sizeof creative_search, CREATIVE_SEARCH_CHARS, 0);
	renaming = 1;
}

static void slot_click(int index, int button)
{
	UiSlot *s = &ui_slots[index];
	ItemStack *st = s->stack;
	switch (s->type) {
	case UT_LIST: list_click(st, button); return;
	case UT_DESTROY: clear_stack(&held_stack); return;
	case UT_SEARCH: start_search(); return;
	case UT_TAB:
		if (creative_tab == s->arg) return;
		open_tab(s->arg);
		if (creative_tab == CT_SEARCH) /* its text field is what comes next */
			for (ui_cursor = 0; ui_slots[ui_cursor].type != UT_SEARCH; ++ui_cursor) {}
		return;
	default: break;
	}
	if (s->type == UT_OUT_CRAFT) {
		take_craft();
		return;
	}
	if (s->type == UT_OPTION) {
		if (container_kind == UI_BEACON) {
			beacon_press(s->arg);
			return;
		}
		enchant_choose(s->arg);
		work_refresh();
		return;
	}
	if (s->type == UT_ARROW) {
		int next = offer_at + (s->arg ? 1 : -1);
		if (trader && next >= 0 && next < trader->count) offer_at = next;
		trade_refresh();
		return;
	}
	if (s->type == UT_OUT_TRADE) {
		ItemStack made;
		if (!work[2].count) return;
		if (held_stack.count && !(can_merge(&held_stack, &work[2]) && held_stack.count + work[2].count <= item_stack_max(held_stack.item))) return;
		trade_take(&made);
		if (!held_stack.count) held_stack = made;
		else held_stack.count = (u8)(held_stack.count + made.count);
		selected_block = hand_block();
		return;
	}
	if (s->type == UT_NAME) {
		if (!held_stack.count && work[0].count) {
			keyboard_open(anvil_name, 1, sizeof anvil_name, ITEM_NAME_CHARS, 0);
			renaming = 1;
		}
		return;
	}
	if (s->type == UT_OUT_ANVIL) {
		if (!held_stack.count && anvil_can_take()) anvil_take(&held_stack);
		selected_block = hand_block();
		return;
	}
	if (!held_stack.count) {
		int n;
		if (!st->count) return;
		n = (button == 1 && st->count > 1) ? (st->count + 1) / 2 : st->count;
		held_stack = *st;
		held_stack.count = (u8)n;
		if (s->type == UT_OUT_FURNACE) {
			achievement_smelted(st->item);
			furnace_xp(n, st->count);
		}
		/* a brewed bottle out of the stand; a plain water bottle does not count */
		if (container_kind == UI_BREWING && s->area == A_STORE && st->item == ITEM_POTION && st->wear) achievement_unlock(ACH_POTION);
		st->count = (u8)(st->count - n);
		if (!st->count) clear_stack(st);
	} else if (accepts(s, held_stack.item)) {
		int max = slot_max(s, held_stack.item);
		if (!st->count) {
			int n = button == 1 ? 1 : held_stack.count;
			if (n > max) n = max;
			*st = held_stack;
			st->count = (u8)n;
			held_stack.count = (u8)(held_stack.count - n);
		} else if (can_merge(st, &held_stack)) {
			int n = button == 1 ? 1 : held_stack.count;
			if (st->count + n > max) n = max - st->count;
			if (n > 0) {
				st->count = (u8)(st->count + n);
				held_stack.count = (u8)(held_stack.count - n);
			}
		} else if (button == 0 && held_stack.count <= max) {
			ItemStack swap = *st;
			*st = held_stack;
			held_stack = swap;
		}
	}
	if (!held_stack.count) clear_stack(&held_stack);
	if (s->type == UT_GRID) craft_refresh();
	if (container_kind == UI_TRADE) trade_refresh();
	work_refresh();
	selected_block = hand_block();
}

/* Moves as much of src as fits into the slots of the given areas: onto matching stacks first, then into empty slots that take it. */
static void move_stack(ItemStack *src, unsigned areas)
{
	int pass, i;
	for (pass = 0; pass < 2 && src->count; ++pass) {
		for (i = 0; i < ui_slot_count && src->count; ++i) {
			UiSlot *d = &ui_slots[i];
			int max = slot_max(d, src->item);
			if (!((areas >> d->area) & 1u) || d->stack == src || !accepts(d, src->item)) continue;
			if (pass == 0 && d->stack->count && can_merge(d->stack, src) && d->stack->count < max) {
				int n = max - d->stack->count;
				if (n > src->count) n = src->count;
				d->stack->count = (u8)(d->stack->count + n);
				src->count = (u8)(src->count - n);
			} else if (pass == 1 && !d->stack->count) {
				int n = src->count > max ? max : src->count;
				*d->stack = *src;
				d->stack->count = (u8)n;
				src->count = (u8)(src->count - n);
			}
		}
	}
	if (!src->count) clear_stack(src);
}

/* Whether count of an item fit in the player's grid and hotbar. */
static int room_for(int item, int count)
{
	int i, room = 0, max = item_stack_max(item);
	for (i = 0; i < ui_slot_count; ++i) {
		const UiSlot *d = &ui_slots[i];
		if (d->area != A_MAIN && d->area != A_HOTBAR) continue;
		if (!d->stack->count) room += max;
		else if (d->stack->item == item && d->stack->wear == 0 && !d->stack->name && !d->stack->tag && max > 1) room += max - d->stack->count;
	}
	return room >= count;
}

static void quick_move(int index)
{
	UiSlot *s = &ui_slots[index];
	ItemStack *st = s->stack;
	unsigned inv = (1u << A_MAIN) | (1u << A_HOTBAR);
	if (s->type == UT_DESTROY) {
		/* a shift-click on the destroying place empties everything */
		int i;
		for (i = 0; i < ui_slot_count; ++i)
			if (ui_slots[i].type == UT_NORMAL || ui_slots[i].type == UT_ARMOR) clear_stack(ui_slots[i].stack);
		selected_block = hand_block();
		return;
	}
	if (!st->count) return;
	if (s->type == UT_LIST) {
		hold_full(st);
		return;
	}
	if (container_kind == UI_CREATIVE && creative_tab != CT_INVENTORY) {
		/* under a list a shift-click takes the stack off the hotbar */
		clear_stack(st);
		selected_block = hand_block();
		return;
	}
	if (s->type == UT_OUT_TRADE) {
		int guard = 64;
		while (work[2].count && guard-- && room_for(work[2].item, work[2].count)) {
			ItemStack made;
			trade_take(&made);
			move_stack(&made, inv);
		}
		selected_block = hand_block();
		return;
	}
	if (s->type == UT_OUT_ANVIL) {
		if (anvil_can_take() && room_for(st->item, 1)) {
			ItemStack made;
			anvil_take(&made);
			move_stack(&made, inv);
			if (made.count) drop_stack(&made);
			selected_block = hand_block();
		}
		return;
	}
	if (s->type == UT_OUT_CRAFT) {
		/* shift on a result crafts until the grid or the inventory is out */
		int guard = 64;
		while (craft_out.count && guard-- && room_for(craft_out.item, craft_out.count)) {
			ItemStack made = craft_out;
			achievement_crafted(craft_out.item);
			stat_item(made.item, BY_CRAFTED, made.count);
			move_stack(&made, inv);
			recipe_take(craft_grid, craft_w * craft_w);
			craft_refresh();
		}
		return;
	}
	if (s->area == A_MAIN || s->area == A_HOTBAR) {
		if (!is_block_item(st->item) && item_def(st->item)->armor_slot) move_stack(st, 1u << A_ARMOR);
		if (st->count && (container_kind == UI_FURNACE || container_kind == UI_CHEST || container_kind == UI_ANVIL || container_kind == UI_BREWING || container_kind == UI_HORSE || container_kind == UI_TRADE || container_kind == UI_DISPENSER || container_kind == UI_HOPPER ||
			(container_kind == UI_BEACON && beacon_payment(st->item)) ||
			(container_kind == UI_ENCHANT && ench_table_level(st->item, 2, 0)))) move_stack(st, 1u << A_STORE);
		if (st->count) move_stack(st, s->area == A_MAIN ? 1u << A_HOTBAR : 1u << A_MAIN);
	} else {
		int before = st->count, taken = st->item, brewed = st->wear;
		move_stack(st, inv);
		if (s->type == UT_OUT_FURNACE && st->count != before) achievement_smelted(taken);
		if (container_kind == UI_BREWING && s->area == A_STORE && taken == ITEM_POTION && brewed) achievement_unlock(ACH_POTION);
		if (s->type == UT_OUT_FURNACE) furnace_xp(before - st->count, before);
		if (s->type == UT_GRID) craft_refresh();
	}
	if (container_kind == UI_TRADE) trade_refresh();
	work_refresh();
	selected_block = hand_block();
}

static void move_cursor(int dx, int dy)
{
	const UiSlot *cur = &ui_slots[ui_cursor];
	const int row_only = container_kind == UI_CREATIVE && dx; /* its rows wrap by themselves, clear of the tabs */
	int i, best = -1, best_score = 1 << 30;
	/* with an empty hand the list scrolls before the cursor leaves it; a held stack is on its way out */
	if (cur->type == UT_LIST && dy && !held_stack.count && cur->arg == (dy < 0 ? 0 : CREATIVE_ROWS - 1)) {
		const int was = creative_scroll;
		creative_scroll_to(was + dy);
		if (creative_scroll != was) return;
	}
	for (i = 0; i < ui_slot_count; ++i) {
		int ax = ui_slots[i].x - cur->x, ay = ui_slots[i].y - cur->y, along = ax * dx + ay * dy, across = dx ? ay : ax, score;
		if (along <= 0 || (row_only && across)) continue;
		if (across < 0) across = -across;
		score = along + across * 3;
		if (score < best_score) { best_score = score; best = i; }
	}
	/* past the edge the cursor comes back from the far side, as on consoles */
	for (i = 0; best < 0 && i < ui_slot_count; ++i) {
		int ax = ui_slots[i].x - cur->x, ay = ui_slots[i].y - cur->y, along = ax * dx + ay * dy, across = dx ? ay : ax, score;
		int j;
		if (along >= 0 || (row_only && across)) continue;
		if (across < 0) across = -across;
		score = along + across * 1000;
		for (j = 0; j < ui_slot_count; ++j) {
			int bx = ui_slots[j].x - cur->x, by = ui_slots[j].y - cur->y, other = bx * dx + by * dy, side = dx ? by : bx;
			if (other >= 0) continue;
			if (side < 0) side = -side;
			if (other + side * 1000 < score) break;
		}
		if (j == ui_slot_count) best = i;
	}
	if (best >= 0) ui_cursor = best;
}

/* Throws the held stack, or else the one under the cursor, out of the screen. */
static void drop_from_screen(void)
{
	UiSlot *s = &ui_slots[ui_cursor];
	if (held_stack.count) {
		drop_stack(&held_stack);
		clear_stack(&held_stack);
		return;
	}
	if (s->type == UT_LIST) {
		if (s->stack->count) drop_stack(s->stack); /* one, and the list keeps its own */
		return;
	}
	if (s->type == UT_OUT_CRAFT || s->type == UT_OUT_ANVIL || s->type == UT_OUT_TRADE || !s->stack->count) return;
	if (s->type == UT_OUT_FURNACE) furnace_xp(s->stack->count, s->stack->count);
	drop_stack(s->stack);
	clear_stack(s->stack);
	if (s->type == UT_GRID) craft_refresh();
	if (container_kind == UI_TRADE) trade_refresh();
	work_refresh();
	selected_block = hand_block();
}

/* A keyboard is up in the open screen. */
int container_typing(void)
{
	return container_kind == UI_SIGN || (container_kind && renaming) || (container_kind == UI_BOOK && book_typing());
}

void container_input(const InputState *in)
{
	if (container_kind == UI_SIGN) {
		sign_editor_input(in);
		return;
	}
	if (container_kind == UI_BOOK) {
		book_input(in);
		return;
	}
	if (renaming) {
		if (keyboard_input(in)) {
			renaming = 0;
			if (container_kind == UI_CREATIVE) creative_filter();
			work_refresh();
		}
		return;
	}
	/* a horse that died or wandered off takes its screen with it */
	if (container_kind == UI_HORSE && !horse_gear_load()) {
		close_inventory();
		return;
	}
	if (container_kind == UI_CREATIVE) {
		/* L and R, or C on the Wii Remote: the tab before or after */
		const int by = in->pressed & IN_TAB_PREV ? -1 : (in->pressed & IN_TAB_NEXT) || (!input_gamecube && (in->pressed & IN_JUMP)) ? 1 : 0;
		if (by) open_tab((creative_tab + by + CREATIVE_TAB_COUNT) % CREATIVE_TAB_COUNT);
	}
	if (in->pressed & IN_UP) move_cursor(0, -1);
	if (in->pressed & IN_DOWN) move_cursor(0, 1);
	if (in->pressed & IN_LEFT) move_cursor(-1, 0);
	if (in->pressed & IN_RIGHT) move_cursor(1, 0);
	if (in->pressed & IN_SELECT) slot_click(ui_cursor, 0);
	if (in->pressed & IN_CYCLE) slot_click(ui_cursor, 1);
	if (in->pressed & (IN_QUICK | IN_CLIMB_DOWN)) quick_move(ui_cursor);
	if (in->pressed & IN_DROP) drop_from_screen();
	if (container_kind == UI_HORSE) mobs_horse_set_gear(horse_index, work[0].count ? work[0].item : 0, work[1].count ? work[1].item : 0);
	if ((in->pressed & IN_BACK) || anvil_broke) {
		anvil_broke = 0;
		close_inventory();
	}
}

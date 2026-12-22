#include "container.h"
#include "chest.h"
#include "blocks.h"
#include "survival.h"
#include "gameplay.h"
#include "items.h"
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
	s->item = BLOCK_AIR; s->count = 0; s->wear = 0;
}

static void craft_refresh(void)
{
	if (!craft_w || !recipe_find(craft_grid, craft_w, craft_w, &craft_out)) clear_stack(&craft_out);
}

/* The player's 27 grid slots and the hotbar, at the vanilla rows for a panel whose grid starts at grid_y. */
static void add_inventory(int grid_y)
{
	int r, c;
	for (r = 0; r < 3; ++r)
		for (c = 0; c < 9; ++c) add_slot(&inventory[HOTBAR_SLOTS + r * 9 + c], 8 + c * 18, grid_y + r * 18, UT_NORMAL, 0, A_MAIN);
	for (c = 0; c < 9; ++c) add_slot(&inventory[c], 8 + c * 18, grid_y + 58, UT_NORMAL, 0, A_HOTBAR);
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
	}
	craft_refresh();
}

void container_open(int kind, TileEntity *tile)
{
	container_kind = kind;
	ui_tile = tile;
	inventory_open = 1;
	build_layout();
	/* the cursor starts on the selected hotbar slot */
	for (ui_cursor = 0; ui_cursor < ui_slot_count; ++ui_cursor)
		if (ui_slots[ui_cursor].stack == &inventory[hotbar_selection]) break;
	if (ui_cursor >= ui_slot_count) ui_cursor = 0;
	if (kind == UI_CHEST) {
		sound_play_chest(1);
		if (tile) chest_lid_set(tile->x, tile->y, tile->z, 1);
	}
}

/* Puts the grid and the held stack back in the inventory, or on the ground. */
void container_close(void)
{
	int i;
	for (i = 0; i < 9; ++i) {
		int left;
		if (!craft_grid[i].count) continue;
		left = inventory_give(craft_grid[i].item, craft_grid[i].count);
		if (left > 0) spawn_entity_item(player_x, player_y - PLAYER_EYE_HEIGHT, player_z, craft_grid[i].item, left);
		clear_stack(&craft_grid[i]);
	}
	clear_stack(&craft_out);
	if (container_kind == UI_CHEST) {
		sound_play_chest(0);
		if (ui_tile) chest_lid_set(ui_tile->x, ui_tile->y, ui_tile->z, 0);
	}
	container_kind = UI_NONE;
	ui_tile = NULL;
}

static int accepts(const UiSlot *s, int item)
{
	switch (s->type) {
	case UT_OUT_CRAFT: case UT_OUT_FURNACE: return 0;
	case UT_ARMOR: return !is_block_item(item) && item_def(item)->armor_slot == s->arg;
	case UT_FUEL: return item_fuel_time(item) > 0;
	case UT_INPUT: { int a, b, c; return smelt_lookup(item, &a, &b, &c); }
	default: return 1;
	}
}

static int can_merge(const ItemStack *a, const ItemStack *b)
{
	return a->item == b->item && a->wear == b->wear && item_stack_max(a->item) > 1;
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
	recipe_take(craft_grid, craft_w * craft_w);
	craft_refresh();
}

static void slot_click(int index, int button)
{
	UiSlot *s = &ui_slots[index];
	ItemStack *st = s->stack;
	if (s->type == UT_OUT_CRAFT) {
		take_craft();
		return;
	}
	if (!held_stack.count) {
		int n;
		if (!st->count) return;
		n = (button == 1 && st->count > 1) ? (st->count + 1) / 2 : st->count;
		held_stack = *st;
		held_stack.count = (u8)n;
		if (s->type == UT_OUT_FURNACE) furnace_xp(n, st->count);
		st->count = (u8)(st->count - n);
		if (!st->count) clear_stack(st);
	} else if (accepts(s, held_stack.item)) {
		int max = item_stack_max(held_stack.item);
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
		} else if (button == 0) {
			ItemStack swap = *st;
			*st = held_stack;
			held_stack = swap;
		}
	}
	if (!held_stack.count) clear_stack(&held_stack);
	if (s->type == UT_GRID) craft_refresh();
	selected_block = hand_block();
}

/* Moves as much of src as fits into the slots of the given areas: onto matching stacks first, then into empty slots that take it. */
static void move_stack(ItemStack *src, unsigned areas)
{
	int pass, i;
	for (pass = 0; pass < 2 && src->count; ++pass) {
		for (i = 0; i < ui_slot_count && src->count; ++i) {
			UiSlot *d = &ui_slots[i];
			int max = item_stack_max(src->item);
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
		else if (d->stack->item == item && d->stack->wear == 0 && max > 1) room += max - d->stack->count;
	}
	return room >= count;
}

static void quick_move(int index)
{
	UiSlot *s = &ui_slots[index];
	ItemStack *st = s->stack;
	unsigned inv = (1u << A_MAIN) | (1u << A_HOTBAR);
	if (!st->count) return;
	if (s->type == UT_OUT_CRAFT) {
		/* shift on a result crafts until the grid or the inventory is out */
		int guard = 64;
		while (craft_out.count && guard-- && room_for(craft_out.item, craft_out.count)) {
			ItemStack made = craft_out;
			move_stack(&made, inv);
			recipe_take(craft_grid, craft_w * craft_w);
			craft_refresh();
		}
		return;
	}
	if (s->area == A_MAIN || s->area == A_HOTBAR) {
		if (!is_block_item(st->item) && item_def(st->item)->armor_slot) move_stack(st, 1u << A_ARMOR);
		if (st->count && (container_kind == UI_FURNACE || container_kind == UI_CHEST)) move_stack(st, 1u << A_STORE);
		if (st->count) move_stack(st, s->area == A_MAIN ? 1u << A_HOTBAR : 1u << A_MAIN);
	} else {
		int before = st->count;
		move_stack(st, inv);
		if (s->type == UT_OUT_FURNACE) furnace_xp(before - st->count, before);
		if (s->type == UT_GRID) craft_refresh();
	}
	selected_block = hand_block();
}

static void move_cursor(int dx, int dy)
{
	const UiSlot *cur = &ui_slots[ui_cursor];
	int i, best = -1, best_score = 1 << 30;
	for (i = 0; i < ui_slot_count; ++i) {
		int ax = ui_slots[i].x - cur->x, ay = ui_slots[i].y - cur->y, along = ax * dx + ay * dy, across = dx ? ay : ax, score;
		if (along <= 0) continue;
		if (across < 0) across = -across;
		score = along + across * 3;
		if (score < best_score) { best_score = score; best = i; }
	}
	/* past the edge the cursor comes back from the far side, as on consoles */
	for (i = 0; best < 0 && i < ui_slot_count; ++i) {
		int ax = ui_slots[i].x - cur->x, ay = ui_slots[i].y - cur->y, along = ax * dx + ay * dy, across = dx ? ay : ax, score;
		int j;
		if (along >= 0) continue;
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
	if (s->type == UT_OUT_CRAFT || !s->stack->count) return;
	if (s->type == UT_OUT_FURNACE) furnace_xp(s->stack->count, s->stack->count);
	drop_stack(s->stack);
	clear_stack(s->stack);
	if (s->type == UT_GRID) craft_refresh();
	selected_block = hand_block();
}

void container_input(const InputState *in)
{
	if (in->pressed & IN_UP) move_cursor(0, -1);
	if (in->pressed & IN_DOWN) move_cursor(0, 1);
	if (in->pressed & IN_LEFT) move_cursor(-1, 0);
	if (in->pressed & IN_RIGHT) move_cursor(1, 0);
	if (in->pressed & IN_SELECT) slot_click(ui_cursor, 0);
	if (in->pressed & IN_CYCLE) slot_click(ui_cursor, 1);
	if (in->pressed & (IN_QUICK | IN_CLIMB_DOWN)) quick_move(ui_cursor);
	if (in->pressed & IN_DROP) drop_from_screen();
	if (in->pressed & IN_BACK) close_inventory();
}

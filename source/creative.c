#include "creative.h"
#include "blocks.h"
#include "items.h"
#include "state.h"

CreativeMenu creative_menu;

static u16 block_listing[BLOCK_COUNT + BLOCK2_COUNT];
static u16 item_listing[ITEM_COUNT - ITEM_FIRST];
static int listing_count[CREATIVE_TAB_COUNT];
static int listings_ready;

/* Placeable blocks in id order, then every non-block item in id order. */
static void build_listings(void)
{
	int id;

	if (listings_ready) return;
	for (id = 1; id < BLOCK_COUNT; ++id) {
		if (block_def(id)->flags & BF_PLACEABLE) {
			block_listing[listing_count[0]] = (u16)id;
			++listing_count[0];
		}
	}
	for (id = BLOCK2_FIRST; id < BLOCK2_END; ++id) {
		if (block_def(id)->flags & BF_PLACEABLE) {
			block_listing[listing_count[0]] = (u16)id;
			++listing_count[0];
		}
	}
	for (id = ITEM_FIRST; id < ITEM_COUNT; ++id) {
		if ((id >= ITEM_BOW_PULLING_0 && id <= ITEM_BOW_PULLING_2) || (id >= ITEM_FISHING_ROD_CAST && id <= ITEM_CLOCK_15)) continue;
		item_listing[listing_count[1]] = (u16)id;
		++listing_count[1];
	}
	listings_ready = 1;
}

int creative_count(int tab)
{
	build_listings();
	return listing_count[tab];
}

int creative_entry(int tab, int index)
{
	build_listings();
	return tab == 0 ? block_listing[index] : item_listing[index];
}

int creative_tab_icon(int tab)
{
	return tab == 0 ? BLOCK_GRASS : ITEM_FIRST;
}

void creative_open_menu(void)
{
	creative_menu.cursor = 0;
	creative_menu.scroll = 0;
	creative_menu.on_hotbar = 0;
}

static void follow_cursor(void)
{
	int row = creative_menu.cursor / CREATIVE_COLUMNS;

	if (row < creative_menu.scroll) creative_menu.scroll = row;
	if (row >= creative_menu.scroll + CREATIVE_ROWS) creative_menu.scroll = row - CREATIVE_ROWS + 1;
}

void creative_handle_input(const InputState *in)
{
	int count;

	if (in->pressed & IN_BACK) {
		close_inventory();
		return;
	}
	/* the shoulder buttons step through the tabs; the next button does too, for the Wii Remote */
	if (in->pressed & (IN_CYCLE | IN_TAB_NEXT | IN_TAB_PREV)) {
		creative_menu.tab = (creative_menu.tab + ((in->pressed & IN_TAB_PREV) ? CREATIVE_TAB_COUNT - 1 : 1)) % CREATIVE_TAB_COUNT;
		creative_open_menu();
		return;
	}
	if (creative_menu.on_hotbar) {
		if (in->pressed & IN_LEFT) hotbar_selection = (hotbar_selection + HOTBAR_SLOTS - 1) % HOTBAR_SLOTS;
		if (in->pressed & IN_RIGHT) hotbar_selection = (hotbar_selection + 1) % HOTBAR_SLOTS;
		if (in->pressed & IN_UP) creative_menu.on_hotbar = 0;
		return;
	}

	count = creative_count(creative_menu.tab);
	if ((in->pressed & IN_LEFT) && creative_menu.cursor > 0) --creative_menu.cursor;
	if ((in->pressed & IN_RIGHT) && creative_menu.cursor + 1 < count) ++creative_menu.cursor;
	if ((in->pressed & IN_UP) && creative_menu.cursor >= CREATIVE_COLUMNS) creative_menu.cursor -= CREATIVE_COLUMNS;
	if (in->pressed & IN_DOWN) {
		if (creative_menu.cursor + CREATIVE_COLUMNS < count) creative_menu.cursor += CREATIVE_COLUMNS;
		else creative_menu.on_hotbar = 1;
	}
	follow_cursor();

	if (in->pressed & IN_SELECT) {
		int item = creative_entry(creative_menu.tab, creative_menu.cursor);

		inventory[hotbar_selection].item = (u16)item;
		memset(&inventory[hotbar_selection].wear, 0, sizeof inventory[hotbar_selection] - offsetof(ItemStack, wear));
		inventory[hotbar_selection].count = (u8)item_stack_max(item);
		selected_block = hand_block();
	}
}

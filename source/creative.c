#include "creative.h"
#include "blocks.h"
#include "brewing.h"
#include "enchant.h"
#include "items.h"
#include "names.h"
#include "state.h"
#include <ctype.h>

typedef struct { u16 item; u8 what; } CreativeEntry;
#include "creative_list.h"

#define TAB(n) { creative_tab_##n, sizeof creative_tab_##n / sizeof creative_tab_##n[0] }
static const struct { const CreativeEntry *list; int count; } tabs[CREATIVE_TAB_COUNT] = {
	TAB(0), TAB(1), TAB(2), TAB(3), TAB(4), TAB(5), TAB(6), TAB(7), TAB(8), TAB(9), TAB(10), { NULL, 0 }
};

int creative_tab, creative_scroll;
ItemStack creative_page[CREATIVE_PAGE];
char creative_search[CREATIVE_SEARCH_CHARS + 1];
static u16 found[CREATIVE_LONGEST]; /* places in the search tab's list */
static int found_count;

static void entry_stack(const CreativeEntry *e, ItemStack *out)
{
	memset(out, 0, sizeof *out);
	out->item = e->item;
	out->count = 1;
	if (e->item == ITEM_ENCHANTED_BOOK) ench_add(out, e->what & 31, e->what >> 5);
	else out->wear = e->what;
}

static int shown_count(void)
{
	return creative_tab == CT_SEARCH ? found_count : tabs[creative_tab].count;
}

static void fill_page(void)
{
	int i;
	for (i = 0; i < CREATIVE_PAGE; ++i) {
		const int at = creative_scroll * CREATIVE_COLUMNS + i;
		if (at >= shown_count()) memset(&creative_page[i], 0, sizeof creative_page[i]);
		else entry_stack(&tabs[creative_tab].list[creative_tab == CT_SEARCH ? found[at] : at], &creative_page[i]);
	}
}

int creative_scroll_max(void)
{
	const int rows = (shown_count() + CREATIVE_COLUMNS - 1) / CREATIVE_COLUMNS - CREATIVE_ROWS;
	return rows > 0 ? rows : 0;
}

void creative_scroll_to(int row)
{
	const int last = creative_scroll_max();
	creative_scroll = row < 0 ? 0 : row > last ? last : row;
	fill_page();
}

static int contains(const char *text, const char *wanted)
{
	const size_t n = strlen(wanted);
	for (; ; ++text) {
		size_t i;
		for (i = 0; i < n && text[i] && tolower((u8)text[i]) == tolower((u8)wanted[i]); ++i) {}
		if (i == n) return 1;
		if (!*text) return 0;
	}
}

/* GuiContainerCreative.updateCreativeSearch: the name and the enchantments are looked through, letters of either size alike. */
void creative_filter(void)
{
	int i;
	found_count = 0;
	for (i = 0; i < tabs[CT_SEARCH].count; ++i) {
		int fits = !creative_search[0];
		if (!fits) {
			char text[64];
			ItemStack stack;
			entry_stack(&tabs[CT_SEARCH].list[i], &stack);
			stack_display_name(&stack, text, sizeof text);
			fits = contains(text, creative_search);
			if (!fits && stack.ench[0]) {
				ench_name(&stack, 0, text, sizeof text);
				fits = contains(text, creative_search);
			}
		}
		if (fits) found[found_count++] = (u16)i;
	}
	creative_scroll_to(0);
}

void creative_select(int tab)
{
	creative_tab = tab;
	creative_search[0] = 0;
	if (tab == CT_SEARCH) creative_filter();
	else creative_scroll_to(0);
}

const char *creative_tab_name(int tab)
{
	static const char *const names[CREATIVE_TAB_COUNT] = {
		"Building Blocks", "Decoration Blocks", "Redstone", "Transportation", "Miscellaneous", "Search Items", "Foodstuffs", "Tools", "Combat", "Brewing", "Materials", "Survival Inventory"
	};
	return names[tab];
}

/* CreativeTabs.getTabIconItem */
int creative_tab_icon(int tab)
{
	static const u16 icons[CREATIVE_TAB_COUNT] = {
		BLOCK_BRICKS, BLOCK_PEONY, ITEM_REDSTONE, BLOCK_POWERED_RAIL, ITEM_LAVA_BUCKET, ITEM_COMPASS, ITEM_APPLE, ITEM_IRON_AXE, ITEM_GOLD_SWORD, ITEM_POTION, ITEM_STICK, BLOCK_CHEST
	};
	return icons[tab];
}

int creative_tab_of(const ItemStack *stack)
{
	int tab, i;
	for (tab = 0; tab < CREATIVE_TAB_COUNT; ++tab)
		if (tab != CT_SEARCH)
			for (i = 0; i < tabs[tab].count; ++i) {
				ItemStack listed;
				if (tabs[tab].list[i].item != stack->item) continue;
				if (stack->item != ITEM_ENCHANTED_BOOK) return tab;
				entry_stack(&tabs[tab].list[i], &listed);
				if (listed.ench[0] == stack->ench[0]) return tab;
			}
	return -1;
}

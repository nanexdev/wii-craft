#pragma once
#include "common.h"

/* GuiContainerCreative: what its twelve tabs hold. The screen itself is one of the container screens, UI_CREATIVE in container.c. */
enum { CT_BLOCKS, CT_DECORATIONS, CT_REDSTONE, CT_TRANSPORT, CT_MISC, CT_SEARCH, CT_FOOD, CT_TOOLS, CT_COMBAT, CT_BREWING, CT_MATERIALS, CT_INVENTORY, CREATIVE_TAB_COUNT };
#define CREATIVE_COLUMNS 9
#define CREATIVE_ROWS 5
#define CREATIVE_PAGE (CREATIVE_COLUMNS * CREATIVE_ROWS)
#define CREATIVE_SEARCH_CHARS 15

extern int creative_tab, creative_scroll; /* the open tab, and the first row of its list that is shown */
extern ItemStack creative_page[CREATIVE_PAGE]; /* what is shown, one of each */
extern char creative_search[CREATIVE_SEARCH_CHARS + 1];

void creative_select(int tab);
void creative_scroll_to(int row); /* held to what there is */
int creative_scroll_max(void);
void creative_filter(void); /* after the search text changed */
const char *creative_tab_name(int tab);
int creative_tab_icon(int tab);
int creative_tab_of(const ItemStack *stack); /* the tab it is listed in, for the search's tooltips */

#pragma once
#include "common.h"

/* Creative menu: a block tab and an item tab, each listed in id order. The listing is CREATIVE_COLUMNS wide. */
#define CREATIVE_TAB_COUNT 2
#define CREATIVE_COLUMNS 10
#define CREATIVE_ROWS 5

typedef struct {
	int tab;       /* 0 blocks, 1 items */
	int cursor;    /* index into the current tab's listing */
	int scroll;    /* first listing row shown */
	int on_hotbar; /* cursor is on the hotbar row instead of the listing */
} CreativeMenu;

extern CreativeMenu creative_menu;

void creative_open_menu(void);
void creative_handle_input(const InputState *in);
int creative_count(int tab);
int creative_entry(int tab, int index);
int creative_tab_icon(int tab);

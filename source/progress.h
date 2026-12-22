#pragma once
#include "common.h"

/* The statistics of 1.7.10 (StatList) kept per world, and where the two progress screens are scrolled to. */
enum {
	STAT_QUIT, STAT_PLAYED, STAT_WALK, STAT_FALL, STAT_SWIM, STAT_FLY, STAT_CLIMB, STAT_DIVE, STAT_MINECART, STAT_BOAT, STAT_PIG, STAT_HORSE, /* distances in centimetres */
	STAT_JUMP, STAT_DROP, STAT_DEALT, STAT_TAKEN, /* damage in tenths of a half heart */
	STAT_DEATHS, STAT_KILLS, STAT_BRED, STAT_FISH, STAT_TREASURE, STAT_JUNK, STAT_COUNT
};
enum { BY_MINED, BY_CRAFTED, BY_USED, BY_BROKEN, BY_COUNT };
#define STAT_ITEMS 320
#define STAT_MOBS 40

typedef struct {
	u16 item, spare;
	u32 count[BY_COUNT];
} ItemStat;

/* As saved. */
typedef struct {
	u32 stats[STAT_COUNT];
	u16 killed[STAT_MOBS], killed_by[STAT_MOBS];
	ItemStat items[STAT_ITEMS];
} Progress;

extern Progress progress;

void progress_reset(void);
void stat_add(int stat, u32 amount);
void stat_item(int item, int by, int count);
void stat_killed(int kind);
void stat_attacked_by(int kind); /* remembered for the death that may follow */
void stat_died(void);
void progress_update(f32 ticks);

/* The screens. */
enum { STATS_GENERAL, STATS_BLOCKS, STATS_ITEMS, STATS_MOBS, STATS_TABS };
extern int stats_tab, stats_scroll, achievement_cursor;
void progress_screen_input(u32 pressed, int achievements);
int stats_rows(int tab);
/* The n-th entry of the tab's list, in the order first counted; NULL or -1 past the end. */
const ItemStat *stats_item_row(int tab, int n);
int stats_mob_row(int n);
const char *stats_general_row(int n, char *value, int size);
const char *stats_mob_name(int kind);

#include "progress.h"
#include "achievements.h"
#include "blocks.h"
#include "boats.h"
#include "carts.h"
#include "items.h"
#include "mobs.h"
#include "state.h"
#include "world.h"
#include <math.h>
#include <string.h>

#define STATS_VISIBLE 16

Progress progress;
int stats_tab, stats_scroll, achievement_cursor;

static f32 last_x, last_y, last_z, tick_part, cart_x, cart_z;
static int last_known, in_cart, attacker = -1;
static u32 attacked_at;

void progress_reset(void)
{
	memset(&progress, 0, sizeof progress);
	last_known = in_cart = 0;
	attacker = -1;
	tick_part = 0.0f;
}

void stat_add(int stat, u32 amount)
{
	progress.stats[stat] += amount;
}

void stat_item(int item, int by, int count)
{
	int i;
	if (!item || count <= 0) return;
	for (i = 0; i < STAT_ITEMS; ++i) {
		ItemStat *s = &progress.items[i];
		if (s->item && s->item != item) continue;
		s->item = (u16)item;
		s->count[by] += (u32)count;
		return;
	}
}

void stat_killed(int kind)
{
	if (kind >= 0 && kind < STAT_MOBS && progress.killed[kind] < 0xFFFF) ++progress.killed[kind];
	stat_add(STAT_KILLS, 1);
}

void stat_attacked_by(int kind)
{
	attacker = kind;
	attacked_at = progress.stats[STAT_PLAYED];
}

void stat_died(void)
{
	stat_add(STAT_DEATHS, 1);
	/* the blow that was landed in the last half second */
	if (attacker >= 0 && attacker < STAT_MOBS && progress.stats[STAT_PLAYED] - attacked_at <= 10 && progress.killed_by[attacker] < 0xFFFF) ++progress.killed_by[attacker];
	attacker = -1;
	last_known = 0;
}

/* EntityPlayer.addMovementStat, from how far the player came since the last frame and what carried them. */
void progress_update(f32 ticks)
{
	f32 dx = player_x - last_x, dy = player_y - last_y, dz = player_z - last_z, level = sqrtf(dx * dx + dz * dz), all;
	int bx = floor_to_int(player_x), bz = floor_to_int(player_z), head, feet;
	last_x = player_x;
	last_y = player_y;
	last_z = player_z;
	for (tick_part += ticks; tick_part >= 1.0f; tick_part -= 1.0f) stat_add(STAT_PLAYED, 1);
	all = sqrtf(dx * dx + dy * dy + dz * dz);
	if (!last_known || all > 8.0f || spectator_mode) { last_known = 1; return; }
	/* AchievementList.onARail: a kilometre from where the cart was boarded */
	if (carts_riding()) {
		if (!in_cart) { in_cart = 1; cart_x = player_x; cart_z = player_z; }
		if ((player_x - cart_x) * (player_x - cart_x) + (player_z - cart_z) * (player_z - cart_z) >= 1000.0f * 1000.0f) achievement_unlock(ACH_ON_A_RAIL);
	} else in_cart = 0;
	head = block_at(bx, floor_to_int(player_y), bz);
	feet = block_at(bx, floor_to_int(player_y - PLAYER_EYE_HEIGHT + 0.1f), bz);
	if (carts_riding()) stat_add(STAT_MINECART, (u32)(all * 100.0f + 0.5f));
	else if (boats_riding()) stat_add(STAT_BOAT, (u32)(all * 100.0f + 0.5f));
	else if (mobs_riding()) stat_add(mobs_ridden_horse() ? STAT_HORSE : STAT_PIG, (u32)(all * 100.0f + 0.5f));
	else if (is_fluid(head)) stat_add(STAT_DIVE, (u32)(all * 100.0f + 0.5f));
	else if (is_fluid(feet)) stat_add(STAT_SWIM, (u32)(level * 100.0f + 0.5f));
	else if (player_flying) stat_add(STAT_FLY, (u32)(level * 100.0f + 0.5f));
	else if (feet == BLOCK_LADDER || feet == BLOCK_VINE) { if (dy > 0.0f) stat_add(STAT_CLIMB, (u32)(dy * 100.0f + 0.5f)); }
	else {
		if (on_ground) stat_add(STAT_WALK, (u32)(level * 100.0f + 0.5f));
		else if (dy < 0.0f) stat_add(STAT_FALL, (u32)(-dy * 100.0f + 0.5f));
	}
}

/* ---- the screens ---- */

static const struct { u8 stat, unit; const char *name; } general[] = {
	{ STAT_QUIT, 0, "Games quit" }, { STAT_PLAYED, 1, "Minutes Played" }, { STAT_WALK, 2, "Distance Walked" }, { STAT_FALL, 2, "Distance Fallen" },
	{ STAT_SWIM, 2, "Distance Swum" }, { STAT_FLY, 2, "Distance Flown" }, { STAT_CLIMB, 2, "Distance Climbed" }, { STAT_DIVE, 2, "Distance Dove" },
	{ STAT_MINECART, 2, "Distance by Minecart" }, { STAT_BOAT, 2, "Distance by Boat" }, { STAT_PIG, 2, "Distance by Pig" }, { STAT_HORSE, 2, "Distance by Horse" },
	{ STAT_JUMP, 0, "Jumps" }, { STAT_DROP, 0, "Items Dropped" }, { STAT_DEALT, 3, "Damage Dealt" }, { STAT_TAKEN, 3, "Damage Taken" },
	{ STAT_DEATHS, 0, "Number of Deaths" }, { STAT_KILLS, 0, "Mob Kills" }, { STAT_BRED, 0, "Animals Bred" }, { STAT_FISH, 0, "Fish Caught" },
	{ STAT_TREASURE, 0, "Treasure Fished" }, { STAT_JUNK, 0, "Junk Fished" }
};

const char *stats_general_row(int n, char *value, int size)
{
	u32 v;
	if (n < 0 || n >= (int)(sizeof general / sizeof general[0])) return NULL;
	v = progress.stats[general[n].stat];
	/* StatBase's formatters: time, distance and damage */
	if (general[n].unit == 1) {
		f32 minutes = v / 1200.0f;
		if (minutes > 60.0f) snprintf(value, size, "%.2f h", minutes / 60.0f);
		else snprintf(value, size, "%.2f m", minutes);
	} else if (general[n].unit == 2) {
		if (v > 50000) snprintf(value, size, "%.2f km", v / 100000.0f);
		else if (v > 50) snprintf(value, size, "%.2f m", v / 100.0f);
		else snprintf(value, size, "%u cm", (unsigned)v);
	} else if (general[n].unit == 3) snprintf(value, size, "%.1f", v * 0.1f);
	else snprintf(value, size, "%u", (unsigned)v);
	return general[n].name;
}

/* A block has a block's counts; a tool or other item its own tab. */
static int on_tab(const ItemStat *s, int tab)
{
	return s->item && is_block_item(s->item) == (tab == STATS_BLOCKS);
}

const ItemStat *stats_item_row(int tab, int n)
{
	int i;
	for (i = 0; i < STAT_ITEMS; ++i)
		if (on_tab(&progress.items[i], tab) && !n--) return &progress.items[i];
	return NULL;
}

int stats_mob_row(int n)
{
	int i;
	for (i = 0; i < STAT_MOBS; ++i)
		if ((progress.killed[i] || progress.killed_by[i]) && !n--) return i;
	return -1;
}

const char *stats_mob_name(int kind)
{
	static const char *const names[MOB_COUNT] = {
		"Pig", "Cow", "Sheep", "Chicken", "Zombie", "Skeleton", "Creeper", "Spider", "Wolf", "Ocelot", "Enderman", "Cave Spider", "Silverfish", "Zombie Pigman", "Squid", "Mooshroom",
		"Bat", "Slime", "Magma Cube", "Ghast", "Blaze", "Snow Golem", "Villager", "Iron Golem", "Horse", "Witch", "Giant", "Wither", "Ender Dragon", "Ender Crystal"
	};
	return kind >= 0 && kind < MOB_COUNT ? names[kind] : "";
}

int stats_rows(int tab)
{
	int n = 0;
	char value[24];
	if (tab == STATS_GENERAL) while (stats_general_row(n, value, sizeof value)) ++n;
	else if (tab == STATS_MOBS) while (stats_mob_row(n) >= 0) ++n;
	else while (stats_item_row(tab, n)) ++n;
	return n;
}

/* The achievement nearest the chosen one in a direction. */
static void achievement_move(int dx, int dy)
{
	const char *name, *about;
	int icon, parent, col, row, at_col, at_row, i, best = -1, best_score = 1 << 30;
	achievement_info(achievement_cursor, &name, &about, &icon, &at_col, &at_row, &parent);
	for (i = 0; i < ACH_COUNT; ++i) {
		int ax, ay, along, across, score;
		achievement_info(i, &name, &about, &icon, &col, &row, &parent);
		ax = col - at_col;
		ay = row - at_row;
		along = ax * dx + ay * dy;
		across = dx ? ay : ax;
		if (along <= 0) continue;
		if (across < 0) across = -across;
		score = along + across * 2;
		if (score < best_score) { best_score = score; best = i; }
	}
	if (best >= 0) achievement_cursor = best;
}

void progress_screen_input(u32 pressed, int achievements)
{
	int rows;
	if (achievements) {
		if (pressed & IN_UP) achievement_move(0, -1);
		if (pressed & IN_DOWN) achievement_move(0, 1);
		if (pressed & IN_LEFT) achievement_move(-1, 0);
		if (pressed & IN_RIGHT) achievement_move(1, 0);
		return;
	}
	if (pressed & (IN_LEFT | IN_TAB_PREV)) { stats_tab = (stats_tab + STATS_TABS - 1) % STATS_TABS; stats_scroll = 0; }
	if (pressed & (IN_RIGHT | IN_TAB_NEXT)) { stats_tab = (stats_tab + 1) % STATS_TABS; stats_scroll = 0; }
	rows = stats_rows(stats_tab);
	if (pressed & IN_UP) --stats_scroll;
	if (pressed & IN_DOWN) ++stats_scroll;
	if (stats_scroll > rows - STATS_VISIBLE) stats_scroll = rows - STATS_VISIBLE;
	if (stats_scroll < 0) stats_scroll = 0;
}

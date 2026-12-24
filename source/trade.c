#include "trade.h"
#include "village.h"
#include "blockdata.h"
#include "blocks.h"
#include "enchant.h"
#include "gameplay.h"
#include "hand.h"
#include "items.h"
#include "lighting.h"
#include "mobs.h"
#include "particles.h"
#include "state.h"
#include "survival.h"
#include "world.h"
#include "world_edit.h"
#include <stdlib.h>
#include <string.h>

#define SPAWNER_MAX 64

static Trader traders[TRADER_MAX];
static struct { s32 x, z; u8 y, used; s16 delay; } spawners[SPAWNER_MAX];
static f32 tick_part;

static f32 unit(void) { return (f32)(rand() & 0x7FFF) / 32768.0f; }
static int range(int low, int high) { return low + rand() % (high - low + 1); }

/* ---- trading ---- */

/* The amounts of EntityVillager's two tables: what a villager asks for one emerald, and what it gives (a negative number: that many for one emerald) or asks. */
typedef struct { u16 item; s8 low, high; } Amount;
/* A line of a profession's list: the item, the chance in a hundred, and whether the villager buys it. */
typedef struct { u16 item; u8 chance, buys; } Line;

#define BUY(item, chance) { item, chance, 1 }
#define SELL(item, chance) { item, chance, 0 }

static const Line farmer[] = {
	BUY(ITEM_WHEAT, 90), BUY(BLOCK_WHITE_WOOL, 50), BUY(ITEM_RAW_CHICKEN, 50), BUY(ITEM_COOKED_COD, 40),
	SELL(ITEM_BREAD, 90), SELL(ITEM_MELON_SLICE, 30), SELL(ITEM_APPLE, 30), SELL(ITEM_COOKIE, 30), SELL(ITEM_SHEARS, 30), SELL(ITEM_FLINT_AND_STEEL, 30), SELL(ITEM_COOKED_CHICKEN, 30), SELL(ITEM_ARROW, 50), SELL(ITEM_FLINT, 50)
};
static const Line librarian[] = {
	BUY(ITEM_PAPER, 80), BUY(ITEM_BOOK, 80), BUY(ITEM_WRITTEN_BOOK, 30),
	SELL(BLOCK_BOOKSHELF, 80), SELL(BLOCK_GLASS, 20), SELL(ITEM_COMPASS, 20), SELL(ITEM_CLOCK, 20), SELL(ITEM_ENCHANTED_BOOK, 7)
};
static const Line priest[] = {
	SELL(ITEM_ENDER_EYE, 30), SELL(ITEM_EXPERIENCE_BOTTLE, 20), SELL(ITEM_REDSTONE, 40), SELL(BLOCK_GLOWSTONE, 30),
	SELL(ITEM_IRON_SWORD, 5), SELL(ITEM_DIAMOND_SWORD, 5), SELL(ITEM_IRON_CHESTPLATE, 5), SELL(ITEM_DIAMOND_CHESTPLATE, 5), SELL(ITEM_IRON_AXE, 5), SELL(ITEM_DIAMOND_AXE, 5), SELL(ITEM_IRON_PICKAXE, 5), SELL(ITEM_DIAMOND_PICKAXE, 5)
};
static const Line smith[] = {
	BUY(ITEM_COAL, 70), BUY(ITEM_IRON_INGOT, 50), BUY(ITEM_GOLD_INGOT, 50), BUY(ITEM_DIAMOND, 50),
	SELL(ITEM_IRON_SWORD, 50), SELL(ITEM_DIAMOND_SWORD, 50), SELL(ITEM_IRON_AXE, 30), SELL(ITEM_DIAMOND_AXE, 30), SELL(ITEM_IRON_PICKAXE, 50), SELL(ITEM_DIAMOND_PICKAXE, 50),
	SELL(ITEM_IRON_SHOVEL, 20), SELL(ITEM_DIAMOND_SHOVEL, 20), SELL(ITEM_IRON_HOE, 20), SELL(ITEM_DIAMOND_HOE, 20), SELL(ITEM_IRON_BOOTS, 20), SELL(ITEM_DIAMOND_BOOTS, 20),
	SELL(ITEM_IRON_HELMET, 20), SELL(ITEM_DIAMOND_HELMET, 20), SELL(ITEM_IRON_CHESTPLATE, 20), SELL(ITEM_DIAMOND_CHESTPLATE, 20), SELL(ITEM_IRON_LEGGINGS, 20), SELL(ITEM_DIAMOND_LEGGINGS, 20),
	SELL(ITEM_CHAINMAIL_BOOTS, 10), SELL(ITEM_CHAINMAIL_HELMET, 10), SELL(ITEM_CHAINMAIL_CHESTPLATE, 10), SELL(ITEM_CHAINMAIL_LEGGINGS, 10)
};
static const Line butcher[] = {
	BUY(ITEM_COAL, 70), BUY(ITEM_RAW_PORKCHOP, 50), BUY(ITEM_RAW_BEEF, 50),
	SELL(ITEM_SADDLE, 10), SELL(ITEM_LEATHER_CHESTPLATE, 30), SELL(ITEM_LEATHER_BOOTS, 30), SELL(ITEM_LEATHER_HELMET, 30), SELL(ITEM_LEATHER_LEGGINGS, 30), SELL(ITEM_COOKED_PORKCHOP, 30), SELL(ITEM_COOKED_BEEF, 30)
};

static const struct { const Line *lines; int count; } professions[5] = {
#define LIST(a) { a, (int)(sizeof a / sizeof a[0]) }
	LIST(farmer), LIST(librarian), LIST(priest), LIST(smith), LIST(butcher)
#undef LIST
};

static const Amount buy_amounts[] = {
	{ ITEM_COAL, 16, 24 }, { ITEM_IRON_INGOT, 8, 10 }, { ITEM_GOLD_INGOT, 8, 10 }, { ITEM_DIAMOND, 4, 6 }, { ITEM_PAPER, 24, 36 }, { ITEM_BOOK, 11, 13 }, { ITEM_WRITTEN_BOOK, 1, 1 },
	{ ITEM_RAW_PORKCHOP, 14, 18 }, { ITEM_RAW_BEEF, 14, 18 }, { ITEM_RAW_CHICKEN, 14, 18 }, { ITEM_COOKED_COD, 9, 13 }, { ITEM_WHEAT, 18, 22 }, { BLOCK_WHITE_WOOL, 14, 22 }
};
static const Amount sell_amounts[] = {
	{ ITEM_FLINT_AND_STEEL, 3, 4 }, { ITEM_SHEARS, 3, 4 }, { ITEM_IRON_SWORD, 7, 11 }, { ITEM_DIAMOND_SWORD, 12, 14 }, { ITEM_IRON_AXE, 6, 8 }, { ITEM_DIAMOND_AXE, 9, 12 }, { ITEM_IRON_PICKAXE, 7, 9 }, { ITEM_DIAMOND_PICKAXE, 10, 12 },
	{ ITEM_IRON_SHOVEL, 4, 6 }, { ITEM_DIAMOND_SHOVEL, 7, 8 }, { ITEM_IRON_HOE, 4, 6 }, { ITEM_DIAMOND_HOE, 7, 8 }, { ITEM_IRON_BOOTS, 4, 6 }, { ITEM_DIAMOND_BOOTS, 7, 8 }, { ITEM_IRON_HELMET, 4, 6 }, { ITEM_DIAMOND_HELMET, 7, 8 },
	{ ITEM_IRON_CHESTPLATE, 10, 14 }, { ITEM_DIAMOND_CHESTPLATE, 16, 19 }, { ITEM_IRON_LEGGINGS, 8, 10 }, { ITEM_DIAMOND_LEGGINGS, 11, 14 }, { ITEM_CHAINMAIL_BOOTS, 5, 7 }, { ITEM_CHAINMAIL_HELMET, 5, 7 }, { ITEM_CHAINMAIL_CHESTPLATE, 11, 15 }, { ITEM_CHAINMAIL_LEGGINGS, 9, 11 },
	{ ITEM_BREAD, -4, -2 }, { ITEM_MELON_SLICE, -8, -4 }, { ITEM_APPLE, -8, -4 }, { ITEM_COOKIE, -10, -7 }, { BLOCK_GLASS, -5, -3 }, { BLOCK_BOOKSHELF, 3, 4 },
	{ ITEM_LEATHER_CHESTPLATE, 4, 5 }, { ITEM_LEATHER_BOOTS, 2, 4 }, { ITEM_LEATHER_HELMET, 2, 4 }, { ITEM_LEATHER_LEGGINGS, 2, 4 }, { ITEM_SADDLE, 6, 8 }, { ITEM_EXPERIENCE_BOTTLE, -4, -1 }, { ITEM_REDSTONE, -4, -1 },
	{ ITEM_COMPASS, 10, 12 }, { ITEM_CLOCK, 10, 12 }, { BLOCK_GLOWSTONE, -3, -1 }, { ITEM_COOKED_PORKCHOP, -7, -5 }, { ITEM_COOKED_BEEF, -7, -5 }, { ITEM_COOKED_CHICKEN, -8, -6 }, { ITEM_ENDER_EYE, 7, 11 }, { ITEM_ARROW, -12, -8 }
};

static int amount(const Amount *table, int n, int item)
{
	int i;
	for (i = 0; i < n; ++i)
		if (table[i].item == item) return range(table[i].low, table[i].high);
	return 1;
}

static void stack(ItemStack *s, int item, int count)
{
	memset(s, 0, sizeof *s);
	s->item = (u16)item;
	s->count = (u8)count;
}

static Offer make_offer(const Line *line, int profession)
{
	Offer o;
	int n;
	memset(&o, 0, sizeof o);
	o.limit = 7;
	if (line->buys) {
		stack(&o.buy, line->item, amount(buy_amounts, (int)(sizeof buy_amounts / sizeof buy_amounts[0]), line->item));
		stack(&o.sell, ITEM_EMERALD, 1);
	} else if (line->item == ITEM_FLINT) {
		/* ten gravel and an emerald for flint */
		stack(&o.buy, BLOCK_GRAVEL, 10);
		stack(&o.extra, ITEM_EMERALD, 1);
		stack(&o.sell, ITEM_FLINT, 4 + rand() % 2);
	} else if (line->item == ITEM_ENCHANTED_BOOK) {
		int level;
		stack(&o.sell, ITEM_ENCHANTED_BOOK, 1);
		level = ench_random_book(&o.sell);
		n = 2 + rand() % (5 + level * 10) + 3 * level;
		stack(&o.buy, ITEM_EMERALD, n > 64 ? 64 : n);
		stack(&o.extra, ITEM_BOOK, 1);
	} else if (profession == 2 && item_def(line->item)->durability) {
		/* the priest's gear comes enchanted, two to four emeralds and the plain piece */
		stack(&o.buy, line->item, 1);
		stack(&o.extra, ITEM_EMERALD, 2 + rand() % 3);
		stack(&o.sell, line->item, 1);
		ench_apply_random(&o.sell, 5 + rand() % 15);
	} else {
		n = amount(sell_amounts, (int)(sizeof sell_amounts / sizeof sell_amounts[0]), line->item);
		stack(&o.buy, ITEM_EMERALD, n < 0 ? 1 : n);
		stack(&o.sell, line->item, n < 0 ? -n : 1);
	}
	return o;
}

/* addDefaultEquipmentAndRecipies: each line has its chance, and one of what came up that is not offered yet is added */
static void add_offer(Trader *t)
{
	const Line *picked[32];
	int n = 0, i, j, tries;
	if (t->count >= OFFER_MAX) return;
	for (tries = 0; tries < 8 && !n; ++tries)
		for (i = 0; i < professions[t->profession].count && n < 32; ++i) {
			const Line *line = &professions[t->profession].lines[i];
			if (unit() * 100.0f >= (f32)line->chance) continue;
			for (j = 0; j < t->count; ++j)
				if ((line->buys ? t->offers[j].buy.item : t->offers[j].sell.item) == line->item) break;
			if (j == t->count) picked[n++] = line;
		}
	if (n) t->offers[t->count++] = make_offer(picked[rand() % n], t->profession);
}

void trader_forget(int id)
{
	int i;
	for (i = 0; i < TRADER_MAX; ++i)
		if (traders[i].count && traders[i].id == id) traders[i].count = 0;
}

void trade_reset(void)
{
	memset(traders, 0, sizeof traders);
	memset(spawners, 0, sizeof spawners);
}

Trader *trader_open(int id, int profession)
{
	Trader *t = NULL;
	int i;
	for (i = 0; i < TRADER_MAX; ++i) {
		if (traders[i].count && traders[i].id == id) return &traders[i];
		if (!traders[i].count && !t) t = &traders[i];
	}
	if (!t) return NULL;
	t->id = (u16)id;
	t->profession = (u8)(profession % 5);
	add_offer(t);
	return t->count ? t : NULL;
}

/* EntityVillager.useRecipe: trading the newest offer brings another, and lets the spent ones be used again */
void trader_used(Trader *t, int offer)
{
	int i;
	++t->offers[offer].uses;
	if (offer != t->count - 1) return;
	for (i = 0; i < t->count; ++i)
		if (t->offers[i].uses >= t->offers[i].limit && t->offers[i].limit < 200) t->offers[i].limit = (u8)(t->offers[i].limit + rand() % 6 + rand() % 6 + 2);
	add_offer(t);
	{
		/* a trade that brings new offers raises the player's standing in the village */
		Village *v = village_near(player_x, player_y, player_z, 32);
		if (v) village_reputation(v, 1);
		if (v) mobs_villager_pleased(t->id);
	}
}

int trade_pack(Trader *out)
{
	int i, n = 0;
	for (i = 0; i < TRADER_MAX; ++i)
		if (traders[i].count) out[n++] = traders[i];
	return n;
}

void trade_unpack(const Trader *in, int count)
{
	int i;
	memset(traders, 0, sizeof traders);
	for (i = 0; i < count && i < TRADER_MAX; ++i)
		if (in[i].count <= OFFER_MAX && in[i].profession < 5) traders[i] = in[i];
}

/* ---- spawners ---- */

void spawner_register(int x, int y, int z)
{
	int i, spare = -1;
	for (i = 0; i < SPAWNER_MAX; ++i) {
		if (spawners[i].used && spawners[i].x == x && spawners[i].z == z && spawners[i].y == y) return;
		if (!spawners[i].used && spare < 0) spare = i;
	}
	for (i = 0; i < SPAWNER_MAX && spare < 0; ++i)
		if (!find_loaded_chunk(chunk_coordinate(spawners[i].x), chunk_coordinate(spawners[i].z))) spare = i;
	if (spare < 0) return;
	spawners[spare].x = x; spawners[spare].z = z; spawners[spare].y = (u8)y;
	spawners[spare].used = 1;
	spawners[spare].delay = 20;
}

void spawner_rescan(void)
{
	u32 i;
	memset(spawners, 0, sizeof spawners);
	for (i = 0; i < block_edit_count; ++i)
		if (block_edits[i].block == BLOCK_MOB_SPAWNER) spawner_register(block_edits[i].x, block_edits[i].y, block_edits[i].z);
}

/* MobSpawnerBaseLogic.updateSpawner: with a player in 16 blocks, four tries in a box of four every 200 to 800 ticks, up to six of a kind about */
static void spawner_tick(int s)
{
	int x = spawners[s].x, y = spawners[s].y, z = spawners[s].z, kind, i, j, near = 0, made = 0;
	f32 dx = x + 0.5f - player_x, dy = y + 0.5f - player_y, dz = z + 0.5f - player_z;
	if (dx * dx + dy * dy + dz * dz > 256.0f) return;
	{
		f32 px = x + unit(), py = y + unit(), pz = z + unit();
		spawn_smoke(px, py, pz, 0.0f, 0.0f, 0.0f, 1.0f);
		spawn_flame(px, py, pz, 0.0f, 0.0f, 0.0f);
	}
	if (spawners[s].delay > 0) { --spawners[s].delay; return; }
	kind = bdata_get(x, y, z);
	kind = kind ? kind - 1 : MOB_PIG;
	for (j = 0; j < MOB_MAX; ++j)
		if (mobs[j].active && mobs[j].kind == kind && fabsf(mobs[j].x - x) <= 8.0f && fabsf(mobs[j].y - y) <= 4.0f && fabsf(mobs[j].z - z) <= 8.0f) ++near;
	for (i = 0; i < 4 && near < 6; ++i) {
		int sx = floor_to_int(x + (unit() - unit()) * 4.0f), sy = y + rand() % 3 - 1, sz = floor_to_int(z + (unit() - unit()) * 4.0f);
		if (!mobs_spawner_fits(kind, sx, sy, sz)) continue;
		mobs_spawn_egg(kind, sx + 0.5f, (f32)sy, sz + 0.5f);
		/* level event 2004 round the cage, and the puffs the new mob comes out of */
		for (j = 0; j < 20; ++j) {
			f32 px = x - 0.5f + unit() * 2.0f, py = y - 0.5f + unit() * 2.0f, pz = z - 0.5f + unit() * 2.0f;
			spawn_smoke(px, py, pz, 0.0f, 0.0f, 0.0f, 1.0f);
			spawn_flame(px, py, pz, 0.0f, 0.0f, 0.0f);
		}
		spawn_mob_puffs(sx + 0.5f, (f32)sy, sz + 0.5f, 0.3f, 1.8f);
		++near;
		++made;
	}
	if (!made && near < 6) return; /* nothing would fit: it keeps trying, as the real one does */
	spawners[s].delay = (s16)(200 + rand() % 600);
}

void spawner_update(f32 ticks)
{
	int i;
	tick_part += ticks;
	if (tick_part > 4.0f) tick_part = 4.0f;
	for (; tick_part >= 1.0f; tick_part -= 1.0f)
		for (i = 0; i < SPAWNER_MAX; ++i) {
			if (!spawners[i].used || !find_chunk(chunk_coordinate(spawners[i].x), chunk_coordinate(spawners[i].z))) continue;
			if (block_at(spawners[i].x, spawners[i].y, spawners[i].z) != BLOCK_MOB_SPAWNER) {
				bdata_set(spawners[i].x, spawners[i].y, spawners[i].z, 0);
				spawners[i].used = 0;
				continue;
			}
			spawner_tick(i);
		}
}

int spawner_use(int x, int y, int z)
{
	int egg = hand_spawn_egg();
	if (egg < 0 || egg >= MOB_COUNT || block_at(x, y, z) != BLOCK_MOB_SPAWNER) return 0;
	bdata_set(x, y, z, (u8)(egg + 1));
	spawner_register(x, y, z);
	hand_swing();
	if (survival_active) consume_hand_item();
	return 1;
}

void spawner_draw(void)
{
	int i;
	for (i = 0; i < SPAWNER_MAX; ++i) {
		int x = spawners[i].x, y = spawners[i].y, z = spawners[i].z, kind;
		f32 dx = x + 0.5f - player_x, dz = z + 0.5f - player_z;
		if (!spawners[i].used || dx * dx + dz * dz > 576.0f || block_at(x, y, z) != BLOCK_MOB_SPAWNER) continue;
		kind = bdata_get(x, y, z);
		mobs_draw_miniature(kind ? kind - 1 : MOB_PIG, x + 0.5f, y + 0.2f, z + 0.5f, (f32)(gettime() % secs_to_ticks(360)) / (f32)TB_TIMER_CLOCK / 1000.0f * 3.5f);
	}
}

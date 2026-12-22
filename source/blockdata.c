#include "blockdata.h"
#include "blocks.h"
#include "items.h"
#include "recipes.h"
#include "world.h"
#include "world_edit.h"
#include <stdlib.h>
#include <string.h>

#define BDATA_CAP 4096 /* power of two */

typedef struct {
	s32 x, z;
	u8 y, value, state; /* state: 0 empty, 1 used, 2 deleted */
	u8 spare;
} BDataEntry;

static BDataEntry bdata[BDATA_CAP];

static u32 bdata_hash(int x, int y, int z)
{
	u32 h = (u32)x * 73856093u ^ (u32)z * 19349663u ^ (u32)y * 83492791u;
	h ^= h >> 15;
	return h & (BDATA_CAP - 1);
}

static BDataEntry *bdata_find(int x, int y, int z)
{
	u32 i = bdata_hash(x, y, z), n;
	for (n = 0; n < BDATA_CAP; ++n, i = (i + 1) & (BDATA_CAP - 1)) {
		BDataEntry *e = &bdata[i];
		if (e->state == 0) return NULL;
		if (e->state == 1 && e->x == x && e->z == z && e->y == y) return e;
	}
	return NULL;
}

u8 bdata_get(int x, int y, int z)
{
	const BDataEntry *e = bdata_find(x, y, z);
	return e ? e->value : 0;
}

void bdata_set(int x, int y, int z, u8 value)
{
	BDataEntry *e = bdata_find(x, y, z);
	u32 i, n;
	if (e) {
		if (value) e->value = value;
		else e->state = 2;
		return;
	}
	if (!value) return;
	i = bdata_hash(x, y, z);
	for (n = 0; n < BDATA_CAP; ++n, i = (i + 1) & (BDATA_CAP - 1)) {
		e = &bdata[i];
		if (e->state != 1) {
			e->x = x; e->z = z; e->y = (u8)y; e->value = value; e->state = 1;
			return;
		}
	}
}

void bdata_reset(void)
{
	memset(bdata, 0, sizeof bdata);
}

u8 *bdata_pack(u32 *bytes)
{
	u32 count = 0, i;
	u8 *out, *p;
	for (i = 0; i < BDATA_CAP; ++i) count += bdata[i].state == 1;
	out = malloc(count * 10 + 4);
	if (!out) { *bytes = 0; return NULL; }
	p = out;
	memcpy(p, &count, 4); p += 4;
	for (i = 0; i < BDATA_CAP; ++i) {
		if (bdata[i].state != 1) continue;
		memcpy(p, &bdata[i].x, 4); memcpy(p + 4, &bdata[i].z, 4); p[8] = bdata[i].y; p[9] = bdata[i].value;
		p += 10;
	}
	*bytes = count * 10 + 4;
	return out;
}

void bdata_unpack(const u8 *data, u32 bytes)
{
	u32 count, i;
	s32 x, z;
	if (bytes < 4) return;
	memcpy(&count, data, 4);
	if (count > BDATA_CAP || bytes < 4 + count * 10) return;
	for (i = 0; i < count; ++i) {
		const u8 *p = data + 4 + i * 10;
		memcpy(&x, p, 4); memcpy(&z, p + 4, 4);
		bdata_set(x, p[8], z, p[9]);
	}
}

TileEntity tiles[TILE_MAX];

TileEntity *tile_find(int x, int y, int z)
{
	int i;
	for (i = 0; i < TILE_MAX; ++i)
		if (tiles[i].used && tiles[i].x == x && tiles[i].z == z && tiles[i].y == y) return &tiles[i];
	return NULL;
}

TileEntity *tile_open(int x, int y, int z, int type)
{
	TileEntity *t = tile_find(x, y, z);
	int i;
	if (t) return t;
	for (i = 0; i < TILE_MAX; ++i) {
		if (tiles[i].used) continue;
		memset(&tiles[i], 0, sizeof tiles[i]);
		tiles[i].used = 1; tiles[i].type = (u8)type; tiles[i].x = x; tiles[i].z = z; tiles[i].y = (u8)y;
		return &tiles[i];
	}
	return NULL;
}

void tile_reset(void)
{
	memset(tiles, 0, sizeof tiles);
}

void tile_block_removed(int x, int y, int z)
{
	TileEntity *t = tile_find(x, y, z);
	int i, slots;
	if (!t) return;
	slots = t->type == TILE_CHEST ? TILE_SLOTS : 3;
	for (i = 0; i < slots; ++i) {
		if (!t->slots[i].count) continue;
		/* thrown with its wear, spread by slot so the stacks do not lie in one spot */
		spawn_entity_flung(x + 0.5f, y + 0.5f, z + 0.5f, &t->slots[i], (f32)(i % 5 - 2) * 0.04f, 0.2f, (f32)(i % 3 - 1) * 0.06f);
	}
	t->used = 0;
}

/* TileEntityFurnace.canSmelt and smeltItem. */
static int furnace_can_smelt(const TileEntity *t, int *out_item, int *out_count, int *xp)
{
	int stock;
	if (!t->slots[0].count || !smelt_lookup(t->slots[0].item, out_item, out_count, xp)) return 0;
	if (!t->slots[2].count) return 1;
	if (t->slots[2].item != *out_item) return 0;
	stock = t->slots[2].count + *out_count;
	return stock <= item_stack_max(*out_item);
}

static void furnace_tick(TileEntity *t)
{
	int was = t->burn > 0, out_item, out_count, xp;
	if (was) --t->burn;
	if (!t->burn && furnace_can_smelt(t, &out_item, &out_count, &xp) && t->slots[1].count) {
		int fuel = item_fuel_time(t->slots[1].item);
		if (fuel > 0) {
			t->burn = t->burn_max = (u16)fuel;
			if (--t->slots[1].count == 0) {
				/* a bucket of lava leaves its empty bucket behind */
				t->slots[1].item = t->slots[1].item == ITEM_LAVA_BUCKET ? ITEM_BUCKET : BLOCK_AIR;
				if (t->slots[1].item) t->slots[1].count = 1;
				t->slots[1].wear = 0;
			}
		}
	}
	if (t->burn && furnace_can_smelt(t, &out_item, &out_count, &xp)) {
		if (++t->cook >= 200) {
			t->cook = 0;
			if (!t->slots[2].count) { t->slots[2].item = (u16)out_item; t->slots[2].wear = 0; }
			t->slots[2].count = (u8)(t->slots[2].count + out_count);
			t->xp = (u16)(t->xp + xp);
			if (--t->slots[0].count == 0) { t->slots[0].item = BLOCK_AIR; t->slots[0].wear = 0; }
		}
	} else {
		t->cook = 0;
	}
	if (was != (t->burn > 0)) {
		/* lit and unlit furnaces are two blocks that keep their facing */
		int block = block_at(t->x, t->y, t->z);
		int want = t->burn > 0 ? BLOCK_FURNACE_LIT : BLOCK_FURNACE;
		if (block == BLOCK_FURNACE || block == BLOCK_FURNACE_LIT) { if (block != want) set_block(t->x, t->y, t->z, (u8)want); }
	}
}

void tile_update(f32 ticks)
{
	static f32 carry;
	int i, steps;
	carry += ticks;
	steps = (int)carry;
	carry -= (f32)steps;
	if (steps > 8) steps = 8;
	while (steps-- > 0) {
		for (i = 0; i < TILE_MAX; ++i) {
			if (!tiles[i].used || tiles[i].type != TILE_FURNACE) continue;
			furnace_tick(&tiles[i]);
		}
	}
}

u8 *tile_pack(u32 *bytes)
{
	u32 count = 0, i;
	u8 *out;
	for (i = 0; i < TILE_MAX; ++i) count += tiles[i].used;
	out = malloc(4 + count * sizeof(TileEntity));
	if (!out) { *bytes = 0; return NULL; }
	memcpy(out, &count, 4);
	count = 0;
	for (i = 0; i < TILE_MAX; ++i)
		if (tiles[i].used) memcpy(out + 4 + count++ * sizeof(TileEntity), &tiles[i], sizeof(TileEntity));
	*bytes = 4 + count * (u32)sizeof(TileEntity);
	return out;
}

void tile_unpack(const u8 *data, u32 bytes)
{
	u32 count, i;
	if (bytes < 4) return;
	memcpy(&count, data, 4);
	if (count > TILE_MAX || bytes < 4 + count * sizeof(TileEntity)) return;
	for (i = 0; i < count; ++i) memcpy(&tiles[i], data + 4 + i * sizeof(TileEntity), sizeof(TileEntity));
}

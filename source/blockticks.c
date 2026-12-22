#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "blockticks.h"
#include "blockdata.h"
#include "blocks.h"
#include "gameplay.h"
#include "items.h"
#include "lighting.h"
#include "mobs.h"
#include "particles.h"
#include "sound.h"
#include "state.h"
#include "world.h"
#include "world_edit.h"

#define PENDING_MAX 384
#define GRASS_MAX 384
#define FALL_DELAY 2.0f /* BlockFalling.tickRate */

FallingBlock falling_blocks[FALL_MAX];

static struct { s32 x, z; u8 y; f32 ticks; } pending[PENDING_MAX];
static int pending_count;
static DecayCell leaves[DECAY_MAX], grass[GRASS_MAX];
static int leaf_count, grass_count;
static u32 seed = 0x6C8E9CF5u;

static u32 rnd(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

static int rnd_int(int n)
{
	return (int)((rnd() >> 8) % (u32)n);
}

static int loaded(int x, int z)
{
	return find_chunk(chunk_coordinate(x), chunk_coordinate(z)) != NULL;
}

int is_leaf_block(int block)
{
	return block == BLOCK_LEAVES || (block >= BLOCK_BIRCH_LEAVES && block <= BLOCK_DARK_OAK_LEAVES);
}

int is_log_block(int block)
{
	return block == BLOCK_LOG || (block >= BLOCK_BIRCH_LOG && block <= BLOCK_DARK_OAK_LOG);
}

static int falls(int block)
{
	return block == BLOCK_SAND || block == BLOCK_RED_SAND || block == BLOCK_GRAVEL || block == BLOCK_ANVIL || block == BLOCK_ANVIL_X || block == BLOCK_DRAGON_EGG;
}

/* BlockFalling.func_149831_e: air, fire and fluids give way. */
static int gives_way(int block)
{
	return block == BLOCK_AIR || block == BLOCK_FIRE || is_fluid(block);
}

/* What a landing block may take the place of. */
static int can_replace(int block)
{
	return gives_way(block) || block == BLOCK_TALL_GRASS || block == BLOCK_FERN || block == BLOCK_DEAD_BUSH || block == BLOCK_SNOW_LAYER ||
		(block >= BLOCK_VINE && block <= BLOCK_VINE_SOUTH);
}

void blockticks_reset(void)
{
	memset(falling_blocks, 0, sizeof falling_blocks);
	pending_count = 0;
	leaf_count = 0;
	grass_count = 0;
}

static void fall_later(int x, int y, int z)
{
	int i;
	if (y <= 0 || pending_count >= PENDING_MAX || !falls(block_at(x, y, z)) || !gives_way(block_at(x, y - 1, z))) return;
	for (i = 0; i < pending_count; ++i)
		if (pending[i].x == x && pending[i].z == z && pending[i].y == y) return;
	pending[pending_count].x = x;
	pending[pending_count].z = z;
	pending[pending_count].y = (u8)y;
	pending[pending_count].ticks = FALL_DELAY;
	++pending_count;
}

static void cell_add(DecayCell *list, int *count, int max, int x, int y, int z)
{
	int i;
	if (y < 0 || y >= CHUNK_HEIGHT || *count >= max) return;
	for (i = 0; i < *count; ++i)
		if (list[i].x == x && list[i].z == z && list[i].y == y) return;
	memset(&list[*count], 0, sizeof list[0]);
	list[*count].x = x;
	list[*count].z = z;
	list[*count].y = (u8)y;
	++*count;
}

/* A leaf waiting for its check carries data 2, so no list search is needed. */
static void queue_leaf(int x, int y, int z)
{
	if (y < 0 || y >= CHUNK_HEIGHT || leaf_count >= DECAY_MAX || !is_leaf_block(block_at(x, y, z)) || bdata_get(x, y, z)) return;
	bdata_set(x, y, z, 2);
	leaves[leaf_count].x = x;
	leaves[leaf_count].z = z;
	leaves[leaf_count].y = (u8)y;
	++leaf_count;
}

/* BlockLog.breakBlock: the leaves within four blocks of a log that went are checked on their next random ticks. Leaves the player put down (data 1) stay. */
static void check_leaves_around(int x, int y, int z)
{
	int dx, dy, dz;
	for (dx = -4; dx <= 4; ++dx)
		for (dy = -4; dy <= 4; ++dy)
			for (dz = -4; dz <= 4; ++dz)
				queue_leaf(x + dx, y + dy, z + dz);
}

void blockticks_changed(int x, int y, int z, int old, int block)
{
	fall_later(x, y, z);
	fall_later(x, y + 1, z);
	if (is_log_block(old) && !is_log_block(block)) check_leaves_around(x, y, z);
	if (is_leaf_block(old) && !is_leaf_block(block)) {
		/* BlockLeaves.breakBlock: a leaf that goes has its neighbours checked too */
		int dx, dy, dz;
		bdata_set(x, y, z, 0);
		for (dx = -1; dx <= 1; ++dx)
			for (dy = -1; dy <= 1; ++dy)
				for (dz = -1; dz <= 1; ++dz) queue_leaf(x + dx, y + dy, z + dz);
	}
	/* grass with a solid block put on it turns to dirt on its next tick */
	if (is_opaque(block) && block_at(x, y - 1, z) == BLOCK_GRASS) cell_add(grass, &grass_count, GRASS_MAX, x, y - 1, z);
	if (block == BLOCK_DIRT) cell_add(grass, &grass_count, GRASS_MAX, x, y, z);
	else if (!is_opaque(block) && block_at(x, y - 1, z) == BLOCK_DIRT) cell_add(grass, &grass_count, GRASS_MAX, x, y - 1, z);
}

/* True when a log is within four steps of the leaf, walking through leaves (BlockLeaves.updateTick). */
static int leaf_holds(int x, int y, int z)
{
	static u8 seen[9][9][9];
	static u16 queue[9 * 9 * 9];
	static const s8 step[6][3] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
	int head = 0, tail = 0, d;
	memset(seen, 0, sizeof seen);
	seen[4][4][4] = 1;
	queue[tail++] = 4 * 81 + 4 * 9 + 4;
	while (head < tail) {
		int cell = queue[head++], cx = cell / 81, cy = (cell / 9) % 9, cz = cell % 9, dist = seen[cx][cy][cz];
		if (dist > 4) continue;
		for (d = 0; d < 6; ++d) {
			int nx = cx + step[d][0], ny = cy + step[d][1], nz = cz + step[d][2], b;
			if (nx < 0 || nx > 8 || ny < 0 || ny > 8 || nz < 0 || nz > 8 || seen[nx][ny][nz]) continue;
			b = block_at(x + nx - 4, y + ny - 4, z + nz - 4);
			if (is_log_block(b)) return 1;
			if (!is_leaf_block(b)) continue;
			seen[nx][ny][nz] = (u8)(dist + 1);
			queue[tail++] = (u16)(nx * 81 + ny * 9 + nz);
		}
	}
	return 0;
}

static void leaf_decay(int block, int x, int y, int z)
{
	int count, drop = block_natural_drop(block, &count);
	set_block(x, y, z, BLOCK_AIR);
	if (survival_active && drop != BLOCK_AIR) spawn_entity_item(x + 0.5f, y + 0.3f, z + 0.5f, drop, count);
}

/* Blocks that have come to rest, placed or turned into an item. */
static void land(FallingBlock *f, int y)
{
	int here = block_at(f->x, y, f->z), below = block_at(f->x, y - 1, f->z), anvil = f->block == BLOCK_ANVIL || f->block == BLOCK_ANVIL_X;
	f32 drop = f->start - (f32)y;
	int data = f->data;
	f->active = 0;
	if (anvil && drop > 1.0f) {
		/* EntityFallingBlock.fall: two damage for each block past the first, up to 40, and the anvil may lose a stage */
		f32 damage = fminf(ceilf(drop - 1.0f) * 2.0f, 40.0f), feet = player_y - PLAYER_EYE_HEIGHT;
		if (fabsf(player_x - (f->x + 0.5f)) < 0.8f && fabsf(player_z - (f->z + 0.5f)) < 0.8f && feet < y + 1.0f && feet + PLAYER_HEIGHT > y - 1.0f) {
			/* a helmet takes a quarter of a falling anvil and wears for it */
			f32 mine = damage;
			if (survival_active && armor[0].count) {
				armor_damage(0, (int)(damage * 4.0f) + rnd_int((int)(damage * 2.0f) + 1));
				mine *= 0.75f;
			}
			hurt_player(mine);
		}
		mobs_hurt_cell(f->x, y, f->z, damage);
		/* 5 in 100, and 5 more for each block past the first */
		if ((f32)rnd_int(100) < 5.0f + ceilf(drop - 1.0f) * 5.0f) ++data;
	}
	if (data > 2 && anvil) return; /* worn through on landing: gone, with no sound or item */
	/* a torch, a flower or anything short of a full block under it (a slab, farmland) leaves no room: it drops */
	if (y >= CHUNK_HEIGHT || !can_replace(here) || !(block_def(below)->flags & BF_SOLID) || (is_model(below) && block_def(below)->height < 1.0f)) {
		if (survival_active) spawn_entity_item(f->x + 0.5f, y + 0.3f, f->z + 0.5f, anvil ? BLOCK_ANVIL : f->block, 1);
		return;
	}
	set_block(f->x, y, f->z, f->block);
	if (anvil) {
		bdata_set(f->x, y, f->z, (u8)data);
		mark_neighbourhood_dirty(f->x, f->z);
		sound_play_place(BLOCK_ANVIL);
	}
}

/* The first cell from y down that the block would rest in. */
static int landing_cell(int x, int y, int z, int lowest)
{
	int c;
	for (c = y; c >= lowest; --c)
		if (c <= 0 || (!gives_way(block_at(x, c - 1, z)) && !replaceable_block(block_at(x, c - 1, z)))) return c;
	return -1;
}

static int start_fall(int x, int y, int z)
{
	int i, block = block_at(x, y, z);
	for (i = 0; i < FALL_MAX; ++i) {
		FallingBlock *f = &falling_blocks[i];
		if (f->active) continue;
		f->active = 1;
		f->block = (BlockId)block;
		f->data = (block == BLOCK_ANVIL || block == BLOCK_ANVIL_X) ? bdata_get(x, y, z) : 0;
		f->x = x;
		f->z = z;
		f->y = f->start = (f32)y;
		f->vy = 0.0f;
		set_block(x, y, z, BLOCK_AIR);
		return 1;
	}
	return 0;
}

static f32 egg_rand(void) { return (f32)rand() / ((f32)RAND_MAX + 1.0f); }

/* BlockDragonEgg: touched, it jumps to the first empty cell of up to a thousand picks within 15 across and 7 up or down. */
void dragon_egg_teleport(int x, int y, int z)
{
	int tries, i;
	for (tries = 0; tries < 1000; ++tries) {
		int nx = x + (int)(egg_rand() * 16.0f) - (int)(egg_rand() * 16.0f);
		int ny = y + (int)(egg_rand() * 8.0f) - (int)(egg_rand() * 8.0f);
		int nz = z + (int)(egg_rand() * 16.0f) - (int)(egg_rand() * 16.0f);
		if (ny < 0 || ny >= CHUNK_HEIGHT || !loaded(nx, nz) || block_at(nx, ny, nz) != BLOCK_AIR) continue;
		set_block(nx, ny, nz, BLOCK_DRAGON_EGG);
		set_block(x, y, z, BLOCK_AIR);
		/* portal motes strung between the two places */
		for (i = 0; i < 128; ++i) {
			f32 t = egg_rand();
			spawn_spark(x + (nx - x) * t + egg_rand(), y + (ny - y) * t + egg_rand() - 0.5f, z + (nz - z) * t + egg_rand(),
				(egg_rand() - 0.5f) * 0.2f, (egg_rand() - 0.5f) * 0.2f, (egg_rand() - 0.5f) * 0.2f, 0xa040e0u);
		}
		return;
	}
}

static void update_falling(f32 ticks)
{
	int i;
	for (i = 0; i < pending_count; ) {
		pending[i].ticks -= ticks;
		if (pending[i].ticks > 0.0f) { ++i; continue; }
		{
			int x = pending[i].x, y = pending[i].y, z = pending[i].z;
			if (falls(block_at(x, y, z)) && gives_way(block_at(x, y - 1, z)) && !start_fall(x, y, z)) { ++i; continue; }
			pending[i] = pending[--pending_count];
		}
	}
	for (i = 0; i < FALL_MAX; ++i) {
		FallingBlock *f = &falling_blocks[i];
		int from, rest;
		if (!f->active || !loaded(f->x, f->z)) continue;
		from = floor_to_int(f->y);
		f->vy = (f->vy - 0.04f * ticks) * powf(0.98f, ticks);
		if (f->vy < -3.0f) f->vy = -3.0f;
		f->y += f->vy * ticks;
		rest = landing_cell(f->x, from, f->z, floor_to_int(f->y));
		if (rest >= 0 && f->y <= (f32)rest) land(f, rest);
	}
}

void blockticks_settle(void)
{
	int i, pass;
	for (pass = 0; pass < 4 && pending_count; ++pass) update_falling(FALL_DELAY);
	for (i = 0; i < FALL_MAX; ++i) {
		FallingBlock *f = &falling_blocks[i];
		int rest;
		if (!f->active || !loaded(f->x, f->z)) continue;
		rest = landing_cell(f->x, floor_to_int(f->y), f->z, 0);
		if (rest >= 0) land(f, rest);
	}
}

/* BlockGrass.updateTick seen from the dirt: each grass tick tries four cells of the 3 x 5 x 3 about it. */
static void grass_tick(int x, int y, int z)
{
	int dx, dy, dz, near = 0;
	int sky = light_level_at(LIGHT_SKY, x, y + 1, z), lamp = light_level_at(LIGHT_BLOCK, x, y + 1, z);
	sky = sky * (int)frame_daylight_color.r / 255;
	if ((sky > lamp ? sky : lamp) < 9) return;
	for (dx = -1; dx <= 1; ++dx)
		for (dz = -1; dz <= 1; ++dz)
			for (dy = -1; dy <= 3; ++dy)
				if (block_at(x + dx, y + dy, z + dz) == BLOCK_GRASS) ++near;
	if (rnd_int(45) < near * 4) set_block(x, y, z, BLOCK_GRASS);
}

/* Random ticks come 3 in 4096 per cell and game tick, as in Minecraft. */
void blockticks_update(f32 ticks)
{
	static f32 leaf_owed, grass_owed;
	update_falling(ticks);
	leaf_owed = fminf(leaf_owed + (f32)leaf_count * ticks * 3.0f / 4096.0f, 4.0f);
	while (leaf_owed >= 1.0f && leaf_count) {
		int i = rnd_int(leaf_count), x = leaves[i].x, y = leaves[i].y, z = leaves[i].z, b;
		leaf_owed -= 1.0f;
		if (!loaded(x, z)) continue;
		b = block_at(x, y, z);
		leaves[i] = leaves[--leaf_count];
		if (!is_leaf_block(b) || bdata_get(x, y, z) != 2) continue;
		bdata_set(x, y, z, 0);
		if (!leaf_holds(x, y, z)) leaf_decay(b, x, y, z);
	}
	grass_owed = fminf(grass_owed + (f32)grass_count * ticks * 3.0f / 4096.0f, 4.0f);
	while (grass_owed >= 1.0f && grass_count) {
		int i = rnd_int(grass_count), x = grass[i].x, y = grass[i].y, z = grass[i].z;
		grass_owed -= 1.0f;
		if (!loaded(x, z)) continue;
		{
			int here = block_at(x, y, z), above = block_at(x, y + 1, z);
			if (here == BLOCK_DIRT && !is_opaque(above) && !is_fluid(above)) grass_tick(x, y, z);
			else {
				grass[i] = grass[--grass_count];
				if (here == BLOCK_GRASS && is_opaque(above)) set_block(x, y, z, BLOCK_DIRT);
			}
		}
	}
}

int leaf_decay_pack(DecayCell *out)
{
	memcpy(out, leaves, (size_t)leaf_count * sizeof leaves[0]);
	return leaf_count;
}

void leaf_decay_load(const DecayCell *in, int count)
{
	if (count > DECAY_MAX) count = DECAY_MAX;
	memcpy(leaves, in, (size_t)count * sizeof leaves[0]);
	leaf_count = count;
}

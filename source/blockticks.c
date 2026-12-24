#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "blockticks.h"
#include "blockdata.h"
#include "blocks.h"
#include "gameplay.h"
#include "farming.h"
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
	/* grass or mycelium with a solid block put on it turns to dirt on its next tick */
	if (is_opaque(block) && (block_at(x, y - 1, z) == BLOCK_GRASS || block_at(x, y - 1, z) == BLOCK_MYCELIUM)) cell_add(grass, &grass_count, GRASS_MAX, x, y - 1, z);
	if (block == BLOCK_DIRT) cell_add(grass, &grass_count, GRASS_MAX, x, y, z);
	else if (block == BLOCK_MYCELIUM) {
		/* it creeps into the bare dirt it was set down beside, which nothing else has disturbed */
		int dx, dy, dz;
		for (dx = -1; dx <= 1; ++dx)
			for (dz = -1; dz <= 1; ++dz)
				for (dy = -3; dy <= 1; ++dy)
					if (block_at(x + dx, y + dy, z + dz) == BLOCK_DIRT && !is_opaque(block_at(x + dx, y + dy + 1, z + dz))) cell_add(grass, &grass_count, GRASS_MAX, x + dx, y + dy, z + dz);
	}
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
		sound_play_anvil_land_at(f->x + 0.5f, y + 0.5f, f->z + 0.5f);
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
			spawn_portal(x + (nx - x) * t + egg_rand(), y + (ny - y) * t + egg_rand() - 0.5f, z + (nz - z) * t + egg_rand(),
				(egg_rand() - 0.5f) * 0.2f, (egg_rand() - 0.5f) * 0.2f, (egg_rand() - 0.5f) * 0.2f);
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

/* The light at a cell by the hour of the day. */
static int light_now(int x, int y, int z)
{
	int sky = light_level_at(LIGHT_SKY, x, y, z) * (int)frame_daylight_color.r / 255, lamp = light_level_at(LIGHT_BLOCK, x, y, z);
	return sky > lamp ? sky : lamp;
}

/* BlockGrass and BlockMycelium.updateTick seen from the dirt: each tick of either, in light of 9, tries four cells of the 3 x 5 x 3 about it, and takes one with light of 4. */
static void grass_tick(int x, int y, int z)
{
	int dx, dy, dz, near = 0, spores = 0, roll;
	if (light_now(x, y + 1, z) < 4) return;
	for (dx = -1; dx <= 1; ++dx)
		for (dz = -1; dz <= 1; ++dz)
			for (dy = -1; dy <= 3; ++dy)
			{
				int b = block_at(x + dx, y + dy, z + dz);
				if ((b != BLOCK_GRASS && b != BLOCK_MYCELIUM) || light_now(x + dx, y + dy + 1, z + dz) < 9) continue;
				if (b == BLOCK_GRASS) ++near;
				else ++spores;
			}
	roll = rnd_int(45);
	if (roll < near * 4) set_block(x, y, z, BLOCK_GRASS);
	else if (roll < (near + spores) * 4) set_block(x, y, z, BLOCK_MYCELIUM);
}

/* At most count cells of the kinds from first to last in the 9 x 3 x 9 about a plant: BlockVine and BlockMushroom stop at five. */
static int crowded(int x, int y, int z, int first, int last)
{
	int dx, dy, dz, n = 0;
	for (dx = -4; dx <= 4; ++dx)
		for (dz = -4; dz <= 4; ++dz)
			for (dy = -1; dy <= 1; ++dy) {
				int b = block_at(x + dx, y + dy, z + dz);
				if (b >= first && b <= last && ++n >= 5) return 1;
			}
	return 0;
}

int vine_walls(int block, int x, int y, int z)
{
	const int data = bdata_get(x, y, z);
	return data & VINE_WALLS ? data & 15 : 1 << wall_side(block);
}

/* Hangs a vine on these walls. A cell that is a vine already keeps its block and only changes its data, so nothing around it is woken, as in the game. */
void vine_set(int x, int y, int z, int walls)
{
	int block = block_at(x, y, z), side = 0, data;
	while (side < 3 && !(walls & (1 << side))) ++side;
	if (!is_vine(block)) {
		block = BLOCK_VINE_WEST + side;
		if (walls != 1 << side && !bdata_room()) return;
		set_block(x, y, z, (BlockId)block);
	}
	data = walls == 1 << wall_side(block) ? 0 : VINE_WALLS | walls;
	if (data && !bdata_get(x, y, z) && !bdata_room()) return;
	bdata_set(x, y, z, (u8)data);
	mark_neighbourhood_dirty(x, z);
}

/* BlockVine.func_150094_e: a side stays while its wall does, or while the vine above has the same side */
int vine_settle(int x, int y, int z)
{
	const int above = block_at(x, y + 1, z), walls = vine_walls(block_at(x, y, z), x, y, z);
	const int over = is_vine(above) ? vine_walls(above, x, y + 1, z) : 0;
	int side, kept = 0;
	for (side = 0; side < 4; ++side)
		if ((walls & (1 << side)) && ((over & (1 << side)) || !loaded(x + wall_dx[side], z + wall_dz[side]) || is_solid(block_at(x + wall_dx[side], y, z + wall_dz[side])))) kept |= 1 << side;
	if (!kept && !is_solid(above)) return 0;
	if (kept != walls) vine_set(x, y, z, kept);
	return 1;
}

/* BlockVine.updateTick */
static void vine_tick(int block, int x, int y, int z)
{
	/* the walls in turning order: south, west, north, east */
	static const s8 turn_x[4] = { 0, -1, 0, 1 }, turn_z[4] = { 1, 0, -1, 0 };
	static const u8 bit[4] = { 1 << 3, 1 << 0, 1 << 2, 1 << 1 };
	int way, walls, k;
	if (rnd_int(4)) return;
	walls = vine_walls(block, x, y, z);
	way = rnd_int(6); /* 0 down, 1 up, 2 to 5 sideways */
	if (way == 1 && y + 1 < CHUNK_HEIGHT && block_at(x, y + 1, z) == BLOCK_AIR) {
		int take = rnd_int(16) & walls;
		if (!take || crowded(x, y, z, BLOCK_VINE_WEST, BLOCK_VINE_SOUTH)) return;
		for (k = 0; k < 4; ++k) if (!is_solid(block_at(x + turn_x[k], y + 1, z + turn_z[k]))) take &= ~bit[k];
		if (take) vine_set(x, y + 1, z, take);
		return;
	}
	if (way >= 2 && !(walls & bit[way - 2])) {
		const int d = way - 2, nx = x + turn_x[d], nz = z + turn_z[d];
		int beside;
		if (crowded(x, y, z, BLOCK_VINE_WEST, BLOCK_VINE_SOUTH) || !loaded(nx, nz)) return;
		beside = block_at(nx, y, nz);
		if (beside != BLOCK_AIR) {
			if (is_solid(beside) && block_suffocates(beside)) vine_set(x, y, z, walls | bit[d]); /* one more wall of this cell */
			return;
		}
		/* on along a wall it covers */
		for (k = 1; k <= 3; k += 2) {
			const int side = (d + k) & 3;
			if ((walls & bit[side]) && is_solid(block_at(nx + turn_x[side], y, nz + turn_z[side]))) { vine_set(nx, y, nz, bit[side]); return; }
		}
		/* or round the corner of that wall */
		for (k = 1; k <= 3; k += 2) {
			const int side = (d + k) & 3, cx = nx + turn_x[side], cz = nz + turn_z[side];
			if ((walls & bit[side]) && loaded(cx, cz) && block_at(cx, y, cz) == BLOCK_AIR && is_solid(block_at(x + turn_x[side], y, z + turn_z[side]))) { vine_set(cx, y, cz, bit[(d + 2) & 3]); return; }
		}
		if (y + 1 < CHUNK_HEIGHT && is_solid(block_at(nx, y + 1, nz))) vine_set(nx, y, nz, 0); /* or under a ceiling */
		return;
	}
	if (y > 1) {
		const int below = block_at(x, y - 1, z), take = rnd_int(16) & walls;
		if (below == BLOCK_AIR) {
			if (take) vine_set(x, y - 1, z, take);
		} else if (is_vine(below)) {
			const int had = vine_walls(below, x, y - 1, z);
			if ((had | take) != had) vine_set(x, y - 1, z, had | take);
		}
	}
}

/* BlockMushroom.canBlockStay */
static int mushroom_stays(int x, int y, int z)
{
	int below = block_at(x, y - 1, z), sky, lamp;
	if (below == BLOCK_MYCELIUM || below == BLOCK_PODZOL) return 1;
	sky = light_level_at(LIGHT_SKY, x, y, z);
	lamp = light_level_at(LIGHT_BLOCK, x, y, z);
	return is_opaque(below) && (sky > lamp ? sky : lamp) < 13;
}

/* BlockMushroom.updateTick: one tick in 25 it walks a few steps and sets another there. */
static void mushroom_tick(int block, int x, int y, int z)
{
	int nx, ny, nz, i;
	if (rnd_int(25) || crowded(x, y, z, block, block)) return;
	nx = x + rnd_int(3) - 1;
	ny = y + rnd_int(2) - rnd_int(2);
	nz = z + rnd_int(3) - 1;
	for (i = 0; i < 4; ++i) {
		if (block_at(nx, ny, nz) == BLOCK_AIR && mushroom_stays(nx, ny, nz)) { x = nx; y = ny; z = nz; }
		nx = x + rnd_int(3) - 1;
		ny = y + rnd_int(2) - rnd_int(2);
		nz = z + rnd_int(3) - 1;
	}
	if (loaded(nx, nz) && block_at(nx, ny, nz) == BLOCK_AIR && mushroom_stays(nx, ny, nz)) set_block(nx, ny, nz, block);
}

/* BlockIce: lamplight over 11 beside it turns it to water. Sunlight does nothing to it. */
static void ice_tick(int x, int y, int z)
{
	static const s8 step[6][3] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
	int i;
	for (i = 0; i < 6; ++i)
		if (light_level_at(LIGHT_BLOCK, x + step[i][0], y + step[i][1], z + step[i][2]) > 11) {
			set_block(x, y, z, in_nether() ? BLOCK_AIR : BLOCK_WATER_SOURCE);
			return;
		}
}

/* BlockRedstoneOre.func_150186_m: dust off every face that is open. */
void redstone_ore_sparkle(int x, int y, int z)
{
	int d;
	for (d = 0; d < 6; ++d) {
		static const s8 out[6][3] = { {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}, {1,0,0}, {-1,0,0} };
		f32 at[3];
		int k;
		if (is_opaque(block_at(x + out[d][0], y + out[d][1], z + out[d][2]))) continue;
		for (k = 0; k < 3; ++k) at[k] = out[d][k] > 0 ? 1.0625f : out[d][k] < 0 ? -0.0625f : (f32)(rnd() >> 8) / 16777216.0f;
		spawn_dust((f32)x + at[0], (f32)y + at[1], (f32)z + at[2], 0.0f, 0.0f, 0.0f);
	}
}

/* Struck, used or walked on, the ore throws dust and glows until a random tick puts it out. */
void redstone_ore_touched(int x, int y, int z)
{
	int b = block_at(x, y, z);
	if (b != BLOCK_REDSTONE_ORE && b != BLOCK_REDSTONE_ORE_LIT) return;
	redstone_ore_sparkle(x, y, z);
	if (b == BLOCK_REDSTONE_ORE) set_block(x, y, z, BLOCK_REDSTONE_ORE_LIT);
}

/*
 * Random ticks of what the land itself is made of: there is no list of these cells, so random ones are looked at, at the same rate.
 * They are taken as rows of 16, which lie side by side in memory: a row costs one read from main memory where 16 cells apart would cost 16.
 */
static void wild_ticks(f32 ticks)
{
	static f32 owed;
	static u8 wild[256];
	if (!wild[BLOCK_ICE]) {
		wild[BLOCK_ICE] = wild[BLOCK_SNOW_LAYER] = wild[BLOCK_VINE_WEST] = wild[BLOCK_VINE_EAST] = wild[BLOCK_VINE_NORTH] = wild[BLOCK_VINE_SOUTH] = 1;
		wild[BLOCK_SUGAR_CANE] = wild[BLOCK_CACTUS] = wild[BLOCK_RED_MUSHROOM] = wild[BLOCK_BROWN_MUSHROOM] = wild[CELL_EXT] = 1;
	}
	owed = fminf(owed + ticks * (f32)(CHUNK_PLAY_COUNT * CHUNK_HEIGHT * CHUNK_SIZE) * 3.0f / 4096.0f, 256.0f);
	while (owed >= 1.0f) {
		u32 r = rnd();
		const u32 nth = (r >> 16) % CHUNK_PLAY_COUNT; /* those in play come first in chunk_order */
		const WorldChunk *chunk = chunk_slots[chunk_order[nth]];
		int y = (int)(r >> 1) & (CHUNK_HEIGHT - 1), local_x = (int)(r >> 9) & (CHUNK_SIZE - 1), local_z;
		const u8 *row = chunk->blocks[local_x][y];
		owed -= 1.0f;
		if (nth >= (u32)chunk_order_count || chunk_far[chunk_order[nth]] || !chunk->valid || !chunk->mesh_ready || y > chunk->mesh_y_hi) continue;
		for (local_z = 0; local_z < CHUNK_SIZE; ++local_z) {
			int x, z, block = row[local_z];
			if (!wild[block]) continue;
			x = chunk->chunk_x * CHUNK_SIZE + local_x;
			z = chunk->chunk_z * CHUNK_SIZE + local_z;
			if (block == BLOCK_ICE) ice_tick(x, y, z);
			else if (block == BLOCK_SNOW_LAYER) {
				if (light_level_at(LIGHT_BLOCK, x, y, z) > 11) set_block(x, y, z, BLOCK_AIR);
			} else if (block == BLOCK_SUGAR_CANE || block == BLOCK_CACTUS) farm_wild_tick(block, x, y, z);
			else if (block == BLOCK_RED_MUSHROOM || block == BLOCK_BROWN_MUSHROOM) mushroom_tick(block, x, y, z);
			else if (block == CELL_EXT) {
				if (chunk_block(chunk, local_x, y, local_z) == BLOCK_REDSTONE_ORE_LIT) set_block(x, y, z, BLOCK_REDSTONE_ORE);
			} else vine_tick(block, x, y, z);
		}
	}
}

/* Random ticks come 3 in 4096 per cell and game tick, as in Minecraft. */
void blockticks_update(f32 ticks)
{
	static f32 leaf_owed, grass_owed;
	update_falling(ticks);
	wild_ticks(ticks);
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
				if ((here == BLOCK_GRASS || here == BLOCK_MYCELIUM) && is_opaque(above)) set_block(x, y, z, BLOCK_DIRT);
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

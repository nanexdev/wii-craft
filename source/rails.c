#include "rails.h"
#include "blockdata.h"
#include "blocks.h"
#include "gameplay.h"
#include "hand.h"
#include "items.h"
#include "lighting.h"
#include "redstone.h"
#include "sound.h"
#include "state.h"
#include "world.h"
#include "world_edit.h"
#include <string.h>

/* EntityMinecart's matrix: the offsets of the two ends of each shape */
static const s8 ends[10][2][3] = {
	{ { 0, 0, -1 }, { 0, 0, 1 } }, { { -1, 0, 0 }, { 1, 0, 0 } }, { { -1, -1, 0 }, { 1, 0, 0 } }, { { -1, 0, 0 }, { 1, -1, 0 } }, { { 0, 0, -1 }, { 0, -1, 1 } },
	{ { 0, -1, -1 }, { 0, 0, 1 } }, { { 0, 0, 1 }, { 1, 0, 0 } }, { { 0, 0, 1 }, { -1, 0, 0 } }, { { 0, 0, -1 }, { -1, 0, 0 } }, { { 0, 0, -1 }, { 1, 0, 0 } }
};

/* the four directions a rail can leave a cell: north, south, west, east */
static const int way_x[4] = { 0, 0, -1, 1 }, way_z[4] = { -1, 1, 0, 0 };

int is_rail(int b) { return b >= BLOCK_RAIL && b <= BLOCK_ACTIVATOR_RAIL; }

int rail_shape(int x, int y, int z) { int s = bdata_get(x, y, z) & RAIL_SHAPE; return s > 9 ? 0 : s; }

void rail_end(int shape, int end, int *dx, int *dy, int *dz)
{
	*dx = ends[shape][end][0];
	*dy = ends[shape][end][1];
	*dz = ends[shape][end][2];
}

/* The rail one step that way: level, a block up or a block down. */
static int rail_near(int x, int y, int z, int way, int *ry)
{
	int dy;
	for (dy = 0; dy < 3; ++dy) {
		int at = y + (dy == 0 ? 0 : dy == 1 ? 1 : -1);
		if (is_rail(block_at(x + way_x[way], at, z + way_z[way]))) { *ry = at; return 1; }
	}
	return 0;
}

static int leads(int shape, int way)
{
	int e;
	for (e = 0; e < 2; ++e)
		if (ends[shape][e][0] == way_x[way] && ends[shape][e][2] == way_z[way]) return 1;
	return 0;
}

/* The ways a rail is joined: an end of its shape with a rail there that leads back. */
static int joined(int x, int y, int z)
{
	int way, mask = 0, ry, shape = rail_shape(x, y, z);
	for (way = 0; way < 4; ++way)
		if (leads(shape, way) && rail_near(x, y, z, way, &ry) && leads(rail_shape(x + way_x[way], ry, z + way_z[way]), way ^ 1)) mask |= 1 << way;
	return mask;
}

static int bits(int m) { return (m & 1) + ((m >> 1) & 1) + ((m >> 2) & 1) + ((m >> 3) & 1); }

/* BlockRailBase.Rail: the shape for the ways it should join. flip picks the other corner at a junction, as power does. */
static int shape_for(int x, int y, int z, int block, int mask, int flip)
{
	int n = mask & 1, s = mask & 2, w = mask & 4, e = mask & 8, shape = -1, ry;
	if ((n || s) && !w && !e) shape = 0;
	if ((w || e) && !n && !s) shape = 1;
	if (block == BLOCK_RAIL) {
		if (s && e && !n && !w) shape = 6;
		if (s && w && !n && !e) shape = 7;
		if (n && w && !s && !e) shape = 8;
		if (n && e && !s && !w) shape = 9;
	}
	if (shape < 0) {
		if (n || s) shape = 0;
		if (w || e) shape = 1;
		if (block == BLOCK_RAIL) {
			if (flip) {
				if (s && e) shape = 6;
				if (w && s) shape = 7;
				if (e && n) shape = 9;
				if (n && w) shape = 8;
			} else {
				if (n && w) shape = 8;
				if (e && n) shape = 9;
				if (w && s) shape = 7;
				if (s && e) shape = 6;
			}
		}
	}
	if (shape < 0) shape = 0;
	if (shape == 0) {
		if (rail_near(x, y, z, 0, &ry) && ry == y + 1) shape = 4;
		else if (rail_near(x, y, z, 1, &ry) && ry == y + 1) shape = 5;
	} else if (shape == 1) {
		if (rail_near(x, y, z, 3, &ry) && ry == y + 1) shape = 2;
		else if (rail_near(x, y, z, 2, &ry) && ry == y + 1) shape = 3;
	}
	return shape;
}

static void set_shape(int x, int y, int z, int shape)
{
	int data = bdata_get(x, y, z);
	if ((data & RAIL_SHAPE) == shape) return;
	bdata_set(x, y, z, (u8)((data & ~RAIL_SHAPE) | shape));
	mark_neighbourhood_dirty(x, z);
}

/* Joins a rail just placed to the rails around that have an end free, and turns them to it. */
static void connect(int x, int y, int z, int facing)
{
	int way, ry, mask = 0, block = block_at(x, y, z);
	for (way = 0; way < 4; ++way) {
		if (!rail_near(x, y, z, way, &ry)) continue;
		if (bits(joined(x + way_x[way], ry, z + way_z[way])) < 2) mask |= 1 << way;
	}
	/* a lone rail lies the way the player looks */
	set_shape(x, y, z, mask ? shape_for(x, y, z, block, mask, powered_at(x, y, z)) : facing);
	for (way = 0; way < 4; ++way) {
		int nx = x + way_x[way], nz = z + way_z[way];
		if (!(mask & (1 << way)) || !leads(rail_shape(x, y, z), way) || !rail_near(x, y, z, way, &ry)) continue;
		set_shape(nx, ry, nz, shape_for(nx, ry, nz, block_at(nx, ry, nz), joined(nx, ry, nz) | (1 << (way ^ 1)), 0));
	}
}

/* BlockRailPowered.func_150058_a: power runs on along powered rails of the same kind for eight cells each way. */
static int fed(int x, int y, int z, int block, int end, int depth)
{
	int dx, dy, dz, ry, way, shape = rail_shape(x, y, z);
	if (depth >= 8) return 0;
	rail_end(shape, end, &dx, &dy, &dz);
	for (way = 0; way < 4; ++way)
		if (way_x[way] == dx && way_z[way] == dz) break;
	if (way == 4 || !rail_near(x, y, z, way, &ry) || block_at(x + dx, ry, z + dz) != block || !leads(rail_shape(x + dx, ry, z + dz), way ^ 1)) return 0;
	if (powered_at(x + dx, ry, z + dz)) return 1;
	{
		int next = rail_shape(x + dx, ry, z + dz), e;
		for (e = 0; e < 2; ++e)
			if (ends[next][e][0] != -dx || ends[next][e][2] != -dz) return fed(x + dx, ry, z + dz, block, e, depth + 1);
	}
	return 0;
}

void rail_react(int x, int y, int z)
{
	int block = block_at(x, y, z), data = bdata_get(x, y, z), on, way, ry;
	if (block == BLOCK_POWERED_RAIL || block == BLOCK_ACTIVATOR_RAIL) {
		on = powered_at(x, y, z) || fed(x, y, z, block, 0, 0) || fed(x, y, z, block, 1, 0);
		if (on != !!(data & RAIL_POWERED)) {
			bdata_set(x, y, z, (u8)(data ^ RAIL_POWERED));
			mark_neighbourhood_dirty(x, z);
			redstone_notify(x, y, z);
			for (way = 0; way < 4; ++way)
				if (rail_near(x, y, z, way, &ry)) redstone_notify(x + way_x[way], ry, z + way_z[way]);
		}
	} else if (block == BLOCK_RAIL) {
		/* a junction is switched by power */
		int mask = 0;
		for (way = 0; way < 4; ++way)
			if (rail_near(x, y, z, way, &ry) && leads(rail_shape(x + way_x[way], ry, z + way_z[way]), way ^ 1)) mask |= 1 << way;
		if (bits(mask) == 3) set_shape(x, y, z, shape_for(x, y, z, block, mask, powered_at(x, y, z)));
	}
}

int rail_supported(int x, int y, int z)
{
	int shape = rail_shape(x, y, z), below = block_at(x, y - 1, z);
	if (!is_opaque(below)) return 0;
	/* a rising rail leans on the block it climbs */
	if (shape == 2) return is_solid(block_at(x + 1, y, z));
	if (shape == 3) return is_solid(block_at(x - 1, y, z));
	if (shape == 4) return is_solid(block_at(x, y, z - 1));
	if (shape == 5) return is_solid(block_at(x, y, z + 1));
	return 1;
}

int rail_place(int block)
{
	int facing;
	if (!is_rail(block)) return 0;
	if (place_y <= 0 || place_y >= CHUNK_HEIGHT || !replaceable_block(block_at(place_x, place_y, place_z)) || is_rail(block_at(place_x, place_y, place_z)) || !is_opaque(block_at(place_x, place_y - 1, place_z))) return 1;
	facing = facing_to_player() >= 4 ? 1 : 0;
	bdata_set(place_x, place_y, place_z, (u8)facing);
	set_block(place_x, place_y, place_z, (BlockId)block);
	connect(place_x, place_y, place_z, facing);
	rail_react(place_x, place_y, place_z);
	mark_neighbourhood_dirty(place_x, place_z);
	sound_play_place(block);
	hand_swing();
	if (survival_active) consume_hand_item();
	return 1;
}

static void box(ModelBox *m, int x0, int y0, int z0, int x1, int y1, int z1, int tile)
{
	memset(m, 0, sizeof *m);
	m->min[0] = x0; m->min[1] = y0; m->min[2] = z0;
	m->max[0] = x1; m->max[1] = y1; m->max[2] = z1;
	m->tile[0] = m->tile[1] = m->tile[2] = (u16)tile;
}

/* A flat rail is one plate. A rising one is a stair of eight thin strips, which shows as a slope. */
int rail_boxes(int block, unsigned data, ModelBox *out)
{
	int shape = (int)(data & RAIL_SHAPE), on = (data & RAIL_POWERED) != 0, tile, i, along_x;
	if (shape > 9) shape = 0;
	along_x = shape == 1 || shape == 2 || shape == 3;
	if (block == BLOCK_RAIL) tile = shape >= 6 ? RAIL_CURVE_TILE + shape - 6 : RAIL_TILE + along_x;
	else tile = (block == BLOCK_POWERED_RAIL ? GOLDEN_RAIL_TILE : block == BLOCK_DETECTOR_RAIL ? DETECTOR_RAIL_TILE : ACTIVATOR_RAIL_TILE) + on * 2 + along_x;
	if (shape < 2 || shape >= 6) {
		box(out, 0, 0, 0, 16, 1, 16, tile);
		return 1;
	}
	for (i = 0; i < 8; ++i) {
		int y = i * 2;
		if (shape == 2) box(&out[i], i * 2, y, 0, i * 2 + 2, y + 2, 16, tile);
		else if (shape == 3) box(&out[i], 14 - i * 2, y, 0, 16 - i * 2, y + 2, 16, tile);
		else if (shape == 4) box(&out[i], 0, y, 14 - i * 2, 16, y + 2, 16 - i * 2, tile);
		else box(&out[i], 0, y, i * 2, 16, y + 2, i * 2 + 2, tile);
	}
	return 8;
}

#include "end.h"
#include "blocks.h"
#include "javarand.h"
#include "state.h"
#include "terrain.h"
#include "world.h"
#include "worldgen.h"

#define CELL 8 /* density nodes lie this far apart across, and half as far up */
#define CELL_Y 4
#define NODE_OF(at) ((at) >> 3)
#define NODES (CHUNK_SIZE / CELL + 1)
#define NODE_Y 18 /* of the game's 33: from the 19th up the fade to nothing outweighs any noise */
#define KEPT (NODE_Y - 1) /* the lowest node is never land and is not kept */
#define LIMIT_FREQ_XZ (684.412 * 2.0)
#define LIMIT_FREQ_Y 684.412
#define PICK_FREQ_XZ (LIMIT_FREQ_XZ / 80.0)
#define PICK_FREQ_Y (LIMIT_FREQ_Y / 160.0)
#define VOID_NODES 25 /* this many nodes from the middle the island term has reached its floor of -100, which no noise makes up for */
#define VOID_VALUE -100.0

static TerrainLoan loan;

/* A density column in the making, a part at a time, as in terrain.c. */
static struct {
	int nx, nz, parts;
	f64 pick[NODE_Y], min[NODE_Y], max[NODE_Y];
} work;

static void ensure_end(void)
{
	JavaRandom rand;
	if (!terrain_borrow(&loan)) return;
	work.parts = 0;
	jrand_set_seed(&rand, (u64)world_seed);
	octave_init(loan.min, &rand, 16);
	octave_init(loan.max, &rand, 16);
	octave_init(loan.main, &rand, 8);
	/* two more fields are drawn after these, whose noise the game works out and then does not use */
}

static int column_cached(int nx, int nz)
{
	const int slot = COL_SLOT(nx, nz);
	return loan.column_valid[slot] && loan.column_x[slot] == nx && loan.column_z[slot] == nz;
}

static int in_void(int nx, int nz) { return abs(nx) >= VOID_NODES || abs(nz) >= VOID_NODES || nx * nx + nz * nz >= VOID_NODES * VOID_NODES; }

static void column_store(int nx, int nz)
{
	const int slot = COL_SLOT(nx, nz);
	loan.column_x[slot] = nx;
	loan.column_z[slot] = nz;
	loan.column_valid[slot] = 1;
}

/* One field of noise for the column at work, or the last step: its density. */
static void column_part(void)
{
	int y, needed = 0;
	if (work.parts == 0) {
		octave_populate(loan.main, work.pick, work.nx, 0, work.nz, 1, NODE_Y, 1, PICK_FREQ_XZ, PICK_FREQ_Y, PICK_FREQ_XZ);
	} else {
		/* a limit no height of the column mixes in is left out: it costs 16 octaves */
		f64 *limit = work.parts == 1 ? work.min : work.max;
		for (y = 0; y < NODE_Y; ++y) {
			const f64 pick = (work.pick[y] / 10.0 + 1.0) / 2.0;
			if (work.parts == 1 ? !(pick > 1.0) : !(pick < 0.0)) needed = 1;
		}
		if (needed) octave_populate(work.parts == 1 ? loan.min : loan.max, limit, work.nx, 0, work.nz, 1, NODE_Y, 1, LIMIT_FREQ_XZ, LIMIT_FREQ_Y, LIMIT_FREQ_XZ);
		else memset(limit, 0, sizeof work.min);
	}
	if (++work.parts < 3) return;
	{
		f64 *out = loan.columns[COL_SLOT(work.nx, work.nz)];
		f32 island = 100.0f - (f32)sqrt((f64)((f32)work.nx * (f32)work.nx + (f32)work.nz * (f32)work.nz)) * 8.0f;
		if (island > 80.0f) island = 80.0f;
		if (island < -100.0f) island = -100.0f;
		for (y = 1; y < NODE_Y; ++y) {
			const f64 pick = (work.pick[y] / 10.0 + 1.0) / 2.0, low = work.min[y] / 512.0, high = work.max[y] / 512.0;
			f64 value = pick < 0.0 ? low : pick > 1.0 ? high : low + (high - low) * pick;
			value = value - 8.0 + (f64)island;
			if (y > 14) {
				const f64 fade = (f64)((f32)(y - 14) / 64.0f);
				value = value * (1.0 - fade) + -3000.0 * fade;
			}
			if (y < 8) {
				const f64 fade = (f64)((f32)(8 - y) / 7.0f);
				value = value * (1.0 - fade) + -30.0 * fade;
			}
			out[y - 1] = value;
		}
		column_store(work.nx, work.nz);
		work.parts = 0;
	}
}

/* Does a part of the first column missing from a square of nodes. 0 when none is. */
static int fill_nodes(int nx0, int nz0, int side)
{
	int i, j, y;
	ensure_end();
	for (i = 0; i < side; ++i)
		for (j = 0; j < side; ++j) {
			const int nx = nx0 + i, nz = nz0 + j;
			if (column_cached(nx, nz)) continue;
			if (in_void(nx, nz)) {
				f64 *out = loan.columns[COL_SLOT(nx, nz)];
				for (y = 0; y < KEPT; ++y) out[y] = VOID_VALUE;
				column_store(nx, nz);
				continue;
			}
			if (work.nx != nx || work.nz != nz) work.parts = 0;
			work.nx = nx;
			work.nz = nz;
			column_part();
			return 1;
		}
	return 0;
}

/* The nodes of the chunk and those its pillars look at: the ground under one may reach four blocks past the chunk on one side and twelve on the other. */
int end_prefetch_step(int chunk_x, int chunk_z)
{
	return fill_nodes(chunk_x * 2 - 2, chunk_z * 2 - 2, 7);
}

/* The blocks between two rows of nodes along x. Cells between eight nodes of the void are left as they are. */
static void fill_half(WorldChunk *chunk, int i)
{
	int j, k, dx, dy, dz;
	while (fill_nodes(chunk->chunk_x * 2, chunk->chunk_z * 2, NODES)) {} /* there already, but for a table lost since */
	for (j = 0; j < NODES - 1; ++j) {
		const f64 *near_a = loan.columns[COL_SLOT(chunk->chunk_x * 2 + i, chunk->chunk_z * 2 + j)], *near_b = loan.columns[COL_SLOT(chunk->chunk_x * 2 + i, chunk->chunk_z * 2 + j + 1)];
		const f64 *far_a = loan.columns[COL_SLOT(chunk->chunk_x * 2 + i + 1, chunk->chunk_z * 2 + j)], *far_b = loan.columns[COL_SLOT(chunk->chunk_x * 2 + i + 1, chunk->chunk_z * 2 + j + 1)];
		for (k = 0; k < KEPT - 1; ++k) {
			f64 a = near_a[k], b = near_b[k], c = far_a[k], d = far_b[k];
			const f64 a1 = near_a[k + 1], b1 = near_b[k + 1], c1 = far_a[k + 1], d1 = far_b[k + 1];
			const int land = (a > 0.0) + (b > 0.0) + (c > 0.0) + (d > 0.0) + (a1 > 0.0) + (b1 > 0.0) + (c1 > 0.0) + (d1 > 0.0), y0 = (k + 1) * CELL_Y;
			if (!land) continue;
			if (land == 8) {
				for (dx = 0; dx < CELL; ++dx)
					for (dy = 0; dy < CELL_Y; ++dy) memset(&chunk->blocks[i * CELL + dx][y0 + dy][j * CELL], BLOCK_END_STONE, CELL);
				continue;
			}
			{
				const f64 step_a = (a1 - a) * 0.25, step_b = (b1 - b) * 0.25, step_c = (c1 - c) * 0.25, step_d = (d1 - d) * 0.25;
				for (dy = 0; dy < CELL_Y; ++dy) {
					const f64 step_near = (c - a) * 0.125, step_far = (d - b) * 0.125;
					f64 near = a, far = b;
					for (dx = 0; dx < CELL; ++dx) {
						const f64 step = (far - near) * 0.125;
						f64 value = near;
						u8 *row = &chunk->blocks[i * CELL + dx][y0 + dy][j * CELL];
						for (dz = 0; dz < CELL; ++dz) {
							if (value > 0.0) row[dz] = BLOCK_END_STONE;
							value += step;
						}
						near += step_near;
						far += step_far;
					}
					a += step_a;
					b += step_b;
					c += step_c;
					d += step_d;
				}
			}
		}
	}
}

int end_terrain_step(WorldChunk *chunk)
{
	const int step = chunk->terrain_cursor++;
	ensure_end();
	if (step == 0) {
		memset(chunk->blocks, BLOCK_AIR, sizeof chunk->blocks);
		memset(chunk->biome, BIOME_SKY, sizeof chunk->biome);
		return 1;
	}
	fill_half(chunk, step - 1);
	return step < 2;
}

/* ---- pillars, WorldGenSpikes ---- */

/* Whether the terrain has land at a cell, from the density alone: every chunk a pillar reaches must come to the same answer, whichever neighbours are there. */
static int is_land(int x, int y, int z)
{
	const int nx = NODE_OF(x), nz = NODE_OF(z), k = y / CELL_Y - 1;
	const f64 fx = (f64)(x - nx * CELL) * 0.125, fy = (f64)(y & (CELL_Y - 1)) * 0.25, fz = (f64)(z - nz * CELL) * 0.125;
	f64 at[2][2];
	int i, j;
	if (k < 0 || k >= KEPT - 1) return 0;
	for (i = 0; i < 2; ++i)
		for (j = 0; j < 2; ++j) {
			const f64 *column = loan.columns[COL_SLOT(nx + i, nz + j)];
			at[i][j] = column[k] + (column[k + 1] - column[k]) * fy;
		}
	at[0][0] += (at[1][0] - at[0][0]) * fx;
	at[0][1] += (at[1][1] - at[0][1]) * fx;
	return at[0][0] + (at[0][1] - at[0][0]) * fz > 0.0;
}

int end_far_void(int chunk_x, int chunk_z)
{
	const int nx = clamp_int(0, chunk_x * 2 - 4, chunk_x * 2 + 6), nz = clamp_int(0, chunk_z * 2 - 4, chunk_z * 2 + 6);
	return nx * nx + nz * nz >= (VOID_NODES + 1) * (VOID_NODES + 1);
}

int end_far_column(f32 x, f32 z, f32 *top, f32 *bottom)
{
	const int nx = NODE_OF(floor_to_int(x)), nz = NODE_OF(floor_to_int(z));
	const f32 fx = (x - (f32)(nx * CELL)) / CELL, fz = (z - (f32)(nz * CELL)) / CELL;
	const f64 *a = loan.columns[COL_SLOT(nx, nz)], *b = loan.columns[COL_SLOT(nx, nz + 1)], *c = loan.columns[COL_SLOT(nx + 1, nz)], *d = loan.columns[COL_SLOT(nx + 1, nz + 1)];
	const f32 wa = (1.0f - fx) * (1.0f - fz), wb = (1.0f - fx) * fz, wc = fx * (1.0f - fz), wd = fx * fz;
	f32 before = -1.0f;
	int k, found = 0;
	if (in_void(nx, nz) && in_void(nx + 1, nz) && in_void(nx, nz + 1) && in_void(nx + 1, nz + 1)) return 0;
	for (k = 0; k < KEPT; ++k) {
		const f32 value = (f32)a[k] * wa + (f32)b[k] * wb + (f32)c[k] * wc + (f32)d[k] * wd;
		if (value > 0.0f) {
			if (!found) *bottom = ((f32)(k + 1) - (k ? value / (value - before) : 0.0f)) * CELL_Y;
			found = 1;
			*top = (f32)((k + 1) * CELL_Y);
		} else if (before > 0.0f) *top = ((f32)k + before / (before - value)) * CELL_Y;
		before = value;
	}
	return found;
}

int end_pillar(int chunk_x, int chunk_z, EndPillar *out)
{
	const u32 a = noise_hash(chunk_x * 5 + 6 * 104729, chunk_z * 3 + 6 * 7919), b = noise_hash(chunk_x * 7 + 7 * 104729, chunk_z * 11 + 7 * 7919);
	int x, y, z, dx, dz, r;
	if ((a >> 8) % 5u) return 0;
	x = chunk_x * CHUNK_SIZE + 8 + (int)(b >> 28);
	z = chunk_z * CHUNK_SIZE + 8 + (int)(b >> 24 & 15);
	if (x * x + z * z >= VOID_NODES * CELL * VOID_NODES * CELL) return 0;
	r = 1 + (int)(b >> 20 & 3);
	while (fill_nodes(NODE_OF(x - r), NODE_OF(z - r), 3)) {} /* there already as a rule, see end_prefetch_step */
	for (y = KEPT * CELL_Y + CELL_Y - 1; y > 0 && !is_land(x, y, z); --y) {}
	if (y <= 0) return 0;
	for (dx = -r; dx <= r; ++dx)
		for (dz = -r; dz <= r; ++dz)
			if (dx * dx + dz * dz <= r * r + 1 && !is_land(x + dx, y, z + dz)) return 0;
	out->x = x;
	out->y = y + 1;
	out->z = z;
	out->height = 6 + (int)(b >> 15 & 31);
	out->radius = r;
	return 1;
}

/* Obsidian with bedrock let into the top, and on that the fire the crystal keeps burning (EntityEnderCrystal.onUpdate). */
static void place_pillar(WorldChunk *chunk, const EndPillar *p)
{
	const int r = p->radius, base_x = chunk->chunk_x * CHUNK_SIZE, base_z = chunk->chunk_z * CHUNK_SIZE;
	int dx, dz, y;
	for (dx = -r; dx <= r; ++dx)
		for (dz = -r; dz <= r; ++dz) {
			const int x = p->x + dx - base_x, z = p->z + dz - base_z;
			if ((unsigned)x >= CHUNK_SIZE || (unsigned)z >= CHUNK_SIZE || dx * dx + dz * dz > r * r + 1) continue;
			for (y = p->y; y < p->y + p->height; ++y) chunk->blocks[x][y][z] = BLOCK_OBSIDIAN;
			if (dx || dz) continue;
			chunk->blocks[x][y][z] = BLOCK_BEDROCK;
			chunk->blocks[x][y + 1][z] = BLOCK_FIRE;
		}
}

int end_decorate_step(WorldChunk *chunk)
{
	const int step = chunk->decorate_cursor++;
	EndPillar p;
	if (step == END_SOURCES) {
		apply_block_edits(chunk);
		return 0;
	}
	ensure_end();
	if (end_pillar(chunk->chunk_x - (step & 1), chunk->chunk_z - (step >> 1), &p)) place_pillar(chunk, &p);
	return 1;
}

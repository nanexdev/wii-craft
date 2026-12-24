#include "nether.h"
#include "blocks.h"
#include "caves.h"
#include "javarand.h"
#include "lighting.h"
#include "state.h"
#include "terrain.h"
#include "world.h"
#include "worldgen.h"

#define NODE_Y 17 /* density nodes up a column, 8 blocks apart */
#define NODES 5 /* and across a chunk, 4 blocks apart */
#define LIMIT_FREQ 684.412
#define PICK_FREQ_XZ (684.412 / 80.0)
#define LIMIT_FREQ_Y 2053.236
#define PICK_FREQ_Y (2053.236 / 60.0)

static TerrainLoan loan;
static f64 shape[NODE_Y]; /* what each height adds: nothing in the middle, rock towards the floor and the roof */
static u64 skip_mult, skip_add; /* the stream moved on by the draws of the 118 heights where bedrock cannot be */
#define PLAIN_LOW 5
#define PLAIN_HIGH 122
#define BEACH_LOW 60 /* heights of soul sand and gravel */
#define BEACH_HIGH 65
#define PLAIN_DRAWS (2 * (PLAIN_HIGH - PLAIN_LOW + 1))

/* A density column in the making, a part at a time, as in terrain.c. */
static struct {
	int nx, nz, parts;
	f64 pick[NODE_Y], min[NODE_Y], max[NODE_Y];
} work;

static void ensure_nether(void)
{
	JavaRandom rand;
	int y;
	if (!terrain_borrow(&loan)) return;
	work.parts = 0;
	jrand_set_seed(&rand, (u64)world_seed);
	octave_init(loan.min, &rand, 16);
	octave_init(loan.max, &rand, 16);
	octave_init(loan.main, &rand, 8);
	octave_init(loan.patches, &rand, 4);
	octave_init(loan.depth, &rand, 4);
	for (y = 0; y < NODE_Y; ++y) {
		f64 from_edge = (f64)(y > NODE_Y / 2 ? NODE_Y - 1 - y : y);
		shape[y] = cos((f64)y * 3.14159265358979323846 * 6.0 / (f64)NODE_Y) * 2.0;
		if (from_edge < 4.0) {
			from_edge = 4.0 - from_edge;
			shape[y] -= from_edge * from_edge * from_edge * 10.0;
		}
	}
	skip_mult = 1;
	skip_add = 0;
	for (y = 0; y < PLAIN_DRAWS; ++y) {
		skip_mult = skip_mult * JRAND_MULT & JRAND_MASK;
		skip_add = (skip_add * JRAND_MULT + JRAND_ADD) & JRAND_MASK;
	}
}

static int column_cached(int nx, int nz)
{
	const int slot = COL_SLOT(nx, nz);
	return loan.column_valid[slot] && loan.column_x[slot] == nx && loan.column_z[slot] == nz ? slot : -1;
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
		if (needed) octave_populate(work.parts == 1 ? loan.min : loan.max, limit, work.nx, 0, work.nz, 1, NODE_Y, 1, LIMIT_FREQ, LIMIT_FREQ_Y, LIMIT_FREQ);
		else memset(limit, 0, sizeof work.min);
	}
	if (++work.parts < 3) return;
	{
		const int slot = COL_SLOT(work.nx, work.nz);
		for (y = 0; y < NODE_Y; ++y) {
			const f64 pick = (work.pick[y] / 10.0 + 1.0) / 2.0, low = work.min[y] / 512.0, high = work.max[y] / 512.0;
			f64 value = pick < 0.0 ? low : pick > 1.0 ? high : low + (high - low) * pick;
			value -= shape[y];
			if (y > NODE_Y - 4) {
				const f64 fade = (f64)((f32)(y - (NODE_Y - 4)) / 3.0f);
				value = value * (1.0 - fade) + -10.0 * fade;
			}
			loan.columns[slot][y] = value;
		}
		loan.column_x[slot] = work.nx;
		loan.column_z[slot] = work.nz;
		loan.column_valid[slot] = 1;
		work.parts = 0;
	}
}

int nether_prefetch_step(int chunk_x, int chunk_z)
{
	int i, j;
	ensure_nether();
	for (i = 0; i < NODES; ++i)
		for (j = 0; j < NODES; ++j) {
			const int nx = chunk_x * 4 + i, nz = chunk_z * 4 + j;
			if (column_cached(nx, nz) >= 0) continue;
			if (work.nx != nx || work.nz != nz) work.parts = 0;
			work.nx = nx;
			work.nz = nz;
			column_part();
			return 1;
		}
	return 0;
}

/* The blocks between two rows of nodes along x. Most cells between eight nodes are all rock or all open, and those are written whole. */
static void fill_quarter(WorldChunk *chunk, int i)
{
	const f64 *at[2][NODES];
	int j, k, dx, dy, dz;
	while (nether_prefetch_step(chunk->chunk_x, chunk->chunk_z)) {} /* there already, but for a table lost since */
	for (j = 0; j < NODES; ++j)
		for (k = 0; k < 2; ++k) at[k][j] = loan.columns[COL_SLOT(chunk->chunk_x * 4 + i + k, chunk->chunk_z * 4 + j)];
	for (j = 0; j < NODES - 1; ++j)
		for (k = 0; k < NODE_Y - 1; ++k) {
			const u8 open = k * 8 < NETHER_SEA ? BLOCK_LAVA_SOURCE : BLOCK_AIR;
			f64 a = at[0][j][k], b = at[0][j + 1][k], c = at[1][j][k], d = at[1][j + 1][k];
			const f64 a1 = at[0][j][k + 1], b1 = at[0][j + 1][k + 1], c1 = at[1][j][k + 1], d1 = at[1][j + 1][k + 1];
			const int rock = (a > 0.0) + (b > 0.0) + (c > 0.0) + (d > 0.0) + (a1 > 0.0) + (b1 > 0.0) + (c1 > 0.0) + (d1 > 0.0);
			if (rock == 0 || rock == 8) {
				const u8 block = rock ? BLOCK_NETHERRACK : open;
				for (dx = 0; dx < 4; ++dx)
					for (dy = 0; dy < 8; ++dy) memset(&chunk->blocks[i * 4 + dx][k * 8 + dy][j * 4], block, 4);
				continue;
			}
			{
				const f64 step_a = (a1 - a) * 0.125, step_b = (b1 - b) * 0.125, step_c = (c1 - c) * 0.125, step_d = (d1 - d) * 0.125;
				for (dy = 0; dy < 8; ++dy) {
					const f64 step_near = (c - a) * 0.25, step_far = (d - b) * 0.25;
					f64 near = a, far = b;
					for (dx = 0; dx < 4; ++dx) {
						const f64 step = (far - near) * 0.25;
						f64 value = near;
						u8 *row = &chunk->blocks[i * 4 + dx][k * 8 + dy][j * 4];
						for (dz = 0; dz < 4; ++dz) {
							row[dz] = value > 0.0 ? BLOCK_NETHERRACK : open;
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

/* ChunkProviderHell.replaceBiomeBlocks for one column: bedrock at both ends, and beaches of soul sand and gravel about the lava's height. */
static void surface_column(WorldChunk *chunk, int x, int z, JavaRandom *rand)
{
	const int at = x * CHUNK_SIZE + z;
	const int soul = chunk->nether_noise[0][at] + jrand_next_double(rand) * 0.2 > 0.0;
	const int gravel = chunk->nether_noise[1][at] + jrand_next_double(rand) * 0.2 > 0.0;
	const int depth = (int)(chunk->nether_noise[2][at] / 3.0 + 3.0 + jrand_next_double(rand) * 0.25);
	u8 *cell = &chunk->blocks[x][CHUNK_HEIGHT - 1][z];
	u8 top = BLOCK_NETHERRACK, filler = BLOCK_NETHERRACK;
	int run = -1, y;
	for (y = CHUNK_HEIGHT - 1; y >= 0; --y, cell -= CHUNK_SIZE) {
		if (y > PLAIN_HIGH || y < PLAIN_LOW) {
			if (y >= 127 - jrand_next_int(rand, 5) || y <= jrand_next_int(rand, 5)) {
				*cell = BLOCK_BEDROCK;
				continue;
			}
		} else if (y == PLAIN_HIGH) {
			rand->seed = (rand->seed * skip_mult + skip_add) & JRAND_MASK;
			if (depth > 0) {
				/* down to the beaches there is only rock to put where rock is. What matters there is whether they begin under air */
				run = chunk->blocks[x][BEACH_HIGH + 1][z] == BLOCK_AIR ? -1 : 0;
				y = BEACH_HIGH;
				cell = &chunk->blocks[x][y][z];
			}
		} else if (y == BEACH_LOW - 1 && depth > 0 && top == BLOCK_NETHERRACK && filler == BLOCK_NETHERRACK) {
			y = PLAIN_LOW; /* and with none of them below neither */
			cell = &chunk->blocks[x][y][z];
			continue;
		}
		if (*cell == BLOCK_AIR) {
			run = -1;
			continue;
		}
		if (*cell != BLOCK_NETHERRACK) continue;
		if (run == -1) {
			if (depth <= 0) {
				top = BLOCK_AIR;
				filler = BLOCK_NETHERRACK;
			} else if (y >= BEACH_LOW && y <= BEACH_HIGH) {
				top = gravel ? BLOCK_GRAVEL : BLOCK_NETHERRACK;
				filler = BLOCK_NETHERRACK;
				if (soul) top = filler = BLOCK_SOUL_SAND;
			}
			if (y < 64 && top == BLOCK_AIR) top = BLOCK_LAVA_SOURCE;
			run = depth;
			*cell = y >= 63 ? top : filler;
		} else if (run > 0) {
			--run;
			*cell = filler;
		}
	}
}

#define FILL_STEPS 4
#define NOISE_STEPS 3

int nether_terrain_step(WorldChunk *chunk)
{
	const int step = chunk->terrain_cursor++;
	ensure_nether();
	if (step < FILL_STEPS) {
		fill_quarter(chunk, step);
		return 1;
	}
	if (step < FILL_STEPS + NOISE_STEPS) {
		const f64 fine = 0.03125, wide = 0.0625;
		const int x = chunk->chunk_x * CHUNK_SIZE, z = chunk->chunk_z * CHUNK_SIZE, field = step - FILL_STEPS;
		if (field == 0) octave_populate(loan.patches, chunk->nether_noise[0], x, z, 0, 16, 16, 1, fine, fine, 1.0);
		else if (field == 1) octave_populate(loan.patches, chunk->nether_noise[1], x, 109, z, 16, 1, 16, fine, 1.0, fine);
		else octave_populate(loan.depth, chunk->nether_noise[2], x, z, 0, 16, 16, 1, wide, wide, wide);
		return 1;
	}
	{
		const int z = step - FILL_STEPS - NOISE_STEPS;
		JavaRandom rand;
		int x;
		if (z == 0) {
			jrand_set_seed(&rand, (u64)((s64)chunk->chunk_x * 341873128712LL + (s64)chunk->chunk_z * 132897987541LL));
			memset(chunk->biome, BIOME_HELL, sizeof chunk->biome);
		} else rand.seed = chunk->nether_seed;
		for (x = 0; x < CHUNK_SIZE; ++x) surface_column(chunk, x, z, &rand);
		chunk->nether_seed = rand.seed;
		return z < CHUNK_SIZE - 1;
	}
}

void nether_snapshot(WorldChunk *chunk)
{
	const u32 rock4 = BLOCK_NETHERRACK * 0x01010101u;
	int x, y, w, k;
	for (x = 0; x < CHUNK_SIZE; ++x)
		for (y = 0; y < CHUNK_HEIGHT; ++y) {
			u32 open = 0, rock = 0;
			for (w = 0; w < 4; ++w) {
				u32 cells;
				memcpy(&cells, &chunk->blocks[x][y][w * 4], 4);
				if (cells == rock4) rock |= 0xFu << (w * 4);
				else if (!cells) open |= 0xFu << (w * 4);
				else for (k = 0; k < 4; ++k) {
					const u8 cell = chunk->blocks[x][y][w * 4 + k];
					if (cell == BLOCK_AIR) open |= 1u << (w * 4 + k);
					else if (cell == BLOCK_NETHERRACK) rock |= 1u << (w * 4 + k);
				}
			}
			chunk->bare_open[x][y] = (u16)open;
			chunk->bare_rock[x][y] = (u16)rock;
		}
}

/*
 * ---- decorations ----
 *
 * As in the game a chunk decorates the square of four chunks from itself on, its features centred on their middle. So what lies in a chunk comes
 * from four sources, itself and the ones before it along x, z and both, and each chunk replays all four and writes its own cells. A feature reads
 * only the bare terrain, so every chunk it reaches works out the same one.
 */
#define SOURCES 4

/* The bare terrain of a source's square, in cells from its first. */
typedef struct {
	const WorldChunk *part[2][2];
	int out_x, out_z; /* where the chunk being decorated begins */
	u32 random;
} Square;

static const WorldChunk *bare_chunk(int chunk_x, int chunk_z)
{
	const WorldChunk *chunk = find_loaded_chunk(chunk_x, chunk_z);
	return chunk && chunk->carve_ready ? chunk : NULL;
}

static void open_square(Square *s, const WorldChunk *chunk, int source, u32 salt)
{
	const int sx = chunk->chunk_x - (source & 1), sz = chunk->chunk_z - (source >> 1);
	int i, j;
	for (i = 0; i < 2; ++i)
		for (j = 0; j < 2; ++j) s->part[i][j] = bare_chunk(sx + i, sz + j);
	s->out_x = (source & 1) * CHUNK_SIZE;
	s->out_z = (source >> 1) * CHUNK_SIZE;
	s->random = noise_hash(sx * 5 + (int)salt * 104729, sz * 3 + (int)salt * 7919) | 1u;
}

static inline u32 draw(Square *s)
{
	u32 v = s->random;
	v ^= v << 13;
	v ^= v >> 17;
	v ^= v << 5;
	s->random = v;
	return v * 0x9E3779B1u;
}

static inline int roll(Square *s, int bound) { return (int)((u64)draw(s) * (u32)bound >> 32); }

/* What a chunk that is not there counts as is up to the caller. */
static inline int is_open(const Square *s, int x, int y, int z, int missing)
{
	const WorldChunk *part = s->part[x >> 4][z >> 4];
	return part ? part->bare_open[x & 15][y] >> (z & 15) & 1 : missing;
}

static inline int is_rock(const Square *s, int x, int y, int z)
{
	const WorldChunk *part = s->part[x >> 4][z >> 4];
	return part ? part->bare_rock[x & 15][y] >> (z & 15) & 1 : 0;
}

/* Whether something reaching so far from a centre comes into the chunk being decorated. */
static int reaches(const Square *s, int x, int z, int far)
{
	return x + far >= s->out_x && x - far < s->out_x + CHUNK_SIZE && z + far >= s->out_z && z - far < s->out_z + CHUNK_SIZE;
}

/* The cell of the chunk, or NULL outside it. */
static u8 *own_cell(const Square *s, WorldChunk *chunk, int x, int y, int z)
{
	x -= s->out_x;
	z -= s->out_z;
	return (unsigned)x < CHUNK_SIZE && (unsigned)z < CHUNK_SIZE ? &chunk->blocks[x][y][z] : NULL;
}

/* A step beside a cell: two to each side of a chunk are never needed, as features keep to their square. */
static int inside_square(int x, int z) { return (unsigned)x < 2 * CHUNK_SIZE && (unsigned)z < 2 * CHUNK_SIZE; }

/*
 * WorldGenHellLava run to its end: the game lets the lava of a new spring flow at once. Cells are taken in the order they are reached, each going
 * down when it can and else sideways towards the nearest drop, at the levels world_edit.c would give them, so nothing moves when the chunk is live.
 */
#define FLOW_MAX 384
typedef struct { u8 x, y, z, amount; } FlowCell;
static FlowCell flow[FLOW_MAX];
static int flow_count;
static u32 flow_seen[2 * CHUNK_SIZE][CHUNK_HEIGHT]; /* by x and y, a bit per z; only the rows of flow[] are ever set */

static int flow_free(const Square *s, int x, int y, int z) { return y >= 0 && inside_square(x, z) && is_open(s, x, y, z, 0); }
static int flow_solid(const Square *s, int x, int y, int z)
{
	/* neither open nor lava: the lava sea takes a fall in */
	const WorldChunk *part;
	if (y < 0 || !inside_square(x, z)) return 1;
	part = s->part[x >> 4][z >> 4];
	if (!part) return 1;
	return !(part->bare_open[x & 15][y] >> (z & 15) & 1) && (part->bare_rock[x & 15][y] >> (z & 15) & 1 || y >= NETHER_SEA || y < PLAIN_LOW);
}

static void flow_add(int x, int y, int z, int amount)
{
	if (flow_count == FLOW_MAX || flow_seen[x][y] >> z & 1) return;
	flow_seen[x][y] |= 1u << z;
	flow[flow_count++] = (FlowCell){ (u8)x, (u8)y, (u8)z, (u8)amount };
}

static const s8 beside[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };

static int slope(const Square *s, int x, int y, int z, int from, int depth)
{
	int best = 1000, k;
	for (k = 0; k < 4; ++k) {
		const int nx = x + beside[k][0], nz = z + beside[k][1];
		int far;
		if (k == from || !flow_free(s, nx, y, nz)) continue;
		if (!flow_solid(s, nx, y - 1, nz)) return depth;
		if (depth >= fluid_slope_search[FLUID_LAVA]) continue;
		far = slope(s, nx, y, nz, k ^ 1, depth + 1);
		if (far < best) best = far;
	}
	return best;
}

static void run_spring(const Square *s, WorldChunk *chunk, int x, int y, int z)
{
	int i, k;
	flow_count = 0;
	flow_add(x, y, z, 8);
	for (i = 0; i < flow_count; ++i) {
		const FlowCell c = flow[i];
		int cost[4], best = 1000;
		if (flow_free(s, c.x, c.y - 1, c.z)) {
			flow_add(c.x, c.y - 1, c.z, flow_solid(s, c.x, c.y - 2, c.z) ? 7 : 1);
			if (c.amount < 8) continue;
		} else if (c.amount < 8 && !flow_solid(s, c.x, c.y - 1, c.z)) continue;
		if (c.amount - NETHER_LAVA_DROP <= 0) continue;
		for (k = 0; k < 4; ++k) {
			const int nx = c.x + beside[k][0], nz = c.z + beside[k][1];
			cost[k] = !flow_free(s, nx, c.y, nz) ? 1000 : !flow_solid(s, nx, c.y - 1, nz) ? 0 : slope(s, nx, c.y, nz, k ^ 1, 1);
			if (cost[k] < best) best = cost[k];
		}
		for (k = 0; k < 4; ++k) {
			const int nx = c.x + beside[k][0], nz = c.z + beside[k][1];
			if (cost[k] == best && flow_free(s, nx, c.y, nz)) flow_add(nx, c.y, nz, c.amount - NETHER_LAVA_DROP);
		}
	}
	for (i = 0; i < flow_count; ++i) {
		u8 *cell = own_cell(s, chunk, flow[i].x, flow[i].y, flow[i].z);
		flow_seen[flow[i].x][flow[i].y] = 0;
		if (cell && (i == 0 || *cell == BLOCK_AIR)) *cell = fluid_for_amount(FLUID_LAVA, flow[i].amount);
	}
}

/* A spring in the wall: netherrack above and on four sides of five, open on the last. */
static void springs(WorldChunk *chunk, int source)
{
	Square s;
	int i, k;
	open_square(&s, chunk, source, 1);
	for (i = 0; i < 8; ++i) {
		const int x = 8 + roll(&s, 16), y = roll(&s, 120) + 4, z = 8 + roll(&s, 16);
		int rock, open;
		if (!is_rock(&s, x, y + 1, z) || !(is_rock(&s, x, y, z) || is_open(&s, x, y, z, 0))) continue;
		rock = is_rock(&s, x, y - 1, z);
		open = is_open(&s, x, y - 1, z, 0);
		for (k = 0; k < 4; ++k) {
			rock += is_rock(&s, x + beside[k][0], y, z + beside[k][1]);
			open += is_open(&s, x + beside[k][0], y, z + beside[k][1], 0);
		}
		if (rock == 4 && open == 1) run_spring(&s, chunk, x, y, z);
	}
}

/* Lava shut in on all sides, found only by digging. */
static void hidden_springs(WorldChunk *chunk)
{
	Square s;
	int i, k;
	open_square(&s, chunk, 0, 2);
	for (i = 0; i < 16; ++i) {
		const int x = roll(&s, 16), y = roll(&s, 108) + 10, z = roll(&s, 16);
		int rock = is_rock(&s, x, y - 1, z);
		if (chunk->blocks[x][y][z] != BLOCK_NETHERRACK || !is_rock(&s, x, y + 1, z)) continue;
		for (k = 0; k < 4; ++k) {
			const int nx = x + beside[k][0], nz = z + beside[k][1];
			const WorldChunk *before;
			if (nx >= 0 && nz >= 0) {
				rock += is_rock(&s, nx, y, nz);
				continue;
			}
			before = bare_chunk(chunk->chunk_x - (nx < 0), chunk->chunk_z - (nz < 0));
			if (before) rock += before->bare_rock[nx & 15][y] >> (nz & 15) & 1;
		}
		if (rock == 5) chunk->blocks[x][y][z] = BLOCK_LAVA_SOURCE;
	}
}

/* Tries of WorldGenFire and WorldGenFlowers: 64 about a centre, up to 7 to each side and 3 up or down. */
static void scatter(Square *s, WorldChunk *chunk, int x, int y, int z, int block)
{
	int i;
	if (!reaches(s, x, z, 7)) return;
	for (i = 0; i < 64; ++i) {
		const u32 r = draw(s);
		const int tx = x + (int)(r >> 29) - (int)(r >> 26 & 7) - s->out_x, tz = z + (int)(r >> 23 & 7) - (int)(r >> 20 & 7) - s->out_z;
		const int ty = y + (int)(r >> 18 & 3) - (int)(r >> 16 & 3);
		int below;
		if ((unsigned)tx >= CHUNK_SIZE || (unsigned)tz >= CHUNK_SIZE || ty < 1 || ty >= CHUNK_HEIGHT || chunk->blocks[tx][ty][tz] != BLOCK_AIR) continue;
		below = chunk->blocks[tx][ty - 1][tz];
		if (block == BLOCK_FIRE ? below == BLOCK_NETHERRACK : ty > NETHER_SEA + 2 && (below == BLOCK_NETHERRACK || below == BLOCK_SOUL_SAND || below == BLOCK_GRAVEL)) /* mushrooms: not in the glare of the lava */
			chunk->blocks[tx][ty][tz] = (u8)block;
	}
}

static void fires(WorldChunk *chunk, int source)
{
	Square s;
	int i, count;
	open_square(&s, chunk, source, 3);
	count = roll(&s, roll(&s, 10) + 1) + 1;
	for (i = 0; i < count; ++i) {
		const int x = 8 + roll(&s, 16), y = roll(&s, 120) + 4, z = 8 + roll(&s, 16);
		scatter(&s, chunk, x, y, z, BLOCK_FIRE);
	}
}

static void mushrooms(WorldChunk *chunk, int source)
{
	Square s;
	int i;
	open_square(&s, chunk, source, 4);
	for (i = 0; i < 2; ++i) {
		const int x = 8 + roll(&s, 16), y = roll(&s, 128), z = 8 + roll(&s, 16);
		scatter(&s, chunk, x, y, z, i ? BLOCK_RED_MUSHROOM : BLOCK_BROWN_MUSHROOM);
	}
}

/*
 * WorldGenGlowStone1 and 2: from a cell under netherrack, 1500 tries in the box of 15 by 12 by 15 below it, each taking when just one of its six
 * neighbours glows. Grown in a box of its own, a row of cells to a word, and then written where the chunk has room.
 *
 * Terrain that is not there yet counts as open. late is 1 when such terrain has come since: the blobs that hang from it are the ones to add.
 */
#define BLOB_REACH 7
#define BLOB_DEEP 12

static int blob_write(const Square *s, WorldChunk *chunk, int x, int y, int z, int late)
{
	const int chunk_x = chunk->chunk_x * CHUNK_SIZE, chunk_z = chunk->chunk_z * CHUNK_SIZE;
	u8 *cell = own_cell(s, chunk, x, y, z);
	if (!cell || *cell != BLOCK_AIR) return 0;
	x -= s->out_x;
	z -= s->out_z;
	if (late) {
		if (block_edited(chunk_x + x, y, chunk_z + z)) return 0;
		*cell = BLOCK_GLOWSTONE;
		light_raise(chunk, x, y, z, block_emission(BLOCK_GLOWSTONE));
		return 1;
	}
	*cell = BLOCK_GLOWSTONE;
	return 1;
}

static int grow_blob(Square *s, WorldChunk *chunk, int x, int y, int z, int late)
{
	/* one spare row all round, so that neighbours need no checks */
	u32 glow[2 * BLOB_REACH + 3][BLOB_DEEP + 2], open[2 * BLOB_REACH + 3][BLOB_DEEP + 2];
	int i, j, k, wrote = 0;
	memset(glow, 0, sizeof glow);
	memset(open, 0, sizeof open);
	for (i = 1; i <= 2 * BLOB_REACH + 1; ++i)
		for (j = 1; j <= BLOB_DEEP; ++j) {
			const int cx = x + i - 1 - BLOB_REACH, cy = y - j + 1;
			u32 row = 0;
			if (cy < 0) continue;
			for (k = 0; k < 2; ++k) {
				const WorldChunk *part = s->part[cx >> 4][k];
				row |= (part ? part->bare_open[cx & 15][cy] : 0xFFFFu) << (16 * k);
			}
			/* bit 1 is the first cell of the box */
			open[i][j] = (row >> (z - BLOB_REACH)) << 1 & ((2u << (2 * BLOB_REACH + 1)) - 2u);
		}
	glow[BLOB_REACH + 1][1] = 1u << (BLOB_REACH + 1);
	for (k = 0; k < 1500; ++k) {
		const u32 r = draw(s);
		const int bi = 1 + BLOB_REACH + (int)(r >> 29) - (int)(r >> 26 & 7), bk = 1 + BLOB_REACH + (int)(r >> 23 & 7) - (int)(r >> 20 & 7);
		const int bj = 1 + (int)((r & 0xFFFFFu) * BLOB_DEEP >> 20);
		u32 around;
		if (!(open[bi][bj] >> bk & 1) || glow[bi][bj] >> bk & 1) continue;
		around = (glow[bi - 1][bj] >> bk & 1) + (glow[bi + 1][bj] >> bk & 1) + (glow[bi][bj - 1] >> bk & 1) + (glow[bi][bj + 1] >> bk & 1)
			+ (glow[bi][bj] >> (bk - 1) & 1) + (glow[bi][bj] >> (bk + 1) & 1);
		if (around == 1) glow[bi][bj] |= 1u << bk;
	}
	for (i = 1; i <= 2 * BLOB_REACH + 1; ++i)
		for (j = 1; j <= BLOB_DEEP; ++j) {
			u32 row = glow[i][j];
			while (row) {
				const int bit = 31 - __builtin_clz(row);
				row &= ~(1u << bit);
				wrote += blob_write(s, chunk, x + i - 1 - BLOB_REACH, y - j + 1, z + bit - 1 - BLOB_REACH, late);
			}
		}
	return wrote;
}

static int glowstone(WorldChunk *chunk, int source, int late)
{
	Square s;
	int i, count, wrote = 0;
	open_square(&s, chunk, source, 5);
	count = roll(&s, roll(&s, 10) + 1);
	for (i = 0; i < count + 10; ++i) {
		const int x = 8 + roll(&s, 16), y = i < count ? roll(&s, 120) + 4 : roll(&s, 127), z = 8 + roll(&s, 16);
		const u32 after = draw(&s) | 1u; /* the stream goes on the same whether or not this one grows */
		if (reaches(&s, x, z, BLOB_REACH) && is_open(&s, x, y, z, 0) && is_rock(&s, x, y + 1, z)) wrote += grow_blob(&s, chunk, x, y, z, late);
		s.random = after;
	}
	return wrote;
}

enum { DECO_SPRINGS, DECO_FIRE, DECO_GLOWSTONE, DECO_MUSHROOMS = DECO_GLOWSTONE + SOURCES, DECO_QUARTZ, DECO_HIDDEN, DECO_EDITS, DECO_STEPS };

const char *nether_decorate_name(const WorldChunk *chunk)
{
	const int step = chunk->decorate_cursor;
	if (chunk->data_ready) return "REPLAY GLOWSTONE";
	return step == DECO_SPRINGS ? "NETHER SPRINGS" : step == DECO_FIRE ? "NETHER FIRE" : step < DECO_MUSHROOMS ? "NETHER GLOWSTONE" : step == DECO_MUSHROOMS ? "NETHER MUSHROOMS" : step == DECO_QUARTZ ? "NETHER QUARTZ" : step == DECO_HIDDEN ? "NETHER SPRINGS" : "NETHER EDITS";
}

/* ChunkProviderHell.populate, a kind at a time in its order. */
int nether_decorate_step(WorldChunk *chunk)
{
	const int step = chunk->decorate_cursor++;
	int k;
	switch (step) {
	case DECO_SPRINGS: for (k = 0; k < SOURCES; ++k) springs(chunk, k); break;
	case DECO_FIRE: for (k = 0; k < SOURCES; ++k) fires(chunk, k); break;
	case DECO_MUSHROOMS: for (k = 0; k < SOURCES; ++k) mushrooms(chunk, k); break;
	case DECO_QUARTZ: place_nether_quartz(chunk); break;
	case DECO_HIDDEN: hidden_springs(chunk); break;
	case DECO_EDITS: apply_block_edits(chunk); break;
	default: glowstone(chunk, step - DECO_GLOWSTONE, 0); break;
	}
	return step + 1 < DECO_STEPS;
}

int nether_regrow_step(WorldChunk *chunk)
{
	const int step = chunk->retree_cursor;
	if (step == 0) chunk->tree_level = chunk->tree_gate_level;
	if (step < SOURCES) {
		if (glowstone(chunk, step, 1)) cave_mark_dirty(chunk);
		++chunk->retree_cursor;
		return 1;
	}
	if (light_spread_raised()) return 1;
	chunk->retree_cursor = 0;
	return 0;
}

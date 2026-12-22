#include "terrain.h"
#include "blocks.h"
#include "genlayer.h"
#include "javarand.h"
#include "state.h"
#include "worldgen.h"

/*
 * Port of Minecraft 1.7.10 ChunkProviderGenerate: noise construction order, density, fill,
 * surface and genTerrainBlocks. Blocks are stored [x][y][z] with y below CHUNK_HEIGHT, so the
 * Java (x * 16 + z) * 256 + y index does not apply here.
 *
 * Density is sampled on a node grid 4 blocks across and 8 blocks up (CHUNK_HEIGHT / 8 + 1 height nodes).
 * Terrain stops at TERRAIN_MAX_HEIGHT. Surface rules run for the chunk's own columns only.
 * Ring heights around the chunk are an approximation (see terrain_ring_heights).
 */

#define NODE_STEP_XZ 4
#define NODE_STEP_Y 8
#define NODE_Y_COUNT (CHUNK_HEIGHT / NODE_STEP_Y + 1)
#define NODE_Y_USED (TERRAIN_MAX_HEIGHT / NODE_STEP_Y + 1) /* heights that reach a block: terrain stops at TERRAIN_MAX_HEIGHT */
#define OWN_NODES 5
#define RING_NODES 7
#define BLEND_RADIUS 2
#define BLEND_WIDE (2 * BLEND_RADIUS + 1)
#define CELL_SIDE (RING_NODES + 2 * BLEND_RADIUS)
#define OWN_NODE_MAX (OWN_NODES * OWN_NODES * NODE_Y_COUNT)
#define RING_NODE_MAX (RING_NODES * RING_NODES * NODE_Y_COUNT)
#define NODE_AT(n, x, z, y) (((x) * (n) + (z)) * NODE_Y_COUNT + (y))

/* 1.7.10 noise frequencies. */
#define LIMIT_FREQ 684.412
#define MAIN_FREQ_XZ (LIMIT_FREQ / 80.0)
#define MAIN_FREQ_Y (LIMIT_FREQ / 160.0)
#define DEPTH_FREQ 200.0

/* Vertical shift that keeps the density's sea share as in the 63-level world. */
#define VANILLA_SEA_LEVEL 63
#define SEA_NODE_SHIFT ((VANILLA_SEA_LEVEL - SEA_LEVEL) / (f64)NODE_STEP_Y)

/* Noise generators, constructed in the 1.7.10 constructor order. */
static OctaveNoise noise_min;
static OctaveNoise noise_max;
static OctaveNoise noise_main;
static PerlinNoise noise_surface;

/* BiomeGenMesa colour bands, rebuilt per world seed. 16 = plain terracotta. */
static PerlinNoise mesa_noise;
static u8 mesa_colour[64];

/* Noise for extreme hills stone patches, rebuilt per world seed. */
static PerlinNoise stone_noise;
static OctaveNoise noise_scale;
static OctaveNoise noise_depth;
static OctaveNoise noise_spawner;
static u64 noise_seed;
static int noise_ready;

/* Chunk random source for genTerrainBlocks. */
static JavaRandom gen_rand;

/* Blend weights, indexed (dx + 2) + (dz + 2) * 5. */
static f32 blend_weight[BLEND_WIDE * BLEND_WIDE];

/*
 * Node-column cache. Density is a pure function of absolute node coordinates, so each (nx, nz) column is
 * computed once and reused by every chunk whose node window contains it. Slots are indexed by the low bits of
 * the absolute coordinates and tagged with the full coordinates, so an aliased slot is simply recomputed.
 * Window spans stay well under COL_CACHE_SIDE, so live columns never alias.
 */
#define COL_CACHE_SIDE 64
#define COL_CACHE_MASK (COL_CACHE_SIDE - 1)
#define COL_SLOT(nx, nz) ((((nx) & COL_CACHE_MASK) * COL_CACHE_SIDE) + ((nz) & COL_CACHE_MASK))

static f64 col_q[COL_CACHE_SIDE * COL_CACHE_SIDE][NODE_Y_COUNT];
static int col_nx[COL_CACHE_SIDE * COL_CACHE_SIDE];
static int col_nz[COL_CACHE_SIDE * COL_CACHE_SIDE];
static u8 col_valid[COL_CACHE_SIDE * COL_CACHE_SIDE];

/* Scratch buffers. */
static u8 cell_buf[CELL_SIDE * CELL_SIDE];
static int cell_origin_valid, cell_origin_x, cell_origin_z;

static int pending_part; /* parts done of the column that terrain_prefetch_step is working on */
static f64 own_q[OWN_NODE_MAX];
static f64 ring_q[RING_NODE_MAX];

/* ring_q holds the grid for this origin. Reused while the origin and seed stay the same. Cleared by ensure_noise. */
static int ring_origin_valid, ring_origin_cx, ring_origin_cz;

static float sqrt_float(float v)
{
	return (float)sqrt((double)v);
}

static f64 lerp(f64 a, f64 b, f64 t)
{
	return a + (b - a) * t;
}

static f64 clamped_lerp(f64 a, f64 b, f64 t)
{
	if (t < 0.0) {
		return a;
	}
	if (t > 1.0) {
		return b;
	}
	return a + (b - a) * t;
}

/* 1.7.10 BiomeGenMesa.a(long): colour band table. Uses its own random source, so the terrain streams are unchanged. */
static int mesa_next_bool(JavaRandom *rand)
{
	return jrand_next(rand, 1) != 0;
}

static void mesa_colour_runs(JavaRandom *rand, u8 colour, int min_width)
{
	int n = jrand_next_int(rand, 4) + 2;
	int r, k;

	for (r = 0; r < n; ++r) {
		int width = jrand_next_int(rand, 3) + min_width;
		int start = jrand_next_int(rand, 64);

		for (k = 0; start + k < 64 && k < width; ++k) {
			mesa_colour[start + k] = colour;
		}
	}
}

static void build_mesa_bands(u64 seed)
{
	JavaRandom rand;
	int i, n, r, pos;

	memset(mesa_colour, 16, sizeof(mesa_colour));
	jrand_set_seed(&rand, seed);
	perlin_init(&mesa_noise, &rand, 1);

	/* Orange (1) at random gaps of 1 to 5 rows. */
	for (i = 0; i < 64;) {
		i += jrand_next_int(&rand, 5) + 1;
		if (i < 64) {
			mesa_colour[i] = 1;
		}
		++i;
	}

	mesa_colour_runs(&rand, 4, 1);
	mesa_colour_runs(&rand, 12, 2);
	mesa_colour_runs(&rand, 14, 1);

	/* White (0) rows, each with an optional light gray (8) neighbour on either side. */
	n = jrand_next_int(&rand, 3) + 3;
	pos = 0;
	for (r = 0; r < n; ++r) {
		pos += jrand_next_int(&rand, 16) + 4;
		if (pos < 64) {
			mesa_colour[pos] = 0;
			if (pos > 1 && mesa_next_bool(&rand)) {
				mesa_colour[pos - 1] = 8;
			}
			if (pos < 63 && mesa_next_bool(&rand)) {
				mesa_colour[pos + 1] = 8;
			}
		}
	}
}

static void build_stone_noise(u64 seed)
{
	JavaRandom rand;

	jrand_set_seed(&rand, seed ^ 0x5DEECE66DULL);
	perlin_init(&stone_noise, &rand, 2);
}

static void ensure_noise(void)
{
	JavaRandom rand;
	int dx;
	int dz;

	if (noise_ready && noise_seed == (u64)world_seed) {
		return;
	}

	jrand_set_seed(&rand, (u64)world_seed);
	octave_init(&noise_min, &rand, 16);
	octave_init(&noise_max, &rand, 16);
	octave_init(&noise_main, &rand, 8);
	perlin_init(&noise_surface, &rand, 4);
	octave_init(&noise_scale, &rand, 10);
	octave_init(&noise_depth, &rand, 16);
	octave_init(&noise_spawner, &rand, 8);

	for (dx = -BLEND_RADIUS; dx <= BLEND_RADIUS; ++dx) {
		for (dz = -BLEND_RADIUS; dz <= BLEND_RADIUS; ++dz) {
			blend_weight[(dx + BLEND_RADIUS) + (dz + BLEND_RADIUS) * BLEND_WIDE] =
				10.0f / sqrt_float((float)(dx * dx + dz * dz) + 0.2f);
		}
	}

	build_mesa_bands((u64)world_seed);
	build_stone_noise((u64)world_seed);
	noise_seed = (u64)world_seed;
	noise_ready = 1;
	memset(col_valid, 0, sizeof(col_valid));
	cell_origin_valid = 0;
	ring_origin_valid = 0;
	pending_part = 0;
}

/* Maps a legacy 1.7.10 biome id to a Biome. Legacy 15 (mushroom shore) has no entry and maps to beach. */
static Biome biome_of_legacy(int legacy)
{
	static u8 table[256];
	static int ready;
	int i;

	if (!ready) {
		for (i = 0; i < 256; ++i) {
			table[i] = BIOME_PLAINS;
		}
		for (i = 0; i < BIOME_COUNT; ++i) {
			int id = biome_def(i)->legacy_id;
			if (id >= 0 && id < 256) {
				table[id] = (u8)i;
			}
		}
		table[15] = BIOME_BEACH;
		ready = 1;
	}

	if (legacy < 0 || legacy >= 256) {
		return BIOME_PLAINS;
	}
	return (Biome)table[legacy];
}

/* Biome blend for one node: returns root (min height) and var (max height), as in 1.7.10. */
static void blend_node(const u8 *cells, int stride, int x, int z, f32 *root, f32 *var)
{
	const BiomeDef *center = biome_def(biome_of_legacy(cells[(x + BLEND_RADIUS) + (z + BLEND_RADIUS) * stride]));
	f32 sum_max = 0.0f;
	f32 sum_min = 0.0f;
	f32 sum_w = 0.0f;
	int dx;
	int dz;

	for (dx = -BLEND_RADIUS; dx <= BLEND_RADIUS; ++dx) {
		for (dz = -BLEND_RADIUS; dz <= BLEND_RADIUS; ++dz) {
			const BiomeDef *nb = biome_def(biome_of_legacy(cells[(x + dx + BLEND_RADIUS) + (z + dz + BLEND_RADIUS) * stride]));
			f32 mn = nb->min_height;
			f32 mx = nb->max_height;
			f32 w = blend_weight[(dx + BLEND_RADIUS) + (dz + BLEND_RADIUS) * BLEND_WIDE] / (mn + 2.0f);

			if (mn > center->min_height) {
				w /= 2.0f;
			}
			sum_max += mx * w;
			sum_min += mn * w;
			sum_w += w;
		}
	}

	sum_max /= sum_w;
	sum_min /= sum_w;
	*var = sum_max * 0.9f + 0.1f;
	*root = (sum_min * 4.0f - 1.0f) / 8.0f;
}

/* A density column in the making. Its noise costs up to 56 octaves, so prefetching works on it one field at a time. */
typedef struct {
	int nx, nz;
	f64 depth;
	f64 main_v[NODE_Y_COUNT];
	f64 min_v[NODE_Y_COUNT];
	f64 max_v[NODE_Y_COUNT];
} NodeColumn;

#define COLUMN_PARTS 3

/*
 * Works out one part of the noise of absolute node column (nx, nz). The noise fills heights upward, and nothing above NODE_Y_USED
 * ever becomes a block, so those samples are left out.
 */
static void column_part(NodeColumn *w, int part)
{
	int needed = 0, y;

	if (part == 0) {
		octave_populate2d(&noise_depth, &w->depth, w->nx, w->nz, 1, 1, DEPTH_FREQ, DEPTH_FREQ);
		octave_populate(&noise_main, w->main_v, w->nx, 0, w->nz, 1, NODE_Y_USED, 1, MAIN_FREQ_XZ, MAIN_FREQ_Y, MAIN_FREQ_XZ);
		return;
	}
	/* The main noise picks between the two limits, and outside 0 to 1 it takes one of them as it is. A limit that no height of this column uses is not worked out: each costs 16 octaves. */
	for (y = 0; y < NODE_Y_USED; ++y) {
		f64 pick = (w->main_v[y] / 10.0 + 1.0) / 2.0;
		if (part == 1 ? !(pick > 1.0) : !(pick < 0.0)) needed = 1;
	}
	if (part == 1) {
		if (needed) octave_populate(&noise_min, w->min_v, w->nx, 0, w->nz, 1, NODE_Y_USED, 1, LIMIT_FREQ, LIMIT_FREQ, LIMIT_FREQ);
		else memset(w->min_v, 0, sizeof(w->min_v));
	} else {
		if (needed) octave_populate(&noise_max, w->max_v, w->nx, 0, w->nz, 1, NODE_Y_USED, 1, LIMIT_FREQ, LIMIT_FREQ, LIMIT_FREQ);
		else memset(w->max_v, 0, sizeof(w->max_v));
	}
}

/*
 * Density of a column whose noise is complete. cells is the biome window of the ring grid (stride CELL_SIDE), and (i, j) is this
 * column's index inside that window's ring grid.
 */
static void finish_node_column(const NodeColumn *w, const u8 *cells, int i, int j, f64 *q)
{
	f64 depth;
	f32 root;
	f32 var;
	f64 d23;
	f64 d25;
	f64 d27;
	f64 d29;
	int y;

	blend_node(cells, CELL_SIDE, i, j, &root, &var);
	depth = w->depth;

	d23 = depth / 8000.0;
	if (d23 < 0.0) {
		d23 = -d23 * 0.3;
	}
	d23 = d23 * 3.0 - 2.0;
	if (d23 < 0.0) {
		d23 /= 2.0;
		if (d23 < -1.0) {
			d23 = -1.0;
		}
		d23 /= 1.4;
		d23 /= 2.0;
	} else {
		if (d23 > 1.0) {
			d23 = 1.0;
		}
		d23 /= 8.0;
	}

	d25 = (f64)root + d23 * 0.2;
	d25 = d25 * 8.5 / 8.0;
	d29 = (8.5 - SEA_NODE_SHIFT) + d25 * 4.0;
	d27 = (f64)var;

	for (y = 0; y < NODE_Y_USED; ++y) {
		f64 d32 = ((f64)y - d29) * 12.0 * 128.0 / 256.0 / d27;
		f64 d34;
		f64 d36;
		f64 d38;
		f64 d40;

		if (d32 < 0.0) {
			d32 *= 4.0;
		}
		d34 = w->min_v[y] / 512.0;
		d36 = w->max_v[y] / 512.0;
		d38 = (w->main_v[y] / 10.0 + 1.0) / 2.0;
		d40 = clamped_lerp(d34, d36, d38) - d32;

		if (y > 29) {
			f64 d42 = (f64)((f32)(y - 29) / 3.0f);
			d40 = d40 * (1.0 - d42) + -10.0 * d42;
		}
		q[y] = d40;
	}
	for (; y < NODE_Y_COUNT; ++y) q[y] = 0.0; /* never read */
}

static void compute_node_column(const u8 *cells, int i, int j, int nx, int nz, f64 *q)
{
	NodeColumn w;
	int part;

	w.nx = nx;
	w.nz = nz;
	for (part = 0; part < COLUMN_PARTS; ++part) column_part(&w, part);
	finish_node_column(&w, cells, i, j, q);
}

/* Returns the cache slot holding absolute node column (nx, nz), or -1 if it is not cached. */
static int cached_column(int nx, int nz)
{
	int slot = COL_SLOT(nx, nz);

	if (col_valid[slot] && col_nx[slot] == nx && col_nz[slot] == nz) {
		return slot;
	}
	return -1;
}

/* Loads blend cells for the ring at node origin (ox, oz). Returns 0 when cell_buf already holds it. */
static int ring_cells(int ox, int oz)
{
	if (cell_origin_valid && cell_origin_x == ox && cell_origin_z == oz) return 0;
	biome_cells(ox - BLEND_RADIUS, oz - BLEND_RADIUS, CELL_SIDE, CELL_SIDE, cell_buf);
	cell_origin_x = ox;
	cell_origin_z = oz;
	cell_origin_valid = 1;
	return 1;
}

/*
 * Works on the first cold density column of the ring around a chunk: its biome cells, or one part of its noise, per call. A step that
 * does the whole column takes several milliseconds, and the frame has to keep that much free. Returns 0 when the whole ring is cached.
 */
int terrain_prefetch_step(int chunk_x, int chunk_z)
{
	static NodeColumn work;
	int ox = chunk_x * NODE_STEP_XZ - 1;
	int oz = chunk_z * NODE_STEP_XZ - 1;
	int i;
	int j;

	ensure_noise();
	for (i = 0; i < RING_NODES; ++i) {
		for (j = 0; j < RING_NODES; ++j) {
			int nx = ox + i;
			int nz = oz + j;
			int slot;

			if (cached_column(nx, nz) >= 0) continue;
			/* another chunk's column may have come first since the last call */
			if (pending_part && (work.nx != nx || work.nz != nz)) pending_part = 0;
			if (pending_part < COLUMN_PARTS) {
				if (!pending_part && ring_cells(ox, oz)) return 1;
				work.nx = nx;
				work.nz = nz;
				column_part(&work, pending_part++);
				if (pending_part < COLUMN_PARTS) return 1;
			}
			ring_cells(ox, oz); /* the window may have moved between the parts */
			slot = COL_SLOT(nx, nz);
			finish_node_column(&work, cell_buf, i, j, col_q[slot]);
			pending_part = 0;
			col_nx[slot] = nx;
			col_nz[slot] = nz;
			col_valid[slot] = 1;
			return 1;
		}
	}
	return 0;
}

/* Fills ring_q with the RING_NODES x RING_NODES density grid around chunk (cx, cz), computing only missing columns. */
static void fill_ring_density(int cx, int cz)
{
	int ox = cx * NODE_STEP_XZ - 1;
	int oz = cz * NODE_STEP_XZ - 1;
	int i;
	int j;
	int missing = 0;

	if (ring_origin_valid && ring_origin_cx == cx && ring_origin_cz == cz) return;

	for (i = 0; i < RING_NODES && !missing; ++i) {
		for (j = 0; j < RING_NODES; ++j) {
			if (cached_column(ox + i, oz + j) < 0) {
				missing = 1;
				break;
			}
		}
	}

	if (missing) ring_cells(ox, oz);

	for (i = 0; i < RING_NODES; ++i) {
		for (j = 0; j < RING_NODES; ++j) {
			int nx = ox + i;
			int nz = oz + j;
			int slot = cached_column(nx, nz);

			if (slot < 0) {
				slot = COL_SLOT(nx, nz);
				compute_node_column(cell_buf, i, j, nx, nz, col_q[slot]);
				col_nx[slot] = nx;
				col_nz[slot] = nz;
				col_valid[slot] = 1;
			}
			memcpy(&ring_q[NODE_AT(RING_NODES, i, j, 0)], col_q[slot], sizeof(col_q[slot]));
		}
	}
	ring_origin_valid = 1;
	ring_origin_cx = cx;
	ring_origin_cz = cz;
}

/* Trilinear sample of a node grid; x and z in node units (block / 4), y in node units (block / 8). */
static f64 sample_nodes(const f64 *q, int n, f64 x, f64 y, f64 z)
{
	int ix = (int)x;
	int iy = (int)y;
	int iz = (int)z;
	f64 tx = x - ix;
	f64 ty = y - iy;
	f64 tz = z - iz;
	f64 c00 = lerp(q[NODE_AT(n, ix, iz, iy)], q[NODE_AT(n, ix, iz, iy + 1)], ty);
	f64 c10 = lerp(q[NODE_AT(n, ix + 1, iz, iy)], q[NODE_AT(n, ix + 1, iz, iy + 1)], ty);
	f64 c01 = lerp(q[NODE_AT(n, ix, iz + 1, iy)], q[NODE_AT(n, ix, iz + 1, iy + 1)], ty);
	f64 c11 = lerp(q[NODE_AT(n, ix + 1, iz + 1, iy)], q[NODE_AT(n, ix + 1, iz + 1, iy + 1)], ty);
	f64 c0 = lerp(c00, c10, tx);
	f64 c1 = lerp(c01, c11, tx);

	return lerp(c0, c1, tz);
}

/* Fill: writes stone, water or air for the x quarter [i5_first, i5_end) of the chunk from the own density grid. */
static void fill_terrain(WorldChunk *chunk, const f64 *q, int i5_first, int i5_end)
{
	int i5;
	int i8;
	int i13;
	int i32;
	int i43;
	int i52;

	for (i5 = i5_first; i5 < i5_end; ++i5) {
		for (i8 = 0; i8 < OWN_NODES - 1; ++i8) {
			int i9 = NODE_AT(OWN_NODES, i5, i8, 0);
			int i10 = NODE_AT(OWN_NODES, i5, i8 + 1, 0);
			int i11 = NODE_AT(OWN_NODES, i5 + 1, i8, 0);
			int i12 = NODE_AT(OWN_NODES, i5 + 1, i8 + 1, 0);

			for (i13 = 0; i13 < NODE_Y_USED - 1; ++i13) { /* above, the cleared chunk is air already */
				f64 d16 = q[i9 + i13];
				f64 d18 = q[i10 + i13];
				f64 d20 = q[i11 + i13];
				f64 d22 = q[i12 + i13];
				f64 d24 = (q[i9 + i13 + 1] - d16) * 0.125;
				f64 d26 = (q[i10 + i13 + 1] - d18) * 0.125;
				f64 d28 = (q[i11 + i13 + 1] - d20) * 0.125;
				f64 d30 = (q[i12 + i13 + 1] - d22) * 0.125;

				for (i32 = 0; i32 < NODE_STEP_Y; ++i32) {
					f64 d35 = d16;
					f64 d37 = d18;
					f64 d39 = (d20 - d16) * 0.25;
					f64 d41 = (d22 - d18) * 0.25;

					for (i43 = 0; i43 < NODE_STEP_XZ; ++i43) {
						f64 d48 = d35;
						f64 d50 = (d37 - d35) * 0.25;
						d48 -= d50;

						for (i52 = 0; i52 < NODE_STEP_XZ; ++i52) {
							int x = i43 + i5 * NODE_STEP_XZ;
							int y = i13 * NODE_STEP_Y + i32;
							int z = i8 * NODE_STEP_XZ + i52;
							u8 *cell = &chunk->blocks[x][y][z];

							d48 += d50;
							if (d48 > 0.0) {
								*cell = BLOCK_STONE;
							} else if (y < SEA_LEVEL) {
								*cell = BLOCK_WATER_SOURCE;
							} else {
								*cell = BLOCK_AIR;
							}
						}

						d35 += d39;
						d37 += d41;
					}

					d16 += d24;
					d18 += d26;
					d20 += d28;
					d22 += d30;
				}
			}
		}
	}
}

static int stone_patch_at(int wx, int wz)
{
	return perlin_point(&stone_noise, wx / 24.0, wz / 24.0) > 0.35;
}

/* genTerrainBlocks for one column. col = lx * 16 + lz. top, filler and depth persist across the column (vanilla). */
static void generate_column(WorldChunk *chunk, int col, const BiomeDef *rule, f64 noise, int stone)
{
	u8 biome_top = stone ? BLOCK_STONE : (rule->sand_top ? BLOCK_SAND : rule->top);
	u8 biome_filler = stone ? BLOCK_STONE : (rule->sand_top ? BLOCK_SAND : rule->filler);
	u8 top = biome_top;
	u8 filler = biome_filler;
	int run = (int)(noise / 3.0 + 3.0 + jrand_next_double(&gen_rand) * 0.25);
	int depth = -1;
	int bedrock = 0;
	int y;
	u64 seed;

	/* Every height draws a nextInt(5). Above 4 it cannot reach y, so only the draw is kept. The seed stays in registers, since there are 32,768 draws a chunk. */
	seed = gen_rand.seed;
	for (y = CHUNK_HEIGHT - 1; y >= 0; --y) {
		u8 *cell = &chunk->blocks[col >> 4][y][col & 15];

		if (y > 4) {
			seed = jrand_seed_skip_int5(seed);
		} else {
			gen_rand.seed = seed;
			bedrock = y <= jrand_next_int(&gen_rand, 5);
			seed = gen_rand.seed;
		}
		if (bedrock) {
			*cell = BLOCK_BEDROCK;
			continue;
		}
		if (*cell == BLOCK_AIR) {
			depth = -1;
			continue;
		}
		if (*cell != BLOCK_STONE) {
			continue;
		}

		if (depth == -1) {
			if (run <= 0) {
				top = BLOCK_AIR;
				filler = BLOCK_STONE;
			} else if (y >= SEA_LEVEL - 4 && y <= SEA_LEVEL + 1) {
				top = biome_top;
				filler = biome_filler;
			} else if (y > SEA_LEVEL + 3 && rule->sand_top) {
				/* Sand stays in the shore band; higher ground keeps the biome's own surface. */
				top = rule->top;
				filler = rule->filler;
			}

			if (y < SEA_LEVEL && top == BLOCK_AIR) {
				top = rule->temperature < 0.15f ? BLOCK_ICE : BLOCK_WATER_SOURCE;
			}

			depth = run;
			if (y >= SEA_LEVEL - 1) {
				*cell = top;
			} else if (y < SEA_LEVEL - 7 - run) {
				top = BLOCK_AIR;
				filler = BLOCK_STONE;
				*cell = BLOCK_GRAVEL;
			} else {
				*cell = filler;
			}
		} else if (depth > 0) {
			--depth;
			*cell = filler;
			if (depth == 0 && filler == BLOCK_SAND) {
				gen_rand.seed = seed;
				depth = jrand_next_int(&gen_rand, 4) + (y > SEA_LEVEL ? y - SEA_LEVEL : 0);
				seed = gen_rand.seed;
				filler = BLOCK_SANDSTONE;
			}
		}
	}
	gen_rand.seed = seed;
}

static int column_top(const WorldChunk *chunk, int lx, int lz)
{
	int y;

	for (y = CHUNK_HEIGHT - 1; y >= 0; --y) {
		if (is_solid(chunk->blocks[lx][y][lz])) {
			return y;
		}
	}
	return 0;
}

static int ring_column_top(int bx, int bz)
{
	f64 x = bx / 4.0;
	f64 z = bz / 4.0;
	int ix = (int)x;
	int iz = (int)z;
	int iy;
	int y;

	for (iy = (TERRAIN_MAX_HEIGHT - 1) / 8; iy >= 0; --iy) {
		/* A sample mixes the eight corner nodes of its cell, so a cell with no positive corner has no solid block. */
		if (ring_q[NODE_AT(RING_NODES, ix, iz, iy)] <= 0.0 && ring_q[NODE_AT(RING_NODES, ix, iz, iy + 1)] <= 0.0
			&& ring_q[NODE_AT(RING_NODES, ix + 1, iz, iy)] <= 0.0 && ring_q[NODE_AT(RING_NODES, ix + 1, iz, iy + 1)] <= 0.0
			&& ring_q[NODE_AT(RING_NODES, ix, iz + 1, iy)] <= 0.0 && ring_q[NODE_AT(RING_NODES, ix, iz + 1, iy + 1)] <= 0.0
			&& ring_q[NODE_AT(RING_NODES, ix + 1, iz + 1, iy)] <= 0.0 && ring_q[NODE_AT(RING_NODES, ix + 1, iz + 1, iy + 1)] <= 0.0)
			continue;
		for (y = iy * 8 + 7; y >= iy * 8; --y) {
			if (y >= TERRAIN_MAX_HEIGHT) continue;
			if (sample_nodes(ring_q, RING_NODES, x, y / 8.0, z) > 0.0) {
				return y;
			}
		}
	}
	return 0;
}

/*
 * Terrain runs as cursor steps so no single call takes much of the frame budget. Steps are:
 * ring rows 0..RING_SIDE-1, fill quarters, one surface step, then one column row per local z.
 * Per-chunk state lives in WorldChunk (rng_seed, legacy_biome, surface_noise), so steps of
 * different chunks can interleave with the shared scratch buffers rebuilt on every step.
 */
#define TERRAIN_RING_STEPS RING_SIDE
#define TERRAIN_FILL_STEPS (OWN_NODES - 1)
#define TERRAIN_SURFACE_STEP (TERRAIN_RING_STEPS + TERRAIN_FILL_STEPS)
#define TERRAIN_COLUMN_STEP (TERRAIN_SURFACE_STEP + 1)
#define TERRAIN_STEP_COUNT (TERRAIN_COLUMN_STEP + CHUNK_SIZE)

/* One ring row of surface heights. Rebuilds the ring density so the step does not depend on earlier steps. */
static void terrain_ring_row(WorldChunk *chunk, int rx)
{
	int rz;

	ensure_noise();
	fill_ring_density(chunk->chunk_x, chunk->chunk_z);
	for (rz = 0; rz < RING_SIDE; ++rz) {
		chunk->heights[rx][rz] = ring_column_top(rx + 1, rz + 1);
	}
}

/* One x quarter of the density fill. The first quarter also clears the chunk and seeds its random source. */
static void terrain_fill_quarter(WorldChunk *chunk, int quarter)
{
	int lx;
	int lz;
	int y;

	ensure_noise();
	fill_ring_density(chunk->chunk_x, chunk->chunk_z);

	/* Own nodes are the inner OWN_NODES x OWN_NODES block of the ring grid (ring origin is one node earlier). */
	for (lx = 0; lx < OWN_NODES; ++lx) {
		for (lz = 0; lz < OWN_NODES; ++lz) {
			for (y = 0; y < NODE_Y_COUNT; ++y) {
				own_q[NODE_AT(OWN_NODES, lx, lz, y)] = ring_q[NODE_AT(RING_NODES, lx + 1, lz + 1, y)];
			}
		}
	}

	if (quarter == 0) {
		s64 chunk_seed = (s64)chunk->chunk_x * 341873128712LL + (s64)chunk->chunk_z * 132897987541LL;

		memset(chunk->blocks, BLOCK_AIR, sizeof(chunk->blocks));
		jrand_set_seed(&gen_rand, (u64)chunk_seed);
	} else {
		gen_rand.seed = chunk->rng_seed;
	}
	fill_terrain(chunk, own_q, quarter, quarter + 1);
	chunk->rng_seed = gen_rand.seed;
}

/* Biome ids and surface noise for the chunk's own columns. */
static void terrain_surface(WorldChunk *chunk)
{
	int cx = chunk->chunk_x;
	int cz = chunk->chunk_z;

	ensure_noise();
	biome_blocks(cx * CHUNK_SIZE, cz * CHUNK_SIZE, CHUNK_SIZE, CHUNK_SIZE, chunk->legacy_biome);
	perlin_populate(&noise_surface, chunk->surface_noise, cx * CHUNK_SIZE, cz * CHUNK_SIZE,
		CHUNK_SIZE, CHUNK_SIZE, 0.0625, 0.0625, 1.0, 0.5);
}

/* Vanilla absolute y = repo y + 15 (63 - SEA_LEVEL). */
#define MESA_Y_OFFSET (63 - SEA_LEVEL)
#define MESA_ORANGE (BLOCK_WHITE_CLAY + 1)

/* BiomeGenMesa.d(x, y, z): band block for vanilla y, with off = round(noise(x/512, z/512) * 2). */
static u8 mesa_band_block(int vy, int off)
{
	int idx = (vy + off + 64) % 64;
	int colour;

	if (idx < 0) {
		idx += 64;
	}
	colour = mesa_colour[idx];
	return colour < 16 ? (u8)(BLOCK_WHITE_CLAY + colour) : (u8)BLOCK_TERRACOTTA;
}

/* genTerrainBlocks for BiomeGenMesa columns (1.7.10). Plateau raise and Bryce pillars are not ported. */
static void generate_mesa_column(WorldChunk *chunk, int col, f64 noise)
{
	int lx = col >> 4;
	int lz = col & 15;
	int wx = chunk->chunk_x * CHUNK_SIZE + lx;
	int wz = chunk->chunk_z * CHUNK_SIZE + lz;
	int run = (int)(noise / 3.0 + 3.0 + jrand_next_double(&gen_rand) * 0.25);
	int flat = cos(noise / 3.0 * 3.14159265358979323846) > 0.0;
	int off = (int)floor(perlin_point(&mesa_noise, wx / 512.0, wz / 512.0) * 2.0 + 0.5);
	int depth = -1;
	int sand = 0;
	int y;

	for (y = CHUNK_HEIGHT - 1; y >= 0; --y) {
		u8 *cell = &chunk->blocks[lx][y][lz];
		int vy = y + MESA_Y_OFFSET;

		if (y <= jrand_next_int(&gen_rand, 5)) {
			*cell = BLOCK_BEDROCK;
			continue;
		}
		if (*cell == BLOCK_AIR) {
			depth = -1;
			continue;
		}
		if (*cell != BLOCK_STONE) {
			continue;
		}

		if (depth == -1) {
			depth = run + (vy > 63 ? vy - 63 : 0);
			sand = 0;
			if (vy < 62) {
				*cell = run <= 0 ? BLOCK_STONE : MESA_ORANGE;
			} else if (vy <= 66 + run) {
				*cell = BLOCK_RED_SAND;
				sand = 1;
			} else if (vy < 64 || vy > 127) {
				*cell = MESA_ORANGE;
			} else if (flat) {
				*cell = BLOCK_TERRACOTTA;
			} else {
				*cell = mesa_band_block(vy, off);
			}
		} else if (depth > 0) {
			--depth;
			*cell = sand ? MESA_ORANGE : mesa_band_block(vy, off);
		}
	}
}

/* One z row of columns, then the tops of that row. Restores the chunk random source from its seed. */
static void terrain_column_row(WorldChunk *chunk, int lz)
{
	int lx;

	gen_rand.seed = chunk->rng_seed;
	/* Java: outer i8 (lz), inner i9 (lx). Biome and noise index lx + lz * 16. */
	for (lx = 0; lx < CHUNK_SIZE; ++lx) {
		int i = lx + lz * CHUNK_SIZE;
		Biome biome = biome_of_legacy(chunk->legacy_biome[i]);

		if (biome_def(biome)->mesa_clay) {
			generate_mesa_column(chunk, lx * CHUNK_SIZE + lz, chunk->surface_noise[i]);
		} else {
			generate_column(chunk, lx * CHUNK_SIZE + lz, biome_def(biome), chunk->surface_noise[i],
				biome_def(biome)->stone_patch && stone_patch_at(chunk->chunk_x * CHUNK_SIZE + lx, chunk->chunk_z * CHUNK_SIZE + lz));
		}
		chunk->biome[lx][lz] = (u8)biome;
		chunk->tops[lx][lz] = column_top(chunk, lx, lz);
		chunk->heights[lx + HEIGHT_RING][lz + HEIGHT_RING] = chunk->tops[lx][lz];
	}
	chunk->rng_seed = gen_rand.seed;
}

/* Runs one terrain step. Returns 1 while steps remain. */
int terrain_chunk_step(WorldChunk *chunk)
{
	int step = chunk->terrain_cursor;

	if (step < TERRAIN_RING_STEPS) {
		terrain_ring_row(chunk, step);
	} else if (step < TERRAIN_SURFACE_STEP) {
		terrain_fill_quarter(chunk, step - TERRAIN_RING_STEPS);
	} else if (step == TERRAIN_SURFACE_STEP) {
		terrain_surface(chunk);
	} else {
		terrain_column_row(chunk, step - TERRAIN_COLUMN_STEP);
	}

	chunk->terrain_cursor = step + 1;
	return step + 1 < TERRAIN_STEP_COUNT;
}

/*
 * Approximate surface heights for the ring around the chunk (HEIGHT_RING blocks on each side).
 * Uses density only; surface rules are ignored, so steep slopes can read slightly high.
 */
/* The height of the land at one column from the noise alone, so it is the same whichever chunk asks. */
int terrain_height_at(int wx, int wz)
{
	int cx = wx >> 4, cz = wz >> 4;
	ensure_noise();
	fill_ring_density(cx, cz);
	/* the ring starts four blocks before the chunk */
	return ring_column_top(wx - cx * CHUNK_SIZE + 4, wz - cz * CHUNK_SIZE + 4);
}

void terrain_ring_heights(int chunk_x, int chunk_z, int heights[RING_SIDE][RING_SIDE])
{
	int rx;
	int rz;

	ensure_noise();
	fill_ring_density(chunk_x, chunk_z);

	/* Ring node origin is block (cx * 4 - 1) * 4 = cx * 16 - 4, so ring index rx is block offset rx + 1 from it. */
	for (rx = 0; rx < RING_SIDE; ++rx) {
		for (rz = 0; rz < RING_SIDE; ++rz) {
			heights[rx][rz] = ring_column_top(rx + 1, rz + 1);
		}
	}
}

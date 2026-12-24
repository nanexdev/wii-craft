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
#define NODE_CELLS (NODE_Y_USED - 1) /* cells of a node column, one above the other */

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
static int noise_lent; /* to the dimension of that number, the Nether or the End */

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
typedef union {
	f64 q[NODE_Y_COUNT];
	struct {
		f64 used[NODE_Y_USED];
		/* the heights above never reach a block, and here they hold what is known of the column. The masks have a bit for each height. */
		f64 middle, var; /* about where the ground is, and how far it may stray */
		u16 exact; /* q is the density to the last bit */
		u16 picked; /* else q is which of the two limits counts, from 0 to 1 and beyond */
		u16 solid, open; /* the density is surely above 0, or surely below: enough in the middle of a hill or of the sky */
	};
} NodeColumn;
static NodeColumn col_q[COL_CACHE_SIDE * COL_CACHE_SIDE];
static int col_nx[COL_CACHE_SIDE * COL_CACHE_SIDE];
static int col_nz[COL_CACHE_SIDE * COL_CACHE_SIDE];
static u8 col_valid[COL_CACHE_SIDE * COL_CACHE_SIDE];

/* Scratch buffers. */
static u8 cell_buf[CELL_SIDE * CELL_SIDE];
static int cell_origin_valid, cell_origin_x, cell_origin_z;

/* The columns around one chunk, and of the cells between them which are rock through and through and which are clear. Reused while the origin and seed stay the same. Cleared by ensure_noise. */
static NodeColumn ring_q[RING_NODES][RING_NODES];
static u16 cell_solid[RING_NODES - 1][RING_NODES - 1], cell_open[RING_NODES - 1][RING_NODES - 1];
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
	noise_lent = 0;
	memset(col_valid, 0, sizeof(col_valid));
	cell_origin_valid = 0;
	ring_origin_valid = 0;
}

int terrain_borrow(TerrainLoan *loan)
{
	const int fresh = noise_lent != world_dimension || noise_seed != (u64)world_seed;
	noise_ready = 0;
	noise_lent = world_dimension;
	noise_seed = (u64)world_seed;
	loan->min = &noise_min;
	loan->max = &noise_max;
	loan->main = &noise_main;
	loan->patches = &noise_scale;
	loan->depth = &noise_depth;
	loan->columns = &col_q[0].q;
	loan->column_x = col_nx;
	loan->column_z = col_nz;
	loan->column_valid = col_valid;
	if (fresh) memset(col_valid, 0, sizeof(col_valid));
	return fresh;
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

/* The two heights of each legacy biome, and what a node comes to with the same one all round it. */
static struct { f32 low, high, root, var; u8 known, alone; } blend_biome[256];

static void blend_sum(const u8 *cells, int stride, int x, int z, f32 *root, f32 *var)
{
	const f32 center = blend_biome[cells[(x + BLEND_RADIUS) + (z + BLEND_RADIUS) * stride]].low;
	f32 sum_max = 0.0f;
	f32 sum_min = 0.0f;
	f32 sum_w = 0.0f;
	int dx;
	int dz;

	for (dx = -BLEND_RADIUS; dx <= BLEND_RADIUS; ++dx) {
		for (dz = -BLEND_RADIUS; dz <= BLEND_RADIUS; ++dz) {
			const int id = cells[(x + dx + BLEND_RADIUS) + (z + dz + BLEND_RADIUS) * stride];
			const f32 mn = blend_biome[id].low;
			const f32 mx = blend_biome[id].high;
			f32 w = blend_weight[(dx + BLEND_RADIUS) + (dz + BLEND_RADIUS) * BLEND_WIDE] / (mn + 2.0f);

			if (mn > center) {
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

/* Biome blend for one node: returns root (min height) and var (max height), as in 1.7.10. */
static void blend_node(const u8 *cells, int stride, int x, int z, f32 *root, f32 *var)
{
	const u8 *c = cells + x + z * stride;
	const int id = c[BLEND_RADIUS + BLEND_RADIUS * stride];
	int i, k, same = 1;

	for (i = 0; i < BLEND_WIDE; ++i, c += stride) {
		for (k = 0; k < BLEND_WIDE; ++k) {
			if (c[k] == id) continue;
			same = 0;
			if (blend_biome[c[k]].known) continue;
			blend_biome[c[k]].low = biome_def(biome_of_legacy(c[k]))->min_height;
			blend_biome[c[k]].high = biome_def(biome_of_legacy(c[k]))->max_height;
			blend_biome[c[k]].known = 1;
		}
	}
	if (!blend_biome[id].known) {
		blend_biome[id].low = biome_def(biome_of_legacy(id))->min_height;
		blend_biome[id].high = biome_def(biome_of_legacy(id))->max_height;
		blend_biome[id].known = 1;
	}
	if (same && blend_biome[id].alone) {
		*root = blend_biome[id].root;
		*var = blend_biome[id].var;
		return;
	}
	blend_sum(cells, stride, x, z, root, var);
	if (!same) return;
	blend_biome[id].root = *root;
	blend_biome[id].var = *var;
	blend_biome[id].alone = 1;
}

/* The height, in nodes, about which a column's density changes sign: from its depth noise and the biomes around it. */
static f64 node_middle(f64 depth, f32 root)
{
	f64 d23 = depth / 8000.0, d25;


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
	return (8.5 - SEA_NODE_SHIFT) + d25 * 4.0;
}

/*
 * What the noise can come to at most. A gradient takes two of the three offsets, and over the corners of a cell those of x and z weigh at most a half
 * each; the one of y can be a whole block, since a cell's gradients may come from a lower sample. So no octave leaves 1.5 times its weight of 2^o.
 */
#define LIMIT_REACH 193.0 /* 1.5 * 65535 / 512, both limits have 16 octaves */
#define ROUGH_FIRST 12 /* the first octave of a rough look */
#define ROUGH_REACH 12.01 /* 1.5 * 4095 / 512, what the ones before it can still add */
#define SURE 1e-6 /* a density this far from 0 keeps its sign when it is mixed with others of the same */

/* What the height takes off the density of a node: the further up, the more, and below the middle it adds. */
static f64 node_fall(const NodeColumn *column, int y)
{
	f64 d32 = ((f64)y - column->middle) * 12.0 * 128.0 / 256.0 / column->var;
	return d32 < 0.0 ? d32 * 4.0 : d32;
}

/* The main noise at some heights: it picks between the two limits, and outside 0 to 1 it takes one of them as it is. */
static void column_picks(NodeColumn *column, int nx, int nz, u32 want)
{
	f64 noise[NODE_Y_USED];
	int y;
	if (!want) return;
	octave_column(&noise_main, 0, noise, nx, nz, NODE_Y_USED, want, MAIN_FREQ_XZ, MAIN_FREQ_Y, MAIN_FREQ_XZ);
	for (y = 0; y < NODE_Y_USED; ++y)
		if (want >> y & 1) column->q[y] = (noise[y] / 10.0 + 1.0) / 2.0;
	column->picked |= (u16)want;
}

/* The density at some heights that have their pick, from the octaves of the limits from first on. A limit that a height does not use is not worked out there: each costs 16 octaves. */
static void column_density(const NodeColumn *column, int nx, int nz, int first, u32 want, f64 *out)
{
	f64 low[NODE_Y_USED] = { 0.0 }, high[NODE_Y_USED] = { 0.0 };
	u32 want_low = 0, want_high = 0;
	int y;
	for (y = 0; y < NODE_Y_USED; ++y) {
		if (!(want >> y & 1)) continue;
		if (!(column->q[y] > 1.0)) want_low |= 1u << y;
		if (!(column->q[y] < 0.0)) want_high |= 1u << y;
	}
	if (want_low) octave_column(&noise_min, first, low, nx, nz, NODE_Y_USED, want_low, LIMIT_FREQ, LIMIT_FREQ, LIMIT_FREQ);
	if (want_high) octave_column(&noise_max, first, high, nx, nz, NODE_Y_USED, want_high, LIMIT_FREQ, LIMIT_FREQ, LIMIT_FREQ);
	for (y = 0; y < NODE_Y_USED; ++y)
		if (want >> y & 1) out[y] = clamped_lerp(low[y] / 512.0, high[y] / 512.0, column->q[y]) - node_fall(column, y);
}

/*
 * A first look at the node column (nx, nz): at which heights it is surely rock and at which surely clear. cells is the biome window of the ring grid
 * (stride CELL_SIDE), and (i, j) is this column's index inside that window's ring grid. Most heights are settled by how far they are from the ground,
 * and most of the others by the four coarsest octaves, which make up fifteen parts in sixteen of the noise.
 */
static void column_rough(NodeColumn *column, const u8 *cells, int i, int j, int nx, int nz)
{
	f64 depth, density[NODE_Y_USED];
	f32 root, var;
	u32 unsure = 0;
	int y;

	octave_populate2d(&noise_depth, &depth, nx, nz, 1, 1, DEPTH_FREQ, DEPTH_FREQ);
	blend_node(cells, CELL_SIDE, i, j, &root, &var);
	column->middle = node_middle(depth, root);
	column->var = (f64)var;
	column->exact = column->picked = column->solid = column->open = 0;
	for (y = 0; y < NODE_Y_USED; ++y) {
		const f64 fall = node_fall(column, y);
		if (fall > LIMIT_REACH) column->open |= (u16)(1u << y);
		else if (fall < -LIMIT_REACH) column->solid |= (u16)(1u << y);
		else unsure |= 1u << y;
	}
	if (!unsure) return;
	column_picks(column, nx, nz, unsure);
	column_density(column, nx, nz, ROUGH_FIRST, unsure, density);
	for (y = 0; y < NODE_Y_USED; ++y) {
		if (!(unsure >> y & 1)) continue;
		if (density[y] > ROUGH_REACH) column->solid |= (u16)(1u << y);
		else if (density[y] < -ROUGH_REACH) column->open |= (u16)(1u << y);
	}
}

/* The density at some heights of a column that has had its first look, to the last bit what the game's own sum gives. */
static void column_exact(NodeColumn *column, int nx, int nz, u32 want)
{
	f64 density[NODE_Y_USED];
	int y;
	want &= ~(u32)column->exact;
	if (!want) return;
	column_picks(column, nx, nz, want & ~(u32)column->picked);
	column_density(column, nx, nz, 0, want, density);
	for (y = 0; y < NODE_Y_USED; ++y) {
		if (!(want >> y & 1)) continue;
		column->q[y] = density[y];
		column->solid &= (u16)~(1u << y);
		column->open &= (u16)~(1u << y);
		if (density[y] > SURE) column->solid |= (u16)(1u << y);
		else if (density[y] < -SURE) column->open |= (u16)(1u << y);
	}
	column->exact |= (u16)want;
	column->picked &= (u16)~want;
}

/* Of the cells between four columns, which are solid all through and which are clear: all eight corners are. */
static void cells_between(const NodeColumn *a, const NodeColumn *b, const NodeColumn *c, const NodeColumn *d, u32 *solid, u32 *open)
{
	const u32 rock = a->solid & b->solid & c->solid & d->solid, air = a->open & b->open & c->open & d->open;
	*solid = rock & rock >> 1;
	*open = air & air >> 1;
}

/*
 * Land seen from far off (farland.c). Only the surface is wanted, and only roughly, so the finest octaves stay out: they move it by less than
 * half a block. Nor is the noise looked at anywhere but about the surface: the density falls by 6 / var a node above the middle and by four times that
 * below it, against noise that stays within FAR_NOISE_REACH. In that range the coarsest octaves tell the sky from what may be ground, and only from the
 * highest of that down is it worked out in full, until there is some.
 */
#define FAR_LIMIT_FIRST 8
#define FAR_MAIN_FIRST 2
#define FAR_DEPTH_FIRST 9
#define FAR_NOISE_REACH 90.0
#define FAR_ROUGH_FIRST 12
#define FAR_ROUGH_REACH 11.26 /* 1.5 * (4096 - 256) / 512, what the octaves before that can add */

f32 terrain_far_height(int nx, int nz, const u8 *cells, f32 *slope)
{
	f64 pick[NODE_Y_USED], low[NODE_Y_USED], high[NODE_Y_USED];
	f64 depth, middle, above = 0.0, step;
	f32 root, var;
	int top, bottom, y;
	u32 want, want_low = 0, want_high = 0, full = 0;

	ensure_noise();
	blend_node(cells, BLEND_WIDE, 0, 0, &root, &var);
	octave_populate_from(&noise_depth, FAR_DEPTH_FIRST, &depth, nx, 10.0, nz, 1, 1, 1, DEPTH_FREQ, 1.0, DEPTH_FREQ);
	middle = node_middle(depth, root);
	step = 6.0 / (f64)var;
	top = clamp_int((int)ceil(middle + FAR_NOISE_REACH / step), 1, NODE_Y_USED - 1);
	bottom = clamp_int((int)floor(middle - FAR_NOISE_REACH / (step * 4.0)), 0, top); /* rock from here down */
	want = ((2u << top) - 1u) & ~((1u << bottom) - 1u);
	octave_column(&noise_main, FAR_MAIN_FIRST, pick, nx, nz, NODE_Y_USED, want, MAIN_FREQ_XZ, MAIN_FREQ_Y, MAIN_FREQ_XZ);
	for (y = bottom; y <= top; ++y) {
		pick[y] = (pick[y] / 10.0 + 1.0) / 2.0;
		if (!(pick[y] > 1.0)) want_low |= 1u << y;
		if (!(pick[y] < 0.0)) want_high |= 1u << y;
		low[y] = high[y] = 0.0;
	}
	octave_column_add(&noise_min, FAR_ROUGH_FIRST, noise_min.count, low, nx, nz, NODE_Y_USED, want_low, LIMIT_FREQ, LIMIT_FREQ, LIMIT_FREQ);
	octave_column_add(&noise_max, FAR_ROUGH_FIRST, noise_max.count, high, nx, nz, NODE_Y_USED, want_high, LIMIT_FREQ, LIMIT_FREQ, LIMIT_FREQ);
	for (y = top; y >= 0; --y) {
		f64 fall = ((f64)y - middle) * 6.0 / (f64)var, q;
		if (fall < 0.0) fall *= 4.0;
		if (y < bottom) q = -fall; /* never comes to this: the bottom is rock */
		else {
			q = clamped_lerp(low[y] / 512.0, high[y] / 512.0, pick[y]) - fall;
			if (q < -FAR_ROUGH_REACH) continue;
			/* the one above too, for where between the two the surface is, and the next, which is as likely as not to be needed */
			want = (1u << y | (y < top ? 2u << y : 0u) | (y > bottom ? 1u << (y - 1) : 0u)) & ~full;
			octave_column_add(&noise_min, FAR_LIMIT_FIRST, FAR_ROUGH_FIRST, low, nx, nz, NODE_Y_USED, want & want_low, LIMIT_FREQ, LIMIT_FREQ, LIMIT_FREQ);
			octave_column_add(&noise_max, FAR_LIMIT_FIRST, FAR_ROUGH_FIRST, high, nx, nz, NODE_Y_USED, want & want_high, LIMIT_FREQ, LIMIT_FREQ, LIMIT_FREQ);
			full |= want;
			q = clamped_lerp(low[y] / 512.0, high[y] / 512.0, pick[y]) - fall;
		}
		if (q > 0.0) {
			if (y == top) {
				above = q - step; /* the land reaches past what was looked at */
			} else {
				f64 fall_above = ((f64)(y + 1) - middle) * 6.0 / (f64)var;
				if (fall_above < 0.0) fall_above *= 4.0;
				above = clamped_lerp(low[y + 1] / 512.0, high[y + 1] / 512.0, pick[y + 1]) - fall_above;
			}
			*slope = (f32)(q - above);
			return (f32)(((f64)y + (above < 0.0 ? q / (q - above) : 1.0)) * NODE_STEP_Y);
		}
	}
	*slope = 24.0f / var;
	return 0.0f;
}

int terrain_biome(int legacy)
{
	return biome_of_legacy(legacy);
}

static int stone_patch_at(int wx, int wz);
static u8 mesa_band_block(int vy, int off);

int terrain_far_top(int biome, int wx, int wz, int y)
{
	const BiomeDef *rule = biome_def(biome);

	if (y < SEA_LEVEL - 1) return rule->filler;
	if (rule->stone_patch && stone_patch_at(wx, wz)) return BLOCK_STONE;
	if (rule->mesa_clay) {
		const int vy = y + VANILLA_SEA_LEVEL - SEA_LEVEL;
		f64 noise;

		if (vy <= 69) return BLOCK_RED_SAND;
		perlin_populate(&noise_surface, &noise, wx, wz, 1, 1, 0.0625, 0.0625, 1.0, 0.5);
		if (cos(noise / 3.0 * 3.14159265358979323846) > 0.0) return BLOCK_TERRACOTTA;
		return mesa_band_block(vy, (int)floor(perlin_point(&mesa_noise, wx / 512.0, wz / 512.0) * 2.0 + 0.5));
	}
	return rule->top;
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

/* The first look at one column of the ring at node origin (ox, oz), unless it is cached. Returns 0 when it is. */
static int ring_rough(int ox, int oz, int i, int j)
{
	const int nx = ox + i, nz = oz + j, slot = COL_SLOT(nx, nz);

	if (cached_column(nx, nz) >= 0) return 0;
	ring_cells(ox, oz);
	column_rough(&col_q[slot], cell_buf, i, j, nx, nz);
	col_nx[slot] = nx;
	col_nz[slot] = nz;
	col_valid[slot] = 1;
	return 1;
}

/* Which heights of a ring's columns the ground passes near, where only the exact density will do. All columns have to be cached. */
static void ring_needs(int ox, int oz, u16 need[RING_NODES][RING_NODES])
{
	int i, j;

	memset(need, 0, RING_NODES * RING_NODES * sizeof(u16));
	for (i = 0; i < RING_NODES - 1; ++i) {
		for (j = 0; j < RING_NODES - 1; ++j) {
			u32 solid, open, unsure;

			cells_between(&col_q[COL_SLOT(ox + i, oz + j)], &col_q[COL_SLOT(ox + i, oz + j + 1)],
				&col_q[COL_SLOT(ox + i + 1, oz + j)], &col_q[COL_SLOT(ox + i + 1, oz + j + 1)], &solid, &open);
			unsure = ~(solid | open) & ((1u << NODE_CELLS) - 1);
			unsure |= unsure << 1;
			need[i][j] |= (u16)unsure;
			need[i][j + 1] |= (u16)unsure;
			need[i + 1][j] |= (u16)unsure;
			need[i + 1][j + 1] |= (u16)unsure;
		}
	}
}

/*
 * One step towards the density around a chunk: a square of the biome map, the first look at a column, or the exact density where the ground passes
 * through one. A step that did a whole ring would take many milliseconds, and the frame has to keep that much free. Returns 0 when all of it is cached.
 */
int terrain_prefetch_step(int chunk_x, int chunk_z)
{
	const int ox = chunk_x * NODE_STEP_XZ - 1, oz = chunk_z * NODE_STEP_XZ - 1;
	u16 need[RING_NODES][RING_NODES];
	int i;
	int j;

	ensure_noise();
	for (i = 0; i < RING_NODES; ++i) {
		for (j = 0; j < RING_NODES; ++j) {
			if (cached_column(ox + i, oz + j) >= 0) continue;
			if (!biome_cells_step(ox - BLEND_RADIUS, oz - BLEND_RADIUS, CELL_SIDE, CELL_SIDE)) ring_rough(ox, oz, i, j);
			return 1;
		}
	}
	ring_needs(ox, oz, need);
	for (i = 0; i < RING_NODES; ++i) {
		for (j = 0; j < RING_NODES; ++j) {
			NodeColumn *column = &col_q[COL_SLOT(ox + i, oz + j)];

			if (!(need[i][j] & ~column->exact)) continue;
			column_exact(column, ox + i, oz + j, need[i][j]);
			return 1;
		}
	}
	return 0;
}

/* Fills ring_q with the RING_NODES x RING_NODES density grid around chunk (cx, cz), computing only what is missing. */
static void fill_ring_density(int cx, int cz)
{
	const int ox = cx * NODE_STEP_XZ - 1, oz = cz * NODE_STEP_XZ - 1;
	u16 need[RING_NODES][RING_NODES];
	int i;
	int j;

	if (ring_origin_valid && ring_origin_cx == cx && ring_origin_cz == cz) return;

	for (i = 0; i < RING_NODES; ++i)
		for (j = 0; j < RING_NODES; ++j) ring_rough(ox, oz, i, j);
	ring_needs(ox, oz, need);
	for (i = 0; i < RING_NODES; ++i) {
		for (j = 0; j < RING_NODES; ++j) {
			NodeColumn *column = &col_q[COL_SLOT(ox + i, oz + j)];

			column_exact(column, ox + i, oz + j, need[i][j]);
			ring_q[i][j] = *column;
		}
	}
	for (i = 0; i < RING_NODES - 1; ++i) {
		for (j = 0; j < RING_NODES - 1; ++j) {
			u32 solid, open;

			cells_between(&ring_q[i][j], &ring_q[i][j + 1], &ring_q[i + 1][j], &ring_q[i + 1][j + 1], &solid, &open);
			cell_solid[i][j] = (u16)solid;
			cell_open[i][j] = (u16)open;
		}
	}
	ring_origin_valid = 1;
	ring_origin_cx = cx;
	ring_origin_cz = cz;
}

/* Trilinear sample of a cell of the ring; the shares are how far into it the point is. */
static f64 sample_nodes(int ix, int iy, int iz, f64 tx, f64 ty, f64 tz)
{
	const f64 *a = &ring_q[ix][iz].q[iy], *b = &ring_q[ix + 1][iz].q[iy], *c = &ring_q[ix][iz + 1].q[iy], *d = &ring_q[ix + 1][iz + 1].q[iy];
	f64 c00 = lerp(a[0], a[1], ty);
	f64 c10 = lerp(b[0], b[1], ty);
	f64 c01 = lerp(c[0], c[1], ty);
	f64 c11 = lerp(d[0], d[1], ty);
	f64 c0 = lerp(c00, c10, tx);
	f64 c1 = lerp(c01, c11, tx);

	return lerp(c0, c1, tz);
}

/* Fill: writes stone, water or air for an x quarter of the chunk from the density around it. The chunk is cleared to air already. */
static void fill_terrain(WorldChunk *chunk, int quarter)
{
	int i8;
	int i13;
	int i32;
	int i43;
	int i52;

	for (i8 = 0; i8 < OWN_NODES - 1; ++i8) {
		/* the chunk's own nodes start one after the ring's */
		const f64 *near_0 = ring_q[quarter + 1][i8 + 1].q;
		const f64 *near_1 = ring_q[quarter + 1][i8 + 2].q;
		const f64 *far_0 = ring_q[quarter + 2][i8 + 1].q;
		const f64 *far_1 = ring_q[quarter + 2][i8 + 2].q;
		const u32 solid = cell_solid[quarter + 1][i8 + 1];
		const u32 open = cell_open[quarter + 1][i8 + 1];

		chunk->node_solid[quarter][i8] = (u16)solid; /* for the columns, whose turn comes when another chunk may have had the use of these */
		chunk->node_open[quarter][i8] = (u16)open;

		for (i13 = 0; i13 < NODE_CELLS; ++i13) { /* above, all is air */
			f64 d16, d18, d20, d22, d24, d26, d28, d30;

			if ((solid | open) >> i13 & 1) {
				for (i43 = 0; i43 < NODE_STEP_XZ; ++i43) {
					u8 *cell = &chunk->blocks[quarter * NODE_STEP_XZ + i43][i13 * NODE_STEP_Y][i8 * NODE_STEP_XZ];

					for (i32 = 0; i32 < NODE_STEP_Y; ++i32, cell += CHUNK_SIZE) {
						if (solid >> i13 & 1) memset(cell, BLOCK_STONE, NODE_STEP_XZ);
						else if (i13 * NODE_STEP_Y + i32 < SEA_LEVEL) memset(cell, BLOCK_WATER_SOURCE, NODE_STEP_XZ);
					}
				}
				continue;
			}
			d16 = near_0[i13];
			d18 = near_1[i13];
			d20 = far_0[i13];
			d22 = far_1[i13];
			d24 = (near_0[i13 + 1] - d16) * 0.125;
			d26 = (near_1[i13 + 1] - d18) * 0.125;
			d28 = (far_0[i13 + 1] - d20) * 0.125;
			d30 = (far_1[i13 + 1] - d22) * 0.125;

			for (i32 = 0; i32 < NODE_STEP_Y; ++i32) {
				const int y = i13 * NODE_STEP_Y + i32;
				const u8 clear = y < SEA_LEVEL ? BLOCK_WATER_SOURCE : BLOCK_AIR;
				f64 d35 = d16;
				f64 d37 = d18;
				f64 d39 = (d20 - d16) * 0.25;
				f64 d41 = (d22 - d18) * 0.25;

				for (i43 = 0; i43 < NODE_STEP_XZ; ++i43) {
					u8 *cell = &chunk->blocks[quarter * NODE_STEP_XZ + i43][y][i8 * NODE_STEP_XZ];
					f64 d48 = d35;
					f64 d50 = (d37 - d35) * 0.25;
					d48 -= d50;

					for (i52 = 0; i52 < NODE_STEP_XZ; ++i52) {
						d48 += d50;
						cell[i52] = d48 > 0.0 ? BLOCK_STONE : clear;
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

static int stone_patch_at(int wx, int wz)
{
	return perlin_point(&stone_noise, wx / 24.0, wz / 24.0) > 0.35;
}

/* A seed after n draws of nextInt(5) whose results are not needed. n is at most CHUNK_HEIGHT. */
static u64 draws_skipped(u64 seed, int n)
{
	static u64 mult[CHUNK_HEIGHT + 1], add[CHUNK_HEIGHT + 1]; /* n steps in one */
	u32 low = (u32)seed;
	int i;
	if (!mult[0]) {
		mult[0] = 1;
		for (i = 0; i < CHUNK_HEIGHT; ++i) {
			mult[i + 1] = mult[i] * JRAND_MULT & JRAND_MASK;
			add[i + 1] = (add[i] * JRAND_MULT + JRAND_ADD) & JRAND_MASK;
		}
	}
	/*
	 * nextInt(5) throws away the three highest draws and draws again. Their low 32 bits are among the highest too, and those take one
	 * multiplication to follow. One time in a hundred the low bits look like it, and the draws are gone through one by one.
	 */
	for (i = 0; i < n; ++i) {
		low = low * (u32)JRAND_MULT + (u32)JRAND_ADD;
		if (low >= (u32)(2147483645ULL << 17)) {
			for (i = 0; i < n; ++i) seed = jrand_seed_skip_int5(seed);
			return seed;
		}
	}
	return (seed * mult[n] + add[n]) & JRAND_MASK;
}

/* genTerrainBlocks for one column. col = lx * 16 + lz. top, filler and depth persist across the column (vanilla). open and solid: bit per NODE_STEP_Y heights that the noise left without any stone, or without anything else. */
static void generate_column(WorldChunk *chunk, int col, const BiomeDef *rule, f64 noise, int stone, u32 open, u32 solid)
{
	u8 biome_top = stone ? BLOCK_STONE : rule->top;
	u8 biome_filler = stone ? BLOCK_STONE : rule->filler;
	u8 top = biome_top;
	u8 filler = biome_filler;
	int run = (int)(noise / 3.0 + 3.0 + jrand_next_double(&gen_rand) * 0.25);
	int depth = -1;
	int drawn = CHUNK_HEIGHT; /* the heights from here up have had their draw */
	int y;

	/* Every height draws a nextInt(5). Above 4 it cannot reach y, so only the draws are kept, and made together when the next number is needed. */
	for (y = CHUNK_HEIGHT - 1; y >= 0; --y) {
		u8 *cell = &chunk->blocks[col >> 4][y][col & 15];

		if (y > 4) {
			if ((y & (NODE_STEP_Y - 1)) == NODE_STEP_Y - 1 && y >= NODE_STEP_Y) {
				/* nothing but air or water, or nothing but stone too deep to change */
				if (open >> (y / NODE_STEP_Y) & 1) {
					if (y >= SEA_LEVEL) depth = -1;
					y -= NODE_STEP_Y - 1;
					continue;
				}
				if (depth == 0 && (solid >> (y / NODE_STEP_Y) & 1)) {
					y -= NODE_STEP_Y - 1;
					continue;
				}
			}
		} else {
			gen_rand.seed = draws_skipped(gen_rand.seed, drawn - y - 1);
			drawn = y;
			if (y <= jrand_next_int(&gen_rand, 5)) {
				*cell = BLOCK_BEDROCK;
				continue;
			}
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
				gen_rand.seed = draws_skipped(gen_rand.seed, drawn - y);
				drawn = y;
				depth = jrand_next_int(&gen_rand, 4) + (y > SEA_LEVEL ? y - SEA_LEVEL : 0);
				filler = BLOCK_SANDSTONE;
			}
		}
	}
}

static int column_top(const WorldChunk *chunk, int lx, int lz, u32 open)
{
	int y;

	for (y = CHUNK_HEIGHT - 1; y >= 0; --y) {
		if ((y & (NODE_STEP_Y - 1)) == NODE_STEP_Y - 1 && (open >> (y / NODE_STEP_Y) & 1)) {
			y -= NODE_STEP_Y - 1;
			continue;
		}
		const int cell = chunk->blocks[lx][y][lz];
		if (cell != BLOCK_AIR && cell != BLOCK_WATER_SOURCE && is_solid(cell)) {
			return y;
		}
	}
	return 0;
}

static int ring_column_top(int bx, int bz)
{
	const int ix = bx >> 2, iz = bz >> 2;
	const f64 tx = bx / 4.0 - ix, tz = bz / 4.0 - iz;
	int iy;
	int y;

	for (iy = NODE_CELLS - 1; iy >= 0; --iy) {
		if (cell_open[ix][iz] >> iy & 1) continue;
		if (cell_solid[ix][iz] >> iy & 1) return iy * NODE_STEP_Y + NODE_STEP_Y - 1;
		for (y = NODE_STEP_Y - 1; y >= 0; --y) {
			if (sample_nodes(ix, iy, iz, tx, y / 8.0, tz) > 0.0) {
				return iy * NODE_STEP_Y + y;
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
		/* the chunk's own columns get theirs when their blocks are laid */
		if (rx >= HEIGHT_RING && rx < HEIGHT_RING + CHUNK_SIZE && rz >= HEIGHT_RING && rz < HEIGHT_RING + CHUNK_SIZE) continue;
		chunk->heights[rx][rz] = ring_column_top(rx + 1, rz + 1);
	}
}

/* One x quarter of the density fill. The first quarter also clears the chunk and seeds its random source. */
static void terrain_fill_quarter(WorldChunk *chunk, int quarter)
{
	ensure_noise();
	fill_ring_density(chunk->chunk_x, chunk->chunk_z);
	if (quarter == 0) {
		s64 chunk_seed = (s64)chunk->chunk_x * 341873128712LL + (s64)chunk->chunk_z * 132897987541LL;

		memset(chunk->blocks, BLOCK_AIR, sizeof(chunk->blocks));
		jrand_set_seed(&gen_rand, (u64)chunk_seed);
	} else {
		gen_rand.seed = chunk->rng_seed;
	}
	fill_terrain(chunk, quarter);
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
		const u32 open = chunk->node_open[lx / NODE_STEP_XZ][lz / NODE_STEP_XZ];

		if (biome_def(biome)->mesa_clay) {
			generate_mesa_column(chunk, lx * CHUNK_SIZE + lz, chunk->surface_noise[i]);
		} else {
			generate_column(chunk, lx * CHUNK_SIZE + lz, biome_def(biome), chunk->surface_noise[i],
				biome_def(biome)->stone_patch && stone_patch_at(chunk->chunk_x * CHUNK_SIZE + lx, chunk->chunk_z * CHUNK_SIZE + lz),
				open, chunk->node_solid[lx / NODE_STEP_XZ][lz / NODE_STEP_XZ]);
		}
		chunk->biome[lx][lz] = (u8)biome;
		chunk->tops[lx][lz] = column_top(chunk, lx, lz, open);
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

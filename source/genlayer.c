#include <stdlib.h>
#include "genlayer.h"
#include "state.h"

/*
 * Minecraft 1.7.10 biome generation: the GenLayer chain, rebuilt from the 1.7.10 client bytecode.
 * Every layer is a pure function of the world seed and absolute cell coordinates, so neighbouring
 * chunks agree without storing anything. A layer asks its parent(s) for the region it needs and
 * returns a row-major w by h array (out[k * w + i] is the cell at (x + i, z + k)).
 *
 * Cell sizes: island 4096 blocks, A 256, BIOME 4 (layer 0 of the result), VOR 1 (layer 1).
 */

#define GL_MULT 6364136223846793005ULL
#define GL_ADD 1442695040888963407ULL

/* Biome ids used by the chain (legacy 1.7.10 numbering). */
enum {
	ID_OCEAN = 0, ID_PLAINS = 1, ID_DESERT = 2, ID_EXTREME_HILLS = 3, ID_FOREST = 4, ID_TAIGA = 5, ID_SWAMPLAND = 6,
	ID_RIVER = 7, ID_FROZEN_OCEAN = 10, ID_FROZEN_RIVER = 11, ID_ICE_PLAINS = 12, ID_ICE_MOUNTAINS = 13,
	ID_MUSHROOM_ISLAND = 14, ID_MUSHROOM_SHORE = 15, ID_BEACH = 16, ID_DESERT_HILLS = 17, ID_FOREST_HILLS = 18,
	ID_TAIGA_HILLS = 19, ID_EXTREME_HILLS_EDGE = 20, ID_JUNGLE = 21, ID_JUNGLE_HILLS = 22, ID_JUNGLE_EDGE = 23,
	ID_DEEP_OCEAN = 24, ID_STONE_BEACH = 25, ID_COLD_BEACH = 26, ID_BIRCH_FOREST = 27, ID_BIRCH_FOREST_HILLS = 28,
	ID_ROOFED_FOREST = 29, ID_COLD_TAIGA = 30, ID_COLD_TAIGA_HILLS = 31, ID_MEGA_TAIGA = 32, ID_MEGA_TAIGA_HILLS = 33,
	ID_EXTREME_HILLS_PLUS = 34, ID_SAVANNA = 35, ID_SAVANNA_PLATEAU = 36, ID_MESA = 37, ID_MESA_PLATEAU_F = 38,
	ID_MESA_PLATEAU = 39
};

/* Java class of each biome id 0 to 39 (BiomeGenBase.areBiomesSimilar compares these). */
static const u8 biome_class[40] = {
	1, 2, 3, 4, 5, 6, 7, 8, 9, 10,
	1, 8, 11, 11, 12, 12, 13, 3, 5, 6,
	4, 14, 14, 14, 1, 15, 13, 5, 5, 5,
	6, 6, 6, 6, 4, 16, 16, 17, 17, 17
};

/* Temperature category used by the edge helper: ocean, cold, medium, warm. */
enum { CAT_OCEAN, CAT_COLD, CAT_MEDIUM, CAT_WARM };

/* Climate codes written by the first biome layers (land cells before the biome layer). */
enum { CLIMATE_WARM = 1, CLIMATE_COOL = 2, CLIMATE_COLD = 3, CLIMATE_ICE = 4 };

typedef enum {
	GL_ISLAND,
	GL_ZOOM,
	GL_FUZZY_ZOOM,
	GL_ADD_ISLAND,
	GL_ADD_SNOW,
	GL_REMOVE_OCEAN,
	GL_MUSHROOM,
	GL_DEEP_OCEAN,
	GL_BIOME,
	GL_EDGE_COOL,
	GL_EDGE_HEAT,
	GL_EDGE_SPECIAL,
	GL_BIOME_EDGE,
	GL_HILLS,
	GL_RIVER_INIT,
	GL_RIVER,
	GL_SMOOTH,
	GL_RARE_BIOME,
	GL_SHORE,
	GL_RIVER_MIX,
	GL_VORONOI
} GenKind;

typedef struct GenLayer GenLayer;

struct GenLayer {
	GenKind kind;
	u64 world;          /* worldGenSeed of this layer */
	GenLayer *parent;   /* first (or only) parent */
	GenLayer *other;    /* second parent, used by GL_HILLS and GL_RIVER_MIX */
};

typedef struct {
	GenLayer *biome;    /* BIOME layer, 4 block cells */
	GenLayer *vor;      /* VOR layer, single blocks */
} GenChain;

#define GEN_POOL_SIZE 64
static GenLayer gen_pool[GEN_POOL_SIZE];
static int gen_pool_used;

/* GenLayer constructor (baseSeed from the layer id) and initWorldGenSeed (worldGenSeed from the world seed). */
static u64 layer_world(u64 seed, u64 id)
{
	u64 base = id, world = seed;
	int i;
	for (i = 0; i < 3; ++i) {
		base *= base * GL_MULT + GL_ADD;
		base += id;
	}
	for (i = 0; i < 3; ++i) {
		world *= world * GL_MULT + GL_ADD;
		world += base;
	}
	return world;
}

static GenLayer *layer_make(GenKind kind, u64 seed, u64 id, GenLayer *parent, GenLayer *other)
{
	GenLayer *layer;
	if (gen_pool_used >= GEN_POOL_SIZE) return NULL;
	layer = &gen_pool[gen_pool_used++];
	layer->kind = kind;
	layer->world = layer_world(seed, id);
	layer->parent = parent;
	layer->other = other;
	return layer;
}

/* count zoom layers with seeds base, base + 1, ... (magnify). */
static GenLayer *zoom_chain(u64 seed, GenLayer *src, int count, u64 base)
{
	int i;
	for (i = 0; i < count; ++i) src = layer_make(GL_ZOOM, seed, base + (u64)i, src, NULL);
	return src;
}

/* initChunkSeed: a pure function of the layer seed and the absolute cell coordinates. */
static u64 cseed(u64 world, s64 x, s64 z)
{
	u64 c = world;
	c *= c * GL_MULT + GL_ADD;
	c += (u64)x;
	c *= c * GL_MULT + GL_ADD;
	c += (u64)z;
	c *= c * GL_MULT + GL_ADD;
	c += (u64)x;
	c *= c * GL_MULT + GL_ADD;
	c += (u64)z;
	return c;
}

/* nextInt(bound): signed high bits, then advance the chunk seed. */
static int nint(u64 *seed, u64 world, int bound)
{
	/* (signed high 40 bits) mod bound, never negative. A 64-bit division is a slow library call, so small bounds take the value 16 bits
	 * at a time. The remainder shifted up by 16 has to fit 32 bits, which the river layer's 299999 does not. */
	s32 r;
	if (bound <= 65536) {
		const u32 low = (u32)(*seed >> 24) & 0xFFFFu;
		s32 high = (s32)((s64)*seed >> 40) % bound;
		if (high < 0) high += bound;
		r = (s32)((((u32)high << 16) | low) % (u32)bound);
	} else {
		r = (s32)(((s64)*seed >> 24) % bound);
		if (r < 0) r += bound;
	}
	*seed = *seed * (*seed * GL_MULT + GL_ADD) + world;
	return (int)r;
}

static int pick2(u64 *seed, u64 world, int a, int b)
{
	return nint(seed, world, 2) == 0 ? a : b;
}

static int pick4(u64 *seed, u64 world, int a, int b, int c, int d)
{
	switch (nint(seed, world, 4)) {
	case 0: return a;
	case 1: return b;
	case 2: return c;
	default: return d;
	}
}

/* selectModeOrRandom: most common value, otherwise a random pick. */
static int mode_or_random(u64 *seed, u64 world, int a, int b, int c, int d)
{
	if (b == c && c == d) return b;
	if (a == b && a == c) return a;
	if (a == b && a == d) return a;
	if (a == c && a == d) return a;
	if (a == b && c != d) return a;
	if (a == c && b != d) return a;
	if (a == d && b != c) return a;
	if (b == c && a != d) return b;
	if (b == d && a != c) return b;
	if (c == d && a != b) return c;
	return pick4(seed, world, a, b, c, d);
}

static int biome_registered(int id)
{
	return id >= 0 && id < 40;
}

/* areBiomesSimilar: Mesa ids 38 and 39 match each other, otherwise biomes must share a Java class. */
static int biomes_similar(int a, int b)
{
	if (a == b) return 1;
	if (a == ID_MESA_PLATEAU_F || a == ID_MESA_PLATEAU) return b == ID_MESA_PLATEAU_F || b == ID_MESA_PLATEAU;
	if (!biome_registered(a) || !biome_registered(b)) return 0;
	return biome_class[a] == biome_class[b];
}

static int biome_cat(int id)
{
	switch (id) {
	case ID_OCEAN: case ID_FROZEN_OCEAN: case ID_DEEP_OCEAN: return CAT_OCEAN;
	case ID_FROZEN_RIVER: case ID_ICE_PLAINS: case ID_ICE_MOUNTAINS: case ID_COLD_BEACH: case ID_COLD_TAIGA:
	case ID_COLD_TAIGA_HILLS: return CAT_COLD;
	case 8: /* hell */
	case ID_DESERT: case ID_DESERT_HILLS: case ID_SAVANNA: case ID_SAVANNA_PLATEAU:
	case ID_MESA: case ID_MESA_PLATEAU_F: case ID_MESA_PLATEAU: return CAT_WARM;
	default: return CAT_MEDIUM;
	}
}

/* Edge helper b(x, y): similar, or both registered and temperature categories agree or one is medium. */
static int biomes_edge_similar(int a, int b)
{
	int ca, cb;
	if (biomes_similar(a, b)) return 1;
	if (!biome_registered(a) || !biome_registered(b)) return 0;
	ca = biome_cat(a);
	cb = biome_cat(b);
	return ca == cb || ca == CAT_MEDIUM || cb == CAT_MEDIUM;
}

static int edge_all_similar(int target, int n, int e, int w, int s)
{
	return biomes_similar(n, target) && biomes_similar(e, target) && biomes_similar(w, target) && biomes_similar(s, target);
}

static int edge_all_edge_similar(int target, int n, int e, int w, int s)
{
	return biomes_edge_similar(n, target) && biomes_edge_similar(e, target) && biomes_edge_similar(w, target) && biomes_edge_similar(s, target);
}

/* Biome edge (1.7.10 GenLayerBiomeEdge): extreme hills, mesa plateaus and mega taiga get edge variants; desert and swamp next to odd biomes are changed. */
static int biome_edge_value(int c, int n, int e, int w, int s)
{
	if (biomes_similar(c, ID_EXTREME_HILLS)) return edge_all_edge_similar(ID_EXTREME_HILLS, n, e, w, s) ? c : ID_EXTREME_HILLS_EDGE;
	if (c == ID_MESA_PLATEAU_F) return edge_all_similar(ID_MESA_PLATEAU_F, n, e, w, s) ? c : ID_MESA;
	if (c == ID_MESA_PLATEAU) return edge_all_similar(ID_MESA_PLATEAU, n, e, w, s) ? c : ID_MESA;
	if (c == ID_MEGA_TAIGA) return edge_all_similar(ID_MEGA_TAIGA, n, e, w, s) ? c : ID_TAIGA;
	if (c == ID_DESERT) return (n == ID_ICE_PLAINS || e == ID_ICE_PLAINS || w == ID_ICE_PLAINS || s == ID_ICE_PLAINS) ? ID_EXTREME_HILLS_PLUS : c;
	if (c == ID_SWAMPLAND) {
		if (n == ID_DESERT || e == ID_DESERT || w == ID_DESERT || s == ID_DESERT
			|| n == ID_COLD_TAIGA || e == ID_COLD_TAIGA || w == ID_COLD_TAIGA || s == ID_COLD_TAIGA
			|| n == ID_ICE_PLAINS || e == ID_ICE_PLAINS || w == ID_ICE_PLAINS || s == ID_ICE_PLAINS)
			return ID_PLAINS;
		if (n == ID_JUNGLE || e == ID_JUNGLE || w == ID_JUNGLE || s == ID_JUNGLE) return ID_JUNGLE_EDGE;
	}
	return c;
}

/* Shore helpers. */
static int is_ocean_id(int v)
{
	return v == ID_OCEAN || v == ID_DEEP_OCEAN || v == ID_FROZEN_OCEAN;
}

static int is_ocean_any(int n, int e, int w, int s)
{
	return is_ocean_id(n) || is_ocean_id(e) || is_ocean_id(w) || is_ocean_id(s);
}

static int shore_c(int v)
{
	return v == 4 || v == 5 || v == ID_JUNGLE || v == ID_JUNGLE_HILLS || v == ID_JUNGLE_EDGE || is_ocean_id(v);
}

static int is_mesa(int v)
{
	return v == ID_MESA || v == ID_MESA_PLATEAU_F || v == ID_MESA_PLATEAU;
}

static int shore_value(int c, int n, int e, int w, int s)
{
	if (c == ID_MUSHROOM_ISLAND) return (n == 0 || e == 0 || w == 0 || s == 0) ? ID_MUSHROOM_SHORE : c;
	if (c == ID_JUNGLE || c == ID_JUNGLE_HILLS || c == ID_JUNGLE_EDGE) {
		if (shore_c(n) && shore_c(e) && shore_c(w) && shore_c(s)) return c;
		return ID_JUNGLE_EDGE;
	}
	if (c == ID_MESA || c == ID_MESA_PLATEAU_F) {
		if (is_ocean_any(n, e, w, s)) return c;
		if (is_mesa(n) && is_mesa(e) && is_mesa(w) && is_mesa(s)) return c;
		return ID_DESERT;
	}
	return c;
}

/* RiverMix100 (1.7.10 GenLayerRiverMix, seed 100). */
static int river_mix_value(int biome, int river)
{
	if (biome == ID_OCEAN || biome == ID_DEEP_OCEAN) return biome;
	if (river == ID_RIVER) {
		if (biome == ID_ICE_PLAINS) return ID_FROZEN_RIVER;
		if (biome == ID_MUSHROOM_ISLAND || biome == ID_MUSHROOM_SHORE) return ID_MUSHROOM_SHORE;
		return ID_RIVER;
	}
	return biome;
}

/* Mutated biome ids (id + 128) registered in 1.7.10. */
static int mutated_registered(int id)
{
	return (id >= 129 && id <= 134) || id == 140 || id == 149 || id == 151
		|| (id >= 155 && id <= 158) || (id >= 160 && id <= 167);
}

/* Hills table of 1.7.10 GenLayerRiverMix (seed 1000): the hilly variant chosen for biome b. Uses the layer random only where the original does. */
static int hills_table(u64 *seed, u64 world, int b)
{
	switch (b) {
	case ID_DESERT: return ID_DESERT_HILLS;
	case ID_FOREST: return ID_FOREST_HILLS;
	case ID_BIRCH_FOREST: return ID_BIRCH_FOREST_HILLS;
	case ID_ROOFED_FOREST: return ID_PLAINS;
	case ID_TAIGA: return ID_TAIGA_HILLS;
	case ID_MEGA_TAIGA: return ID_MEGA_TAIGA_HILLS;
	case ID_COLD_TAIGA: return ID_COLD_TAIGA_HILLS;
	case ID_PLAINS: return nint(seed, world, 3) == 0 ? ID_FOREST_HILLS : ID_FOREST;
	case ID_ICE_PLAINS: return ID_ICE_MOUNTAINS;
	case ID_JUNGLE: return ID_JUNGLE_HILLS;
	case ID_OCEAN: return ID_DEEP_OCEAN;
	case ID_EXTREME_HILLS: return ID_EXTREME_HILLS_PLUS;
	case ID_SAVANNA: return ID_SAVANNA_PLATEAU;
	case ID_DEEP_OCEAN:
		if (nint(seed, world, 3) == 0) return nint(seed, world, 2) == 0 ? ID_PLAINS : ID_FOREST;
		return b;
	default:
		if (biomes_similar(b, ID_MESA_PLATEAU_F)) return ID_MESA;
		return b;
	}
}

static int *cells_alloc(int w, int h)
{
	return malloc(sizeof(int) * (size_t)w * (size_t)h);
}

static int *gen(GenLayer *layer, s64 x, s64 z, int w, int h);

/* Island: random land cells, spawn cell (0, 0) always land. */
static int *gen_island(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int *out = cells_alloc(w, h);
	int i, k;
	if (!out) return NULL;
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			u64 seed = cseed(layer->world, x + i, z + k);
			out[k * w + i] = nint(&seed, layer->world, 10) == 0 ? 1 : 0;
		}
	if (x > -w && x <= 0 && z > -h && z <= 0) out[(int)(-z) * w + (int)(-x)] = 1;
	return out;
}

/* Zoom: doubles the resolution. Parent cell (px + i, pz + k) gives a 2 by 2 block, child (x, z) is at offset (x & 1, z & 1). */
static int *gen_zoom(GenLayer *layer, s64 x, s64 z, int w, int h, int fuzzy)
{
	s64 px = x >> 1, pz = z >> 1;
	int pw = (w >> 1) + 2, ph = (h >> 1) + 2;
	int bw = 2 * (pw - 1), bh = 2 * (ph - 1);
	int *parent, *big, *out;
	int i, k;

	parent = gen(layer->parent, px, pz, pw, ph);
	big = cells_alloc(bw, bh);
	out = cells_alloc(w, h);
	if (!parent || !big || !out) {
		free(parent);
		free(big);
		free(out);
		return NULL;
	}
	for (k = 0; k < ph - 1; ++k)
		for (i = 0; i < pw - 1; ++i) {
			int a = parent[k * pw + i];
			int b = parent[k * pw + i + 1];
			int c = parent[(k + 1) * pw + i];
			int d = parent[(k + 1) * pw + i + 1];
			u64 seed = cseed(layer->world, 2 * (px + i), 2 * (pz + k));
			big[(2 * k) * bw + 2 * i] = a;
			big[(2 * k + 1) * bw + 2 * i] = pick2(&seed, layer->world, a, c);
			big[(2 * k) * bw + 2 * i + 1] = pick2(&seed, layer->world, a, b);
			big[(2 * k + 1) * bw + 2 * i + 1] = fuzzy
				? pick4(&seed, layer->world, a, b, c, d)
				: mode_or_random(&seed, layer->world, a, b, c, d);
		}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i)
			out[k * w + i] = big[((int)(z & 1) + k) * bw + (int)(x & 1) + i];
	free(parent);
	free(big);
	return out;
}

/* AddIsland: land grows into ocean corners, land sometimes drops out. Parent region is one cell larger on every side. */
static int *gen_add_island(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int pw = w + 2;
	int *p = gen(layer->parent, x - 1, z - 1, pw, h + 2);
	int *out = cells_alloc(w, h);
	int i, k;
	if (!p || !out) {
		free(p);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int center = p[(k + 1) * pw + i + 1];
			int corners[4];
			int res = 0, cnt = 1, j, value;
			u64 seed = cseed(layer->world, x + i, z + k);
			corners[0] = p[k * pw + i];
			corners[1] = p[k * pw + i + 2];
			corners[2] = p[(k + 2) * pw + i];
			corners[3] = p[(k + 2) * pw + i + 2];
			if (center == 0) {
				int any = 0;
				for (j = 0; j < 4; ++j)
					if (corners[j] != 0) any = 1;
				value = 0;
				if (any) {
					for (j = 0; j < 4; ++j)
						if (corners[j] != 0) {
							if (nint(&seed, layer->world, cnt) == 0) res = corners[j];
							++cnt;
						}
					value = nint(&seed, layer->world, 3) == 0 ? res : (res == 4 ? 4 : 0);
				}
			} else if (center > 0) {
				if (corners[0] != 0 && corners[1] != 0 && corners[2] != 0 && corners[3] != 0) value = center;
				else value = nint(&seed, layer->world, 5) == 0 ? (center == 4 ? 4 : 0) : center;
			} else {
				value = center;
			}
			out[k * w + i] = value;
		}
	free(p);
	return out;
}

/* AddSnow: some land becomes cold (3) or ice (4) land; land is 1 otherwise. */
static int *gen_add_snow(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int pw = w + 2;
	int *p = gen(layer->parent, x - 1, z - 1, pw, h + 2);
	int *out = cells_alloc(w, h);
	int i, k;
	if (!p || !out) {
		free(p);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int center = p[(k + 1) * pw + i + 1];
			u64 seed = cseed(layer->world, x + i, z + k);
			if (center == 0) {
				out[k * w + i] = 0;
			} else {
				int r = nint(&seed, layer->world, 6);
				out[k * w + i] = r == 0 ? 4 : (r == 1 ? 3 : 1);
			}
		}
	free(p);
	return out;
}

/* RemoveTooMuchOcean: some lonely ocean cells become land. */
static int *gen_remove_ocean(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int pw = w + 2;
	int *p = gen(layer->parent, x - 1, z - 1, pw, h + 2);
	int *out = cells_alloc(w, h);
	int i, k;
	if (!p || !out) {
		free(p);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int center = p[(k + 1) * pw + i + 1];
			int north = p[k * pw + i + 1], east = p[(k + 1) * pw + i + 2];
			int west = p[(k + 1) * pw + i], south = p[(k + 2) * pw + i + 1];
			int value = center;
			u64 seed = cseed(layer->world, x + i, z + k);
			if (center == 0 && north == 0 && east == 0 && west == 0 && south == 0 && nint(&seed, layer->world, 2) == 0) value = 1;
			out[k * w + i] = value;
		}
	free(p);
	return out;
}



/* MushroomIsland: rare mushroom islands in the middle of empty ocean (diagonal corners and centre tested). */
static int *gen_mushroom(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int pw = w + 2;
	int *p = gen(layer->parent, x - 1, z - 1, pw, h + 2);
	int *out = cells_alloc(w, h);
	int i, k;
	if (!p || !out) {
		free(p);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int center = p[(k + 1) * pw + i + 1];
			int nw = p[k * pw + i], ne = p[k * pw + i + 2];
			int sw = p[(k + 2) * pw + i], se = p[(k + 2) * pw + i + 2];
			int value = center;
			u64 seed = cseed(layer->world, x + i, z + k);
			if (center == 0 && nw == 0 && ne == 0 && sw == 0 && se == 0 && nint(&seed, layer->world, 100) == 0)
				value = ID_MUSHROOM_ISLAND;
			out[k * w + i] = value;
		}
	free(p);
	return out;
}

/* DeepOcean: ocean surrounded by ocean on all four sides becomes deep ocean. */
static int *gen_deep_ocean(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int pw = w + 2;
	int *p = gen(layer->parent, x - 1, z - 1, pw, h + 2);
	int *out = cells_alloc(w, h);
	int i, k;
	if (!p || !out) {
		free(p);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int center = p[(k + 1) * pw + i + 1];
			int north = p[k * pw + i + 1], east = p[(k + 1) * pw + i + 2];
			int west = p[(k + 1) * pw + i], south = p[(k + 2) * pw + i + 1];
			out[k * w + i] = (center == 0 && north == 0 && east == 0 && west == 0 && south == 0) ? ID_DEEP_OCEAN : center;
		}
	free(p);
	return out;
}

/* Biome: land gets a climate-specific biome. Temperature bits (0xF00) are set by the special layer. */
static int *gen_biome(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	static const int warm[6] = { ID_DESERT, ID_DESERT, ID_DESERT, ID_SAVANNA, ID_SAVANNA, ID_PLAINS };
	static const int cool[6] = { ID_FOREST, ID_ROOFED_FOREST, ID_EXTREME_HILLS, ID_PLAINS, ID_BIRCH_FOREST, ID_SWAMPLAND };
	static const int cold[4] = { ID_FOREST, ID_EXTREME_HILLS, ID_TAIGA, ID_PLAINS };
	static const int ice[4] = { ID_ICE_PLAINS, ID_ICE_PLAINS, ID_ICE_PLAINS, ID_COLD_TAIGA };
	int *p = gen(layer->parent, x, z, w, h);
	int *out = cells_alloc(w, h);
	int i, k;
	if (!p || !out) {
		free(p);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int v = p[k * w + i];
			int temp = (v >> 8) & 15;
			int value;
			u64 seed = cseed(layer->world, x + i, z + k);
			v &= ~0xF00;
			if (is_ocean_id(v) || v == ID_MUSHROOM_ISLAND) value = v;
			else if (v == CLIMATE_WARM) value = temp > 0 ? (nint(&seed, layer->world, 3) == 0 ? ID_MESA_PLATEAU : ID_MESA_PLATEAU_F)
				: warm[nint(&seed, layer->world, 6)];
			else if (v == CLIMATE_COOL) value = temp > 0 ? ID_JUNGLE : cool[nint(&seed, layer->world, 6)];
			else if (v == CLIMATE_COLD) value = temp > 0 ? ID_MEGA_TAIGA : cold[nint(&seed, layer->world, 4)];
			else if (v == CLIMATE_ICE) value = ice[nint(&seed, layer->world, 4)];
			else value = ID_MUSHROOM_ISLAND;
			out[k * w + i] = value;
		}
	free(p);
	return out;
}

/* Edge: cool and warm biomes next to each other get a transition biome. */
static int *gen_edge_cool(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int pw = w + 2;
	int *p = gen(layer->parent, x - 1, z - 1, pw, h + 2);
	int *out = cells_alloc(w, h);
	int i, k;
	if (!p || !out) {
		free(p);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int c = p[(k + 1) * pw + i + 1];
			int n = p[k * pw + i + 1], e = p[(k + 1) * pw + i + 2];
			int wv = p[(k + 1) * pw + i], s = p[(k + 2) * pw + i + 1];
			int value = c;
			if (c == 1 && (n == 3 || e == 3 || wv == 3 || s == 3 || n == 4 || e == 4 || wv == 4 || s == 4)) value = 2;
			out[k * w + i] = value;
		}
	free(p);
	return out;
}

static int *gen_edge_heat(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int pw = w + 2;
	int *p = gen(layer->parent, x - 1, z - 1, pw, h + 2);
	int *out = cells_alloc(w, h);
	int i, k;
	if (!p || !out) {
		free(p);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int c = p[(k + 1) * pw + i + 1];
			int n = p[k * pw + i + 1], e = p[(k + 1) * pw + i + 2];
			int wv = p[(k + 1) * pw + i], s = p[(k + 2) * pw + i + 1];
			int value = c;
			if (c == 4 && (n == 1 || e == 1 || wv == 1 || s == 1 || n == 2 || e == 2 || wv == 2 || s == 2)) value = 3;
			out[k * w + i] = value;
		}
	free(p);
	return out;
}

/* Special: some non-ocean cells get a temperature (bits 8 to 11) that the biome layer reads. */
static int *gen_edge_special(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int *p = gen(layer->parent, x, z, w, h);
	int *out = cells_alloc(w, h);
	int i, k;
	if (!p || !out) {
		free(p);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int v = p[k * w + i];
			u64 seed = cseed(layer->world, x + i, z + k);
			if (v != 0 && nint(&seed, layer->world, 13) == 0)
				v |= ((1 + nint(&seed, layer->world, 15)) << 8) & 0xF00;
			out[k * w + i] = v;
		}
	free(p);
	return out;
}

/* BiomeEdge (1.7.10 GenLayerBiomeEdge, seed 1000). */
static int *gen_biome_edge(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int pw = w + 2;
	int *p = gen(layer->parent, x - 1, z - 1, pw, h + 2);
	int *out = cells_alloc(w, h);
	int i, k;
	if (!p || !out) {
		free(p);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int c = p[(k + 1) * pw + i + 1];
			int n = p[k * pw + i + 1], e = p[(k + 1) * pw + i + 2];
			int wv = p[(k + 1) * pw + i], s = p[(k + 2) * pw + i + 1];
			out[k * w + i] = biome_edge_value(c, n, e, wv, s);
		}
	free(p);
	return out;
}

/* Hills mix (1.7.10 GenLayerRiverMix, seed 1000): biome from the biome parent, hilly variants from river parity. */
static int *gen_hills(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int pw = w + 2, ph = h + 2;
	int *biome = gen(layer->parent, x - 1, z - 1, pw, ph);
	int *river = biome ? gen(layer->other, x - 1, z - 1, pw, ph) : NULL;
	int *out = cells_alloc(w, h);
	int i, k;
	if (!biome || !river || !out) {
		free(biome);
		free(river);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int b = biome[(k + 1) * pw + i + 1];
			int r = river[(k + 1) * pw + i + 1];
			int rr = (r - 2) % 29 == 0;
			int value = b;
			u64 seed = cseed(layer->world, x + i, z + k);
			if (b != 0 && r >= 2 && (r - 2) % 29 == 1 && b < 128) {
				value = mutated_registered(b + 128) ? b + 128 : b;
			} else if (nint(&seed, layer->world, 3) == 0 || rr) {
				int k2 = hills_table(&seed, layer->world, b);
				if (rr && k2 != b) k2 = mutated_registered(k2 + 128) ? k2 + 128 : b;
				if (k2 == b) {
					value = b;
				} else {
					int cnt = biomes_similar(biome[k * pw + i + 1], b)
						+ biomes_similar(biome[(k + 1) * pw + i + 2], b)
						+ biomes_similar(biome[(k + 1) * pw + i], b)
						+ biomes_similar(biome[(k + 2) * pw + i + 1], b);
					value = cnt >= 3 ? k2 : b;
				}
			}
			out[k * w + i] = value;
		}
	free(biome);
	free(river);
	return out;
}

/* RiverInit: rivers start at random positions over land. */
static int *gen_river_init(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int *p = gen(layer->parent, x, z, w, h);
	int *out = cells_alloc(w, h);
	int i, k;
	if (!p || !out) {
		free(p);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int v = p[k * w + i];
			u64 seed = cseed(layer->world, x + i, z + k);
			out[k * w + i] = v > 0 ? nint(&seed, layer->world, 299999) + 2 : 0;
		}
	free(p);
	return out;
}

static int river_class(int v)
{
	return v < 2 ? v : 2 + (v & 1);
}

/* River: a river cell (7) wherever the neighbourhood is not uniform, -1 otherwise. */
static int *gen_river(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int pw = w + 2;
	int *p = gen(layer->parent, x - 1, z - 1, pw, h + 2);
	int *out = cells_alloc(w, h);
	int i, k;
	if (!p || !out) {
		free(p);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int c = river_class(p[(k + 1) * pw + i + 1]);
			int n = river_class(p[k * pw + i + 1]), e = river_class(p[(k + 1) * pw + i + 2]);
			int wv = river_class(p[(k + 1) * pw + i]), s = river_class(p[(k + 2) * pw + i + 1]);
			out[k * w + i] = (c == n && c == e && c == wv && c == s) ? -1 : ID_RIVER;
		}
	free(p);
	return out;
}

/* Smooth: removes single-cell spikes; a random pick when both pairs agree. */
static int *gen_smooth(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int pw = w + 2;
	int *p = gen(layer->parent, x - 1, z - 1, pw, h + 2);
	int *out = cells_alloc(w, h);
	int i, k;
	if (!p || !out) {
		free(p);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int west = p[(k + 1) * pw + i], east = p[(k + 1) * pw + i + 2];
			int north = p[k * pw + i + 1], south = p[(k + 2) * pw + i + 1];
			int c = p[(k + 1) * pw + i + 1];
			int value = c;
			if (west == east && north == south) {
				u64 seed = cseed(layer->world, x + i, z + k);
				value = nint(&seed, layer->world, 2) == 0 ? west : north;
			} else if (west == east) {
				value = west;
			} else if (north == south) {
				value = north;
			}
			out[k * w + i] = value;
		}
	free(p);
	return out;
}

/* RareBiome: rarely plains become sunflower plains (129). */
static int *gen_rare_biome(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int pw = w + 2;
	int *p = gen(layer->parent, x - 1, z - 1, pw, h + 2);
	int *out = cells_alloc(w, h);
	int i, k;
	if (!p || !out) {
		free(p);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int center = p[(k + 1) * pw + i + 1];
			u64 seed = cseed(layer->world, x + i, z + k);
			out[k * w + i] = (nint(&seed, layer->world, 57) == 0 && center == ID_PLAINS) ? 129 : center;
		}
	free(p);
	return out;
}

/* Shore (1.7.10 GenLayerShore, seed 1000): jungle, mushroom and mesa edges next to ocean. Beaches are set later in terrain.c. */
static int *gen_shore(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int pw = w + 2;
	int *p = gen(layer->parent, x - 1, z - 1, pw, h + 2);
	int *out = cells_alloc(w, h);
	int i, k;
	if (!p || !out) {
		free(p);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i) {
			int c = p[(k + 1) * pw + i + 1];
			int n = p[k * pw + i + 1], e = p[(k + 1) * pw + i + 2];
			int wv = p[(k + 1) * pw + i], s = p[(k + 2) * pw + i + 1];
			out[k * w + i] = shore_value(c, n, e, wv, s);
		}
	free(p);
	return out;
}

/* RiverMix (1.7.10 GenLayerRiverMix, seed 100): rivers and frozen or mushroom rivers cut into the biome map. */
static int *gen_river_mix(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int *biome = gen(layer->parent, x, z, w, h);
	int *river = biome ? gen(layer->other, x, z, w, h) : NULL;
	int *out = cells_alloc(w, h);
	int i, k;
	if (!biome || !river || !out) {
		free(biome);
		free(river);
		free(out);
		return NULL;
	}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i)
			out[k * w + i] = river_mix_value(biome[k * w + i], river[k * w + i]);
	free(biome);
	free(river);
	return out;
}

/* Voronoi zoom: each block takes the biome of the nearest jittered parent point (1.7.10 GenLayerVoronoiZoom, seed 10). */
static double voronoi_jitter(u64 *seed, u64 world)
{
	return ((double)nint(seed, world, 1024) / 1024.0 - 0.5) * 3.6;
}

static double sq(double v)
{
	return v * v;
}

/*
 * The four-block cells last asked for, in squares of TILE_SIDE. A run of the layers costs nearly the same for one cell as for a thousand, since most of
 * it goes into the coarse layers above, and every chunk asks for its own cells several times over, its neighbours for the ones along the edge.
 */
#define TILE_BITS 5
#define TILE_SIDE (1 << TILE_BITS)
#define TILE_TABLE 8 /* each way: a thousand blocks, more than the farthest view */
#define DIRECT_CELLS 4 /* a spot this small in a square that is not here is looked up alone: it is mostly far away and not asked for again */
static struct {
	s32 x, z;
	u8 made;
	u8 cell[TILE_SIDE * TILE_SIDE];
} tiles[TILE_TABLE][TILE_TABLE];
static GenChain chain; /* of the seed below, like the tiles */
static u64 chain_seed;
static int chain_made;

static void build_chain(u64 seed, GenChain *out);

static void chain_check(void)
{
	int i, j;
	if (chain_made && chain_seed == (u64)world_seed) return;
	build_chain((u64)world_seed, &chain);
	chain_seed = (u64)world_seed;
	chain_made = 1;
	for (i = 0; i < TILE_TABLE; ++i)
		for (j = 0; j < TILE_TABLE; ++j) tiles[i][j].made = 0;
}

static int tile_here(s32 tx, s32 tz)
{
	return tiles[tx & (TILE_TABLE - 1)][tz & (TILE_TABLE - 1)].made && tiles[tx & (TILE_TABLE - 1)][tz & (TILE_TABLE - 1)].x == tx
		&& tiles[tx & (TILE_TABLE - 1)][tz & (TILE_TABLE - 1)].z == tz;
}

/* Makes the first square missing under some cells. 0 when all are here, -1 without memory. */
static int tile_step(int x, int z, int w, int h)
{
	int tx, tz, i, *values;
	for (tx = x >> TILE_BITS; tx <= (x + w - 1) >> TILE_BITS; ++tx)
		for (tz = z >> TILE_BITS; tz <= (z + h - 1) >> TILE_BITS; ++tz) {
			const int a = tx & (TILE_TABLE - 1), b = tz & (TILE_TABLE - 1);
			if (tile_here(tx, tz)) continue;
			tiles[a][b].made = 0;
			values = gen(chain.biome, tx * TILE_SIDE, tz * TILE_SIDE, TILE_SIDE, TILE_SIDE);
			if (!values) return -1;
			for (i = 0; i < TILE_SIDE * TILE_SIDE; ++i) tiles[a][b].cell[i] = (u8)values[i];
			free(values);
			tiles[a][b].x = tx;
			tiles[a][b].z = tz;
			tiles[a][b].made = 1;
			return 1;
		}
	return 0;
}

static int cell_at(int x, int z)
{
	return tiles[x >> TILE_BITS & (TILE_TABLE - 1)][z >> TILE_BITS & (TILE_TABLE - 1)].cell[(z & (TILE_SIDE - 1)) << TILE_BITS | (x & (TILE_SIDE - 1))];
}

/* Whether the squares under these cells are here, made if need be. 0 leaves the caller to run the layers itself. */
static int cells_ready(int x, int z, int w, int h)
{
	int step;
	if (w > TILE_SIDE || h > TILE_SIDE) return 0;
	if (w * h <= DIRECT_CELLS && !(tile_here(x >> TILE_BITS, z >> TILE_BITS) && tile_here((x + w - 1) >> TILE_BITS, z >> TILE_BITS)
		&& tile_here(x >> TILE_BITS, (z + h - 1) >> TILE_BITS) && tile_here((x + w - 1) >> TILE_BITS, (z + h - 1) >> TILE_BITS))) return 0;
	do step = tile_step(x, z, w, h);
	while (step > 0);
	return !step;
}

int biome_cells_step(int cell_x, int cell_z, int w, int h)
{
	chain_check();
	return tile_step(cell_x, cell_z, w, h) > 0;
}

/* The cells under a piece of the block layer. */
static int *voronoi_cells(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	int *out, i, k;
	if (layer != chain.biome || !cells_ready((int)x, (int)z, w, h)) return gen(layer, x, z, w, h);
	out = cells_alloc(w, h);
	for (k = 0; out && k < h; ++k)
		for (i = 0; i < w; ++i) out[k * w + i] = cell_at((int)x + i, (int)z + k);
	return out;
}

/* A parent point of the block layer, off its place by up to 1.8 blocks. */
typedef struct {
	double x, z;
} Jitter;

static Jitter voronoi_point(const GenLayer *layer, s64 x, s64 z)
{
	u64 seed = cseed(layer->world, 4 * x, 4 * z);
	Jitter at;
	at.x = voronoi_jitter(&seed, layer->world);
	at.z = voronoi_jitter(&seed, layer->world);
	return at;
}

static int *gen_voronoi(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	s64 xp = x - 2, zp = z - 2;
	s64 px = xp >> 2, pz = zp >> 2;
	int ox = (int)(xp & 3), oz = (int)(zp & 3);
	int pw = ((ox + w - 1) >> 2) + 2, ph = ((oz + h - 1) >> 2) + 2;
	int bw = (pw - 1) * 4, bh = (ph - 1) * 4;
	int *p, *big, *out;
	int i, k, sx, sz;

	p = voronoi_cells(layer->parent, px, pz, pw, ph);
	big = cells_alloc(bw, bh);
	out = cells_alloc(w, h);
	if (!p || !big || !out) {
		free(p);
		free(big);
		free(out);
		return NULL;
	}
	for (k = 0; k < ph - 1; ++k)
		for (i = 0; i < pw - 1; ++i) {
			int va = p[k * pw + i] & 255;
			int vb = p[k * pw + i + 1] & 255;
			int vc = p[(k + 1) * pw + i] & 255;
			int vd = p[(k + 1) * pw + i + 1] & 255;
			double xa, za, xb, zb, xc, zc, xd, zd;
			Jitter at;

			if (va == vb && va == vc && va == vd) { /* whichever is nearest */
				for (sx = 0; sx < 4; ++sx)
					for (sz = 0; sz < 4; ++sz) big[(4 * k + sx) * bw + 4 * i + sz] = va;
				continue;
			}
			at = voronoi_point(layer, px + i, pz + k);
			xa = at.x;
			za = at.z;
			at = voronoi_point(layer, px + i + 1, pz + k);
			xb = at.x + 4.0;
			zb = at.z;
			at = voronoi_point(layer, px + i, pz + k + 1);
			xc = at.x;
			zc = at.z + 4.0;
			at = voronoi_point(layer, px + i + 1, pz + k + 1);
			xd = at.x + 4.0;
			zd = at.z + 4.0;

			for (sx = 0; sx < 4; ++sx)
				for (sz = 0; sz < 4; ++sz) {
					double da = sq(sx - za) + sq(sz - xa);
					double db = sq(sx - zb) + sq(sz - xb);
					double dc = sq(sx - zc) + sq(sz - xc);
					double dd = sq(sx - zd) + sq(sz - xd);
					int v;
					if (da < db && da < dc && da < dd) v = va;
					else if (db < da && db < dc && db < dd) v = vb;
					else if (dc < da && dc < db && dc < dd) v = vc;
					else v = vd;
					big[(4 * k + sx) * bw + 4 * i + sz] = v;
				}
		}
	for (k = 0; k < h; ++k)
		for (i = 0; i < w; ++i)
			out[k * w + i] = big[(oz + k) * bw + ox + i];
	free(p);
	free(big);
	return out;
}

static int *gen(GenLayer *layer, s64 x, s64 z, int w, int h)
{
	if (!layer || w <= 0 || h <= 0) return NULL;
	switch (layer->kind) {
	case GL_ISLAND: return gen_island(layer, x, z, w, h);
	case GL_ZOOM: return gen_zoom(layer, x, z, w, h, 0);
	case GL_FUZZY_ZOOM: return gen_zoom(layer, x, z, w, h, 1);
	case GL_ADD_ISLAND: return gen_add_island(layer, x, z, w, h);
	case GL_ADD_SNOW: return gen_add_snow(layer, x, z, w, h);
	case GL_REMOVE_OCEAN: return gen_remove_ocean(layer, x, z, w, h);
	case GL_MUSHROOM: return gen_mushroom(layer, x, z, w, h);
	case GL_DEEP_OCEAN: return gen_deep_ocean(layer, x, z, w, h);
	case GL_BIOME: return gen_biome(layer, x, z, w, h);
	case GL_EDGE_COOL: return gen_edge_cool(layer, x, z, w, h);
	case GL_EDGE_HEAT: return gen_edge_heat(layer, x, z, w, h);
	case GL_EDGE_SPECIAL: return gen_edge_special(layer, x, z, w, h);
	case GL_BIOME_EDGE: return gen_biome_edge(layer, x, z, w, h);
	case GL_HILLS: return gen_hills(layer, x, z, w, h);
	case GL_RIVER_INIT: return gen_river_init(layer, x, z, w, h);
	case GL_RIVER: return gen_river(layer, x, z, w, h);
	case GL_SMOOTH: return gen_smooth(layer, x, z, w, h);
	case GL_RARE_BIOME: return gen_rare_biome(layer, x, z, w, h);
	case GL_SHORE: return gen_shore(layer, x, z, w, h);
	case GL_RIVER_MIX: return gen_river_mix(layer, x, z, w, h);
	case GL_VORONOI: return gen_voronoi(layer, x, z, w, h);
	}
	return NULL;
}

/* Builds the full 1.7.10 chain for the world seed (same order and seeds as GenLayer.initializeAllBiomeGenerators). */
static void build_chain(u64 seed, GenChain *out)
{
	GenLayer *layer, *river_init, *biome_edge, *hills, *rare, *river, *smooth_river;
	int i;

	gen_pool_used = 0;

	/* Island (4096 blocks) to A (256 blocks). */
	layer = layer_make(GL_ISLAND, seed, 1, NULL, NULL);
	layer = layer_make(GL_FUZZY_ZOOM, seed, 2000, layer, NULL);
	layer = layer_make(GL_ADD_ISLAND, seed, 1, layer, NULL);
	layer = layer_make(GL_ZOOM, seed, 2001, layer, NULL);
	layer = layer_make(GL_ADD_ISLAND, seed, 2, layer, NULL);
	layer = layer_make(GL_ADD_ISLAND, seed, 50, layer, NULL);
	layer = layer_make(GL_ADD_ISLAND, seed, 70, layer, NULL);
	layer = layer_make(GL_REMOVE_OCEAN, seed, 2, layer, NULL);
	layer = layer_make(GL_ADD_SNOW, seed, 2, layer, NULL);
	layer = layer_make(GL_ADD_ISLAND, seed, 3, layer, NULL);
	layer = layer_make(GL_EDGE_COOL, seed, 2, layer, NULL);
	layer = layer_make(GL_EDGE_HEAT, seed, 2, layer, NULL);
	layer = layer_make(GL_EDGE_SPECIAL, seed, 3, layer, NULL);
	layer = layer_make(GL_ZOOM, seed, 2002, layer, NULL);
	layer = layer_make(GL_ZOOM, seed, 2003, layer, NULL);
	layer = layer_make(GL_ADD_ISLAND, seed, 4, layer, NULL);
	layer = layer_make(GL_MUSHROOM, seed, 5, layer, NULL);
	layer = layer_make(GL_DEEP_OCEAN, seed, 4, layer, NULL);

	/* A feeds the biome layer and the river initialisation. */
	river_init = layer_make(GL_RIVER_INIT, seed, 100, layer, NULL);
	layer = layer_make(GL_BIOME, seed, 200, layer, NULL);

	/* Biome path: two zooms (64 blocks), edge, then hills mixed with the river path (also two zooms). */
	biome_edge = layer_make(GL_BIOME_EDGE, seed, 1000, zoom_chain(seed, layer, 2, 1000), NULL);
	hills = layer_make(GL_HILLS, seed, 1000, biome_edge, zoom_chain(seed, river_init, 2, 1000));

	/* Rare biomes, then four zooms (4 blocks) with the third-zoom addition and shore; then smooth. */
	rare = layer_make(GL_RARE_BIOME, seed, 1001, hills, NULL);
	for (i = 0; i < 4; ++i) {
		rare = layer_make(GL_ZOOM, seed, 1000 + (u64)i, rare, NULL);
		if (i == 0) rare = layer_make(GL_ADD_ISLAND, seed, 3, rare, NULL);
		if (i == 1) rare = layer_make(GL_SHORE, seed, 1000, rare, NULL);
	}
	rare = layer_make(GL_SMOOTH, seed, 1000, rare, NULL);

	/* River path: six zooms in total (from 256 to 4 blocks), river, then smooth. */
	river = layer_make(GL_RIVER, seed, 1, zoom_chain(seed, zoom_chain(seed, river_init, 2, 1000), 4, 1000), NULL);
	smooth_river = layer_make(GL_SMOOTH, seed, 1000, river, NULL);

	out->biome = layer_make(GL_RIVER_MIX, seed, 100, rare, smooth_river);
	out->vor = layer_make(GL_VORONOI, seed, 10, out->biome, NULL);
}

/* Runs the chain for the w by h region at (x, z) of the given layer. Failed allocations give ocean. */
static void biome_fill(int vor, s64 x, s64 z, int w, int h, u8 *out)
{
	int *values, i, k, n = w * h;
	chain_check();
	if (!vor && cells_ready((int)x, (int)z, w, h)) {
		for (k = 0; k < h; ++k)
			for (i = 0; i < w; ++i) out[k * w + i] = (u8)cell_at((int)x + i, (int)z + k);
		return;
	}
	values = gen(vor ? chain.vor : chain.biome, x, z, w, h);
	for (i = 0; i < n; ++i) out[i] = values ? (u8)values[i] : (u8)ID_OCEAN;
	free(values);
}

void biome_cells(int cell_x, int cell_z, int w, int h, u8 *out)
{
	biome_fill(0, cell_x, cell_z, w, h, out);
}

void biome_blocks(int x, int z, int w, int h, u8 *out)
{
	biome_fill(1, x, z, w, h, out);
}

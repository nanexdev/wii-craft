#pragma once
#include "common.h"

u32 noise_hash(int x, int z);
/* Grows the tree of the sapling at a world cell. Returns 0 when there is no room. */
int grow_sapling(int x, int y, int z);
void apply_block_edits(WorldChunk *chunk);
const BiomeDef *biome_def(int biome);
/* 0xRRGGBB of a tint kind in a biome. Glass and other untinted tint layer faces are white. */
static inline u32 biome_tint(int biome, int kind) { return kind == TINT_PLAIN ? 0xFFFFFF : biome_def(biome)->tint[kind]; }
int carve_chunk_step(WorldChunk *chunk);
void place_nether_quartz(WorldChunk *chunk);
void place_ore_spec(WorldChunk *chunk, int spec);
void record_root_blocks(WorldChunk *chunk);
int decorate_chunk_step(WorldChunk *chunk);
const char *decorate_step_name(const WorldChunk *chunk);
int retree_chunk_step(WorldChunk *chunk);
void retree_chunk_finish(WorldChunk *chunk);

/* A tree as distant land shows it: a trunk under a few boxes of leaves. Places count in blocks from the trunk's foot, heights from the block it begins on, and the
 * ends are not included. A box is for the kinds of detail nearest to furthest only, see farland.c. */
typedef struct {
	s8 x0, z0, x1, z1;
	u8 low, high;
	u8 nearest, furthest;
} FarClump;
#define FAR_CLUMP_MAX 14
#define FAR_TREE_REACH 8 /* no leaf is further from the foot */
typedef struct {
	FarClump clump[FAR_CLUMP_MAX];
	u8 count;
	u8 trunk, width; /* height and width of the trunk */
	BlockId log, leaves;
} FarTree;
void far_tree_site(int chunk_x, int chunk_z, int cell, int *local_x, int *local_z); /* cell is x / 4 + z / 4 * 4 in the chunk */
int far_tree_grows(int chunk_x, int chunk_z, int cell, int biome); /* whether one is tried at a site at all */
int far_tree_at(int chunk_x, int chunk_z, int cell, int biome, int base, FarTree *tree); /* of a site where one grows: base is the highest ground block there. 0 when it does not stand after all */

/* What grows on the ground of a chunk that is not there: grass, ferns, flowers, dead bushes and cacti, from the rolls the chunk itself will make. */
#define FAR_PLANT_SOURCES 4
typedef struct {
	int chunk_x, chunk_z;
	int biome[FAR_PLANT_SOURCES]; /* at the middle of the chunk, of the one before it in x, the one before it in z and the one before it in both */
	int (*top)(int chunk_x, int chunk_z, int x, int z); /* the highest ground block at a place, up to 8 outside the chunk */
	BlockId ground[CHUNK_SIZE][CHUNK_SIZE]; /* that block */
	u8 base[CHUNK_SIZE][CHUNK_SIZE]; /* where a plant would stand, or 0 */
	BlockId plant[CHUNK_SIZE][CHUNK_SIZE]; /* what does: BLOCK_AIR before */
	u8 tall[CHUNK_SIZE][CHUNK_SIZE]; /* in blocks */
} FarPlants;
void far_plants(FarPlants *far);

/* Cuts below this y are filled with lava, as in 1.7.10. */
#define CARVE_LAVA_Y 10
int biome_flower(int biome, int x, int z, u32 roll);
int biome_freezes(int biome, int x, int y, int z); /* whether what falls there is snow: BiomeGenBase.getFloatTemperature under 0.15. y is a height of this world */

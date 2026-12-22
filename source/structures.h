#pragma once
#include "blockdata.h"

/*
 * The structures of 1.7.10. A structure is a function of the world seed: every chunk it reaches works out the same list of pieces and
 * writes its own part. Entities and the contents of chests are made once, told apart by a block edit at their cell.
 */
#define STRUCTURE_STEPS 6

void structure_step(WorldChunk *chunk, int step);
/* The structures that stand on the ground, once more: trees replayed over a chunk may have grown into them. */
void structure_surface_replay(WorldChunk *chunk);
/* A chest tile just made: fills it when the chest came with a structure and nobody has opened it. */
void structure_loot_open(TileEntity *tile);
int structure_loot_waiting(int x, int y, int z);
void structures_reset(void);
void structures_nearest_stronghold(f32 x, f32 z, f32 *out_x, f32 *out_y, f32 *out_z);
int structures_place_eye(int x, int y, int z); /* puts an eye in the frame there; 0 when there is none to fill */
void structures_update(void); /* brings in the mobs that waited for their chunk */
/* Whether a cell is inside a witch hut, where only witches spawn. */
int structure_witch_hut(int x, int y, int z);

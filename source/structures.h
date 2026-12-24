#pragma once
#include "blockdata.h"

/*
 * The structures of 1.7.10. A structure is a function of the world seed: every chunk it reaches works out the same list of pieces and
 * writes its own part. Entities and the contents of chests are made once, told apart by a block edit at their cell.
 */
#define STRUCTURE_STEPS 6
#define STRUCTURE_UNDER_STEPS 2 /* the first steps are the underground ones, run before the lakes */

/* Runs a part of one step. Returns 1 while the same step has more to do. */
int structure_step(WorldChunk *chunk, int step);
/* Writes a part of the Nether fortresses into a chunk just carved. Returns 1 while there is more. */
int fortress_step(WorldChunk *chunk);
/* Whether a cell lies in a fortress, where its own mobs spawn: 1 within a piece, 2 elsewhere in the bounds of the whole. */
int fortress_at(int x, int y, int z);
/* Works out a part of what the replay below needs. Returns 1 while there is more; the replay is short once this returned 0. */
int structure_surface_prepare(WorldChunk *chunk);
/* The structures that stand on the ground, once more: trees replayed over a chunk may have grown into them. All in one call, since the
 * chunk is in play and its block edits go back on top right after. */
void structure_surface_replay(WorldChunk *chunk);
/* A chest tile just made: fills it when the chest came with a structure and nobody has opened it. */
/* What stands on the ground about a chunk, for its lakes and trees, which the game makes after it. Call the first until it returns 0; the others then answer for the
 * chunk and a chunk's width round it. */
int structure_footprint_step(const WorldChunk *chunk);
int structure_footprint_hits(int x, int z, int margin); /* a building or temple within margin of the column, or a road on it */
int structure_village_hits(int x, int z, int size); /* any part of a village in the square */
void structure_tidy_plants(WorldChunk *chunk); /* takes away plants whose ground a building took */
void structure_loot_open(TileEntity *tile);
int structure_loot_waiting(int x, int y, int z);
void structures_reset(void);
void structures_prepare(void); /* lays out what a world has once, behind the loading screen */
void structures_nearest_stronghold(f32 x, f32 z, f32 *out_x, f32 *out_y, f32 *out_z);
int structures_place_eye(int x, int y, int z); /* puts an eye in the frame there; 0 when there is none to fill */
void structures_update(void); /* brings in the mobs that waited for their chunk */
/* Whether a cell is inside a witch hut, where only witches spawn. */
int structure_witch_hut(int x, int y, int z);

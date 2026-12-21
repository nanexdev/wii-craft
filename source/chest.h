#ifndef CHEST_H
#define CHEST_H

#include "common.h"

/* Chest lids: a chest someone has open swings its lid up, as TileEntityChest does (0.1 a tick, eased with 1 - (1 - t)^3 over a quarter turn). The block is meshed without its lid while the lid moves, and the lid is drawn on top. */
typedef struct { int x, y, z; f32 progress; int target; } ChestLid;
#define CHEST_LID_MAX 8

void chest_lid_set(int x, int y, int z, int open);
void chest_lid_update(f32 dt);
void chest_lids_reset(void);
extern ChestLid chest_lids[CHEST_LID_MAX];
extern int chest_lid_count;

#endif

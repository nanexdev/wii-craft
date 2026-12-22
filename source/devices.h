#pragma once
#include "common.h"

/* Blocks that keep their state in the block data byte: doors, trapdoors, fence gates, buttons and signs. */
/* The block a held item places, for items whose block has another id (doors and signs), or BLOCK_AIR. */
int device_item_block(int item);
/* Handles placing for these blocks. Returns 0 when block is not one of them, 1 when the press is used up (whether or not it could be placed). */
int device_place(int block);
/* 1 for a block that takes the use press itself. */
int device_usable(int block);
void device_use(int x, int y, int z);
/* 0 for an open fence gate, which can be walked through. */
int device_collides(int block, int x, int y, int z);
/* 1 when the block has what it hangs on or stands on; -1 when block is not one of these. */
int device_supported(int block, int x, int y, int z);
/* Sets the open state of a door (both halves), trapdoor or fence gate. Returns 1 when it changed. */
int device_set_open(int x, int y, int z, int open);

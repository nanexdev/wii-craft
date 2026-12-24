#pragma once
#include "common.h"

/* The behaviour of the blocks of block2_list.h that do more than stand there. */
int decor_usable(int block);
int decor_takes(int block, int x, int y, int z); /* whether it takes the press with what is held */
void decor_use(int x, int y, int z);
int decor_use_item(int pressed); /* cocoa beans and bone meal on the targeted block */
int decor_place(int item, int pressed); /* items and blocks that need more than one cell or some data; 1 when handled */
void decor_removed(int block, int x, int y, int z, int data); /* a cell of this block is changing to another */
int decor_needs_ground(int block);
int decor_supported(int block, int x, int y, int z); /* -1 for blocks this module does not hold up */
int decor_unsupported_drop(int block); /* what such a block leaves when its support goes, BLOCK_AIR for nothing */
int skull_boxes(int block, unsigned data, ModelBox *out);

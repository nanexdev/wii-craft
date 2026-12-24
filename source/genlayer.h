#pragma once
#include "common.h"

/* Minecraft 1.7.10 biome map, BIOME layer (layer 0 of the chain). Each value covers a 4 by 4 block cell. Cells start at cell_x, cell_z
 * (block coordinate divided by 4) and the output is w by h, row-major by z: out[k * w + i] is the cell at (cell_x + i, cell_z + k).
 * Values are legacy biome ids. */
void biome_cells(int cell_x, int cell_z, int w, int h, u8 *out);

/* Gets the layers behind some cells ready, a square of 32 by 32 at a time. 0 when there is nothing left to do: asking for the cells is a mere copy then. */
int biome_cells_step(int cell_x, int cell_z, int w, int h);

/* Minecraft 1.7.10 VOR layer (layer 1 of the chain): one value per block. out[k * w + i] is the biome at (x + i, z + k). */
void biome_blocks(int x, int z, int w, int h, u8 *out);

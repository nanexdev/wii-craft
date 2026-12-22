#pragma once
#include "common.h"

/* BlockRailBase of 1.7.10. The data holds the shape in its low bits (0 north-south, 1 east-west, 2 to 5 rising east, west, north, south, 6 to 9 the corners south-east, south-west, north-west, north-east) and 16 while powered. */
#define RAIL_SHAPE 15
#define RAIL_POWERED 16

int is_rail(int block);
int rail_shape(int x, int y, int z);
void rail_end(int shape, int end, int *dx, int *dy, int *dz); /* the two ends of a shape */
int rail_place(int block); /* 1 when the press is used up */
void rail_react(int x, int y, int z); /* a neighbour or the power changed */
int rail_supported(int x, int y, int z);
int rail_boxes(int block, unsigned data, ModelBox *out);

#pragma once
#include "common.h"

/* Reads both sheets, so that nothing stalls the first time they are seen. 0 when one is missing. */
int end_draw_load(void);
void draw_end_sky(void);
/* The surface of the End portals, the cells of which the mesher has met. */
void draw_end_portals(void);

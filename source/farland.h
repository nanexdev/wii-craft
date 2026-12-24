#pragma once
#include "mesh.h"

/*
 * Distant land: what lies past the chunks, to look at and nothing else. A place there has no blocks. It is heights and colours, worked out from the same
 * noise, biomes and tree positions the chunks come from, so that what is walked up to is what was seen, and drawn as steps of one colour that get
 * coarser the further off they are.
 *
 * Tiles cover a chunk each. One is shown wherever no finished chunk is, so there is no line between the two that has to be kept.
 */

void far_land_update(void); /* once a frame, before the work and the drawing: follows the player */
u32 far_land_work(u32 budget_us); /* makes what is missing, nearest first. Returns the time it took */
f32 far_land_clear(void); /* blocks from the player to the nearest place that shows nothing yet, or the end of the distant land; 0 when there is none */
void far_land_draw(const ViewFrustum *frustum);
void far_land_drain(void); /* the GPU is done with every list that was given up */
void far_land_forget(void); /* another world, or another dimension of it */

extern u32 debug_far_tiles, debug_far_missing, debug_far_kb, debug_far_hidden;

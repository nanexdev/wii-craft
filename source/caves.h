#pragma once
#include "mesh.h"

/* Recomputes the air connections of one chunk's height bands. Called by mesh.c before a chunk's first slice is rebuilt after a change. */
int cave_update_step(WorldChunk *chunk);

/* Call when blocks of the chunk changed in a way that can open or close air. */
void cave_mark_dirty(WorldChunk *chunk);

/* Searches from the eye through open air, inside the view, and marks which bands of each loaded chunk can be seen. Once per frame. */
void cave_update_visibility(f32 eye_x, f32 eye_y, f32 eye_z, const ViewFrustum *frustum);

/* Bit per band of the slot that the last search reached. Bands with no bit set are not drawn for cube layers. */
u8 cave_visible_bands(int slot);

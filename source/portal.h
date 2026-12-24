#pragma once
#include "common.h"

/* The portals. The Nether's: the block (BlockPortal and its Size), standing in one, and where it leads (Teleporter). A portal cell's data byte is its
 * axis, 1 along x and 2 along z, as the game's metadata. The End's is a surface that takes whoever touches it at once,
 * to the End, and from there home. */

#define PORTAL_MAX 512 /* cells drawn at once */

/* A fire is about to burn here: opens a portal instead when obsidian frames the place. 1 when it did. */
int portal_light(int x, int y, int z);
/* A block changed: portals beside it whose frame no longer holds go out. */
void portal_changed(int x, int y, int z, int old, int block);
void portal_register(int x, int y, int z); /* the mesher met a cell */
void end_portal_register(int x, int y, int z);
/* Counts the time in a portal and goes through when it is up. Call once a frame, before anything reads the player's place. */
void portal_update(f32 ticks);
/* How far the swirl has come over the view, 0 to 1. */
f32 portal_view(void);
/* While the swirl grows the view is stretched along a turning axis, given in eye space. 0 when it is not. */
int portal_warp(f32 axis[3], f32 *stretch);
/* The cells the mesher has met, for draw_portals. */
extern s32 portal_cells[PORTAL_MAX][3];
extern int portal_cell_count;
#define END_PORTAL_MAX 128 /* a stronghold has nine, the fountain twenty */
extern s32 end_portal_cells[END_PORTAL_MAX][3];
extern int end_portal_cell_count;
/* Brings a player who died in the Nether to the Overworld. 0 when that failed. */
int portal_wake_in_overworld(void);
/* What lies on the ground of the dimension being left waits in memory for the player's return, as an unloaded chunk's items do. */
void portal_put_away(int dimension);
void portal_bring_back(int dimension);
void portal_forget(void); /* the world is being left */

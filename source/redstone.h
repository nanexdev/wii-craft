#pragma once
#include "common.h"

/*
 * Redstone as 1.7.10 has it: wire, torches, levers, buttons, plates, repeaters, comparators, lamps, pistons, dispensers, droppers,
 * hoppers, daylight sensors, tripwire and trapped chests. A change queues the cells around it, and timed parts wait on a list of
 * scheduled ticks. Directions are face numbers: 0 up, 1 down, 2 south (+z), 3 north, 4 west, 5 east.
 */
void redstone_reset(void);
void redstone_rescan(void); /* after a world loads */
void redstone_update(f32 ticks);
void redstone_changed(int x, int y, int z, int old, int block); /* every block change goes through here */
void redstone_removed(int old, int block, int x, int y, int z, int data); /* a cell of this block is changing to another */
void redstone_notify(int x, int y, int z); /* a part here changed its data */
void redstone_press_button(int x, int y, int z, int ticks);
int redstone_usable(int block);
void redstone_use(int x, int y, int z);
/* Placing for the parts that need data, or an item whose block has another id. 1 when the press is used up. */
int redstone_place(int item);
int redstone_supported(int block, int x, int y, int z); /* -1 for blocks this module does not hold up */
int redstone_is_part(int block);
int powered_at(int x, int y, int z); /* the power arriving at a cell, 0 to 15 */
void redstone_detector(int x, int y, int z); /* a cart is on the detector rail here */
int redstone_item(int block); /* what a part leaves when it is broken, BLOCK_AIR for nothing */
unsigned redstone_links(int block, int x, int y, int z);
void lever_stick(unsigned links, f32 at[8][3]); /* the corners of the leaning stick, in block units */
int lever_bounds(unsigned links, ModelBox *out); /* the one box a lever is picked and outlined by */
int redstone_boxes(int block, unsigned links, ModelBox *out); /* 0 when the block keeps its plain model */

/*
 * Blocks on their way with a piston (TileEntityPiston). The world has them at their end cell from the first moment; for two ticks the
 * mesher leaves those cells out and the renderer draws the blocks sliding in. After that the drawn block waits for the rebuilt mesh.
 */
#define SLIDE_MAX 64
#define SLIDE_TICKS 2.0f
typedef struct {
	s32 x, z;
	u8 y, active;
	u8 hide; /* the cell is left out of the mesh; else a piston's arm drawing in, which is only drawn */
	u8 dir; /* the way it moves, 6 for a base that stands still */
	u8 data;
	u16 block; /* what to draw, or 0 for whatever the cell holds */
	f32 age;
} PistonSlide;
extern PistonSlide piston_slides[SLIDE_MAX];
extern int piston_slide_count;

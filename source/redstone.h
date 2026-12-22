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
int redstone_boxes(int block, unsigned links, ModelBox *out); /* 0 when the block keeps its plain model */

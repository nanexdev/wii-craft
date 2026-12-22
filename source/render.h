#pragma once
#include "common.h"

extern u8 chunk_drawable[CHUNK_SLOT_COUNT];
void render_world(void);
void mark_gpu_pass(int pass);
void draw_target_outline(void);
void draw_break_overlay(void);
void draw_entities(void);
void draw_particles(void);
/* The block a minecart carries: centred at x, y, z, size across, turned to heading. white washes it out, as a lit TNT cart flashes. */
void draw_cargo_block(int block, f32 x, f32 y, f32 z, f32 size, f32 heading, int white);
/* The item in an item frame, centred at x, y, z and facing heading, turned in the plane by quarter turns. */
void draw_framed_item(const ItemStack *stack, f32 x, f32 y, f32 z, f32 heading, int turns);
/* Whether a dropped or held item of this kind is drawn as a block rather than a flat sprite. */
int entity_item_is_cube(int item);

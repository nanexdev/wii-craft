#pragma once
#include "common.h"

/*
 * Arrows, from the 1.7.10 EntityArrow (zc) and its renderer (bnb).
 * Speeds and the 0.05 gravity are in blocks per game tick, as in Minecraft.
 */
#define ARROW_MAX 48
#define ARROW_GRAVITY 0.05f /* blocks per tick, per tick */
#define ARROW_DRAG 0.99f /* share of speed kept per tick in air */
#define ARROW_WATER_DRAG 0.8f /* share of speed kept per tick in water */
#define ARROW_LIFE_TICKS 1200.0f /* ticks a stuck arrow lasts */
#define ARROW_SHAKE_TICKS 7.0f /* ticks after sticking before an arrow can be picked up */
#define ARROW_HIT_MARGIN 0.3f /* blocks the target box grows, as in EntityArrow */

typedef enum { ARROW_NO_PICKUP, ARROW_PICKUP_ANY, ARROW_PICKUP_CREATIVE } ArrowPickup;

typedef struct {
	u8 active;
	u8 in_ground;
	u8 critical;
	u8 punch, flame; /* levels of the bow enchantments */
	u8 pickup; /* ArrowPickup */
	s8 shooter; /* mob index, or -1 for the player */
	BlockId block; /* block the arrow is stuck in */
	s16 gx, gy, gz; /* cell the arrow is stuck in */
	f32 x, y, z; /* position in blocks */
	f32 vx, vy, vz; /* blocks per tick */
	f32 yaw, pitch; /* degrees, as the vanilla entity rotation */
	f32 damage; /* base damage, 2.0 for a bow shot */
	f32 age; /* ticks in the air, the shooter is ignored for the first 5 */
	f32 stuck; /* ticks stuck in a block */
	f32 shake; /* ticks left of the stick wobble, also the pickup delay */
} Arrow;

extern Arrow arrows[ARROW_MAX];

int arrows_load_textures(void);
void arrows_reset(void);
void arrows_update(f32 ticks);
void arrows_draw(void);

/* An arrow from a dispenser, along (dx, dy, dz): EntityArrow with speed 1.1 and 6 inaccuracy, which can be picked up. */
void arrow_shoot_block(f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz);
/* Draws a bow from the hotbar. Call once per frame with the pressed and held input. */
void bow_update(u32 pressed, u32 held, f32 ticks);
/* Charge of the drawn bow in ticks, 0 when it is not being drawn. */
f32 bow_charge(void);
void bow_cancel(void); /* lets go without a shot */

/* Skeleton shot at the player, as EntityArrow(world, shooter, target, speed, inaccuracy). */
Arrow *arrow_shoot_mob(int mob_index, f32 sx, f32 sy, f32 sz, f32 eye_height, f32 tx, f32 ty, f32 tz, f32 target_height, f32 power);

#pragma once
#include "common.h"

/*
 * Small block chips. Spawned when a block breaks and when the player lands from a fall.
 * Each chip is a camera-facing quad textured from a 4x4 sub-square of a block tile.
 */
typedef struct {
	f32 x, y, z; /* centre in blocks */
	f32 vx, vy, vz; /* blocks per tick */
	f32 age, life; /* ticks */
	f32 half; /* half edge in blocks */
	GXColor light;
	int tile; /* atlas tile, block or tint atlas */
	u8 tinted; /* 1 when sampled from the tint atlas */
	u8 on_ground; /* 1 while resting on a solid block */
	f32 cell_u, cell_v; /* sub-square offset of the tile, 0 to 3 quarter tiles, continuous as vanilla */
	u8 active;
	u8 type; /* ParticleType */
	u8 sprite; /* cell of the 16 by 16 particle sheet, for sprite types */
	f32 base; /* sprite scale at spawn: the half edge is 0.1 times the current scale */
} Particle;

/* Chips come from the block atlas; every other type is a cell of textures/particle/particles.png. */
typedef enum { PT_CHIP, PT_SMOKE, PT_FLAME, PT_LAVA, PT_SPLASH, PT_BUBBLE, PT_DRIP_WATER, PT_DRIP_LAVA, PT_HEART, PT_EXPLODE, PT_ITEM } ParticleType;

extern Particle particles[PARTICLE_MAX];
/* No slot from here on is active, so loops over the pool stop here. */
extern int particle_end;

void spawn_break_particles(int block, int x, int y, int z);
void spawn_landing_particles(f32 fall);
/* The rest are EntityFX of 1.7.10. Each takes a position and the motion to start with. */
void spawn_smoke(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz, f32 scale);
void spawn_flame(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz);
void spawn_lava_pop(f32 x, f32 y, f32 z);
void spawn_splash(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz);
void spawn_bubble(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz);
void spawn_drip(f32 x, f32 y, f32 z, int lava);
/* EntityBreakingFX: a chip of an item's icon (eating crumbs), a random quarter of its texture. */
void spawn_item_crack(int item, f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz);
void spawn_heart(f32 x, f32 y, f32 z);
/* EntityExplodeFX: a grey puff that rises and thins out, from a mob's death or a blast. */
void spawn_explode_puff(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz);
/* Bubbles and splashes of something of the given width entering water at x, y, z with the given motion. */
void spawn_water_entry(f32 x, f32 y, f32 z, f32 width, f32 vx, f32 vy, f32 vz);
void update_particles(f32 ticks);
/* A firework spark of the given colour, glowing. */
void spawn_spark(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz, u32 rgb);

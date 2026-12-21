#ifndef BLAST_H
#define BLAST_H

#include "common.h"

#define TNT_MAX 24
#define BLAST_SPRITE_MAX 64

typedef struct {
	u8 active;
	f32 x, y, z; /* y is the middle of the block */
	f32 vx, vy, vz;
	f32 fuse;
	u8 grounded;
} PrimedTnt;

typedef struct {
	u8 active;
	f32 x, y, z, age, life, scale, grey;
} BlastSprite;

extern PrimedTnt primed_tnts[TNT_MAX];
extern BlastSprite blast_sprites[BLAST_SPRITE_MAX];

/* A lit TNT block: it jumps, hisses and flashes for its fuse (EntityTNTPrimed), then explodes with power 4. */
void tnt_prime(f32 x, f32 y, f32 z, int fuse_ticks);
/* TNT set off by another explosion: a short fuse of 10 to 30 ticks. */
void tnt_prime_chained(f32 x, f32 y, f32 z);
/* The blast's cloud of explosion sprites (EntityHugeExplosionFX for power 2 and over, one puff below). */
void blast_effect(f32 x, f32 y, f32 z, f32 power);
void blast_reset(void);
void blast_update(f32 ticks);

#endif

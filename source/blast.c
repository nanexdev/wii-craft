#include <math.h>
#include "blast.h"
#include "blocks.h"
#include "gameplay.h"
#include "common.h"
#include "particles.h"
#include "projectiles.h"
#include "sound.h"
#include "state.h"
#include "world.h"
#include "world_edit.h"

#define TNT_FUSE 80
#define TNT_POWER 4.0f
#define TNT_SIZE 0.98f
#define TNT_GRAVITY 0.04f
#define TNT_DRAG 0.98f
#define BLAST_EMITTER_MAX 6
#define BLAST_EMITTER_TICKS 8
#define BLAST_SPRITES_PER_TICK 6

PrimedTnt primed_tnts[TNT_MAX];
BlastSprite blast_sprites[BLAST_SPRITE_MAX];
typedef struct {
	u8 active;
	f32 x, y, z, age, carry, power;
} BlastEmitter;

static BlastEmitter emitters[BLAST_EMITTER_MAX];

/* TNT lit while every primed slot is taken. It goes off from blast_update, never from inside the explosion that lit it: that recursed without end when the blast reached the same block again. */
#define TNT_WAITING_MAX 512
static struct { f32 x, y, z; } tnt_waiting[TNT_WAITING_MAX];
static int tnt_waiting_count;
static u32 blast_seed = 0x2545F491u;

static f32 blast_rand(void)
{
	blast_seed ^= blast_seed << 13;
	blast_seed ^= blast_seed >> 17;
	blast_seed ^= blast_seed << 5;
	return (f32)(blast_seed & 0xffffffu) / 16777216.0f;
}

void blast_reset(void)
{
	int i;
	tnt_waiting_count = 0;
	for (i = 0; i < TNT_MAX; ++i) primed_tnts[i].active = 0;
	for (i = 0; i < BLAST_SPRITE_MAX; ++i) blast_sprites[i].active = 0;
	for (i = 0; i < BLAST_EMITTER_MAX; ++i) emitters[i].active = 0;
}

/* The block TNT stands in is gone and a primed one takes its place, thrown up a little and sideways a hair. */
void tnt_prime(f32 x, f32 y, f32 z, int fuse_ticks)
{
	int i;
	f32 angle = blast_rand() * 6.2831853f;
	for (i = 0; i < TNT_MAX; ++i) {
		PrimedTnt *t = &primed_tnts[i];
		if (t->active) continue;
		t->active = 1;
		t->x = x;
		t->y = y;
		t->z = z;
		t->vx = -sinf(angle) * 0.02f;
		t->vy = 0.2f;
		t->vz = -cosf(angle) * 0.02f;
		t->fuse = (f32)fuse_ticks;
		t->grounded = 0;
		sound_play_fuse();
		return;
	}
	/* no room for another: it goes off on the next update */
	if (tnt_waiting_count == TNT_WAITING_MAX) return;
	tnt_waiting[tnt_waiting_count].x = x;
	tnt_waiting[tnt_waiting_count].y = y;
	tnt_waiting[tnt_waiting_count].z = z;
	++tnt_waiting_count;
}

void tnt_prime_chained(f32 x, f32 y, f32 z)
{
	tnt_prime(x, y, z, TNT_FUSE / 8 + (int)(blast_rand() * (TNT_FUSE / 4)));
}

static int tnt_blocked(f32 x, f32 y, f32 z)
{
	int bx = floor_to_int(x), by = floor_to_int(y), bz = floor_to_int(z);
	return is_solid(block_at(bx, by, bz)) || block_model_hits(bx, by, bz, x, y, z, 0.01f, 0.01f);
}

/* One tick of EntityTNTPrimed.onUpdate: gravity 0.04, drag 0.98, on the ground 0.7 sideways and a bounce of -0.5. */
static void tnt_step(PrimedTnt *t, f32 s)
{
	f32 half = TNT_SIZE * 0.5f, nx, ny, nz;
	t->vy -= TNT_GRAVITY * s;
	nx = t->x + t->vx * s;
	ny = t->y + t->vy * s;
	nz = t->z + t->vz * s;
	if (tnt_blocked(nx + (t->vx > 0 ? half : -half), t->y, t->z)) t->vx = 0.0f; else t->x = nx;
	if (tnt_blocked(t->x, t->y, nz + (t->vz > 0 ? half : -half))) t->vz = 0.0f; else t->z = nz;
	t->grounded = 0;
	if (tnt_blocked(t->x, ny + (t->vy > 0 ? half : -half), t->z)) {
		if (t->vy < 0.0f) t->grounded = 1;
		t->vy = 0.0f;
	} else t->y = ny;
	{
		f32 drag = powf(TNT_DRAG, s);
		t->vx *= drag;
		t->vy *= drag;
		t->vz *= drag;
	}
	if (t->grounded) {
		f32 slow = powf(0.7f, s);
		t->vx *= slow;
		t->vz *= slow;
		t->vy *= -0.5f;
	}
}

static void blast_sprite_add(f32 x, f32 y, f32 z, f32 progress)
{
	int i;
	for (i = 0; i < BLAST_SPRITE_MAX; ++i) {
		BlastSprite *p = &blast_sprites[i];
		if (p->active) continue;
		p->active = 1;
		p->x = x;
		p->y = y;
		p->z = z;
		p->age = 0.0f;
		p->life = 6.0f + (f32)(int)(blast_rand() * 4.0f);
		p->scale = 1.0f - progress * 0.5f;
		p->grey = blast_rand() * 0.6f + 0.4f;
		return;
	}
}

void blast_effect(f32 x, f32 y, f32 z, f32 power)
{
	int i;
	if (power < 2.0f) {
		blast_sprite_add(x, y, z, 0.0f);
		return;
	}
	for (i = 0; i < BLAST_EMITTER_MAX; ++i) {
		BlastEmitter *e = &emitters[i];
		if (e->active) continue;
		e->active = 1;
		e->x = x;
		e->y = y;
		e->z = z;
		e->age = 0.0f;
		e->carry = 0.0f;
		e->power = power;
		return;
	}
}

void blast_update(f32 ticks)
{
	int i, n;
	/* one per update, so a large charge never puts every blast in one frame */
	if (tnt_waiting_count) {
		--tnt_waiting_count;
		explosion(tnt_waiting[tnt_waiting_count].x, tnt_waiting[tnt_waiting_count].y + 0.06f, tnt_waiting[tnt_waiting_count].z, TNT_POWER);
	}
	for (i = 0; i < TNT_MAX; ++i) {
		PrimedTnt *t = &primed_tnts[i];
		f32 left = ticks;
		if (!t->active) continue;
		while (left > 0.0f && t->active) {
			f32 s = left < 1.0f ? left : 1.0f;
			left -= s;
			tnt_step(t, s);
			t->fuse -= s;
			if (t->fuse <= 0.0f) {
				t->active = 0;
				explosion(t->x, t->y + 0.06f, t->z, TNT_POWER); /* a primed block's y offset is a sixteenth of its height */
			} else if (blast_rand() < s) {
				spawn_smoke(t->x, t->y + 0.5f, t->z, 0.0f, 0.0f, 0.0f, 1.0f);
			}
		}
	}
	for (i = 0; i < BLAST_EMITTER_MAX; ++i) {
		BlastEmitter *e = &emitters[i];
		if (!e->active) continue;
		e->age += ticks;
		e->carry += ticks * BLAST_SPRITES_PER_TICK;
		n = (int)e->carry;
		e->carry -= (f32)n;
		while (n-- > 0) {
			f32 progress = e->age / (f32)BLAST_EMITTER_TICKS;
			if (progress > 1.0f) progress = 1.0f;
			blast_sprite_add(e->x + (blast_rand() - blast_rand()) * 4.0f, e->y + (blast_rand() - blast_rand()) * 4.0f, e->z + (blast_rand() - blast_rand()) * 4.0f, progress);
		}
		if (e->age >= (f32)BLAST_EMITTER_TICKS) e->active = 0;
	}
	for (i = 0; i < BLAST_SPRITE_MAX; ++i) {
		BlastSprite *p = &blast_sprites[i];
		if (!p->active) continue;
		p->age += ticks;
		if (p->age >= p->life) p->active = 0;
	}
}

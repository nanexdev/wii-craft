#include <stdlib.h>
#include "portal.h"
#include "mesh.h"
#include "weather.h"
#include "ambience.h"
#include "blast.h"
#include "blockdata.h"
#include "blocks.h"
#include "blockticks.h"
#include "gameplay.h"
#include "lighting.h"
#include "menu.h"
#include "world_edit.h"
#include "particles.h"
#include "projectiles.h"
#include "sound.h"
#include "state.h"
#include "world.h"

/*
 * WorldClient.func_73029_E: a thousand cells a tick round the player show what they do, each a random step of up to 15 either
 * way on each axis. The difference of two draws is small far more often than large, so a cell at hand is tried about once in
 * four ticks and one at the edge hardly ever.
 */
#define AMBIENCE_SAMPLES_PER_TICK 1000.0f
#define AMBIENCE_SAMPLES_MAX 700 /* a frame, so a slow one is not followed by a slower */
#define AMBIENCE_PARTICLES 420 /* alive; past this the land throws no more, and leaves the rest of the pool to blows and blasts */
#define FLOW_LEVEL_SOURCE 8 /* fluid_amount of a source block, flowing blocks are 1 to 7 */

static u32 ambience_seed = 0x9E3779B9u;

/* Small xorshift generator. Returns values in [0, 1). */
static u32 ambience_next(void)
{
	ambience_seed ^= ambience_seed << 13;
	ambience_seed ^= ambience_seed >> 17;
	ambience_seed ^= ambience_seed << 5;
	return ambience_seed;
}

static f32 ambience_random(void)
{
	return (f32)(ambience_next() & 0xffffffu) / 16777216.0f;
}

/* The crackle of fire, the pops of lava and the run of water: many cells at once would only cut each other off, so each kind waits a little after it has sounded. */
enum { HUSH_FIRE, HUSH_LAVA, HUSH_WATER, HUSH_COUNT };
static f32 hush[HUSH_COUNT];

static int may_sound(int kind, f32 rest)
{
	if (hush[kind] > 0.0f) return 0;
	hush[kind] = rest;
	return 1;
}

static const int neighbour[6][3] = { {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1} };

/* Fire and lava change blocks through a short queue, a change or two a frame. Every change of a fire block moves light, and a few of those together would make a long frame. A change is dropped if its cell is no longer what it was when it was queued. */
#define CHANGE_QUEUE 64
typedef struct { s32 x, z; u8 y, old, block, age; } BlockChange;
static BlockChange change_queue[CHANGE_QUEUE];
static int change_head, change_count;

static void fire_ignite(int x, int y, int z, int age);

static void queue_aged(int x, int y, int z, int block, int age)
{
	int i;
	if (y < 0 || y >= CHUNK_HEIGHT || change_count >= CHANGE_QUEUE) return;
	for (i = 0; i < change_count; ++i) {
		const BlockChange *c = &change_queue[(change_head + i) % CHANGE_QUEUE];
		if (c->x == x && c->y == y && c->z == z) return;
	}
	{
		BlockChange *c = &change_queue[(change_head + change_count) % CHANGE_QUEUE];
		c->x = x;
		c->y = (u8)y;
		c->z = z;
		c->old = (u8)block_at(x, y, z);
		c->block = (BlockId)block;
		c->age = (u8)age;
		++change_count;
	}
}

static void queue_change(int x, int y, int z, int block) { queue_aged(x, y, z, block, 0); }

/* Applies queued changes within the time left for them: at least one a frame, two when the frame has room. */
static void apply_changes(void)
{
	u64 start = gettime();
	int done = 0, limit = debug_cpu_busy > 100 ? 1 : 2;
	while (change_count && done < limit) {
		BlockChange c = change_queue[change_head];
		change_head = (change_head + 1) % CHANGE_QUEUE;
		--change_count;
		if (block_at(c.x, c.y, c.z) == c.old) {
			if (c.block == BLOCK_FIRE && portal_light(c.x, c.y, c.z)) {
				++done;
				continue;
			}
			set_block(c.x, c.y, c.z, c.block);
			if (c.block == BLOCK_FIRE) fire_ignite(c.x, c.y, c.z, c.age);
			if (c.old == BLOCK_TNT && c.block != BLOCK_TNT) tnt_prime(c.x + 0.5f, c.y + 0.5f, c.z + 0.5f, 80); /* TNT burnt by fire is lit with the full four second fuse, BlockTNT.onBlockDestroyedByPlayer */
		}
		++done;
		if (ticks_to_microsecs(diff_ticks(start, gettime())) >= FIRE_CHANGE_BUDGET_US) break;
	}
}

/* Every fire block has an age of 0 to 15 and its own timer, as the tile tick of BlockFire: it ticks 30 to 39 game ticks apart, so a fire far from the player still burns. The registry of fire cells (from the mesher) says which fires exist; entries here hold their age and due time. Ages are not saved, so fires loaded from a world start at 0. */
typedef struct { s32 x, z; u8 y, age; f32 due; } FireAge;
#define FIRE_TIMERS 256
static FireAge fire_ages[FIRE_TIMERS];
static int fire_age_count;
static f32 fire_clock;
#define FIRE_TICKS_PER_FRAME 6 /* due fires handled in one frame, the rest wait their turn */

static int irand(int n)
{
	int v = (int)(ambience_random() * (f32)n);
	return v >= n ? n - 1 : v;
}

static f32 fire_next_due(void) { return fire_clock + 30.0f + (f32)irand(10); }

static void fire_ignite(int x, int y, int z, int age)
{
	int i;
	for (i = 0; i < fire_age_count; ++i)
		if (fire_ages[i].x == x && fire_ages[i].y == y && fire_ages[i].z == z) break;
	if (i == fire_age_count) {
		if (fire_age_count >= FIRE_TIMERS) return;
		++fire_age_count;
	}
	fire_ages[i].x = x;
	fire_ages[i].y = (u8)y;
	fire_ages[i].z = z;
	fire_ages[i].age = (u8)(age > 15 ? 15 : age);
	fire_ages[i].due = fire_next_due();
}

/* Sets a cell on fire, as flint and steel does. */
void fire_light(int x, int y, int z)
{
	if (portal_light(x, y, z)) return;
	set_block(x, y, z, BLOCK_FIRE);
	fire_ignite(x, y, z, 0);
}

/* BlockFire.tryCatchFire: a neighbour with flammability f burns away with chance f in 300 (250 above and below). It turns to fire if a roll against the age is low, else to air. TNT goes off. */
static void fire_try_catch(int x, int y, int z, int chance, int age)
{
	int flam = block_fire_info(block_at(x, y, z), 0);
	if (flam <= 0 || irand(chance) >= flam) return;
	if (irand(age + 10) < 5) {
		int a = age + irand(5) / 4;
		queue_aged(x, y, z, BLOCK_FIRE, a > 15 ? 15 : a);
	} else queue_change(x, y, z, BLOCK_AIR);
}

/* BlockFire.updateTick of vanilla 1.7.10 (without humidity). A fire with nothing to burn dies once it is past age 3, and one on bare ground at full age dies one tick in four. Fire next to something flammable eats it and spreads to cells around, more slowly the older it is. */
static void fire_update(FireAge *e)
{
	int x = e->x, y = e->y, z = e->z, l = e->age, k, i, j, kk, burns = 0;
	const int endless = block_at(x, y - 1, z) == BLOCK_NETHERRACK || (in_end() && block_at(x, y - 1, z) == BLOCK_BEDROCK); /* on netherrack it neither goes out nor minds the rain */
	if (block_at(x, y, z) != BLOCK_FIRE) {
		e->due = -1.0f;
		return;
	}
	for (k = 0; k < 6; ++k)
		if (block_flammable(block_at(x + neighbour[k][0], y + neighbour[k][1], z + neighbour[k][2]))) burns = 1;
	if (!solid_at(x, y - 1, z) && !burns) {
		queue_change(x, y, z, BLOCK_AIR);
		e->due = -1.0f;
		return;
	}
	/* rain on the fire or beside it puts it out */
	if (!endless && (weather_rains_on(x, y, z) || weather_rains_on(x - 1, y, z) || weather_rains_on(x + 1, y, z) || weather_rains_on(x, y, z - 1) || weather_rains_on(x, y, z + 1))) {
		queue_change(x, y, z, BLOCK_AIR);
		e->due = -1.0f;
		return;
	}
	if (l < 15) e->age = (u8)(l + irand(3) / 2);
	e->due = fire_next_due();
	if (!endless && !burns) {
		if (l > 3) {
			queue_change(x, y, z, BLOCK_AIR);
			e->due = -1.0f;
		}
		return;
	}
	if (!endless && !block_flammable(block_at(x, y - 1, z)) && l == 15 && irand(4) == 0) {
		queue_change(x, y, z, BLOCK_AIR);
		e->due = -1.0f;
		return;
	}
	fire_try_catch(x + 1, y, z, 300, l);
	fire_try_catch(x - 1, y, z, 300, l);
	fire_try_catch(x, y - 1, z, 250, l);
	fire_try_catch(x, y + 1, z, 250, l);
	fire_try_catch(x, y, z + 1, 300, l);
	fire_try_catch(x, y, z - 1, 300, l);
	/* a cell in the 3 by 6 by 3 box can catch when a neighbour encourages fire: (encouragement + 40 + 7 * difficulty) / (age + 30) against a 1 in 100 roll, 1 in 200 and less higher up */
	for (i = x - 1; i <= x + 1; ++i)
		for (kk = z - 1; kk <= z + 1; ++kk)
			for (j = y - 1; j <= y + 4; ++j) {
				int enc = 0, chance_den = 100, e2, n, rate;
				if (i == x && j == y && kk == z) continue;
				if (block_at(i, j, kk) != BLOCK_AIR) continue;
				for (n = 0; n < 6; ++n) {
					block_fire_info(block_at(i + neighbour[n][0], j + neighbour[n][1], kk + neighbour[n][2]), &e2);
					if (e2 > enc) enc = e2;
				}
				if (enc <= 0) continue;
				if (j > y + 1) chance_den += (j - (y + 1)) * 100;
				rate = (enc + 40 + (int)world_settings.difficulty * 7) / (l + 30);
				if (rate > 0 && irand(chance_den) <= rate) {
					int a = l + irand(5) / 4;
					queue_aged(i, j, kk, BLOCK_FIRE, a > 15 ? 15 : a);
				}
			}
}

/* Ticks the fires that are due. Fires the mesher knows of but that have no timer yet (placed by hand, or from a loaded world) are given one every so often. */
static void fire_update_all(f32 ticks)
{
	static int scan;
	int i, done = 0;
	fire_clock += ticks;
	if ((++scan & 15) == 0) {
		static u8 timed[FIRE_MAX / 8];
		int chunk_x = 0, chunk_z = 0, touched = -1;
		memset(timed, 0, sizeof timed);
		for (i = 0; i < fire_age_count; ++i) {
			const int cell = fire_find(fire_ages[i].x, fire_ages[i].y, fire_ages[i].z);
			if (cell >= 0) timed[cell >> 3] |= (u8)(1u << (cell & 7));
		}
		for (i = 0; i < fire_cell_count; ++i) {
			const int cx = chunk_coordinate(fire_cells[i][0]), cz = chunk_coordinate(fire_cells[i][2]);
			if (timed[i >> 3] & 1u << (i & 7)) continue;
			if (!has_sky()) {
				/* the Nether's own fires stand on netherrack with nothing to burn, and the End's on bedrock: they need no timer until somebody has built there */
				if (touched < 0 || cx != chunk_x || cz != chunk_z) touched = first_chunk_edit(cx, cz) >= 0;
				chunk_x = cx;
				chunk_z = cz;
				if (!touched) continue;
			}
			if (block_at(fire_cells[i][0], fire_cells[i][1], fire_cells[i][2]) == BLOCK_FIRE) fire_ignite(fire_cells[i][0], fire_cells[i][1], fire_cells[i][2], 0);
		}
	}
	for (i = 0; i < fire_age_count;) {
		FireAge *e = &fire_ages[i];
		if (e->due < 0.0f) {
			*e = fire_ages[--fire_age_count];
			continue;
		}
		if (e->due <= fire_clock && done < FIRE_TICKS_PER_FRAME) {
			fire_update(e);
			++done;
			if (e->due < 0.0f) continue; /* re-examined as the swapped-in entry or dropped */
		}
		++i;
	}
}

/* BlockFire.randomDisplayTick: a crackle now and then and large smoke, from the top of the cell when it stands on something and from the side that holds it when it clings. */
static void fire_display(int x, int y, int z)
{
	int k;
	if (ambience_random() < 1.0f / 24.0f && may_sound(HUSH_FIRE, 6.0f)) sound_play_fire(x + 0.5f, y + 0.5f, z + 0.5f);
	if (particle_live > AMBIENCE_PARTICLES) return;
	if (solid_at(x, y - 1, z) || block_flammable(block_at(x, y - 1, z))) {
		for (k = 0; k < 3; ++k) spawn_smoke(x + ambience_random(), y + ambience_random() * 0.5f + 0.5f, z + ambience_random(), 0.0f, 0.0f, 0.0f, 2.5f);
		return;
	}
	for (k = 0; k < 2; ++k) {
		if (block_flammable(block_at(x - 1, y, z))) spawn_smoke(x + ambience_random() * 0.1f, y + ambience_random(), z + ambience_random(), 0.0f, 0.0f, 0.0f, 2.5f);
		if (block_flammable(block_at(x + 1, y, z))) spawn_smoke(x + 1.0f - ambience_random() * 0.1f, y + ambience_random(), z + ambience_random(), 0.0f, 0.0f, 0.0f, 2.5f);
		if (block_flammable(block_at(x, y, z - 1))) spawn_smoke(x + ambience_random(), y + ambience_random(), z + ambience_random() * 0.1f, 0.0f, 0.0f, 0.0f, 2.5f);
		if (block_flammable(block_at(x, y, z + 1))) spawn_smoke(x + ambience_random(), y + ambience_random(), z + 1.0f - ambience_random() * 0.1f, 0.0f, 0.0f, 0.0f, 2.5f);
		if (block_flammable(block_at(x, y + 1, z))) spawn_smoke(x + ambience_random(), y + 1.0f - ambience_random() * 0.1f, z + ambience_random(), 0.0f, 0.0f, 0.0f, 2.5f);
	}
}

/* Lava starts fires, as BlockLiquid.updateTick: three random pushes upward and sideways looking for air beside something flammable, or one sideways looking for a flammable block with air over it. This runs at the display tries, chance being what brings them down to the rate of random ticks. */
static void lava_ignite(int x, int y, int z, f32 chance)
{
	int n = (int)(ambience_random() * 3.0f), k, m;
	if (ambience_random() >= chance) return;
	if (n > 0) {
		for (k = 0; k < n; ++k) {
			x += (int)(ambience_random() * 3.0f) - 1;
			y += 1;
			z += (int)(ambience_random() * 3.0f) - 1;
			if (block_at(x, y, z) == BLOCK_AIR) {
				for (m = 0; m < 6; ++m)
					if (block_flammable(block_at(x + neighbour[m][0], y + neighbour[m][1], z + neighbour[m][2]))) {
						queue_change(x, y, z, BLOCK_FIRE);
						return;
					}
			} else if (solid_at(x, y, z)) {
				return;
			}
		}
	} else {
		x += (int)(ambience_random() * 3.0f) - 1;
		z += (int)(ambience_random() * 3.0f) - 1;
		if (block_at(x, y + 1, z) == BLOCK_AIR && block_flammable(block_at(x, y, z))) queue_change(x, y + 1, z, BLOCK_FIRE);
	}
}

/* World.func_147467_a: once in 300 to 900 seconds a dark, sky-less cell within 8 blocks of the player and more than 2 away sounds ambient.cave.cave. The countdown starts at a random share of 600 seconds and runs down tick by tick, then tries cells until one fits. */
static void cave_ambience(f32 ticks)
{
	static f32 countdown = -1.0f;
	int tries;
	if (countdown < 0.0f) countdown = ambience_random() * 12000.0f;
	if (countdown > 0.0f) {
		countdown -= ticks;
		return;
	}
	for (tries = 0; tries < 6; ++tries) {
		int x = floor_to_int(player_x) + (int)(ambience_random() * 17.0f) - 8, y = floor_to_int(player_y) + (int)(ambience_random() * 17.0f) - 8, z = floor_to_int(player_z) + (int)(ambience_random() * 17.0f) - 8;
		f32 dx = (f32)x + 0.5f - player_x, dy = (f32)y + 0.5f - player_y, dz = (f32)z + 0.5f - player_z;
		if (y < 1 || y >= CHUNK_HEIGHT || block_at(x, y, z) != BLOCK_AIR) continue;
		if (light_level_at(LIGHT_BLOCK, x, y, z) > (int)(ambience_random() * 8.0f) || light_level_at(LIGHT_SKY, x, y, z) > 0) continue;
		if (dx * dx + dy * dy + dz * dz <= 4.0f) continue;
		sound_play_cave((f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f);
		countdown = 6000.0f + ambience_random() * 12000.0f;
		return;
	}
}

/* What one cell shows, Block.randomDisplayTick. w is how often the sampling comes to it, (16 - |dx|)(16 - |dy|)(16 - |dz|). */
static void cell_display(int block, int x, int y, int z, int w)
{
	static const s8 way[6][3] = { {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}, {-1,0,0}, {1,0,0} }; /* face numbers of redstone.c */
	const int room = particle_live <= AMBIENCE_PARTICLES;
	f32 fx = x + 0.5f, fy, fz = z + 0.5f;
	int data, d;
	if (block == BLOCK_FIRE) {
		TIME_UPDATE(UPD_FIRE, fire_display(x, y, z));
		return;
	}
	if (is_fluid(block)) {
		const int lava = fluid_kind(block) == FLUID_LAVA;
		if (lava) {
			/* BlockLiquid: with open air above, 1 in 100 throws a spark with a pop, and 1 in 200 a hiss */
			if (block_at(x, y + 1, z) == BLOCK_AIR) {
				if (ambience_random() < 0.01f) {
					fx = x + ambience_random();
					fz = z + ambience_random();
					spawn_lava_pop(fx, y + 0.9f, fz);
					if (may_sound(HUSH_LAVA, 3.0f)) sound_play_lava(1, fx, y + 0.9f, fz);
				}
				if (ambience_random() < 0.005f && may_sound(HUSH_LAVA, 3.0f)) sound_play_lava(0, x, y, z);
			}
			/* random ticks come 3 in 4096 to a cell, these tries w * 1000 in 16^6 */
			TIME_UPDATE(UPD_FIRE, lava_ignite(x, y, z, 12.29f / (f32)w));
		} else if (fluid_amount(block) < FLOW_LEVEL_SOURCE) {
			if (ambience_random() < 1.0f / 64.0f && may_sound(HUSH_WATER, 4.0f)) sound_play_water_flow(fx, y + 0.5f, fz);
		} else if (frame_underwater && ambience_random() < 0.1f) {
			spawn_suspended(x + ambience_random(), y + ambience_random(), z + ambience_random());
		}
		/* A fluid cell sitting on a floor with air under it drips from the floor's underside, 1 in 10. */
		if (room && ambience_random() < 0.1f && solid_at(x, y - 1, z) && !solid_at(x, y - 2, z) && !is_fluid(block_at(x, y - 2, z)))
			spawn_drip(x + ambience_random(), y - 1.05f, z + ambience_random(), lava);
		return;
	}
	if (!room) return;
	if (is_leaf_block(block)) {
		/* rain runs through the leaves and drips off them */
		if (ambience_random() < 1.0f / 15.0f && weather_rains_on(x, y + 1, z) && !solid_at(x, y - 1, z)) spawn_drip(x + ambience_random(), y - 0.05f, z + ambience_random(), 0);
		return;
	}
	if (block_def(block)->flags & BF_TORCH) {
		/* BlockTorch: a standing torch's flame is 0.7 up the middle; a wall torch's is 0.27 toward its wall and 0.92 up. */
		fy = y + 0.7f;
		if (block_def(block)->flags & BF_WALL) {
			int side = block_def(block)->wall_side;
			fx += wall_dx[side] * 0.27f;
			fz += wall_dz[side] * 0.27f;
			fy += 0.22f;
		}
		spawn_smoke(fx, fy, fz, 0.0f, 0.0f, 0.0f, 1.0f);
		spawn_flame(fx, fy, fz, 0.0f, 0.0f, 0.0f);
		return;
	}
	switch (block) {
	case BLOCK_MYCELIUM:
		if (ambience_random() < 0.1f) spawn_aura(x + ambience_random(), y + 1.1f, z + ambience_random());
		break;
	case BLOCK_FURNACE_LIT:
		data = bdata_get(x, y, z);
		if (data < 2 || data > 5) break;
		{
			f32 across = ambience_random() * 0.6f - 0.3f;
			fx += way[data][0] ? way[data][0] * 0.52f : across;
			fz += way[data][2] ? way[data][2] * 0.52f : across;
			fy = y + ambience_random() * 6.0f / 16.0f;
		}
		spawn_smoke(fx, fy, fz, 0.0f, 0.0f, 0.0f, 1.0f);
		spawn_flame(fx, fy, fz, 0.0f, 0.0f, 0.0f);
		break;
	case BLOCK_BREWING_STAND:
		spawn_smoke(x + 0.4f + ambience_random() * 0.2f, y + 0.7f + ambience_random() * 0.3f, z + 0.4f + ambience_random() * 0.2f, 0.0f, 0.0f, 0.0f, 1.0f);
		break;
	case BLOCK_END_PORTAL:
		spawn_smoke(x + ambience_random(), y + 0.8f, z + ambience_random(), 0.0f, 0.0f, 0.0f, 1.0f);
		break;
	case BLOCK_NETHER_PORTAL:
		/* BlockPortal.randomDisplayTick: motes drawn in from both sides */
		if (ambience_random() < 0.01f) sound_play_portal(0, fx, y + 0.5f, fz);
		for (d = 0; d < 4; ++d) {
			f32 sign = ambience_random() < 0.5f ? -1.0f : 1.0f, away = 0.5f + 0.25f * sign, push = ambience_random() * 2.0f * sign;
			f32 vx = (ambience_random() - 0.5f) * 0.5f, vy = (ambience_random() - 0.5f) * 0.5f, vz = (ambience_random() - 0.5f) * 0.5f;
			if (bdata_get(x, y, z) == 2) spawn_portal(x + away, y + ambience_random(), z + ambience_random(), push, vy, vz);
			else spawn_portal(x + ambience_random(), y + ambience_random(), z + away, vx, vy, push);
		}
		break;
	case BLOCK_ENDER_CHEST:
		for (d = 0; d < 3; ++d) {
			u32 r = ambience_next();
			f32 sx = r & 256u ? 1.0f : -1.0f, sz = r & 512u ? 1.0f : -1.0f;
			spawn_portal(fx + 0.25f * sx, y + ambience_random(), fz + 0.25f * sz, ambience_random() * sx, (ambience_random() - 0.5f) * 0.125f, ambience_random() * sz);
		}
		break;
	case BLOCK_REDSTONE_WIRE:
		data = bdata_get(x, y, z) & 15;
		if (data) {
			f32 p = (f32)data / 15.0f, g = p * p * 0.7f - 0.5f, b = p * p * 0.6f - 0.7f;
			spawn_dust(fx + (ambience_random() - 0.5f) * 0.2f, y + 0.0625f, fz + (ambience_random() - 0.5f) * 0.2f, p * 0.6f + 0.4f, fmaxf(g, 0.0f), fmaxf(b, 0.0f));
		}
		break;
	case BLOCK_REDSTONE_TORCH_ON:
		d = bdata_get(x, y, z) & 7;
		fy = y + 0.7f + (ambience_random() - 0.5f) * 0.2f;
		if (d >= 2 && d <= 5) {
			fx += way[d][0] * 0.27f;
			fz += way[d][2] * 0.27f;
			fy += 0.22f;
		}
		spawn_dust(fx + (ambience_random() - 0.5f) * 0.2f, fy, fz + (ambience_random() - 0.5f) * 0.2f, 0.0f, 0.0f, 0.0f);
		break;
	case BLOCK_REPEATER_ON: {
		/* from either of its two torches */
		static const f32 slide[4] = { -0.0625f, 0.0625f, 0.1875f, 0.3125f };
		f32 along;
		data = bdata_get(x, y, z);
		along = ambience_random() < 0.5f ? 0.3125f : -slide[(data >> 2) & 3];
		spawn_dust(fx + (ambience_random() - 0.5f) * 0.2f + wall_dx[data & 3] * along, y + 0.4f + (ambience_random() - 0.5f) * 0.2f, fz + (ambience_random() - 0.5f) * 0.2f + wall_dz[data & 3] * along, 0.0f, 0.0f, 0.0f);
		break;
	}
	case BLOCK_REDSTONE_ORE_LIT:
		redstone_ore_sparkle(x, y, z);
		break;
	case BLOCK_ENCHANTING_TABLE: {
		/* BlockEnchantmentTable: letters fly in from the shelves two blocks off, where nothing stands between */
		int dx, dy, dz;
		for (dx = -2; dx <= 2; ++dx)
			for (dz = -2; dz <= 2; ++dz) {
				if ((abs(dx) < 2 && abs(dz) < 2) || ambience_random() * 16.0f >= 1.0f) continue;
				for (dy = 0; dy <= 1; ++dy) {
					if (block_at(x + dx, y + dy, z + dz) != BLOCK_BOOKSHELF) continue;
					if (block_at(x + dx / 2, y, z + dz / 2) != BLOCK_AIR) break;
					spawn_glyph(x + 0.5f, y + 2.0f, z + 0.5f, dx + ambience_random() - 0.5f, dy - ambience_random() - 1.0f, dz + ambience_random() - 0.5f);
				}
			}
		break;
	}
	default:
		break;
	}
}

/* Which cell bytes have something to show. Most cells tried are air, stone or dirt, and this turns them away with one read. */
static void shown_cells(u8 shown[256])
{
	static const u8 kinds[] = { BLOCK_FIRE, BLOCK_MYCELIUM, BLOCK_FURNACE_LIT, BLOCK_BREWING_STAND, BLOCK_ENCHANTING_TABLE };
	int i;
	for (i = 1; i < BLOCK_COUNT; ++i) shown[i] = is_fluid(i) || is_leaf_block(i) || (block_def(i)->flags & BF_TORCH) != 0;
	for (i = 0; i < (int)sizeof kinds; ++i) shown[kinds[i]] = 1;
	shown[CELL_EXT] = 1;
}

void update_ambience(f32 ticks)
{
	static f32 carry;
	static u8 shown[256];
	const WorldChunk *near[3][3];
	int i, k, samples;
	const int px = floor_to_int(player_x), py = floor_to_int(player_y), pz = floor_to_int(player_z);
	const int cx = chunk_coordinate(px - 15), cz = chunk_coordinate(pz - 15);
	cave_ambience(ticks);
	TIME_UPDATE(UPD_FIRE, apply_changes(); fire_update_all(ticks));
	for (i = 0; i < HUSH_COUNT; ++i) hush[i] = fmaxf(hush[i] - ticks, 0.0f);
	if (!shown[CELL_EXT]) shown_cells(shown);
	for (i = 0; i < 3; ++i)
		for (k = 0; k < 3; ++k) near[i][k] = find_chunk(cx + i, cz + k);
	carry += ticks * AMBIENCE_SAMPLES_PER_TICK;
	samples = (int)carry;
	carry -= (f32)samples;
	if (samples > AMBIENCE_SAMPLES_MAX) samples = AMBIENCE_SAMPLES_MAX;
	for (i = 0; i < samples; ++i) {
		const u32 r = ambience_next() >> 5;
		const int dx = (int)(r & 15u) - (int)(r >> 4 & 15u), dy = (int)(r >> 8 & 15u) - (int)(r >> 12 & 15u), dz = (int)(r >> 16 & 15u) - (int)(r >> 20 & 15u);
		const int x = px + dx, y = py + dy, z = pz + dz;
		const WorldChunk *chunk;
		int cell;
		if (y < 0 || y >= CHUNK_HEIGHT) continue;
		chunk = near[chunk_coordinate(x) - cx][chunk_coordinate(z) - cz];
		if (!chunk) continue;
		cell = chunk->blocks[x & 15][y][z & 15];
		if (cell == BLOCK_AIR) {
			/* the specks that hang over the bottom of the world */
			if (y < 7 && ambience_random() * 8.0f >= (f32)(y + 1)) spawn_aura(x + ambience_random(), y + ambience_random(), z + ambience_random());
			continue;
		}
		if (shown[cell]) cell_display(cell < CELL_FIXED ? cell : chunk_block(chunk, x & 15, y, z & 15), x, y, z, (16 - abs(dx)) * (16 - abs(dy)) * (16 - abs(dz)));
	}
}

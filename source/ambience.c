#include "weather.h"
#include "ambience.h"
#include "blast.h"
#include "blocks.h"
#include "gameplay.h"
#include "lighting.h"
#include "menu.h"
#include "world_edit.h"
#include "particles.h"
#include "projectiles.h"
#include "sound.h"
#include "state.h"
#include "world.h"

/* Minecraft shows block effects by trying 1000 random cells a tick in a 33-block cube, which is 0.028 tries a tick for each cell. The cube here is 17 by 9 by 17 blocks, so 72 tries a tick give a cell the same rate. */
#define AMBIENCE_SAMPLES_PER_TICK 72.0f
#define AMBIENCE_RADIUS_XZ 8 /* blocks around the player, sideways */
#define AMBIENCE_RADIUS_Y 4 /* blocks around the player, up and down */
#define FLOW_LEVEL_SOURCE 8 /* fluid_amount of a source block, flowing blocks are 1 to 7 */

static u32 ambience_seed = 0x9E3779B9u;

/* Small xorshift generator. Returns values in [0, 1). */
static f32 ambience_random(void)
{
	ambience_seed ^= ambience_seed << 13;
	ambience_seed ^= ambience_seed >> 17;
	ambience_seed ^= ambience_seed << 5;
	return (f32)(ambience_seed & 0xffffffu) / 16777216.0f;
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
static FireAge fire_ages[FIRE_MAX];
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
		if (fire_age_count >= FIRE_MAX) return;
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
	/* rain on the fire or beside it puts it out, the sooner the older it is */
	if ((weather_rains_on(x, y, z) || weather_rains_on(x - 1, y, z) || weather_rains_on(x + 1, y, z) || weather_rains_on(x, y, z - 1) || weather_rains_on(x, y, z + 1)) && irand(100) < 20 + l * 3) {
		queue_change(x, y, z, BLOCK_AIR);
		e->due = -1.0f;
		return;
	}
	if (l < 15) e->age = (u8)(l + irand(3) / 2);
	e->due = fire_next_due();
	if (!burns) {
		if (l > 3) {
			queue_change(x, y, z, BLOCK_AIR);
			e->due = -1.0f;
		}
		return;
	}
	if (!block_flammable(block_at(x, y - 1, z)) && l == 15 && irand(4) == 0) {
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
		for (i = 0; i < fire_cell_count; ++i) {
			int j;
			for (j = 0; j < fire_age_count; ++j)
				if (fire_ages[j].x == fire_cells[i][0] && fire_ages[j].y == fire_cells[i][1] && fire_ages[j].z == fire_cells[i][2]) break;
			if (j == fire_age_count && block_at(fire_cells[i][0], fire_cells[i][1], fire_cells[i][2]) == BLOCK_FIRE) fire_ignite(fire_cells[i][0], fire_cells[i][1], fire_cells[i][2], 0);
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
	if (ambience_random() < 1.0f / 24.0f) sound_play_fire();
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

/* Lava starts fires, as BlockLiquid.updateTick: three random pushes upward and sideways looking for air beside something flammable, or one sideways looking for a flammable block with air over it. A random tick reaches a block 0.015 times a second, so one try in 38 of the display tries here. */
static void lava_ignite(int x, int y, int z)
{
	int n = (int)(ambience_random() * 3.0f), k, m;
	if (ambience_random() * 38.0f >= 1.0f) return;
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

/* Samples random cells around the player, as Block.randomDisplayTick does, at the vanilla rate for each cell. Torches put out smoke and a flame. Fire crackles and smokes, and burns. Lava pops sparks and sometimes a sound, and lights fires. Water and lava over a ceiling-less floor drip. Flowing water may play a sound. ticks is the simulation ticks this frame. */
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

void update_ambience(f32 ticks)
{
	cave_ambience(ticks);
	static f32 carry;
	int i, samples;
	int px = floor_to_int(player_x), py = floor_to_int(player_y), pz = floor_to_int(player_z);
	TIME_UPDATE(UPD_FIRE, apply_changes(); fire_update_all(ticks));
	carry += ticks * AMBIENCE_SAMPLES_PER_TICK;
	samples = (int)carry;
	carry -= (f32)samples;
	if (samples > 200) samples = 200;
	for (i = 0; i < samples; ++i) {
		int x = px + (int)(ambience_random() * (2 * AMBIENCE_RADIUS_XZ + 1)) - AMBIENCE_RADIUS_XZ;
		int y = py + (int)(ambience_random() * (2 * AMBIENCE_RADIUS_Y + 1)) - AMBIENCE_RADIUS_Y;
		int z = pz + (int)(ambience_random() * (2 * AMBIENCE_RADIUS_XZ + 1)) - AMBIENCE_RADIUS_XZ;
		int block = block_at(x, y, z);
		if (block == BLOCK_AIR) continue;
		if (block == BLOCK_FIRE) {
			TIME_UPDATE(UPD_FIRE, fire_display(x, y, z));
			continue;
		}
		if (block_def(block)->flags & BF_TORCH) {
			/* BlockTorch: a standing torch's flame is 0.7 up the middle; a wall torch's is 0.27 toward its wall and 0.92 up. */
			f32 fx = x + 0.5f, fy = y + 0.7f, fz = z + 0.5f;
			if (block_def(block)->flags & BF_WALL) {
				int side = block_def(block)->wall_side;
				fx += wall_dx[side] * 0.27f;
				fz += wall_dz[side] * 0.27f;
				fy += 0.22f;
			}
			spawn_smoke(fx, fy, fz, 0.0f, 0.0f, 0.0f, 1.0f);
			spawn_flame(fx, fy, fz, 0.0f, 0.0f, 0.0f);
			continue;
		}
		if (!is_fluid(block)) continue;
		if (fluid_kind(block) == FLUID_LAVA) {
			/* BlockLiquid: with open air above, 1 in 100 throws a spark with a pop, and 1 in 200 a hiss */
			if (block_at(x, y + 1, z) == BLOCK_AIR) {
				if (ambience_random() < 0.01f) {
					spawn_lava_pop(x + ambience_random(), y + 0.9f, z + ambience_random());
					sound_play_lava(1);
				}
				if (ambience_random() < 0.005f) sound_play_lava(0);
			}
			TIME_UPDATE(UPD_FIRE, lava_ignite(x, y, z));
		} else if (fluid_amount(block) < FLOW_LEVEL_SOURCE && ambience_random() < 1.0f / 64.0f) {
			sound_play_water_flow();
		}
		/* A fluid cell sitting on a floor with air under it drips from the floor's underside, 1 in 10. */
		if (ambience_random() < 0.1f && solid_at(x, y - 1, z) && !solid_at(x, y - 2, z) && !is_fluid(block_at(x, y - 2, z)))
			spawn_drip(x + ambience_random(), y - 1.05f, z + ambience_random(), fluid_kind(block) == FLUID_LAVA);
	}
}

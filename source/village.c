#include "village.h"
#include "blockdata.h"
#include "blocks.h"
#include "lighting.h"
#include "menu.h"
#include "mobs.h"
#include "state.h"
#include "world.h"

#define QUEUE_MAX 64
#define DOOR_LIFE 1200
#define MATING_PAUSE 3600

static Village villages[VILLAGE_MAX];
static struct { s32 x, z; u8 y; } queue[QUEUE_MAX];
static int queued;
static VillageRecord saved[VILLAGE_MAX]; /* reputations waiting for their village to be found again */
static int saved_count;
static u32 clock_ticks;
static f32 tick_left, last_phase;

/* VillageSiege: -1 not looked at yet, 0 by day, 1 tonight, 2 not tonight or over. */
static struct {
	int state, set_up, wait, zombies, village;
	int x, y, z;
} siege;

static int roll(int bound) { return rand() % bound; }
static f32 roll_float(void) { return (f32)(rand() % 32768) / 32768.0f; }
static int is_day(f32 phase) { return phase < 0.5225f || phase > 0.9775f; }
static int loaded(int x, int z) { return find_chunk(chunk_coordinate(x), chunk_coordinate(z)) != NULL; }
static int sq(int v) { return v * v; }

void villages_reset(void)
{
	memset(villages, 0, sizeof villages);
	queued = saved_count = 0;
	clock_ticks = 0;
	tick_left = 0.0f;
	siege.state = -1;
}

void village_villager_at(int x, int y, int z)
{
	int i;
	if (queued >= QUEUE_MAX) return;
	for (i = 0; i < queued; ++i)
		if (queue[i].x == x && queue[i].y == y && queue[i].z == z) return;
	queue[queued].x = x;
	queue[queued].y = (u8)y;
	queue[queued].z = z;
	++queued;
}

Village *village_near(f32 x, f32 y, f32 z, int reach)
{
	Village *best = NULL;
	f32 best_d = 0.0f;
	int i;
	for (i = 0; i < VILLAGE_MAX; ++i) {
		Village *v = &villages[i];
		f32 dx = v->x - x, dy = v->y - y, dz = v->z - z, d = dx * dx + dy * dy + dz * dz, edge = (f32)(v->radius + reach);
		if (!v->used || d > edge * edge || (best && d >= best_d)) continue;
		best = v;
		best_d = d;
	}
	return best;
}

int village_mating_allowed(const Village *v)
{
	if (v->no_mating && clock_ticks - v->no_mating < MATING_PAUSE) return 0;
	return v->villagers < (int)((f32)v->door_count * 0.35f);
}

void village_stop_mating(Village *v) { v->no_mating = clock_ticks ? clock_ticks : 1; }

void village_reputation(Village *v, int change)
{
	int value = v->reputation + change;
	v->reputation = (s8)(value < -30 ? -30 : value > 10 ? 10 : value);
}

/* Village.findNearestDoorUnrestricted */
VillageDoor *village_door_for(Village *v, int x, int y, int z)
{
	VillageDoor *best = NULL;
	int best_score = 0x7fffffff, i;
	for (i = 0; i < v->door_count; ++i) {
		VillageDoor *d = &v->doors[i];
		int far = sq(d->x - x) + sq(d->y - y) + sq(d->z - z), score = far > 256 ? (far > 2000000 ? 2000000000 : far * 1000) : d->crowd;
		if (score >= best_score) continue;
		best = d;
		best_score = score;
	}
	return best;
}

/* The middle and the reach of a village follow its doors. */
static void measure(Village *v)
{
	s64 x = 0, y = 0, z = 0;
	int i, far = 0;
	if (!v->door_count) return;
	for (i = 0; i < v->door_count; ++i) {
		x += v->doors[i].x;
		y += v->doors[i].y;
		z += v->doors[i].z;
	}
	v->x = (int)(x / v->door_count);
	v->y = (int)(y / v->door_count);
	v->z = (int)(z / v->door_count);
	for (i = 0; i < v->door_count; ++i) {
		int d = sq(v->doors[i].x - v->x) + sq(v->doors[i].y - v->y) + sq(v->doors[i].z - v->z);
		if (d > far) far = d;
	}
	far = (int)sqrtf((f32)far) + 1;
	v->radius = far > 32 ? far : 32;
}

static int sees_sky(int x, int y, int z)
{
	const WorldChunk *chunk = find_chunk(chunk_coordinate(x), chunk_coordinate(z));
	return chunk && y >= chunk->sky_open[x - chunk->chunk_x * CHUNK_SIZE][z - chunk->chunk_z * CHUNK_SIZE];
}

/* A wooden door found by a villager. It counts when one side of it is more under the sky than the other. */
static void add_door(int x, int y, int z)
{
	VillageDoor door = { 0 };
	int along_x = (bdata_get(x, y, z) >> 2) < 2, open = 0, k, i;
	Village *v = NULL;
	for (k = -5; k <= 5; ++k)
		if (k && sees_sky(x + (along_x ? k : 0), y, z + (along_x ? 0 : k))) open += k < 0 ? -1 : 1;
	if (!open) return;
	door.x = x;
	door.y = y;
	door.z = z;
	door.ix = (s8)(along_x ? (open > 0 ? -2 : 2) : 0);
	door.iz = (s8)(along_x ? 0 : (open > 0 ? -2 : 2));
	door.seen = clock_ticks;
	for (i = 0; i < VILLAGE_MAX && !v; ++i) {
		Village *o = &villages[i];
		if (o->used && sq(o->x - x) + sq(o->y - y) + sq(o->z - z) <= sq(32 + o->radius)) v = o;
	}
	if (!v) {
		for (i = 0; i < VILLAGE_MAX && villages[i].used; ++i) {}
		if (i == VILLAGE_MAX) return;
		v = &villages[i];
		memset(v, 0, sizeof *v);
		v->used = 1;
		v->x = x;
		v->y = y;
		v->z = z;
		v->radius = 32;
		for (k = 0; k < saved_count; ++k)
			if (sq(saved[k].x - x) + sq(saved[k].z - z) <= 64 * 64) {
				v->reputation = (s8)saved[k].reputation;
				saved[k] = saved[--saved_count];
				break;
			}
	}
	if (v->door_count >= VILLAGE_DOORS) return;
	v->doors[v->door_count++] = door;
	v->door_added = clock_ticks;
	measure(v);
}

static VillageDoor *door_at(int x, int y, int z)
{
	int i, k;
	for (i = 0; i < VILLAGE_MAX; ++i) {
		if (!villages[i].used) continue;
		for (k = 0; k < villages[i].door_count; ++k) {
			VillageDoor *d = &villages[i].doors[k];
			if (d->x == x && d->z == z && abs(d->y - y) <= 1) return d;
		}
	}
	return NULL;
}

/* VillageCollection.addUnassignedWoodenDoorsAroundToNewDoorsList, for one villager a tick */
static void look_about(void)
{
	int cx, cy, cz, x, y, z;
	if (!queued) return;
	cx = queue[0].x;
	cy = queue[0].y;
	cz = queue[0].z;
	memmove(&queue[0], &queue[1], (size_t)(--queued) * sizeof queue[0]);
	for (x = cx - 16; x < cx + 16; ++x)
		for (z = cz - 16; z < cz + 16; ++z) {
			const WorldChunk *chunk = find_chunk(chunk_coordinate(x), chunk_coordinate(z));
			int lx, lz;
			if (!chunk) continue;
			lx = x - chunk->chunk_x * CHUNK_SIZE;
			lz = z - chunk->chunk_z * CHUNK_SIZE;
			for (y = cy - 4; y < cy + 4; ++y) {
				VillageDoor *d;
				if (y < 1 || y >= CHUNK_HEIGHT - 1 || chunk_block(chunk, lx, y, lz) != BLOCK_OAK_DOOR || (bdata_get(x, y, z) & 1)) continue;
				d = door_at(x, y, z);
				if (d) d->seen = clock_ticks;
				else add_door(x, y, z);
			}
		}
}

static int count_about(const Village *v, int kind)
{
	int i, n = 0;
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *m = &mobs[i];
		if (m->active && !m->dying && m->kind == kind && fabsf(m->x - v->x) <= v->radius && fabsf(m->z - v->z) <= v->radius && fabsf(m->y - v->y) <= 4.0f) ++n;
	}
	return n;
}

/* Village.tryGetIronGolemSpawningLocation: solid ground with a box of two by four by two clear over it. */
static void spawn_golem(const Village *v)
{
	int tries, x, y, z, i, j, k;
	for (tries = 0; tries < 10; ++tries) {
		x = v->x + roll(16) - 8;
		y = v->y + roll(6) - 3;
		z = v->z + roll(16) - 8;
		if (sq(x - v->x) + sq(y - v->y) + sq(z - v->z) >= sq(v->radius) || y < 1 || y + 4 >= CHUNK_HEIGHT || !loaded(x, z) || !is_opaque(block_at(x, y - 1, z))) continue;
		for (i = x - 1; i <= x; ++i)
			for (j = y; j < y + 4; ++j)
				for (k = z - 1; k <= z; ++k)
					if (is_opaque(block_at(i, j, k))) goto blocked;
		mobs_spawn_egg(MOB_IRON_GOLEM, x + 0.5f, (f32)y, z + 0.5f);
		return;
	blocked:;
	}
}

static void tick_village(Village *v)
{
	int i, changed = 0, crowd_reset;
	/* a village out of reach waits as it is */
	if (!loaded(v->x, v->z)) {
		for (i = 0; i < v->door_count; ++i) v->doors[i].seen = clock_ticks;
		return;
	}
	crowd_reset = roll(50) == 0;
	if (crowd_reset)
		for (i = 0; i < v->door_count; ++i) v->doors[i].crowd = 0;
	/* the doors are gone over once a second: a lost one is noticed that much later */
	for (i = 0; clock_ticks % 20 == 10 && i < v->door_count; ++i) {
		VillageDoor *d = &v->doors[i];
		if (!loaded(d->x, d->z)) {
			d->seen = clock_ticks;
			continue;
		}
		if (block_at(d->x, d->y, d->z) == BLOCK_OAK_DOOR && clock_ticks - d->seen <= DOOR_LIFE) continue;
		v->doors[i--] = v->doors[--v->door_count];
		changed = 1;
	}
	if (!v->door_count) {
		v->used = 0;
		return;
	}
	if (changed) measure(v);
	if (clock_ticks % 20 == 0) v->villagers = (u16)count_about(v, MOB_VILLAGER);
	if (clock_ticks % 30 == 0) v->golems = (u16)count_about(v, MOB_IRON_GOLEM);
	if (v->golems < v->villagers / 10 && v->door_count > 20 && roll(7000) == 0) {
		spawn_golem(v);
		++v->golems;
	}
}

/* A place for one of the besiegers about the chosen point. */
static int siege_spot(const Village *v, int *out_x, int *out_y, int *out_z)
{
	int tries;
	for (tries = 0; tries < 10; ++tries) {
		int x = siege.x + roll(16) - 8, y = siege.y + roll(6) - 3, z = siege.z + roll(16) - 8;
		if (sq(x - v->x) + sq(y - v->y) + sq(z - v->z) >= sq(v->radius) || y < 1 || y + 2 >= CHUNK_HEIGHT || !loaded(x, z)) continue;
		if (!is_opaque(block_at(x, y - 1, z)) || is_collidable(block_at(x, y, z)) || is_fluid(block_at(x, y, z)) || is_collidable(block_at(x, y + 1, z))) continue;
		*out_x = x;
		*out_y = y;
		*out_z = z;
		return 1;
	}
	return 0;
}

static int siege_set_up(void)
{
	Village *v = village_near(player_x, player_y, player_z, 1);
	int tries, x, y, z, i, inside = 1;
	if (!v || v->door_count < 10 || clock_ticks - v->door_added < 20 || v->villagers < 20) return 0;
	for (tries = 0; tries < 10 && inside; ++tries) {
		siege.x = v->x + (int)(cosf(roll_float() * 2.0f * PI) * v->radius * 0.9f);
		siege.y = v->y;
		siege.z = v->z + (int)(sinf(roll_float() * 2.0f * PI) * v->radius * 0.9f);
		inside = 0;
		for (i = 0; i < VILLAGE_MAX; ++i) {
			const Village *o = &villages[i];
			if (o->used && o != v && sq(siege.x - o->x) + sq(siege.y - o->y) + sq(siege.z - o->z) < sq(o->radius)) inside = 1;
		}
	}
	if (inside || !siege_spot(v, &x, &y, &z)) return 0;
	siege.village = (int)(v - villages);
	siege.wait = 0;
	siege.zombies = 20;
	return 1;
}

static void tick_siege(f32 phase)
{
	const Village *v;
	int x, y, z;
	if (is_day(phase)) {
		siege.state = 0;
		siege.set_up = 0;
		return;
	}
	if (siege.state == 2) return;
	if (siege.state == 0) {
		/* only as midnight passes */
		if (!(last_phase < 0.75f && phase >= 0.75f)) return;
		siege.state = roll(10) == 0 ? 1 : 2;
		siege.set_up = 0;
		if (siege.state == 2) return;
	}
	if (siege.state != 1 || world_settings.difficulty == DIFFICULTY_PEACEFUL) return;
	if (!siege.set_up) {
		if (!siege_set_up()) return;
		siege.set_up = 1;
	}
	if (siege.wait > 0) {
		--siege.wait;
		return;
	}
	siege.wait = 2;
	v = &villages[siege.village];
	if (siege.zombies <= 0 || !v->used) {
		siege.state = 2;
		return;
	}
	if (siege_spot(v, &x, &y, &z)) mobs_spawn_egg(MOB_ZOMBIE, x + 0.5f, (f32)y, z + 0.5f);
	--siege.zombies;
}

void villages_update(f32 ticks)
{
	f32 phase = day_phase();
	int steps = 0, i;
	tick_left += ticks;
	while (tick_left >= 1.0f && steps < 4) {
		tick_left -= 1.0f;
		++steps;
		++clock_ticks;
		look_about();
		for (i = 0; i < VILLAGE_MAX; ++i)
			if (villages[i].used) tick_village(&villages[i]);
		tick_siege(phase);
		last_phase = phase;
	}
	if (tick_left > 1.0f) tick_left = 1.0f;
}

int villages_save(VillageRecord *out, int max)
{
	int i, n = 0;
	for (i = 0; i < VILLAGE_MAX && n < max; ++i)
		if (villages[i].used && villages[i].reputation) {
			out[n].x = villages[i].x;
			out[n].y = villages[i].y;
			out[n].z = villages[i].z;
			out[n++].reputation = villages[i].reputation;
		}
	for (i = 0; i < saved_count && n < max; ++i) out[n++] = saved[i];
	return n;
}

void villages_load(const VillageRecord *in, int count)
{
	saved_count = count > VILLAGE_MAX ? VILLAGE_MAX : count;
	memcpy(saved, in, (size_t)saved_count * sizeof *in);
}

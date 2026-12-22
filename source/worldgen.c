#include "genlayer.h"
#include "structures.h"
#include "worldgen.h"
#include "blocks.h"
#include "caves.h"
#include "state.h"
#include "world.h"
#include "world_edit.h"
#include "javarand.h"

u32 noise_hash(int x, int z)
{
	u32 hash = (u32)x * 0x8da6b343u ^ (u32)z * 0xd8163841u ^ 0xcb1ab31fu ^ world_seed * 0x9e3779b9u;
	hash ^= hash >> 16;
	hash *= 0x7feb352du;
	hash ^= hash >> 15;
	hash *= 0x846ca68bu;
	hash ^= hash >> 16;
	return hash;
}

void apply_block_edits(WorldChunk *chunk)
{
	int i;
	int min_x = chunk->chunk_x * CHUNK_SIZE, min_z = chunk->chunk_z * CHUNK_SIZE;
	for (i = first_chunk_edit(chunk->chunk_x, chunk->chunk_z); i >= 0; i = next_chunk_edit(i)) {
		const BlockEdit *edit = &block_edits[i];
		int local_x = edit->x - min_x, local_z = edit->z - min_z;
		if (local_x < 0 || local_x >= CHUNK_SIZE || local_z < 0 || local_z >= CHUNK_SIZE) continue;
		chunk_set_block(chunk, local_x, edit->y, local_z, edit->block);
		if (edit->block == BLOCK_WATER_SOURCE || edit->block == BLOCK_LAVA_SOURCE) queue_fluid_neighbors(fluid_kind(edit->block), edit->x, edit->y, edit->z);
	}
}

/* Biome table, one entry per biome in biome_list.h order. Unset fields are zero. */
/* Universal 1.7.10 counts, overridden per biome: sand 3, gravel 1, clay 1, reeds 10, pumpkin 2 of 256 per 8x8 cell (1 in 32 chunks). */
#define BIOME_DEF(...) { .sand_patches = 3, .gravel_patches = 1, .clay_patches = 1, .pumpkin = 2, __VA_ARGS__ }
#define BIOME_ENTRY(id, def) [BIOME_##id] = def,

static const BiomeDef biome_defs[BIOME_COUNT] = {
#include "biome_list.h"
};

#undef BIOME_ENTRY
#undef BIOME_DEF

/* Ids outside the table return a blank entry with no water and no decoration. */
const BiomeDef *biome_def(int biome)
{
	static const BiomeDef blank = { .name = "?" };
	if (biome < 0 || biome >= BIOME_COUNT) return &blank;
	return &biome_defs[biome];
}

/* Carving follows Minecraft 1.7.10 MapGenBase, MapGenCaves and MapGenRavine. Each origin chunk within MAPGEN_RANGE is replayed from its
 * position and the world seed, so a worm that crosses a border carves the same way in every chunk it reaches. Only this chunk's
 * blocks are written. Deviations from vanilla:
 *   - The world is CHUNK_HEIGHT tall, so the carve top stops at CHUNK_HEIGHT - 1 instead of 248.
 *   - sinf and cosf are used, not the MathHelper sine table, so the last bits of a tunnel path can differ.
 *   - world_seed is 32 bit, so the high half of the vanilla 64 bit seed is zero. */
#define MAPGEN_RANGE 8
#define MAPGEN_SIDE (2 * MAPGEN_RANGE + 1)
#define CARVE_ORIGIN_COUNT (MAPGEN_SIDE * MAPGEN_SIDE)
#define CARVE_STEP_COUNT (2 * CARVE_ORIGIN_COUNT)
/* Worm length cap: 1.7.10 uses range * 16 - 16 = 112 steps, minus nextInt(28). */
#define CARVE_END_SPAN (MAPGEN_RANGE * CHUNK_SIZE - CHUNK_SIZE)
#define CARVE_MAX_Y (CHUNK_HEIGHT - 1)
/* Cuts below this y are filled with lava, as in 1.7.10. */
#define CARVE_LAVA_Y 10

/* Java Random.nextFloat: 24 bit draw over 2^24. Callers draw into separate variables, since C leaves the order of two calls in one
 * expression unspecified. */
static f32 rand_float(JavaRandom *rand) { return (f32)jrand_next(rand, 24) / (f32)(1 << 24); }

/* Java Random.nextLong: the first 32 bit draw is the high word. */
static s64 rand_long(JavaRandom *rand)
{
	u64 hi = (u64)(s64)jrand_next(rand, 32);
	u64 lo = (u64)(s64)jrand_next(rand, 32);
	return (s64)((hi << 32) + lo);
}

/* Block box a worm can touch, clamped to the chunk and to heights 1 to CARVE_MAX_Y as in 1.7.10. */
typedef struct {
	int min_x, max_x, min_y, max_y, min_z, max_z;
} CarveBox;

static CarveBox carve_box(const WorldChunk *chunk, f64 x, f64 y, f64 z, f64 hr, f64 vr)
{
	CarveBox box;
	int base_x = chunk->chunk_x * CHUNK_SIZE, base_z = chunk->chunk_z * CHUNK_SIZE;
	box.min_x = (int)floor(x - hr) - base_x - 1;
	box.max_x = (int)floor(x + hr) - base_x + 1;
	box.min_y = (int)floor(y - vr) - 1;
	box.max_y = (int)floor(y + vr) + 1;
	box.min_z = (int)floor(z - hr) - base_z - 1;
	box.max_z = (int)floor(z + hr) - base_z + 1;
	if (box.min_x < 0) box.min_x = 0;
	if (box.max_x > CHUNK_SIZE) box.max_x = CHUNK_SIZE;
	if (box.min_y < 1) box.min_y = 1;
	if (box.max_y > CARVE_MAX_Y) box.max_y = CARVE_MAX_Y;
	if (box.min_z < 0) box.min_z = 0;
	if (box.max_z > CHUNK_SIZE) box.max_z = CHUNK_SIZE;
	return box;
}

static int carve_is_water(int block) { return is_fluid(block) && fluid_kind(block) == FLUID_WATER; }

/* 1.7.10 pre-scan: a carve is skipped when water touches its box. The shell is checked fully, but interior columns are only checked
 * at their top and bottom, as in vanilla. */
static int carve_box_has_water(WorldChunk *chunk, const CarveBox *box)
{
	int x, y, z;
	for (x = box->min_x; x < box->max_x; ++x)
		for (z = box->min_z; z < box->max_z; ++z)
			for (y = box->max_y + 1; y >= box->min_y - 1; --y) {
				if (y >= 0 && y < CHUNK_HEIGHT && carve_is_water(chunk_block(chunk, x, y, z))) return 1;
				if (y != box->min_y - 1 && x != box->min_x && x != box->max_x - 1 && z != box->min_z && z != box->max_z - 1) y = box->min_y;
			}
	return 0;
}

/* Cuts one block for loop height y. 1.7.10 indexes one block above its height counter, so the block at y + 1 is the one cut.
 * Grass seen above marks the column, and the dirt below the cut then takes the biome top block. Cuts below CARVE_LAVA_Y fill with lava. */
static void carve_cut_block(WorldChunk *chunk, int local_x, int y, int local_z, int *top)
{
	int above = y + 1;
	int block = chunk_block(chunk, local_x, above, local_z);
	if (block == BLOCK_GRASS || block == BLOCK_SNOWY_GRASS) *top = 1;
	if (block != BLOCK_STONE && block != BLOCK_DIRT && block != BLOCK_GRASS && block != BLOCK_SNOWY_GRASS) return;
	if (y < CARVE_LAVA_Y) {
		chunk_set_block(chunk, local_x, above, local_z, BLOCK_LAVA_SOURCE);
		return;
	}
	chunk_set_block(chunk, local_x, above, local_z, BLOCK_AIR);
	if (*top && chunk_block(chunk, local_x, y, local_z) == BLOCK_DIRT)
		chunk_set_block(chunk, local_x, y, local_z, biome_def(chunk->biome[local_x][local_z])->top);
}

/* Height range that a cut shape can reach in one column. d is the offset of the cell centre from the shape centre, y + 0.5 - cy, and the
 * range covers d_lo to d_hi with one cell of margin each way. Cells outside it fail the cut test anyway, so skipping them keeps the carved
 * result the same, and the top-down order is kept. */
static void cut_height_range(f64 cy, f64 d_lo, f64 d_hi, const CarveBox *box, int *first, int *last)
{
	int lo = (int)(cy - 0.5 + d_lo) - 1;
	int hi = (int)(cy - 0.5 + d_hi) + 2;
	*first = lo > box->min_y ? lo : box->min_y;
	*last = hi < box->max_y - 1 ? hi : box->max_y - 1;
}

/* Cave cut: a column must lie inside the horizontal circle, and each height above -0.7 of the centre must lie inside the sphere. */
static void carve_cave_cut(WorldChunk *chunk, f64 cx, f64 cy, f64 cz, f64 hr, f64 vr, const CarveBox *box)
{
	f64 base_x = (f64)(chunk->chunk_x * CHUNK_SIZE), base_z = (f64)(chunk->chunk_z * CHUNK_SIZE);
	int x, z;
	for (x = box->min_x; x < box->max_x; ++x) {
		f64 nx = ((f64)x + base_x + 0.5 - cx) / hr;
		for (z = box->min_z; z < box->max_z; ++z) {
			f64 nz = ((f64)z + base_z + 0.5 - cz) / hr;
			f64 r2 = nx * nx + nz * nz;
			f64 span, lower;
			int top = 0, y, first, last;
			if (r2 >= 1.0) continue;
			span = sqrt(1.0 - r2) * vr;
			lower = 0.7 * vr < span ? 0.7 * vr : span;
			cut_height_range(cy, -lower, span, box, &first, &last);
			for (y = last; y >= first; --y) {
				f64 ny = ((f64)y + 0.5 - cy) / vr;
				if (ny > -0.7 && nx * nx + ny * ny + nz * nz < 1.0) carve_cut_block(chunk, x, y, z, &top);
			}
		}
	}
}

/* Ravine cut: the column is inside the circle, and each height is inside the width-scaled disc, using the per-height width table. */
static void carve_ravine_cut(WorldChunk *chunk, f64 cx, f64 cy, f64 cz, f64 hr, f64 vr, const f32 *width, const CarveBox *box)
{
	f64 base_x = (f64)(chunk->chunk_x * CHUNK_SIZE), base_z = (f64)(chunk->chunk_z * CHUNK_SIZE);
	int x, z;
	for (x = box->min_x; x < box->max_x; ++x) {
		f64 nx = ((f64)x + base_x + 0.5 - cx) / hr;
		for (z = box->min_z; z < box->max_z; ++z) {
			f64 nz = ((f64)z + base_z + 0.5 - cz) / hr;
			f64 r2 = nx * nx + nz * nz;
			int top = 0, y, first, last;
			if (r2 >= 1.0) continue;
			/* Widths are at least 1, so this span is never smaller than the exact test needs. */
			cut_height_range(cy, -sqrt(6.0 * (1.0 - r2)) * vr, sqrt(6.0 * (1.0 - r2)) * vr, box, &first, &last);
			for (y = last; y >= first; --y) {
				f64 ny = ((f64)y + 0.5 - cy) / vr;
				if (r2 * (f64)width[y] + ny * ny / 6.0 < 1.0) carve_cut_block(chunk, x, y, z, &top);
			}
		}
	}
}

/* Deterministic hash for worldgen. Never use rand(): a chunk must rebuild the same way every time. */
static u32 hash3(int x, int y, int z, u32 salt)
{
	return noise_hash(x * 3 + y * 7919 + (int)salt * 104729, z * 5 + (int)salt * 1299709 + y * 31);
}

/* Worm states and step results. A forked worm leaves its two children on the stack and runs the first one next. */
enum { WORM_MORE, WORM_DONE, WORM_FORKED };

/* Carve budget per call, in block cells. Each call runs whole path steps until this runs out, so one call stays short. */
#define CARVE_WORK_BUDGET 1024
/* Budget charged for planning one origin worm, so a call cannot scan every origin for free. */
#define CARVE_PLAN_COST 8

/* Cells a box covers, used to charge a path step for its work. */
static int carve_box_cells(const CarveBox *box)
{
	int dx = box->max_x - box->min_x, dy = box->max_y - box->min_y, dz = box->max_z - box->min_z;
	if (dx <= 0 || dy <= 0 || dz <= 0) return 0;
	return dx * dy * dz;
}

/* MapGenCaves.a, worm setup. Room worms (start -1) carve one cell with yScale 0.5 and never fork. Other worms fork once in two
 * directions when the radius is above 1. Children are at most 1 in radius, so they never fork again. */
static CarveWorm carve_cave_init(s64 seed, f64 x, f64 y, f64 z, f32 radius, f32 yaw, f32 pitch, int start, int end, f64 y_scale)
{
	JavaRandom rand;
	CarveWorm worm;
	jrand_set_seed(&rand, (u64)seed);
	if (end <= 0) end = CARVE_END_SPAN - jrand_next_int(&rand, CARVE_END_SPAN / 4);
	worm.room = 0;
	if (start == -1) {
		start = end / 2;
		worm.room = 1;
	}
	worm.fork = jrand_next_int(&rand, end / 2) + end / 4;
	worm.wobbly = jrand_next_int(&rand, 6) == 0;
	worm.rng = rand.seed;
	worm.x = x;
	worm.y = y;
	worm.z = z;
	worm.y_scale = y_scale;
	worm.radius = radius;
	worm.yaw = yaw;
	worm.pitch = pitch;
	worm.yaw_rate = 0.0f;
	worm.pitch_rate = 0.0f;
	worm.step = start;
	worm.end = end;
	worm.ravine = 0;
	return worm;
}

/* Pushes a worm on top of the carve stack. The stack never fills: each worm forks at most once and children never fork. */
static void carve_push(WorldChunk *chunk, const CarveWorm *worm)
{
	if (chunk->carve_depth < CARVE_STACK_MAX) chunk->carve_stack[chunk->carve_depth++] = *worm;
}

/* One path step of a cave worm, the top of the stack. Returns WORM_DONE when the worm ends, WORM_FORKED when it split. */
static int carve_cave_path_step(WorldChunk *chunk, CarveWorm *worm, int *work)
{
	JavaRandom rand;
	f64 mid_x = (f64)(chunk->chunk_x * CHUNK_SIZE + 8), mid_z = (f64)(chunk->chunk_z * CHUNK_SIZE + 8);
	f64 hr, vr;
	f32 cos_pitch, sin_pitch, a, b, c;
	CarveBox box;
	int step = worm->step, cut = 1;
	if (step >= worm->end) return WORM_DONE;
	*work -= 1;
	rand.seed = worm->rng;
	hr = 1.5 + (f64)(sinf((f32)step * PI / (f32)worm->end) * worm->radius);
	vr = hr * worm->y_scale;
	cos_pitch = cosf(worm->pitch);
	sin_pitch = sinf(worm->pitch);
	worm->x += (f64)(cosf(worm->yaw) * cos_pitch);
	worm->y += (f64)sin_pitch;
	worm->z += (f64)(sinf(worm->yaw) * cos_pitch);
	if (worm->wobbly) worm->pitch *= 0.92f;
	else worm->pitch *= 0.7f;
	worm->pitch += worm->pitch_rate * 0.1f;
	worm->yaw += worm->yaw_rate * 0.1f;
	worm->pitch_rate *= 0.9f;
	worm->yaw_rate *= 0.75f;
	a = rand_float(&rand);
	b = rand_float(&rand);
	c = rand_float(&rand);
	worm->pitch_rate += (a - b) * c * 2.0f;
	a = rand_float(&rand);
	b = rand_float(&rand);
	c = rand_float(&rand);
	worm->yaw_rate += (a - b) * c * 4.0f;
	if (!worm->room && step == worm->fork && worm->radius > 1.0f) {
		CarveWorm first, second;
		s64 first_seed = rand_long(&rand);
		f32 first_radius = rand_float(&rand) * 0.5f + 0.5f;
		s64 second_seed = rand_long(&rand);
		f32 second_radius = rand_float(&rand) * 0.5f + 0.5f;
		first = carve_cave_init(first_seed, worm->x, worm->y, worm->z, first_radius, worm->yaw - 1.5707964f, worm->pitch / 3.0f, step, worm->end, 1.0);
		second = carve_cave_init(second_seed, worm->x, worm->y, worm->z, second_radius, worm->yaw + 1.5707964f, worm->pitch / 3.0f, step, worm->end, 1.0);
		*worm = second;
		carve_push(chunk, &first);
		return WORM_FORKED;
	}
	if (!worm->room && jrand_next_int(&rand, 4) == 0) cut = 0;
	worm->rng = rand.seed;
	if (cut) {
		f64 dx = worm->x - mid_x, dz = worm->z - mid_z, ds = (f64)(worm->end - step);
		f64 reach = (f64)(worm->radius + 2.0f + 16.0f);
		if (dx * dx + dz * dz - ds * ds > reach * reach) return WORM_DONE;
		if (worm->x < mid_x - 16.0 - hr * 2.0 || worm->z < mid_z - 16.0 - hr * 2.0) cut = 0;
		if (worm->x > mid_x + 16.0 + hr * 2.0 || worm->z > mid_z + 16.0 + hr * 2.0) cut = 0;
	}
	if (cut) {
		box = carve_box(chunk, worm->x, worm->y, worm->z, hr, vr);
		*work -= carve_box_cells(&box);
		if (!carve_box_has_water(chunk, &box)) carve_cave_cut(chunk, worm->x, worm->y, worm->z, hr, vr, &box);
	}
	worm->step = step + 1;
	return WORM_MORE;
}

/* MapGenCaves.a for one origin chunk: a 1 in 7 gate, then up to 1 to 15 worms, each started at a random point of the origin chunk.
 * The stream is replayed from its seed on every call, which is cheap. Writes worm number `which` to out and returns 1, or returns 0
 * when the origin plans no such worm. */
static int carve_cave_origin(int src_x, int src_z, s64 origin_seed, int which, CarveWorm *out)
{
	JavaRandom rand;
	int count, i, worm = 0;
	jrand_set_seed(&rand, (u64)origin_seed);
	count = jrand_next_int(&rand, 15) + 1;
	count = jrand_next_int(&rand, count) + 1;
	count = jrand_next_int(&rand, count);
	if (jrand_next_int(&rand, 7) != 0) count = 0;
	for (i = 0; i < count; ++i) {
		f64 x, y, z;
		int rooms, j, span;
		x = (f64)(src_x * CHUNK_SIZE + jrand_next_int(&rand, 16));
		span = jrand_next_int(&rand, 120) + 8;
		y = (f64)jrand_next_int(&rand, span);
		z = (f64)(src_z * CHUNK_SIZE + jrand_next_int(&rand, 16));
		rooms = 1;
		if (jrand_next_int(&rand, 4) == 0) {
			s64 room_seed = rand_long(&rand);
			f32 room_radius = 1.0f + rand_float(&rand) * 6.0f;
			if (worm++ == which) {
				*out = carve_cave_init(room_seed, x, y, z, room_radius, 0.0f, 0.0f, -1, -1, 0.5);
				return 1;
			}
			rooms = 1 + jrand_next_int(&rand, 4);
		}
		for (j = 0; j < rooms; ++j) {
			f32 yaw = rand_float(&rand) * PI * 2.0f;
			f32 pitch = (rand_float(&rand) - 0.5f) * 2.0f / 8.0f;
			f32 a = rand_float(&rand);
			f32 b = rand_float(&rand);
			f32 radius = a * 2.0f + b;
			s64 worm_seed;
			if (jrand_next_int(&rand, 10) == 0) {
				a = rand_float(&rand);
				b = rand_float(&rand);
				radius *= a * b * 3.0f + 1.0f;
			}
			worm_seed = rand_long(&rand);
			if (worm++ == which) {
				*out = carve_cave_init(worm_seed, x, y, z, radius, yaw, pitch, 0, 0, 1.0);
				return 1;
			}
		}
	}
	return 0;
}


/* MapGenRavine.a, canyon worm setup. The width table is rebuilt for every ravine into the chunk, so walls change width down the canyon. */
static void carve_ravine_init(WorldChunk *chunk, CarveWorm *worm, s64 seed, f64 x, f64 y, f64 z, f32 radius, f32 yaw, f32 pitch)
{
	JavaRandom rand;
	f32 f = 1.0f;
	int end, i;
	jrand_set_seed(&rand, (u64)seed);
	end = CARVE_END_SPAN - jrand_next_int(&rand, CARVE_END_SPAN / 4);
	for (i = 0; i < CARVE_WIDTH_COUNT; ++i) {
		if (i == 0 || jrand_next_int(&rand, 3) == 0) {
			f32 a = rand_float(&rand);
			f32 b = rand_float(&rand);
			f = 1.0f + a * b * 1.0f;
		}
		chunk->carve_width[i] = f * f;
	}
	worm->rng = rand.seed;
	worm->x = x;
	worm->y = y;
	worm->z = z;
	worm->y_scale = 3.0;
	worm->radius = radius;
	worm->yaw = yaw;
	worm->pitch = pitch;
	worm->yaw_rate = 0.0f;
	worm->pitch_rate = 0.0f;
	worm->step = 0;
	worm->end = end;
	worm->fork = 0;
	worm->wobbly = 0;
	worm->room = 0;
	worm->ravine = 1;
}

/* One path step of a canyon worm, the top of the stack. Each step carves a disc, and the heading and pitch drift by the same random
 * rates as the caves, but with 0.7 and 0.8 decay. */
static int carve_ravine_path_step(WorldChunk *chunk, CarveWorm *worm, int *work)
{
	JavaRandom rand;
	f64 mid_x = (f64)(chunk->chunk_x * CHUNK_SIZE + 8), mid_z = (f64)(chunk->chunk_z * CHUNK_SIZE + 8);
	f64 hr0, vr0, hr, vr;
	f32 cos_pitch, sin_pitch, a, b, c;
	CarveBox box;
	int step = worm->step, cut = 1;
	if (step >= worm->end) return WORM_DONE;
	*work -= 1;
	rand.seed = worm->rng;
	hr0 = 1.5 + (f64)(sinf((f32)step * PI / (f32)worm->end) * worm->radius);
	vr0 = hr0 * worm->y_scale;
	a = rand_float(&rand);
	hr = hr0 * ((f64)a * 0.25 + 0.75);
	a = rand_float(&rand);
	vr = vr0 * ((f64)a * 0.25 + 0.75);
	cos_pitch = cosf(worm->pitch);
	sin_pitch = sinf(worm->pitch);
	worm->x += (f64)(cosf(worm->yaw) * cos_pitch);
	worm->y += (f64)sin_pitch;
	worm->z += (f64)(sinf(worm->yaw) * cos_pitch);
	worm->pitch = worm->pitch * 0.7f;
	worm->pitch += worm->pitch_rate * 0.05f;
	worm->yaw += worm->yaw_rate * 0.05f;
	worm->pitch_rate *= 0.8f;
	worm->yaw_rate *= 0.5f;
	a = rand_float(&rand);
	b = rand_float(&rand);
	c = rand_float(&rand);
	worm->pitch_rate += (a - b) * c * 2.0f;
	a = rand_float(&rand);
	b = rand_float(&rand);
	c = rand_float(&rand);
	worm->yaw_rate += (a - b) * c * 4.0f;
	if (jrand_next_int(&rand, 4) == 0) cut = 0;
	worm->rng = rand.seed;
	if (cut) {
		f64 dx = worm->x - mid_x, dz = worm->z - mid_z, ds = (f64)(worm->end - step);
		f64 reach = (f64)(worm->radius + 2.0f + 16.0f);
		if (dx * dx + dz * dz - ds * ds > reach * reach) return WORM_DONE;
		if (worm->x < mid_x - 16.0 - hr * 2.0 || worm->z < mid_z - 16.0 - hr * 2.0) cut = 0;
		if (worm->x > mid_x + 16.0 + hr * 2.0 || worm->z > mid_z + 16.0 + hr * 2.0) cut = 0;
	}
	if (cut) {
		box = carve_box(chunk, worm->x, worm->y, worm->z, hr, vr);
		*work -= carve_box_cells(&box);
		if (!carve_box_has_water(chunk, &box)) carve_ravine_cut(chunk, worm->x, worm->y, worm->z, hr, vr, chunk->carve_width, &box);
	}
	worm->step = step + 1;
	return WORM_MORE;
}

/* MapGenRavine.a for one origin chunk: a 1 in 50 gate, then one worm starting at y 20 to 59. Returns 1 when the origin has a worm. */
static int carve_ravine_origin(WorldChunk *chunk, int src_x, int src_z, s64 origin_seed, CarveWorm *out)
{
	JavaRandom rand;
	f64 x, y, z;
	f32 yaw, pitch, a, b, radius;
	int span;
	s64 worm_seed;
	jrand_set_seed(&rand, (u64)origin_seed);
	if (jrand_next_int(&rand, 50) != 0) return 0;
	x = (f64)(src_x * CHUNK_SIZE + jrand_next_int(&rand, 16));
	span = jrand_next_int(&rand, 40) + 8;
	y = (f64)(jrand_next_int(&rand, span) + 20);
	z = (f64)(src_z * CHUNK_SIZE + jrand_next_int(&rand, 16));
	yaw = rand_float(&rand) * PI * 2.0f;
	pitch = (rand_float(&rand) - 0.5f) * 2.0f / 8.0f;
	a = rand_float(&rand);
	b = rand_float(&rand);
	radius = (a * 2.0f + b) * 2.0f;
	worm_seed = rand_long(&rand);
	carve_ravine_init(chunk, out, worm_seed, x, y, z, radius, yaw, pitch);
	return 1;
}

/* MapGenBase.a seeding: xs and zs come from the world seed, and each origin's stream is seeded with (srcX * xs) ^ (srcZ * zs) ^ seed. */
static s64 carve_origin_seed(int src_x, int src_z, s64 xs, s64 zs)
{
	return (s64)(((u64)(s64)src_x * (u64)xs) ^ ((u64)(s64)src_z * (u64)zs) ^ (u64)world_seed);
}

/* Pushes the next worm of the current origin onto the stack, or moves the cursor to the next origin when none is left. carve_worm counts
 * the cave worms already planned for the origin, and for a ravine origin it is 1 while the ravine is planned. */
static void carve_plan_next(WorldChunk *chunk)
{
	int step = chunk->carve_cursor;
	int index = step < CARVE_ORIGIN_COUNT ? step : step - CARVE_ORIGIN_COUNT;
	int src_x = chunk->chunk_x + index / MAPGEN_SIDE - MAPGEN_RANGE;
	int src_z = chunk->chunk_z + index % MAPGEN_SIDE - MAPGEN_RANGE;
	JavaRandom base;
	s64 xs, zs, origin_seed;
	CarveWorm worm = { 0 };
	int found = 0;
	jrand_set_seed(&base, (u64)world_seed);
	xs = rand_long(&base);
	zs = rand_long(&base);
	origin_seed = carve_origin_seed(src_x, src_z, xs, zs);
	if (step < CARVE_ORIGIN_COUNT) {
		found = carve_cave_origin(src_x, src_z, origin_seed, chunk->carve_worm, &worm);
		if (found) ++chunk->carve_worm;
	} else if (chunk->carve_worm == 0) {
		chunk->carve_worm = 1;
		found = carve_ravine_origin(chunk, src_x, src_z, origin_seed, &worm);
	}
	if (found) {
		carve_push(chunk, &worm);
		return;
	}
	chunk->carve_cursor = step + 1;
	chunk->carve_worm = 0;
}

/* Carving visits every origin in the MAPGEN_RANGE window, caves first and then ravines. Each call runs path steps of the pending worms
 * until CARVE_WORK_BUDGET cells are used, so one call stays short however large a worm is. The state lives on the chunk, so chunks can
 * interleave. Returns 1 while origins remain. */
int carve_chunk_step(WorldChunk *chunk)
{
	int work = CARVE_WORK_BUDGET;
	while (chunk->carve_cursor < CARVE_STEP_COUNT) {
		CarveWorm *top;
		int result;
		if (work <= 0) break;
		if (chunk->carve_depth == 0) {
			carve_plan_next(chunk);
			work -= CARVE_PLAN_COST;
			continue;
		}
		top = &chunk->carve_stack[chunk->carve_depth - 1];
		if (top->ravine) result = carve_ravine_path_step(chunk, top, &work);
		else result = carve_cave_path_step(chunk, top, &work);
		if (result == WORM_DONE) --chunk->carve_depth;
	}
	return chunk->carve_cursor < CARVE_STEP_COUNT;
}


/* Per-chunk counts, vein sizes and height ranges from the 1.7.10 BiomeDecorator. Lapis is triangular, peaking at y 16 over 0 to 32.
 * Dirt and gravel run to 256 as vanilla's do; the tries above this world's top place nothing, as vanilla's in the open air. */
static const OreSpec ore_specs[] = {
	{ BLOCK_DIRT, 20, 0, 256, 32, 0 },
	{ BLOCK_GRAVEL, 10, 0, 256, 32, 0 },
	{ BLOCK_COAL_ORE, 20, 0, 128, 16, 0 },
	{ BLOCK_IRON_ORE, 20, 0, 64, 8, 0 },
	{ BLOCK_GOLD_ORE, 2, 0, 32, 8, 0 },
	{ BLOCK_REDSTONE_ORE, 8, 0, 16, 7, 0 },
	{ BLOCK_DIAMOND_ORE, 1, 0, 16, 7, 0 },
	{ BLOCK_LAPIS_ORE, 1, 0, 32, 6, 1 },
};

/* WorldGenMinable.generate: a vein is `size` overlapping ellipsoids laid along a random diagonal through the attempt point.
 * Each ellipsoid replaces stone only. The line is laid 8 blocks on from the attempt point, so it lands across the chunk it was tried in and
 * the next one each way; local_x and local_z are counted from the chunk being filled, and only the part inside it is written. */
static void place_vein(WorldChunk *chunk, BlockId block, int size, int local_x, int y, int local_z, JavaRandom *rand)
{
	/* most of a neighbour's veins never come near this chunk, and are dropped before any of the work */
	f32 reach = (f32)size * (1.0f / 8.0f + 1.0f / 16.0f) + 0.5f, mid_x = (f32)(local_x + 8), mid_z = (f32)(local_z + 8);
	f32 angle;
	if (mid_x + reach < 0.0f || mid_x - reach >= (f32)CHUNK_SIZE || mid_z + reach < 0.0f || mid_z - reach >= (f32)CHUNK_SIZE || y - size / 16 - 3 >= CHUNK_HEIGHT) return;
	angle = rand_float(rand) * PI;
	f64 x0 = (f64)((f32)(local_x + 8) + sinf(angle) * (f32)size / 8.0f);
	f64 x1 = (f64)((f32)(local_x + 8) - sinf(angle) * (f32)size / 8.0f);
	f64 z0 = (f64)((f32)(local_z + 8) + cosf(angle) * (f32)size / 8.0f);
	f64 z1 = (f64)((f32)(local_z + 8) - cosf(angle) * (f32)size / 8.0f);
	f64 y0, y1;
	int i;
	y0 = (f64)(y + jrand_next_int(rand, 3) - 2);
	y1 = (f64)(y + jrand_next_int(rand, 3) - 2);
	for (i = 0; i < size; ++i) {
		f32 t = (f32)i / (f32)size;
		f64 cx = x0 + (x1 - x0) * (f64)t;
		f64 cy = y0 + (y1 - y0) * (f64)t;
		f64 cz = z0 + (z1 - z0) * (f64)t;
		f64 spread = jrand_next_double(rand) * (f64)size / 16.0;
		f64 half = ((f64)(sinf(PI * t) + 1.0f) * spread + 1.0) / 2.0;
		int min_x = (int)floor(cx - half), max_x = (int)floor(cx + half);
		int min_y = (int)floor(cy - half), max_y = (int)floor(cy + half);
		int min_z = (int)floor(cz - half), max_z = (int)floor(cz + half);
		int kx, ky, kz;
		if (min_x < 0) min_x = 0;
		if (max_x > CHUNK_SIZE - 1) max_x = CHUNK_SIZE - 1;
		if (min_y < 0) min_y = 0;
		if (max_y > CHUNK_HEIGHT - 1) max_y = CHUNK_HEIGHT - 1;
		if (min_z < 0) min_z = 0;
		if (max_z > CHUNK_SIZE - 1) max_z = CHUNK_SIZE - 1;
		for (kx = min_x; kx <= max_x; ++kx) {
			f64 nx = ((f64)kx + 0.5 - cx) / half;
			if (nx * nx >= 1.0) continue;
			for (ky = min_y; ky <= max_y; ++ky) {
				f64 ny = ((f64)ky + 0.5 - cy) / half;
				if (nx * nx + ny * ny >= 1.0) continue;
				for (kz = min_z; kz <= max_z; ++kz) {
					f64 nz;
					if (chunk_block(chunk, kx, ky, kz) != BLOCK_STONE) continue;
					nz = ((f64)kz + 0.5 - cz) / half;
					if (nx * nx + ny * ny + nz * nz < 1.0)
						chunk_set_block(chunk, kx, ky, kz, block);
				}
			}
		}
	}
}

/* A chunk's veins reach into it from the four chunks that try them there: itself, and the ones before it along x, z and both. */
#define ORE_SOURCES 4

/* One ore spec per decorate step. Each attempt has its own JavaRandom, seeded from the chunk that tries it, the attempt and the spec, so every
 * chunk a vein crosses lays the same one. Draw order per attempt: x, then y (one draw, or two for triangular), then z. */
void place_ore_spec(WorldChunk *chunk, int spec)
{
	const OreSpec *ore = &ore_specs[spec];
	int source, attempt;
	for (source = 0; source < ORE_SOURCES; ++source) {
		int back_x = source & 1, back_z = source >> 1, cx = chunk->chunk_x - back_x, cz = chunk->chunk_z - back_z;
		for (attempt = 0; attempt < ore->count; ++attempt) {
			JavaRandom rand;
			u32 hi = hash3(cx, attempt, cz, 100 + (u32)spec);
			u32 lo = hash3(cz, attempt, cx, 300 + (u32)spec);
			int x, y, z;
			jrand_set_seed(&rand, ((u64)hi << 32) | (u64)lo);
			x = jrand_next_int(&rand, CHUNK_SIZE);
			if (ore->triangular) {
				int range = (ore->max_y - ore->min_y) / 2;
				y = jrand_next_int(&rand, range);
				y += jrand_next_int(&rand, range);
				y += ore->min_y;
			} else {
				y = ore->min_y + jrand_next_int(&rand, ore->max_y - ore->min_y);
			}
			z = jrand_next_int(&rand, CHUNK_SIZE);
			place_vein(chunk, ore->block, ore->size, x - back_x * CHUNK_SIZE, y, z - back_z * CHUNK_SIZE, &rand);
		}
	}
}

/* BiomeGenHills.decorate (Extreme Hills, its edge and Plus): emerald ore one block at a time, 3 to 8 tries between y 4 and 31, then seven veins of eight infested stone below y 64.
 * One source chunk per step. Its biome is the one at its far corner, where ChunkProviderGenerate.populate reads it. Emeralds are set where tried, the veins 8 blocks on like any ore. */
static void place_hills(WorldChunk *chunk, int source)
{
	int back_x = source & 1, back_z = source >> 1, cx = chunk->chunk_x - back_x, cz = chunk->chunk_z - back_z, i, count;
	JavaRandom rand;
	u8 legacy;
	biome_blocks((cx + 1) * CHUNK_SIZE, (cz + 1) * CHUNK_SIZE, 1, 1, &legacy);
	/* extreme hills, their edge, and both of the plus kinds */
	if (legacy != 3 && legacy != 20 && legacy != 34 && legacy != 131 && legacy != 162) return;
	if (!source) {
		jrand_set_seed(&rand, ((u64)hash3(cx, 1, cz, 520) << 32) | (u64)hash3(cz, 1, cx, 521));
		count = 3 + jrand_next_int(&rand, 6);
		for (i = 0; i < count; ++i) {
			int x = jrand_next_int(&rand, CHUNK_SIZE), y = jrand_next_int(&rand, 28) + 4, z = jrand_next_int(&rand, CHUNK_SIZE);
			if (chunk_block(chunk, x, y, z) == BLOCK_STONE) chunk_set_block(chunk, x, y, z, BLOCK_EMERALD_ORE);
		}
	}
	for (i = 0; i < 7; ++i) {
		int x, y, z;
		jrand_set_seed(&rand, ((u64)hash3(cx, i, cz, 522) << 32) | (u64)hash3(cz, i, cx, 523));
		x = jrand_next_int(&rand, CHUNK_SIZE);
		y = jrand_next_int(&rand, 64);
		z = jrand_next_int(&rand, CHUNK_SIZE);
		place_vein(chunk, BLOCK_STONE_MONSTER_EGG, 8, x - back_x * CHUNK_SIZE, y, z - back_z * CHUNK_SIZE, &rand);
	}
}

/* Water bed patch from 1.7.10 WorldGenSand and WorldGenClay: a disc of radius nextInt(size-2)+2 around a water surface centre, replacing dirt and `other` within `reach` of the surface.
 * Each attempt has its own JavaRandom, seeded from the chunk, the attempt and the kind. Centres stay in this chunk, a documented deviation: vanilla centres reach into neighbours. */
static void place_water_bed(WorldChunk *chunk, u8 block, u8 other, int size, int reach, u32 kind, int count)
{
	const int surface = SEA_LEVEL - 1;
	int attempt;
	for (attempt = 0; attempt < count; ++attempt) {
		JavaRandom rand;
		u32 hi = hash3(chunk->chunk_x, attempt, chunk->chunk_z, 400 + kind);
		u32 lo = hash3(chunk->chunk_z, attempt, chunk->chunk_x, 410 + kind);
		int x, z, radius, dx, dz, dy;
		jrand_set_seed(&rand, ((u64)hi << 32) | (u64)lo);
		x = jrand_next_int(&rand, CHUNK_SIZE);
		z = jrand_next_int(&rand, CHUNK_SIZE);
		if (chunk_block(chunk, x, surface, z) != BLOCK_WATER_SOURCE) continue;
		radius = jrand_next_int(&rand, size - 2) + 2;
		for (dx = -radius; dx <= radius; ++dx) {
			for (dz = -radius; dz <= radius; ++dz) {
				int lx = x + dx, lz = z + dz;
				if (dx * dx + dz * dz > radius * radius || lx < 0 || lx >= CHUNK_SIZE || lz < 0 || lz >= CHUNK_SIZE) continue;
				for (dy = -reach; dy <= reach; ++dy) {
					int ly = surface + dy;
					BlockId cur = chunk_block(chunk, lx, ly, lz);
					if (cur == BLOCK_DIRT || cur == other) chunk_set_block(chunk, lx, ly, lz, block);
				}
			}
		}
	}
}

/* Runs one water bed kind for this chunk: 0 sand (size 7, reach 2), 1 clay (size 4, reach 1), 2 gravel (size 6, reach 2). Counts come from the biome at the chunk centre. */
static void place_water_bed_step(WorldChunk *chunk, int kind)
{
	const BiomeDef *rule = biome_def(chunk->biome[8][8]);
	if (kind == 0) place_water_bed(chunk, BLOCK_SAND, BLOCK_GRASS, 7, 2, 0, rule->sand_patches);
	else if (kind == 1) place_water_bed(chunk, BLOCK_CLAY, BLOCK_CLAY, 4, 1, 1, rule->clay_patches);
	else place_water_bed(chunk, BLOCK_GRAVEL, BLOCK_GRASS, 6, 2, 2, rule->gravel_patches);
}

/* Tree generators, one per TREE_* kind. They follow the 1.7.10 generators the biome pickers use: WorldGenTrees (oak and small jungle),
 * WorldGenBirchTree, WorldGenShrub, WorldGenBigTree, WorldGenSavannaTree (acacia), WorldGenCanopyTree (dark oak),
 * WorldGenTaiga1 and WorldGenTaiga2 (spruce), WorldGenMegaPineTree, WorldGenMegaJungle and WorldGenSwamp.
 * Each takes the air cell above the ground (x, y, z). Trees are built as intents and flushed per owner chunk (see tree_flush). */

#define TREE_FLAG_LEAF 1
#define TREE_FLAG_LOG 2
#define TREE_FLAG_VINE 4
#define TREE_FLAG_GROUND 8 /* grass or dirt: trunks replace it, and it counts as clear space */

#define TREE_CELLS 16 /* one candidate per 4x4 cell; offsets of 0 or 1 keep trunks 3 apart, even across chunks */

static const int tree_dir_x[4] = { 0, -1, 0, 1 };
static const int tree_dir_z[4] = { 1, 0, -1, 0 };

static const u8 tree_log_ids[] = { BLOCK_LOG, BLOCK_BIRCH_LOG, BLOCK_SPRUCE_LOG, BLOCK_JUNGLE_LOG, BLOCK_ACACIA_LOG, BLOCK_DARK_OAK_LOG };

static const u8 tree_leaf_ids[] = { BLOCK_LEAVES, BLOCK_BIRCH_LEAVES, BLOCK_SPRUCE_LEAVES, BLOCK_JUNGLE_LEAVES, BLOCK_ACACIA_LEAVES, BLOCK_DARK_OAK_LEAVES };

static u8 tree_flags[256];

static int tree_flags_ready;

static void init_tree_flags(void)
{
	int b, i;
	for (b = 0; b < 256; ++b) tree_flags[b] = is_vine(b) ? TREE_FLAG_VINE : 0;
	for (i = 0; i < (int)sizeof(tree_log_ids); ++i) tree_flags[tree_log_ids[i]] |= TREE_FLAG_LOG;
	for (i = 0; i < (int)sizeof(tree_leaf_ids); ++i) tree_flags[tree_leaf_ids[i]] |= TREE_FLAG_LEAF;
	tree_flags[BLOCK_GRASS] |= TREE_FLAG_GROUND;
	tree_flags[BLOCK_SNOWY_GRASS] |= TREE_FLAG_GROUND;
	tree_flags[BLOCK_DIRT] |= TREE_FLAG_GROUND;
	tree_flags[BLOCK_PODZOL] |= TREE_FLAG_GROUND;
	tree_flags_ready = 1;
}

static int tree_flag(int block)
{
	if (!tree_flags_ready) init_tree_flags();
	return (unsigned)block < 256 ? tree_flags[block] : 0;
}

static int tree_is_leaf(int block) { return (tree_flag(block) & TREE_FLAG_LEAF) != 0; }

static int tree_is_ground(int block) { return (tree_flag(block) & TREE_FLAG_GROUND) != 0; }

/* Air or leaves: the only cells a trunk or leaf may take (1.7.10 isAir || isLeaves). */
static int tree_is_air_or_leaf(int block) { return block == BLOCK_AIR || tree_is_leaf(block); }
/* Ground cover that a trunk or leaf may take the place of. Vanilla grows trees before the plants, so it never meets these; the replay that completes a tree cut by the load edge runs after the plants are down, and without this a tall grass or fern in a trunk's cell kept the trunk out. */
static int tree_is_plant(int block)
{
	return block == BLOCK_TALL_GRASS || block == BLOCK_FERN || block == BLOCK_DEAD_BUSH || block == BLOCK_ROSE || block == BLOCK_DANDELION || block == BLOCK_RED_MUSHROOM || block == BLOCK_BROWN_MUSHROOM || block == BLOCK_SNOW_LAYER;
}
static int tree_is_water(int block) { return is_fluid(block) && fluid_kind(block) == FLUID_WATER; }

/* Ice rules as 1.7.10 checks them. A spike takes air, dirt, snow or ice; an ice path takes dirt, snow or ice only. */
static int ice_spike_site(int block) { return block == BLOCK_AIR || block == BLOCK_DIRT || block == BLOCK_SNOW || block == BLOCK_ICE; }
static int ice_path_site(int block) { return block == BLOCK_DIRT || block == BLOCK_SNOW || block == BLOCK_ICE; }
/* A spike base keeps walking down through spike sites and packed ice, and stops at anything else. */
static int ice_base_site(int block) { return ice_spike_site(block) || block == BLOCK_PACKED_ICE; }

static int chunk_has_xz(int x, int z) { return x >= 0 && x < CHUNK_SIZE && z >= 0 && z < CHUNK_SIZE; }

/*
 * Trees are built as intents. A tree writes only into a window around its root. Each write records a block and a mode.
 * Shape decisions read only those intents, the pre-carve tops and the carve snapshot root_block, never live blocks.
 * tree_flush then applies the intents that fall inside the chunk being decorated. Every chunk that builds the same tree
 * records the same intents, so neighbouring chunks agree on the cells they share.
 */
#define TREE_REACH 18 /* widest horizontal reach from a root, enough for the mega pine canopy radius of 17 */
#define TREE_WINDOW (2 * TREE_REACH + 1)
#define TREE_Y_LOW 8 /* window cells this far below the root */
#define TREE_Y_SPAN 60 /* window height: TREE_Y_LOW below the root and up to 51 above (ice spikes reach 51; trees stay within TREE_MAX_HEIGHT) */
#define TREE_TOUCH_MAX 4096
#define TREE_PATCH_MAX 256
#define TREE_MODE_FORCE 0 /* 1.7.10 setBlock: flush overwrites whatever is live */
#define TREE_MODE_TRY 1 /* 1.7.10 trunk and leaf rule: flush writes only over air or leaves */
#define TREE_MODE_AIR 2 /* vine rule: flush writes only over air */
#define TREE_MODE_WATER 3 /* swamp trunk rule: flush writes over air, leaves or water, so trunks stand in shallow swamp water */
#define TREE_MODE_ICE 4 /* ice spike rule: flush writes over air, dirt, snow or ice */
#define TREE_MODE_ICE_PATH 5 /* ice path rule: flush writes over dirt, snow or ice */

typedef struct {
	u16 stamp; /* tree_stamp of the tree that wrote the cell. Any other stamp reads as air. */
	u8 block;
	u8 mode;
} TreeCell;

typedef struct {
	int x, y, z;
} TreePatch;

static TreeCell tree_cells[TREE_WINDOW * TREE_WINDOW * TREE_Y_SPAN];
static u32 tree_touch[TREE_TOUCH_MAX];
static int tree_touch_count;
static TreePatch tree_patch[TREE_PATCH_MAX];
static int tree_patch_count;
static u16 tree_stamp;
static int tree_root_x, tree_root_y, tree_root_z;

/* Slices whose blocks a tree flush changed since the last reset, and whether one of them was on the chunk border. Read by the tree redo. */
static u32 tree_changed_slices;
static int tree_changed_border;

/* Starts a tree rooted at owner-local (root_x, root_y, root_z). Intents from earlier trees go stale through the stamp. */
static void tree_begin(int root_x, int root_y, int root_z)
{
	int i;
	if (++tree_stamp == 0) {
		for (i = 0; i < TREE_WINDOW * TREE_WINDOW * TREE_Y_SPAN; ++i) tree_cells[i].stamp = 0;
		tree_stamp = 1;
	}
	tree_root_x = root_x;
	tree_root_y = root_y;
	tree_root_z = root_z;
	tree_touch_count = 0;
	tree_patch_count = 0;
}

/* Index of an owner-local cell in the window, or -1 when it is outside. */
static int tree_cell_index(int x, int y, int z)
{
	int dx = x - tree_root_x + TREE_REACH, dz = z - tree_root_z + TREE_REACH, dy = y - tree_root_y + TREE_Y_LOW;
	if (dx < 0 || dx >= TREE_WINDOW || dz < 0 || dz >= TREE_WINDOW || dy < 0 || dy >= TREE_Y_SPAN) return -1;
	return (dx * TREE_WINDOW + dz) * TREE_Y_SPAN + dy;
}

/* Records an intent. A later intent on the same cell replaces the earlier one. */
static void tree_write(int x, int y, int z, int block, int mode)
{
	int index = tree_cell_index(x, y, z);
	TreeCell *cell;
	if (index < 0) return;
	cell = &tree_cells[index];
	if (cell->stamp != tree_stamp) {
		if (tree_touch_count == TREE_TOUCH_MAX) return;
		cell->stamp = tree_stamp;
		tree_touch[tree_touch_count++] = (u32)index;
	}
	cell->block = (BlockId)block;
	cell->mode = (u8)mode;
}

/* Intent of an owner-local cell in the current tree. Cells the tree did not write read as air. */
static int tree_get(WorldChunk *chunk, int x, int y, int z)
{
	int index = tree_cell_index(x, y, z);
	if (index < 0 || tree_cells[index].stamp != tree_stamp) return BLOCK_AIR;
	return tree_cells[index].block;
}

/* Writes a cell with the 1.7.10 setBlock rule. */
static void tree_put(WorldChunk *chunk, int x, int y, int z, int block)
{
	tree_write(x, y, z, block, TREE_MODE_FORCE);
}

/* Writes over air or leaves only, as 1.7.10 leaves and trunks do. The intent check is shape-only; flush checks the live block. */
static void tree_try_put(WorldChunk *chunk, int x, int y, int z, int block)
{
	if (tree_is_air_or_leaf(tree_get(chunk, x, y, z))) tree_write(x, y, z, block, TREE_MODE_TRY);
}

static void tree_set_dirt(WorldChunk *chunk, int x, int y, int z) { tree_put(chunk, x, y, z, BLOCK_DIRT); }

/* Swamp trunk rule: writes over air, leaves or water. The intent check is shape-only; flush checks the live block. */
static void tree_try_trunk(WorldChunk *chunk, int x, int y, int z, int block)
{
	if (tree_is_air_or_leaf(tree_get(chunk, x, y, z))) tree_write(x, y, z, block, TREE_MODE_WATER);
}

/* Owner-local column (x, z) as its chunk and local column, or NULL when that chunk is not loaded. */
static const WorldChunk *tree_column(const WorldChunk *owner, int x, int z, int *lx, int *lz)
{
	int wx = owner->chunk_x * CHUNK_SIZE + x, wz = owner->chunk_z * CHUNK_SIZE + z;
	int cx = chunk_coordinate(wx), cz = chunk_coordinate(wz);
	*lx = wx - cx * CHUNK_SIZE;
	*lz = wz - cz * CHUNK_SIZE;
	return find_loaded_chunk(cx, cz);
}

/* Pre-carve surface top of an owner-local column, or -1 when its chunk has no terrain. */
static int tree_column_top(const WorldChunk *owner, int x, int z)
{
	int lx, lz;
	const WorldChunk *c;
	if (chunk_has_xz(x, z)) return owner->tops[x][z];
	c = tree_column(owner, x, z, &lx, &lz);
	return c && c->terrain_ready ? c->tops[lx][lz] : -1;
}

/* Set while a sapling grows in a world already in play: the checks then read live blocks, not the generation snapshot. */
static int tree_growing;

static int tree_is_sapling(int block) { return (block >= BLOCK_OAK_SAPLING && block <= BLOCK_DARK_OAK_SAPLING) || block == BLOCK_ACACIA_SAPLING; }

static int tree_live(const WorldChunk *owner, int x, int y, int z);

/* Clear space for a trunk, leaf or clearance check: above the pre-carve surface, and not in the sea (water fills below SEA_LEVEL). */
static int tree_space_free(const WorldChunk *owner, int x, int y, int z)
{
	int top, block;
	if (tree_growing) {
		block = tree_live(owner, x, y, z);
		return tree_is_air_or_leaf(block) || tree_is_plant(block) || tree_is_sapling(block) || is_vine(block);
	}
	top = tree_column_top(owner, x, z);
	return top >= 0 && y > top && y >= SEA_LEVEL;
}

/* Swamp clearance: as tree_space_free, but water down to 2 blocks under the surface counts as clear, so swamp trunks can stand in it. */
static int tree_space_free_swamp(const WorldChunk *owner, int x, int y, int z)
{
	int top = tree_column_top(owner, x, z);
	return top >= 0 && y > top && y >= SEA_LEVEL - 2;
}

/* Whether the ground under an owner-local root is grass, dirt or podzol. Reads the carve snapshot, never live blocks. */
static int tree_root_ground(const WorldChunk *owner, int x, int z)
{
	int lx, lz;
	const WorldChunk *c;
	if (tree_growing) return tree_is_ground(tree_live(owner, x, tree_root_y - 1, z));
	c = tree_column(owner, x, z, &lx, &lz);
	return c && c->carve_ready && tree_is_ground(c->root_block[lx][lz]);
}

/* Whether the root column's top is snow, where 1.7.10 spikes and ice paths root. Reads the carve snapshot. */
static int ice_root_snow(const WorldChunk *owner, int x, int z)
{
	int lx, lz;
	const WorldChunk *c = tree_column(owner, x, z, &lx, &lz);
	return c && c->carve_ready && c->root_block[lx][lz] == BLOCK_SNOW;
}

/* Live block of an owner-local cell. Air where no terrain is loaded or the cell is outside the world height. */
static int tree_live(const WorldChunk *owner, int x, int y, int z)
{
	int lx, lz;
	const WorldChunk *c;
	if (y < 0 || y >= CHUNK_HEIGHT) return BLOCK_AIR;
	if (chunk_has_xz(x, z)) return chunk_block(owner, x, y, z);
	c = tree_column(owner, x, z, &lx, &lz);
	return c && c->terrain_ready ? chunk_block(c, lx, y, lz) : BLOCK_AIR;
}

/* What a spike sees at an owner-local cell: the current tree's intent when it wrote one, else the live block. */
static int tree_effective(const WorldChunk *owner, int x, int y, int z)
{
	int index = tree_cell_index(x, y, z);
	if (index >= 0 && tree_cells[index].stamp == tree_stamp) return tree_cells[index].block;
	return tree_live(owner, x, y, z);
}

/* Records a podzol column. The conversion runs in tree_flush, after the intents. */
static void tree_patch_add(int x, int y, int z)
{
	if (tree_patch_count == TREE_PATCH_MAX) return;
	tree_patch[tree_patch_count].x = x;
	tree_patch[tree_patch_count].y = y;
	tree_patch[tree_patch_count].z = z;
	++tree_patch_count;
}

/*
 * Applies the current tree to the cells that chunk owns. Conditional modes check the live block first. Podzol patches run last,
 * each converting the topmost grass, dirt or snowy grass in its column from y + 2 down to y - 3.
 */
static void tree_flush(WorldChunk *chunk)
{
	int i, index, dx, dy, dz, x, y, z, live, mode;
	for (i = 0; i < tree_touch_count; ++i) {
		index = (int)tree_touch[i];
		dy = index % TREE_Y_SPAN;
		dz = (index / TREE_Y_SPAN) % TREE_WINDOW;
		dx = index / (TREE_Y_SPAN * TREE_WINDOW);
		x = dx + tree_root_x - TREE_REACH;
		z = dz + tree_root_z - TREE_REACH;
		y = dy + tree_root_y - TREE_Y_LOW;
		if (!chunk_has_xz(x, z) || y < 0 || y >= CHUNK_HEIGHT) continue;
		live = chunk_block(chunk, x, y, z);
		mode = tree_cells[index].mode;
		if (mode == TREE_MODE_TRY && !tree_is_air_or_leaf(live) && !tree_is_plant(live)) continue;
		if (mode == TREE_MODE_AIR && live != BLOCK_AIR) continue;
		if (mode == TREE_MODE_WATER && !tree_is_air_or_leaf(live) && !tree_is_plant(live) && !tree_is_water(live)) continue;
		if (mode == TREE_MODE_ICE && !ice_spike_site(live)) continue;
		if (mode == TREE_MODE_ICE_PATH && !ice_path_site(live)) continue;
		if (live != tree_cells[index].block) {
			tree_changed_slices |= ((7u << x) >> 1) & 0xFFFFu;
			if (x == 0 || x == CHUNK_SIZE - 1 || z == 0 || z == CHUNK_SIZE - 1) tree_changed_border = 1;
		}
		chunk_set_block(chunk, x, y, z, tree_cells[index].block);
	}
	for (i = 0; i < tree_patch_count; ++i) {
		x = tree_patch[i].x;
		z = tree_patch[i].z;
		if (!chunk_has_xz(x, z)) continue;
		for (y = tree_patch[i].y; y >= tree_patch[i].y - 5; --y) {
			if (y < 0 || y >= CHUNK_HEIGHT) continue;
			live = chunk_block(chunk, x, y, z);
			if (live == BLOCK_GRASS || live == BLOCK_DIRT || live == BLOCK_SNOWY_GRASS) {
				chunk_set_block(chunk, x, y, z, BLOCK_PODZOL);
				break;
			}
		}
	}
}

/* Vine block for a vanilla vine bit: 8 = wall at +x, 2 = wall at -x, 1 = wall at +z, 4 = wall at -z. */
static int tree_vine_block(int meta)
{
	int wdx = meta == 8 ? 1 : (meta == 2 ? -1 : 0);
	int wdz = meta == 1 ? 1 : (meta == 4 ? -1 : 0);
	int side;
	for (side = 0; side < 4; ++side)
		if (wall_dx[side] == wdx && wall_dz[side] == wdz) return wall_variant(BLOCK_VINE, side);
	return BLOCK_VINE;
}

static void tree_vine(WorldChunk *chunk, int x, int y, int z, int meta) { tree_write(x, y, z, tree_vine_block(meta), TREE_MODE_AIR); }

/* Vanilla hangVine: the vine, then up to four more cells straight down through air. */
static void tree_hang_vine(WorldChunk *chunk, int x, int y, int z, int meta)
{
	int i, block = tree_vine_block(meta);
	tree_write(x, y, z, block, TREE_MODE_AIR);
	for (i = 1; i <= 4; ++i) {
		if (tree_get(chunk, x, y - i, z) != BLOCK_AIR) break;
		tree_write(x, y - i, z, block, TREE_MODE_AIR);
	}
}

/* Trunk vine: the 2 in 3 draw happens first, as in 1.7.10, then the cell must be air. */
static void tree_vine_gated(WorldChunk *chunk, JavaRandom *rng, int x, int y, int z, int meta)
{
	if (jrand_next_int(rng, 3) > 0 && tree_get(chunk, x, y, z) == BLOCK_AIR) tree_vine(chunk, x, y, z, meta);
}

/* WorldGenTrees clearance: radius 0 at the base, 1 in the middle, 2 for the top two layers. Checked against the surface, so every chunk agrees. */
static int tree_clear_oak(WorldChunk *chunk, int x, int y, int z, int h)
{
	int i, dx, dz, r;
	for (i = y; i <= y + 1 + h; ++i) {
		r = i == y ? 0 : (i >= y + h - 1 ? 2 : 1);
		for (dx = -r; dx <= r; ++dx)
			for (dz = -r; dz <= r; ++dz)
				if (!tree_space_free(chunk, x + dx, i, z + dz)) return 0;
	}
	return 1;
}

/* WorldGenSwamp clearance: radius 0 at the base, 1 in the middle, 3 for the top two layers. */
static int tree_clear_swamp(WorldChunk *chunk, int x, int y, int z, int h)
{
	int i, dx, dz, r;
	for (i = y; i <= y + 1 + h; ++i) {
		r = i == y ? 0 : (i >= y + h - 1 ? 3 : 1);
		for (dx = -r; dx <= r; ++dx)
			for (dz = -r; dz <= r; ++dz)
				if (!tree_space_free_swamp(chunk, x + dx, i, z + dz)) return 0;
	}
	return 1;
}

/* WorldGenHugeTrees clearance: radius 1 at the base, 2 above. */
static int tree_clear_huge(WorldChunk *chunk, int x, int y, int z, int h)
{
	int i, dx, dz, r;
	for (i = y; i <= y + 1 + h; ++i) {
		r = i == y ? 1 : 2;
		for (dx = -r; dx <= r; ++dx)
			for (dz = -r; dz <= r; ++dz)
				if (!tree_space_free(chunk, x + dx, i, z + dz)) return 0;
	}
	return 1;
}

/* Spruce clearance: radius 0 for the first first_wide layers, then max_r. */
static int tree_clear_spruce(WorldChunk *chunk, int x, int y, int z, int h, int first_wide, int max_r)
{
	int i, dx, dz, r;
	for (i = y; i <= y + 1 + h; ++i) {
		r = i - y < first_wide ? 0 : max_r;
		for (dx = -r; dx <= r; ++dx)
			for (dz = -r; dz <= r; ++dz)
				if (!tree_space_free(chunk, x + dx, i, z + dz)) return 0;
	}
	return 1;
}

/* Hanging vines under the canopy (WorldGenTrees and WorldGenSwamp). */
static void tree_canopy_vines(WorldChunk *chunk, JavaRandom *rng, int x, int top, int z)
{
	int i, dx, dz, t, rad;
	for (i = top - 3; i <= top; ++i) {
		t = i - top;
		rad = 2 - t / 2;
		for (dx = -rad; dx <= rad; ++dx)
			for (dz = -rad; dz <= rad; ++dz) {
				int lx = x + dx, lz = z + dz;
				if (!tree_is_leaf(tree_get(chunk, lx, i, lz))) continue;
				if (jrand_next_int(rng, 4) == 0 && tree_get(chunk, lx - 1, i, lz) == BLOCK_AIR) tree_hang_vine(chunk, lx - 1, i, lz, 8);
				if (jrand_next_int(rng, 4) == 0 && tree_get(chunk, lx + 1, i, lz) == BLOCK_AIR) tree_hang_vine(chunk, lx + 1, i, lz, 2);
				if (jrand_next_int(rng, 4) == 0 && tree_get(chunk, lx, i, lz - 1) == BLOCK_AIR) tree_hang_vine(chunk, lx, i, lz - 1, 1);
				if (jrand_next_int(rng, 4) == 0 && tree_get(chunk, lx, i, lz + 1) == BLOCK_AIR) tree_hang_vine(chunk, lx, i, lz + 1, 4);
			}
	}
}

/* WorldGenTrees (oak, small jungle with vines) and WorldGenBirchTree (birch, min_h 5, no vines). */
static void tree_generic(WorldChunk *chunk, JavaRandom *rng, int x, int y, int z, int min_h, int wood, int leaves, int vines)
{
	int h = jrand_next_int(rng, 3) + min_h, top, i, dx, dz, t, rad;
	top = y + h;
	if (y < 1 || top + 1 >= CHUNK_HEIGHT) return;
	if (!tree_clear_oak(chunk, x, y, z, h)) return;
	tree_set_dirt(chunk, x, y - 1, z);
	for (i = top - 3; i <= top; ++i) {
		t = i - top;
		rad = 1 - t / 2;
		for (dx = -rad; dx <= rad; ++dx)
			for (dz = -rad; dz <= rad; ++dz) {
				int corner = abs(dx) == rad && abs(dz) == rad;
				if (!corner || (jrand_next_int(rng, 2) != 0 && t != 0)) tree_try_put(chunk, x + dx, i, z + dz, leaves);
			}
	}
	for (i = 0; i < h; ++i) {
		tree_try_put(chunk, x, y + i, z, wood);
		if (vines && i > 0) {
			tree_vine_gated(chunk, rng, x - 1, y + i, z, 8);
			tree_vine_gated(chunk, rng, x + 1, y + i, z, 2);
			tree_vine_gated(chunk, rng, x, y + i, z - 1, 1);
			tree_vine_gated(chunk, rng, x, y + i, z + 1, 4);
		}
	}
	if (vines) tree_canopy_vines(chunk, rng, x, top, z);
	/* WorldGenTrees: one jungle tree in five carries cocoa under its crown. The pods sit east of the trunk, the side whose data is 0, and draw on a hash so the trees stay as they were. */
	if (vines && wood == BLOCK_JUNGLE_LOG && h > 5 && hash3(x, y, z, 781) % 5 == 0)
		for (i = 0; i < 2; ++i)
			if (hash3(x, y + i, z, 782) % 3 != 0) tree_try_put(chunk, x + 1, y + h - 5 + i, z, BLOCK_COCOA);
}

/* WorldGenSwamp: a 5 to 8 block trunk under a 7 wide canopy on the top four layers, with hanging vines. */
static void tree_swamp(WorldChunk *chunk, JavaRandom *rng, int x, int y, int z)
{
	int h = jrand_next_int(rng, 4) + 5, top, i, dx, dz, t, rad;
	/* Water-rooted trunks grow until the lowest canopy layer (top - 3) is 2 blocks above the water surface. */
	if (y < SEA_LEVEL && h < SEA_LEVEL + 5 - y) h = SEA_LEVEL + 5 - y;
	top = y + h;
	if (y < 1 || top + 1 >= CHUNK_HEIGHT) return;
	if (!tree_clear_swamp(chunk, x, y, z, h)) return;
	tree_set_dirt(chunk, x, y - 1, z);
	for (i = top - 3; i <= top; ++i) {
		t = i - top;
		rad = 2 - t / 2;
		for (dx = -rad; dx <= rad; ++dx)
			for (dz = -rad; dz <= rad; ++dz) {
				int corner = abs(dx) == rad && abs(dz) == rad;
				if (!corner || (jrand_next_int(rng, 2) != 0 && t != 0)) tree_try_put(chunk, x + dx, i, z + dz, BLOCK_LEAVES);
			}
	}
	for (i = 0; i < h; ++i) tree_try_trunk(chunk, x, y + i, z, BLOCK_LOG);
	tree_canopy_vines(chunk, rng, x, top, z);
}

/* WorldGenShrub: a jungle log on grass or dirt, with leaf layers of radius 2, 1 and 0. Corners drop half the time. */
static void tree_shrub(WorldChunk *chunk, JavaRandom *rng, int x, int y, int z)
{
	int ground_y = tree_column_top(chunk, x, z), layer, i, dx, dz, r;
	if (ground_y < 0 || !tree_root_ground(chunk, x, z)) return;
	layer = ground_y + 1;
	tree_put(chunk, x, layer, z, BLOCK_JUNGLE_LOG);
	for (i = 0; i < 3; ++i) {
		r = 2 - i;
		for (dx = -r; dx <= r; ++dx)
			for (dz = -r; dz <= r; ++dz) {
				if (abs(dx) == r && abs(dz) == r && jrand_next(rng, 1) != 0) continue;
				tree_try_put(chunk, x + dx, layer + i, z + dz, BLOCK_LEAVES);
			}
	}
}

/* Tree rules that use the Java random sequence: a float in [0, 1) as java.util.Random.nextFloat. */
static double tree_rand_float(JavaRandom *rng) { return jrand_next(rng, 24) / (double)(1 << 24); }

/* Walks the 1.7.10 line between two points, one step per block along the longest axis. With place set it writes logs and returns -1.
 * Otherwise it returns -1 when every cell is clear, or the step that hit a blocker. */
static int tree_line(WorldChunk *chunk, int x0, int y0, int z0, int x1, int y1, int z1, int place)
{
	static const int axis_a[6] = { 2, 0, 0, 1, 2, 1 };
	int from[3] = { x0, y0, z0 }, to[3] = { x1, y1, z1 };
	int delta[3], max = 0, s1, s2, sign, end, step, p[3], k;
	double r1, r2;
	for (k = 0; k < 3; ++k) delta[k] = to[k] - from[k];
	for (k = 1; k < 3; ++k)
		if (abs(delta[k]) > abs(delta[max])) max = k;
	if (delta[max] == 0) return -1;
	s1 = axis_a[max];
	s2 = axis_a[max + 3];
	sign = delta[max] > 0 ? 1 : -1;
	r1 = (double)delta[s1] / delta[max];
	r2 = (double)delta[s2] / delta[max];
	end = delta[max] + sign;
	for (step = 0; step != end; step += sign) {
		p[max] = from[max] + step;
		p[s1] = (int)floor(from[s1] + step * r1 + 0.5);
		p[s2] = (int)floor(from[s2] + step * r2 + 0.5);
		if (place) tree_put(chunk, p[0], p[1], p[2], BLOCK_LOG);
		else if (!tree_space_free(chunk, p[0], p[1], p[2])) return abs(step);
	}
	return -1;
}

/* One branch point of a big oak: leaf centre (x, y, z) and the height where its branch leaves the trunk. */
typedef struct {
	int x, y, z, branch_y;
} TreeNode;

/* 1.7.10 WorldGenBigTree.layerSize. */
static double big_oak_layer(int height_limit, int t)
{
	double half = height_limit / 2.0, h3, r;
	if (t < 0.3 * height_limit) return -1.618;
	h3 = half - t;
	if (h3 == 0.0) r = half;
	else if (fabs(h3) >= half) r = 0.0;
	else r = sqrt(half * half - h3 * h3);
	return r * 0.5;
}

/* 1.7.10 WorldGenBigTree leaf disc at height cy with radius r. */
static void big_oak_disc(WorldChunk *chunk, int cx, int cy, int cz, double r)
{
	int R = (int)(r + 0.618), dx, dz;
	for (dx = -R; dx <= R; ++dx)
		for (dz = -R; dz <= R; ++dz) {
			double ax = abs(dx) + 0.5, az = abs(dz) + 0.5;
			if (ax * ax + az * az > r * r) continue;
			tree_try_put(chunk, cx + dx, cy, cz + dz, BLOCK_LEAVES);
		}
}

/* WorldGenBigTree with setScale(1, 1, 1): heightLimitLimit 12, leafDistanceLimit 5, leafDensity 1. */
static void tree_big_oak(WorldChunk *chunk, JavaRandom *rng, int x, int y, int z)
{
	const int leaf_distance = 5;
	TreeNode nodes[64];
	int node_count = 0, e, f, i1, i6, i7, j3, nx, nz, cy, i, t, check;
	double layer, d11, d13, d20, d22;
	e = 5 + jrand_next_int(rng, 12);
	if (y < 1 || !tree_root_ground(chunk, x, z)) return;
	if (y + e + 1 >= CHUNK_HEIGHT) return;
	check = tree_line(chunk, x, y, z, x, y + e - 1, z, 0);
	if (check != -1) {
		if (check < 6) return;
		e = check;
	}
	f = (int)(e * 0.618);
	if (f >= e) f = e - 1;
	i1 = (int)(1.382 + pow(e / 13.0, 2.0));
	if (i1 < 1) i1 = 1;
	nodes[0].x = x;
	nodes[0].y = y + e - leaf_distance;
	nodes[0].z = z;
	nodes[0].branch_y = y + f;
	node_count = 1;
	for (i6 = e - leaf_distance; i6 >= 0; --i6) {
		layer = big_oak_layer(e, i6);
		if (layer < 0.0) continue;
		for (i7 = 0; i7 < i1; ++i7) {
			d11 = layer * (tree_rand_float(rng) + 0.328);
			d13 = tree_rand_float(rng) * 2.0 * 3.14159;
			nx = (int)floor(d11 * sin(d13) + x + 0.5);
			nz = (int)floor(d11 * cos(d13) + z + 0.5);
			j3 = y + i6;
			if (tree_line(chunk, nx, j3, nz, nx, j3 + leaf_distance, nz, 0) != -1) continue;
			d20 = sqrt((double)((x - nx) * (x - nx) + (z - nz) * (z - nz)));
			d22 = d20 * 0.381;
			cy = (j3 - d22 > y + f) ? y + f : (int)(j3 - d22);
			if (tree_line(chunk, x, cy, z, nx, j3, nz, 0) == -1 && node_count < 64) {
				nodes[node_count].x = nx;
				nodes[node_count].y = j3;
				nodes[node_count].z = nz;
				nodes[node_count].branch_y = cy;
				++node_count;
			}
		}
	}
	for (i = 0; i < node_count; ++i)
		for (t = 0; t < leaf_distance; ++t)
			big_oak_disc(chunk, nodes[i].x, nodes[i].y + t, nodes[i].z, (t == 0 || t == leaf_distance - 1) ? 2.0 : 3.0);
	tree_line(chunk, x, y, z, x, y + f, z, 1);
	for (i = 0; i < node_count; ++i)
		if ((double)(nodes[i].branch_y - y) >= 0.2 * e)
			tree_line(chunk, x, nodes[i].branch_y, z, nodes[i].x, nodes[i].y, nodes[i].z, 1);
}

/* Leaf disc for the mega canopies (1.7.10 WorldGenHugeTrees.a rule): the four-corner test keeps a step on the +x and +z sides. */
static void tree_disc_round(WorldChunk *chunk, int x, int y, int z, int R, int leaf)
{
	int dx, dz, rr = R * R;
	for (dx = -R; dx <= R + 1; ++dx)
		for (dz = -R; dz <= R + 1; ++dz)
			if (dx * dx + dz * dz <= rr || (dx - 1) * (dx - 1) + (dz - 1) * (dz - 1) <= rr
				|| dx * dx + (dz - 1) * (dz - 1) <= rr || (dx - 1) * (dx - 1) + dz * dz <= rr)
				tree_try_put(chunk, x + dx, y, z + dz, leaf);
}

/* Plain leaf disc (1.7.10 WorldGenMegaJungle.b). */
static void tree_disc_plain(WorldChunk *chunk, int x, int y, int z, int R, int leaf)
{
	int dx, dz;
	for (dx = -R; dx <= R; ++dx)
		for (dz = -R; dz <= R; ++dz)
			if (dx * dx + dz * dz <= R * R) tree_try_put(chunk, x + dx, y, z + dz, leaf);
}

/* Dirt under the 2x2 trunk base of a huge tree (1.7.10 WorldGenHugeTrees). */
static void tree_huge_ground(WorldChunk *chunk, int x, int y, int z)
{
	tree_set_dirt(chunk, x, y - 1, z);
	tree_set_dirt(chunk, x + 1, y - 1, z);
	tree_set_dirt(chunk, x, y - 1, z + 1);
	tree_set_dirt(chunk, x + 1, y - 1, z + 1);
}

/* Mega pine canopy (1.7.10 WorldGenMegaPineTree): leaf discs from r cells below the top to the top, radius growing downward. */
static void tree_pine_canopy(WorldChunk *chunk, int x, int top_y, int z, int r, int leaf)
{
	int i9, i10, rad, flag, prev = 0;
	for (i9 = top_y - r; i9 <= top_y; ++i9) {
		i10 = top_y - i9;
		rad = (int)floor(3.5 * i10 / r);
		flag = i10 > 0 && rad == prev && (i9 & 1) == 0;
		prev = rad;
		tree_disc_round(chunk, x, i9, z, rad + flag, leaf);
	}
}

/* Podzol patch (1.7.10 WorldGenMegaPineTree.b/c): a 5x5 without corners. Each column is recorded here; tree_flush turns its topmost grass or dirt to podzol. */
static void tree_podzol_patch(WorldChunk *chunk, int x, int y, int z)
{
	int dx, dz;
	for (dx = -2; dx <= 2; ++dx)
		for (dz = -2; dz <= 2; ++dz)
			if (!(abs(dx) == 2 && abs(dz) == 2)) tree_patch_add(x + dx, y + 2, z + dz);
}

/* WorldGenMegaPineTree: small (big 0, canopy r 3 to 7) or big (big 1, r 13 to 17). 2x2 base, one-wide trunk, leaf discs and podzol patches. */
static void tree_mega_pine(WorldChunk *chunk, JavaRandom *rng, int x, int y, int z, int big)
{
	int h = 13 + jrand_next_int(rng, 3) + jrand_next_int(rng, 15), top_y = y + h, i, r, idx, mx, mz;
	if (y < 1 || top_y + 1 >= CHUNK_HEIGHT) return;
	if (!tree_clear_huge(chunk, x, y, z, h)) return;
	if (!tree_root_ground(chunk, x, z)) return;
	tree_huge_ground(chunk, x, y, z);
	r = jrand_next_int(rng, 5) + (big ? 13 : 3);
	tree_pine_canopy(chunk, x, top_y, z, r, BLOCK_SPRUCE_LEAVES);
	for (i = 0; i < h; ++i) {
		tree_try_put(chunk, x, y + i, z, BLOCK_SPRUCE_LOG);
		if (i < h - 1) {
			tree_try_put(chunk, x + 1, y + i, z, BLOCK_SPRUCE_LOG);
			tree_try_put(chunk, x + 1, y + i, z + 1, BLOCK_SPRUCE_LOG);
			tree_try_put(chunk, x, y + i, z + 1, BLOCK_SPRUCE_LOG);
		}
	}
	tree_podzol_patch(chunk, x - 1, y, z - 1);
	tree_podzol_patch(chunk, x + 2, y, z - 1);
	tree_podzol_patch(chunk, x - 1, y, z + 2);
	tree_podzol_patch(chunk, x + 2, y, z + 2);
	for (i = 0; i < 5; ++i) {
		idx = jrand_next_int(rng, 64);
		mx = idx % 8;
		mz = idx / 8;
		if (mx == 0 || mx == 7 || mz == 0 || mz == 7) tree_podzol_patch(chunk, x - 3 + mx, y, z - 3 + mz);
	}
}

/* WorldGenMegaJungle: 2x2 trunk with a disc crown, side limbs of logs with disc leaves, and vines. */
static void tree_mega_jungle(WorldChunk *chunk, JavaRandom *rng, int x, int y, int z)
{
	int h = 10 + jrand_next_int(rng, 3) + jrand_next_int(rng, 20), top_y = y + h, i7, i8, i11, i, len, L, px = x, pz = z;
	double ang;
	if (y < 1 || top_y + 1 >= CHUNK_HEIGHT) return;
	if (!tree_clear_huge(chunk, x, y, z, h)) return;
	if (!tree_root_ground(chunk, x, z)) return;
	tree_huge_ground(chunk, x, y, z);
	for (i8 = top_y - 2; i8 <= top_y; ++i8) tree_disc_round(chunk, x, i8, z, 3 - (i8 - top_y), BLOCK_JUNGLE_LEAVES);
	i7 = top_y - 2 - jrand_next_int(rng, 4);
	while (i7 > y + h / 2) {
		ang = tree_rand_float(rng) * 2.0 * 3.14159;
		for (i11 = 0; i11 < 5; ++i11) {
			px = x + (int)(1.5 + cos(ang) * i11);
			pz = z + (int)(1.5 + sin(ang) * i11);
			tree_put(chunk, px, i7 - 3 + i11 / 2, pz, BLOCK_JUNGLE_LOG);
		}
		len = 1 + jrand_next_int(rng, 2);
		for (L = i7 - len; L <= i7; ++L) tree_disc_plain(chunk, px, L, pz, 1 + i7 - L, BLOCK_JUNGLE_LEAVES);
		i7 -= 2 + jrand_next_int(rng, 4);
	}
	for (i = 0; i < h; ++i) {
		tree_try_put(chunk, x, y + i, z, BLOCK_JUNGLE_LOG);
		if (i < h - 1) {
			tree_try_put(chunk, x + 1, y + i, z, BLOCK_JUNGLE_LOG);
			tree_try_put(chunk, x + 1, y + i, z + 1, BLOCK_JUNGLE_LOG);
			tree_try_put(chunk, x, y + i, z + 1, BLOCK_JUNGLE_LOG);
		}
		if (i > 0) {
			tree_vine_gated(chunk, rng, x - 1, y + i, z, 8);
			tree_vine_gated(chunk, rng, x, y + i, z - 1, 1);
			if (i < h - 1) {
				tree_vine_gated(chunk, rng, x + 2, y + i, z, 2);
				tree_vine_gated(chunk, rng, x + 1, y + i, z - 1, 1);
				tree_vine_gated(chunk, rng, x + 2, y + i, z + 1, 2);
				tree_vine_gated(chunk, rng, x + 1, y + i, z + 2, 4);
				tree_vine_gated(chunk, rng, x - 1, y + i, z + 1, 8);
				tree_vine_gated(chunk, rng, x, y + i, z + 2, 4);
			}
		}
	}
}
/* WorldGenTaiga1 (small spruce): leaf cones of radius up to max_r, trunk of h - 1 logs. */
static void tree_taiga1(WorldChunk *chunk, JavaRandom *rng, int x, int y, int z)
{
	int h = jrand_next_int(rng, 5) + 7;
	int i7 = h - jrand_next_int(rng, 2) - 3;
	int max_r = 1 + jrand_next_int(rng, h - i7 + 1);
	int rr = 0, L, dx, dz, i;
	if (y < 1 || y + h + 1 >= CHUNK_HEIGHT) return;
	if (!tree_clear_spruce(chunk, x, y, z, h, i7, max_r)) return;
	if (!tree_root_ground(chunk, x, z)) return;
	tree_set_dirt(chunk, x, y - 1, z);
	for (L = y + h; L >= y + i7; --L) {
		for (dx = -rr; dx <= rr; ++dx)
			for (dz = -rr; dz <= rr; ++dz) {
				if (rr > 0 && abs(dx) == rr && abs(dz) == rr) continue;
				tree_try_put(chunk, x + dx, L, z + dz, BLOCK_SPRUCE_LEAVES);
			}
		if (rr >= 1 && L == y + i7 + 1) --rr;
		else if (rr < max_r) ++rr;
	}
	for (i = 0; i < h - 1; ++i) tree_try_put(chunk, x, y + i, z, BLOCK_SPRUCE_LOG);
}

/* WorldGenTaiga2 (tall spruce): leaf tiers that shrink toward the top, then a trunk with a random cut. */
static void tree_taiga2(WorldChunk *chunk, JavaRandom *rng, int x, int y, int z)
{
	int h = jrand_next_int(rng, 4) + 6;
	int i7 = 1 + jrand_next_int(rng, 2);
	int i8 = h - i7;
	int max_r = 2 + jrand_next_int(rng, 2);
	int rr, cur = 1, nxt = 0, k, L, dx, dz, top, i;
	if (y < 1 || y + h + 1 >= CHUNK_HEIGHT) return;
	if (!tree_clear_spruce(chunk, x, y, z, h, i7, max_r)) return;
	if (!tree_root_ground(chunk, x, z)) return;
	tree_set_dirt(chunk, x, y - 1, z);
	rr = jrand_next_int(rng, 2);
	for (k = 0; k <= i8; ++k) {
		L = y + h - k;
		for (dx = -rr; dx <= rr; ++dx)
			for (dz = -rr; dz <= rr; ++dz) {
				if (rr > 0 && abs(dx) == rr && abs(dz) == rr) continue;
				tree_try_put(chunk, x + dx, L, z + dz, BLOCK_SPRUCE_LEAVES);
			}
		if (rr >= cur) {
			rr = nxt;
			nxt = 1;
			++cur;
			if (cur > max_r) cur = max_r;
		} else {
			++rr;
		}
	}
	top = jrand_next_int(rng, 3);
	for (i = 0; i < h - top; ++i) tree_try_put(chunk, x, y + i, z, BLOCK_SPRUCE_LOG);
}

/* Acacia canopy cap around (px, top, pz): a 3x3 at top + 1, optional arms two out, and a disc without corners of radius R at top. */
static void tree_acacia_cap(WorldChunk *chunk, int px, int top, int pz, int R, int arms)
{
	int dx, dz;
	for (dx = -1; dx <= 1; ++dx)
		for (dz = -1; dz <= 1; ++dz)
			tree_try_put(chunk, px + dx, top + 1, pz + dz, BLOCK_ACACIA_LEAVES);
	if (arms) {
		tree_try_put(chunk, px + 2, top + 1, pz, BLOCK_ACACIA_LEAVES);
		tree_try_put(chunk, px - 2, top + 1, pz, BLOCK_ACACIA_LEAVES);
		tree_try_put(chunk, px, top + 1, pz + 2, BLOCK_ACACIA_LEAVES);
		tree_try_put(chunk, px, top + 1, pz - 2, BLOCK_ACACIA_LEAVES);
	}
	for (dx = -R; dx <= R; ++dx)
		for (dz = -R; dz <= R; ++dz)
			if (!(abs(dx) == R && abs(dz) == R)) tree_try_put(chunk, px + dx, top, pz + dz, BLOCK_ACACIA_LEAVES);
}

/* WorldGenSavannaTree (acacia): a trunk that leans once, with up to two branches, each ending in a flat leaf cap. */
static void tree_acacia(WorldChunk *chunk, JavaRandom *rng, int x, int y, int z)
{
	int h = jrand_next_int(rng, 3) + jrand_next_int(rng, 3) + 5;
	int d1, d2, top0, cnt, px, pz, top_y = 0, top2 = 0, i, j, qx, qz, len, i16, by;
	if (y < 1 || y + h + 1 >= CHUNK_HEIGHT) return;
	if (!tree_clear_oak(chunk, x, y, z, h)) return;
	if (!tree_root_ground(chunk, x, z)) return;
	tree_set_dirt(chunk, x, y - 1, z);
	d1 = jrand_next_int(rng, 4);
	top0 = h - jrand_next_int(rng, 4) - 1;
	cnt = 3 - jrand_next_int(rng, 3);
	px = x;
	pz = z;
	for (i = 0; i < h; ++i) {
		if (i >= top0 && cnt > 0) {
			px += tree_dir_x[d1];
			pz += tree_dir_z[d1];
			--cnt;
		}
		if (tree_is_air_or_leaf(tree_get(chunk, px, y + i, pz))) {
			tree_try_put(chunk, px, y + i, pz, BLOCK_ACACIA_LOG);
			top_y = y + i;
		}
	}
	if (top_y > 0) tree_acacia_cap(chunk, px, top_y, pz, 3, 1);
	d2 = jrand_next_int(rng, 4);
	if (d2 == d1) return;
	i16 = top0 - jrand_next_int(rng, 2) - 1;
	len = 1 + jrand_next_int(rng, 3);
	qx = x;
	qz = z;
	for (j = i16; j < h && len > 0; ++j) {
		if (j < 1) continue;
		by = y + j;
		qx += tree_dir_x[d2];
		qz += tree_dir_z[d2];
		tree_try_put(chunk, qx, by, qz, BLOCK_ACACIA_LOG);
		top2 = by;
		--len;
	}
	if (top2 > 0) tree_acacia_cap(chunk, qx, top2, qz, 2, 0);
}

/* Four leaves around the 2x2 trunk, mirrored across it (1.7.10 WorldGenCanopyTree quads). */
static void tree_mirror_quad(WorldChunk *chunk, int px, int y, int pz, int dx, int dz)
{
	tree_try_put(chunk, px + dx, y, pz + dz, BLOCK_DARK_OAK_LEAVES);
	tree_try_put(chunk, px + 1 - dx, y, pz + dz, BLOCK_DARK_OAK_LEAVES);
	tree_try_put(chunk, px + dx, y, pz + 1 - dz, BLOCK_DARK_OAK_LEAVES);
	tree_try_put(chunk, px + 1 - dx, y, pz + 1 - dz, BLOCK_DARK_OAK_LEAVES);
}

/* WorldGenCanopyTree (dark oak): 2x2 trunk, flat wide canopy, and side canopy clumps. */
static void tree_dark_oak(WorldChunk *chunk, JavaRandom *rng, int x, int y, int z)
{
	int h = jrand_next_int(rng, 3) + jrand_next_int(rng, 2) + 6;
	int d, top0, cnt, px, pz, top_y = 0, i, dx, dz, ri, rj, di, dj;
	if (y < 1 || y + h + 1 >= CHUNK_HEIGHT) return;
	if (!tree_clear_oak(chunk, x, y, z, h)) return;
	if (!tree_root_ground(chunk, x, z)) return;
	tree_huge_ground(chunk, x, y, z);
	d = jrand_next_int(rng, 4);
	top0 = h - jrand_next_int(rng, 4);
	cnt = 2 - jrand_next_int(rng, 3);
	px = x;
	pz = z;
	for (i = 0; i < h; ++i) {
		if (i >= top0 && cnt > 0) {
			px += tree_dir_x[d];
			pz += tree_dir_z[d];
			--cnt;
		}
		if (tree_is_air_or_leaf(tree_get(chunk, px, y + i, pz))) {
			for (dx = 0; dx <= 1; ++dx)
				for (dz = 0; dz <= 1; ++dz)
					tree_try_put(chunk, px + dx, y + i, pz + dz, BLOCK_DARK_OAK_LOG);
			top_y = y + i;
		}
	}
	for (dx = -2; dx <= 0; ++dx)
		for (dz = -2; dz <= 0; ++dz)
			tree_mirror_quad(chunk, px, top_y - 1, pz, dx, dz);
	for (dx = -2; dx <= 0; ++dx)
		for (dz = -2; dz <= 0; ++dz) {
			if ((dx == -2 && dz == -1) || (dx == -2 && dz == -2) || (dx == -1 && dz == -2)) continue;
			tree_mirror_quad(chunk, px, top_y + 1, pz, dx, dz);
		}
	if (jrand_next(rng, 1) != 0) {
		tree_try_put(chunk, px, top_y + 2, pz, BLOCK_DARK_OAK_LEAVES);
		tree_try_put(chunk, px + 1, top_y + 2, pz, BLOCK_DARK_OAK_LEAVES);
		tree_try_put(chunk, px + 1, top_y + 2, pz + 1, BLOCK_DARK_OAK_LEAVES);
		tree_try_put(chunk, px, top_y + 2, pz + 1, BLOCK_DARK_OAK_LEAVES);
	}
	for (dx = -3; dx <= 4; ++dx)
		for (dz = -3; dz <= 4; ++dz)
			if (!(abs(dx) >= 3 && abs(dz) >= 3)) tree_try_put(chunk, px + dx, top_y, pz + dz, BLOCK_DARK_OAK_LEAVES);
	for (ri = -1; ri <= 2; ++ri)
		for (rj = -1; rj <= 2; ++rj) {
			if (ri >= 0 && ri <= 1 && rj >= 0 && rj <= 1) continue;
			if (jrand_next_int(rng, 3) > 0) continue;
			for (di = -1; di <= 1; ++di)
				for (dj = -1; dj <= 1; ++dj)
					tree_try_put(chunk, px + ri + di, top_y, pz + rj + dj, BLOCK_DARK_OAK_LEAVES);
			for (di = -2; di <= 2; ++di)
				for (dj = -2; dj <= 2; ++dj)
					if (!(abs(di) == 2 && abs(dj) == 2)) tree_try_put(chunk, px + ri + di, top_y - 1, pz + rj + dj, BLOCK_DARK_OAK_LEAVES);
		}
}

/* Picks the tree kind from a biome mix. roll is below TREE_MIX_BASE. */
static int pick_tree_kind(const BiomeDef *rule, int roll)
{
	int i;
	for (i = 0; i < TREE_MIX_MAX; ++i)
		if (rule->tree_cut[i] > roll) return rule->tree_kind[i];
	return TREE_NONE;
}

static void place_tree_kind(WorldChunk *chunk, JavaRandom *rng, int kind, int x, int y, int z)
{
	switch (kind) {
	case TREE_OAK: tree_generic(chunk, rng, x, y, z, 4, BLOCK_LOG, BLOCK_LEAVES, 0); break;
	case TREE_BIRCH: tree_generic(chunk, rng, x, y, z, 5, BLOCK_BIRCH_LOG, BLOCK_BIRCH_LEAVES, 0); break;
	case TREE_JUNGLE: tree_generic(chunk, rng, x, y, z, 4 + jrand_next_int(rng, 7), BLOCK_JUNGLE_LOG, BLOCK_JUNGLE_LEAVES, 1); break;
	case TREE_SHRUB: tree_shrub(chunk, rng, x, y, z); break;
	case TREE_BIG_OAK: tree_big_oak(chunk, rng, x, y, z); break;
	case TREE_SPRUCE: tree_taiga1(chunk, rng, x, y, z); break;
	case TREE_TAIGA_TALL: tree_taiga2(chunk, rng, x, y, z); break;
	case TREE_ACACIA: tree_acacia(chunk, rng, x, y, z); break;
	case TREE_DARK_OAK: tree_dark_oak(chunk, rng, x, y, z); break;
	case TREE_MEGA_JUNGLE: tree_mega_jungle(chunk, rng, x, y, z); break;
	case TREE_MEGA_PINE: tree_mega_pine(chunk, rng, x, y, z, 0); break;
	case TREE_MEGA_PINE_BIG: tree_mega_pine(chunk, rng, x, y, z, 1); break;
	case TREE_SWAMP: tree_swamp(chunk, rng, x, y, z); break;
	default: break;
	}
}

/* One candidate cell on a source column: tries out of TREE_CELLS scale the chance, then ground, then the biome mix picks the generator. */
static void place_tree_attempt(WorldChunk *owner, WorldChunk *source, int local_x, int local_z, int cell, int extra, u32 r)
{
	const BiomeDef *rule = biome_def(source->biome[local_x][local_z]);
	int base = source->tops[local_x][local_z], kind, tries, root_x, root_z, min_base;
	JavaRandom rng;
	tries = rule->tree_attempts + (rule->tree_extra && extra ? 1 : 0);
	if (tries > TREE_CELLS) tries = TREE_CELLS;
	if (((r >> 8) & 255) >= rule->tree_chance * tries / TREE_CELLS) return;
	kind = pick_tree_kind(rule, (int)((((r >> 16) & 0xFFFF) * TREE_MIX_BASE) >> 16));
	if (kind == TREE_NONE) return;
	/* Swamp trees may root 2 blocks deep in water (base SEA_LEVEL - 3, trunk on SEA_LEVEL - 2 and - 1). Other trees stay on land. */
	min_base = kind == TREE_SWAMP ? SEA_LEVEL - 3 : SEA_LEVEL - 1;
	if (base < min_base || base + TREE_MAX_HEIGHT >= CHUNK_HEIGHT) return;
	root_x = (source->chunk_x - owner->chunk_x) * CHUNK_SIZE + local_x;
	root_z = (source->chunk_z - owner->chunk_z) * CHUNK_SIZE + local_z;
	if (!tree_root_ground(owner, root_x, root_z)) return;
	jrand_set_seed(&rng, ((u64)r << 32) | hash3(source->chunk_x, cell + 97, source->chunk_z, 230));
	tree_begin(root_x, base + 1, root_z);
	place_tree_kind(owner, &rng, kind, root_x, base + 1, root_z);
	tree_flush(owner);
}

/* BlockSapling.func_149878_d: builds the sapling's tree where it stands. Dark oak needs four saplings in a square. Returns 0 when there is no room for it. */
int grow_sapling(int x, int y, int z)
{
	int sapling = block_at(x, y, z), kind, i, grown = 0, root_x, root_z;
	WorldChunk *owner;
	JavaRandom rng;
	static u32 grown_count;
	switch (sapling) {
	case BLOCK_OAK_SAPLING: kind = TREE_OAK; break;
	case BLOCK_SPRUCE_SAPLING: kind = TREE_TAIGA_TALL; break;
	case BLOCK_BIRCH_SAPLING: kind = TREE_BIRCH; break;
	case BLOCK_ACACIA_SAPLING: kind = TREE_ACACIA; break;
	case BLOCK_JUNGLE_SAPLING: kind = TREE_JUNGLE; break;
	case BLOCK_DARK_OAK_SAPLING: {
		int dx, dz, found = 0;
		kind = TREE_DARK_OAK;
		for (dx = -1; dx <= 0 && !found; ++dx)
			for (dz = -1; dz <= 0 && !found; ++dz)
				if (block_at(x + dx, y, z + dz) == sapling && block_at(x + dx + 1, y, z + dz) == sapling && block_at(x + dx, y, z + dz + 1) == sapling && block_at(x + dx + 1, y, z + dz + 1) == sapling) {
					x += dx;
					z += dz;
					found = 1;
				}
		if (!found) return 0;
		break;
	}
	default: return 0;
	}
	owner = find_loaded_chunk(chunk_coordinate(x), chunk_coordinate(z));
	if (!owner || !owner->terrain_ready) return 0;
	root_x = x - owner->chunk_x * CHUNK_SIZE;
	root_z = z - owner->chunk_z * CHUNK_SIZE;
	jrand_set_seed(&rng, ((u64)hash3(x, y, z, 231) << 32) | ++grown_count);
	if (kind == TREE_OAK && jrand_next_int(&rng, 10) == 0) kind = TREE_BIG_OAK;
	tree_growing = 1;
	tree_begin(root_x, y, root_z);
	if (tree_root_ground(owner, root_x, root_z)) {
		/* a sapling's jungle tree is the plain small one, without the vines of a wild one */
		if (kind == TREE_JUNGLE) tree_generic(owner, &rng, root_x, y, root_z, 4 + jrand_next_int(&rng, 7), BLOCK_JUNGLE_LOG, BLOCK_JUNGLE_LEAVES, 0);
		else place_tree_kind(owner, &rng, kind, root_x, y, root_z);
	}
	tree_growing = 0;
	for (i = 0; i < tree_touch_count; ++i) {
		int index = (int)tree_touch[i], mode = tree_cells[index].mode, block = tree_cells[index].block, live;
		int cy = index % TREE_Y_SPAN + tree_root_y - TREE_Y_LOW;
		int cz = (index / TREE_Y_SPAN) % TREE_WINDOW + tree_root_z - TREE_REACH + owner->chunk_z * CHUNK_SIZE;
		int cx = index / (TREE_Y_SPAN * TREE_WINDOW) + tree_root_x - TREE_REACH + owner->chunk_x * CHUNK_SIZE;
		if (cy < 0 || cy >= CHUNK_HEIGHT) continue;
		live = block_at(cx, cy, cz);
		if (mode == TREE_MODE_TRY && !tree_is_air_or_leaf(live) && !tree_is_plant(live) && !tree_is_sapling(live)) continue;
		if (mode == TREE_MODE_AIR && live != BLOCK_AIR) continue;
		if (live != block) {
			set_block(cx, cy, cz, (BlockId)block);
			if (block != BLOCK_DIRT) grown = 1;
		}
	}
	return grown;
}

/* Ground under an owner-local column for a big mushroom root: dirt, grass or mycelium, read from the carve snapshot. */
static int mushroom_root_ground(const WorldChunk *owner, int x, int z)
{
	int lx, lz, block;
	const WorldChunk *c = tree_column(owner, x, z, &lx, &lz);
	if (!c || !c->carve_ready) return 0;
	block = c->root_block[lx][lz];
	return block == BLOCK_DIRT || block == BLOCK_GRASS || block == BLOCK_MYCELIUM;
}

/* 1.7.10 WorldGenBigMushroom (aru) rooted at owner-local column (x, z). Brown is one 7x7 layer at the stem top without corners. Red is a 5x5 ring without corners on the three layers below the top, and a 3x3 top layer. Stem is 4 to 6 high. Type and height are drawn before any check so every owner sees the same sequence. */
static void tree_big_mushroom(WorldChunk *owner, JavaRandom *rng, int x, int z)
{
	int type = jrand_next_int(rng, 2);
	int h = jrand_next_int(rng, 3) + 4;
	int base, y, yy, i, dx, dz, r, cap_start, top_layer, edge_x, edge_z;
	base = tree_column_top(owner, x, z);
	if (base < 0 || !mushroom_root_ground(owner, x, z)) return;
	y = base + 1;
	if (y < SEA_LEVEL || y + h + 1 >= CHUNK_HEIGHT) return;
	for (yy = y; yy <= y + h + 1; ++yy) {
		r = yy > y + 3 ? 3 : 0;
		for (dx = -r; dx <= r; ++dx) {
			for (dz = -r; dz <= r; ++dz) {
				if (!tree_is_air_or_leaf(tree_live(owner, x + dx, yy, z + dz))) return;
			}
		}
	}
	tree_begin(x, y, z);
	cap_start = type == 1 ? y + h - 3 : y + h;
	for (yy = cap_start; yy <= y + h; ++yy) {
		top_layer = yy == y + h;
		r = type == 0 ? 3 : (top_layer ? 1 : 2);
		for (dx = -r; dx <= r; ++dx) {
			for (dz = -r; dz <= r; ++dz) {
				edge_x = abs(dx) == r;
				edge_z = abs(dz) == r;
				if ((type == 0 || !top_layer) && edge_x && edge_z) continue;
				if (!top_layer && !edge_x && !edge_z) continue;
				tree_try_put(owner, x + dx, yy, z + dz, type == 0 ? BLOCK_BROWN_MUSHROOM_BLOCK : BLOCK_RED_MUSHROOM_BLOCK);
			}
		}
	}
	for (i = 0; i < h; ++i) tree_try_put(owner, x, y + i, z, BLOCK_MUSHROOM_STEM);
	tree_flush(owner);
}

/* Big mushroom sub-step for owner: Mushroom Island gets uniform roots per source chunk, Roofed Forest tests each 4x4 subcell with a 1 in odds roll. Shares the tree window so caps cross chunk borders. */
static void place_big_mushroom_source(WorldChunk *owner, const WorldChunk *source)
{
	const BiomeDef *rule = biome_def(source->biome[8][8]);
	int ox = (source->chunk_x - owner->chunk_x) * CHUNK_SIZE, oz = (source->chunk_z - owner->chunk_z) * CHUNK_SIZE;
	JavaRandom rng;
	int i, sub_x, sub_z, x, z;
	if (!rule->big_mushrooms && !rule->big_mushroom_odds) return;
	jrand_set_seed(&rng, ((u64)hash3(source->chunk_x, 0, source->chunk_z, 740) << 32) | hash3(source->chunk_z, 0, source->chunk_x, 750));
	for (i = 0; i < rule->big_mushrooms; ++i) {
		x = jrand_next_int(&rng, CHUNK_SIZE);
		z = jrand_next_int(&rng, CHUNK_SIZE);
		tree_big_mushroom(owner, &rng, ox + x, oz + z);
	}
	if (!rule->big_mushroom_odds) return;
	for (sub_x = 0; sub_x < 4; ++sub_x) {
		for (sub_z = 0; sub_z < 4; ++sub_z) {
			x = sub_x * 4 + 1 + jrand_next_int(&rng, 3);
			z = sub_z * 4 + 1 + jrand_next_int(&rng, 3);
			if (jrand_next_int(&rng, rule->big_mushroom_odds) == 0) tree_big_mushroom(owner, &rng, ox + x, oz + z);
		}
	}
}

/* Tree decorate sub-step for owner: the trees rooted in the chunk at index (0 to 8) of its 3x3, in row order, then its big mushrooms. Only owner's cells are written. */
static void place_tree_source(WorldChunk *owner, int index)
{
	WorldChunk *source = find_loaded_chunk(owner->chunk_x + index % 3 - 1, owner->chunk_z + index / 3 - 1);
	int cell, extra, local_x, local_z;
	u32 r;
	if (!source || !source->terrain_ready) return;
	extra = hash3(source->chunk_x, 0, source->chunk_z, 220) % 10 == 0;
	for (cell = 0; cell < TREE_CELLS; ++cell) {
		r = hash3(source->chunk_x, cell, source->chunk_z, 201);
		local_x = (cell & 3) * 4 + (int)(r & 1);
		local_z = (cell >> 2) * 4 + (int)((r >> 1) & 1);
		place_tree_attempt(owner, source, local_x, local_z, cell, extra, r);
	}
	place_big_mushroom_source(owner, source);
}

/* 1.7.10 spike bases stop at y 50, 13 below its sea level of 63. Here the same 13 blocks are counted down from SEA_LEVEL. */
#define ICE_SPIKE_FLOOR (SEA_LEVEL - 13)

/* Writes a spike cell where the spike would see a spike site. Flush checks the live block again. */
static void ice_spike_put(const WorldChunk *owner, int x, int y, int z)
{
	if (ice_spike_site(tree_effective(owner, x, y, z))) tree_write(x, y, z, BLOCK_PACKED_ICE, TREE_MODE_ICE);
}

/* WorldGenIceSpike (1.7.10 arw) rooted at the owner-local snow top (x, y, z). */
static void tree_ice_spike(const WorldChunk *owner, JavaRandom *rng, int x, int y, int z)
{
	int h, radius, reach, dy, dx, dz, k, by, j2;
	float f, fx, fz;

	y += jrand_next_int(rng, 4);
	h = jrand_next_int(rng, 4) + 7;
	radius = h / 4 + jrand_next_int(rng, 2);
	if (radius > 1 && jrand_next_int(rng, 60) == 0) y += 10 + jrand_next_int(rng, 30);

	for (dy = 0; dy < h; ++dy) {
		f = (1.0f - (float)dy / (float)h) * (float)radius;
		reach = (int)f;
		if ((float)reach < f) ++reach; /* Java ceiling of a non-negative float */
		for (dx = -reach; dx <= reach; ++dx) {
			fx = (float)abs(dx) - 0.25f;
			for (dz = -reach; dz <= reach; ++dz) {
				fz = (float)abs(dz) - 0.25f;
				if ((dx != 0 || dz != 0) && fx * fx + fz * fz > f * f) continue;
				if ((dx == -reach || dx == reach || dz == -reach || dz == reach) && tree_rand_float(rng) > 0.75) continue;
				ice_spike_put(owner, x + dx, y + dy, z + dz);
				if (dy != 0 && reach > 1) ice_spike_put(owner, x + dx, y - dy, z + dz);
			}
		}
	}

	k = radius - 1;
	if (k > 1) k = 1;
	for (dx = -k; dx <= k; ++dx)
		for (dz = -k; dz <= k; ++dz) {
			by = y - 1;
			j2 = 50;
			if (abs(dx) == 1 && abs(dz) == 1) j2 = jrand_next_int(rng, 5);
			while (by > ICE_SPIKE_FLOOR && ice_base_site(tree_effective(owner, x + dx, by, z + dz))) {
				tree_write(x + dx, by, z + dz, BLOCK_PACKED_ICE, TREE_MODE_ICE);
				--by;
				if (--j2 <= 0) {
					by -= jrand_next_int(rng, 5) + 1;
					j2 = jrand_next_int(rng, 5);
				}
			}
		}
}

/* WorldGenIcePath with radius 2 or 3 (1.7.10 arv) rooted at the owner-local snow top (x, y, z): packed ice in the ground one below to one above. */
static void tree_ice_path(const WorldChunk *owner, JavaRandom *rng, int x, int y, int z)
{
	int radius = jrand_next_int(rng, 2) + 2, dx, dz, dy;
	for (dx = -radius; dx <= radius; ++dx)
		for (dz = -radius; dz <= radius; ++dz) {
			if (dx * dx + dz * dz > radius * radius) continue;
			for (dy = y - 1; dy <= y + 1; ++dy) tree_write(x + dx, dy, z + dz, BLOCK_PACKED_ICE, TREE_MODE_ICE_PATH);
		}
}

/*
 * Ice decorate sub-step for owner: the 1.7.10 spiky biome decorate (3 spikes, then 2 ice paths) for the source chunk at index of its 3x3.
 * The source centre column stands in for 1.7.10's chunk biome. Each attempt rolls its own seed, so an owner that cannot see one root never shifts later rolls.
 */
static void place_ice_source(WorldChunk *owner, int index)
{
	WorldChunk *source = find_loaded_chunk(owner->chunk_x + index % 3 - 1, owner->chunk_z + index / 3 - 1);
	int attempt, root_x, root_z, top;
	JavaRandom rng;
	if (!source || !source->terrain_ready || !biome_def(source->biome[8][8])->ice_spikes) return;
	for (attempt = 0; attempt < 5; ++attempt) {
		jrand_set_seed(&rng, ((u64)hash3(source->chunk_x, attempt, source->chunk_z, 310) << 32) | hash3(source->chunk_x, attempt + 8, source->chunk_z, 311));
		root_x = (source->chunk_x - owner->chunk_x) * CHUNK_SIZE + 8 + jrand_next_int(&rng, 16);
		root_z = (source->chunk_z - owner->chunk_z) * CHUNK_SIZE + 8 + jrand_next_int(&rng, 16);
		top = tree_column_top(owner, root_x, root_z);
		if (top < 0 || !ice_root_snow(owner, root_x, root_z)) continue;
		tree_begin(root_x, top, root_z);
		if (attempt < 3) tree_ice_spike(owner, &rng, root_x, top, root_z);
		else tree_ice_path(owner, &rng, root_x, top, root_z);
		tree_flush(owner);
	}
}

/* Snapshots each column's top block at the end of carving. Root ground reads this snapshot, so decoration in a neighbour never changes another chunk's tree shape. */
void record_root_blocks(WorldChunk *chunk)
{
	int x, z, top;
	for (x = 0; x < CHUNK_SIZE; ++x)
		for (z = 0; z < CHUNK_SIZE; ++z) {
			top = chunk->tops[x][z];
			chunk->root_block[x][z] = (top >= 0 && top < CHUNK_HEIGHT) ? chunk_block(chunk, x, top, z) : BLOCK_AIR;
		}
}

/* Writes up to height blocks upward from y. Only air cells are replaced. */
static void place_column(WorldChunk *chunk, int local_x, int y, int local_z, int block, int height)
{
	int i;
	for (i = 0; i < height && y + i < CHUNK_HEIGHT; ++i)
		if (chunk_block(chunk, local_x, y + i, local_z) == BLOCK_AIR) chunk_set_block(chunk, local_x, y + i, local_z, (BlockId)block);
}

/* Pumpkin patches: each 8x8 cell may hold one plus-shaped patch centred inside it, so patches never cross cells. */
static int pumpkin_patch_at(int world_x, int world_z, int chance)
{
	u32 cell = hash3(world_x >> 3, 3, world_z >> 3, 600);
	int mx, mz, dx, dz;
	if ((cell & 255) >= chance) return 0;
	mx = 1 + (int)((cell >> 8) % 6);
	mz = 1 + (int)((cell >> 12) % 6);
	dx = (world_x & 7) - mx;
	dz = (world_z & 7) - mz;
	if (abs(dx) + abs(dz) > 1) return 0;
	return (hash3(world_x, 4, world_z, 601) & 255) < 200;
}

#define CACTUS_CHANCE_DENOM 1536 /* biome cactus values are out of this, 6x rarer than out of 256 */

/* Heights are column tops, so a side column is solid at y exactly when its top reaches y. */
static int cactus_side_free(const int heights[RING_SIDE][RING_SIDE], int rx, int rz, int y)
{
	return heights[rx - 1][rz] < y && heights[rx + 1][rz] < y && heights[rx][rz - 1] < y && heights[rx][rz + 1] < y;
}

/* Vanilla heightmaps sit 15 above ours, so reed Y draws use the vanilla range and shift back by this offset. */

/* Heightmap as 1.7.10 reports it: the column top plus one, or the water surface when the column is lower. */
static int column_heightmap(int top)
{
	return top + 1 > SEA_LEVEL ? top + 1 : SEA_LEVEL;
}

/* Reed water test: water sits at level below sea level and above a neighbour column's top. */
static int reed_water_beside(const int heights[RING_SIDE][RING_SIDE], int local_x, int local_z, int level)
{
	int rx = local_x + HEIGHT_RING, rz = local_z + HEIGHT_RING;
	if (level >= SEA_LEVEL) return 0;
	return heights[rx - 1][rz] < level || heights[rx + 1][rz] < level || heights[rx][rz - 1] < level || heights[rx][rz + 1] < level;
}

/* One 1.7.10 WorldGenReed call: 20 tries scattered around a random column. A try needs air above grass, dirt or sand with water beside it, then stacks 2 to 4 reeds. Writes stay in this chunk, a documented deviation. */
static void place_reed_call(WorldChunk *chunk, JavaRandom *rand)
{
	int x = jrand_next_int(rand, CHUNK_SIZE), z = jrand_next_int(rand, CHUNK_SIZE);
	int y = jrand_next_int(rand, 2 * (column_heightmap(chunk->tops[x][z]) + VANILLA_Y_OFFSET)) - VANILLA_Y_OFFSET;
	int attempt;
	for (attempt = 0; attempt < 20; ++attempt) {
		int tx = x + jrand_next_int(rand, 4) - jrand_next_int(rand, 4);
		int tz = z + jrand_next_int(rand, 4) - jrand_next_int(rand, 4);
		int ground;
		if (tx < 0 || tx >= CHUNK_SIZE || tz < 0 || tz >= CHUNK_SIZE || y < 1 || y >= CHUNK_HEIGHT) continue;
		if (chunk_block(chunk, tx, y, tz) != BLOCK_AIR) continue;
		ground = chunk_block(chunk, tx, y - 1, tz);
		if (ground != BLOCK_GRASS && ground != BLOCK_DIRT && ground != BLOCK_SAND) continue;
		if (!reed_water_beside(chunk->heights, tx, tz, y - 1)) continue;
		place_column(chunk, tx, y, tz, BLOCK_SUGAR_CANE, 2 + jrand_next_int(rand, jrand_next_int(rand, 3) + 1));
	}
}

/* Reed step: 10 fixed calls plus one per reed count of the biome at the chunk centre. */
static void place_reed_step(WorldChunk *chunk)
{
	const BiomeDef *rule = biome_def(chunk->biome[8][8]);
	int call;
	for (call = 0; call < 10 + rule->reeds; ++call) {
		JavaRandom rand;
		jrand_set_seed(&rand, ((u64)hash3(chunk->chunk_x, call, chunk->chunk_z, 700) << 32) | hash3(chunk->chunk_z, call, chunk->chunk_x, 710));
		place_reed_call(chunk, &rand);
	}
}

/* 1.7.10 WorldGenFlowers for mushrooms: 64 tries scattered around a centre on the heightmap, each placing on air above valid ground. Writes stay in this chunk. */
static void place_mushroom_patch(WorldChunk *chunk, JavaRandom *rand, u8 block)
{
	int x = jrand_next_int(rand, CHUNK_SIZE), z = jrand_next_int(rand, CHUNK_SIZE);
	int y = column_heightmap(chunk->tops[x][z]);
	int attempt;
	for (attempt = 0; attempt < 64; ++attempt) {
		int tx = x + jrand_next_int(rand, 8) - jrand_next_int(rand, 8);
		int ty = y + jrand_next_int(rand, 4) - jrand_next_int(rand, 4);
		int tz = z + jrand_next_int(rand, 8) - jrand_next_int(rand, 8);
		if (tx < 0 || tx >= CHUNK_SIZE || tz < 0 || tz >= CHUNK_SIZE || ty < 1 || ty >= CHUNK_HEIGHT) continue;
		if (chunk_block(chunk, tx, ty, tz) == BLOCK_AIR && plant_ground_ok(block, chunk_block(chunk, tx, ty - 1, tz))) chunk_set_block(chunk, tx, ty, tz, block);
	}
}

/* Mushroom step: each biome patch roll places a brown patch with chance 1 in 4 and a red patch with chance 1 in 8. Counts come from the biome at the chunk centre. */
static void place_mushroom_step(WorldChunk *chunk)
{
	const BiomeDef *rule = biome_def(chunk->biome[8][8]);
	int i;
	for (i = 0; i < rule->mushroom_patches; ++i) {
		JavaRandom rand;
		jrand_set_seed(&rand, ((u64)hash3(chunk->chunk_x, i, chunk->chunk_z, 720) << 32) | hash3(chunk->chunk_z, i, chunk->chunk_x, 730));
		if (jrand_next_int(&rand, 4) == 0) place_mushroom_patch(chunk, &rand, BLOCK_BROWN_MUSHROOM);
		if (jrand_next_int(&rand, 8) == 0) place_mushroom_patch(chunk, &rand, BLOCK_RED_MUSHROOM);
	}
}

/* Lake volume of 16 by 8 by 16 cells as in 1.7.10 WorldGenLakes, indexed by LAKE_INDEX(k, l, i). */
#define LAKE_X 16
#define LAKE_Y 8
#define LAKE_Z 16
#define LAKE_INDEX(k, l, i) (((k) * LAKE_Z + (l)) * LAKE_Y + (i))
#define LAKE_SOURCE_COUNT 4 /* a lake spans 16 cells east and south of its origin, so sources at offsets -1 and 0 reach each owner */
static u8 lake_filled[LAKE_X * LAKE_Y * LAKE_Z];
static u8 lake_edge[LAKE_X * LAKE_Y * LAKE_Z];

/* Whether an owner-local lake cell is in the world and in a loaded chunk. */
static int lake_visible(const WorldChunk *owner, int x, int y, int z)
{
	int lx, lz;
	const WorldChunk *c;
	if (y < 0 || y >= CHUNK_HEIGHT) return 0;
	if (chunk_has_xz(x, z)) return 1;
	c = tree_column(owner, x, z, &lx, &lz);
	return c && c->terrain_ready;
}

/* Source chunk for lake sub-step index of owner, or NULL when it is not loaded. */
static WorldChunk *lake_source(WorldChunk *owner, int index)
{
	WorldChunk *source = find_loaded_chunk(owner->chunk_x + index % 2 - 1, owner->chunk_z + index / 2 - 1);
	return source && source->terrain_ready ? source : NULL;
}

/* 1.7.10 WorldGenLakes from a source-local origin, written into owner. Cells of unloaded chunks are skipped in the tests, a documented deviation. */
static void place_lake(WorldChunk *owner, WorldChunk *source, JavaRandom *rand, u8 liquid, int x0, int y, int z0)
{
	int blobs = jrand_next_int(rand, 4) + 4;
	int b, k, l, i, dk, dl, di;
	int block, base_x, base_z;
	base_x = (source->chunk_x - owner->chunk_x) * CHUNK_SIZE + x0;
	base_z = (source->chunk_z - owner->chunk_z) * CHUNK_SIZE + z0;
	while (y > 0 && tree_live(owner, base_x, y, base_z) == BLOCK_AIR) --y;
	if (y + VANILLA_Y_OFFSET <= 4) return;
	y -= 4;
	for (i = 0; i < LAKE_X * LAKE_Y * LAKE_Z; ++i) {
		lake_filled[i] = 0;
		lake_edge[i] = 0;
	}
	for (b = 0; b < blobs; ++b) {
		double d0 = jrand_next_double(rand) * 6.0 + 3.0;
		double d1 = jrand_next_double(rand) * 4.0 + 2.0;
		double d2 = jrand_next_double(rand) * 6.0 + 3.0;
		double d3 = jrand_next_double(rand) * (16.0 - d0 - 2.0) + 1.0 + d0 / 2.0;
		double d4 = jrand_next_double(rand) * (8.0 - d1 - 4.0) + 2.0 + d1 / 2.0;
		double d5 = jrand_next_double(rand) * (16.0 - d2 - 2.0) + 1.0 + d2 / 2.0;
		for (k = 1; k < LAKE_X - 1; ++k) {
			for (l = 1; l < LAKE_Z - 1; ++l) {
				for (i = 1; i < LAKE_Y - 1; ++i) {
					double e0 = (k - d3) / (d0 / 2.0);
					double e1 = (i - d4) / (d1 / 2.0);
					double e2 = (l - d5) / (d2 / 2.0);
					if (e0 * e0 + e1 * e1 + e2 * e2 < 1.0) lake_filled[LAKE_INDEX(k, l, i)] = 1;
				}
			}
		}
	}
	for (k = 0; k < LAKE_X; ++k) {
		for (l = 0; l < LAKE_Z; ++l) {
			for (i = 0; i < LAKE_Y; ++i) {
				int edge = 0;
				for (dk = -1; dk <= 1; dk += 2) if (k + dk >= 0 && k + dk < LAKE_X && lake_filled[LAKE_INDEX(k + dk, l, i)]) edge = 1;
				for (dl = -1; dl <= 1; dl += 2) if (l + dl >= 0 && l + dl < LAKE_Z && lake_filled[LAKE_INDEX(k, l + dl, i)]) edge = 1;
				for (di = -1; di <= 1; di += 2) if (i + di >= 0 && i + di < LAKE_Y && lake_filled[LAKE_INDEX(k, l, i + di)]) edge = 1;
				if (!edge || lake_filled[LAKE_INDEX(k, l, i)]) continue;
				lake_edge[LAKE_INDEX(k, l, i)] = 1;
				if (!lake_visible(owner, base_x + k, y + i, base_z + l)) continue;
				block = tree_live(owner, base_x + k, y + i, base_z + l);
				if (i >= 4 && is_fluid(block)) return;
				if (i < 4 && !is_solid(block) && block != liquid) return;
			}
		}
	}
	tree_begin(base_x, y, base_z);
	for (k = 0; k < LAKE_X; ++k) {
		for (l = 0; l < LAKE_Z; ++l) {
			for (i = 0; i < LAKE_Y; ++i) {
				if (!lake_filled[LAKE_INDEX(k, l, i)] || !lake_visible(owner, base_x + k, y + i, base_z + l)) continue;
				tree_put(owner, base_x + k, y + i, base_z + l, i >= 4 ? BLOCK_AIR : liquid);
			}
		}
	}
	if (liquid == BLOCK_LAVA_SOURCE) {
		for (k = 0; k < LAKE_X; ++k) {
			for (l = 0; l < LAKE_Z; ++l) {
				for (i = 0; i < LAKE_Y; ++i) {
					if (!lake_edge[LAKE_INDEX(k, l, i)]) continue;
					if (i >= 4 && jrand_next_int(rand, 2) == 0) continue;
					if (lake_visible(owner, base_x + k, y + i, base_z + l) && is_solid(tree_live(owner, base_x + k, y + i, base_z + l))) tree_put(owner, base_x + k, y + i, base_z + l, BLOCK_STONE);
				}
			}
		}
	}
	tree_flush(owner);
}

/* Water lake sub-step for one source chunk: 1 in 4 sources, origin in the source, height over the vanilla range. */
static void place_water_lake_source(WorldChunk *owner, int index)
{
	WorldChunk *source = lake_source(owner, index);
	JavaRandom rand;
	int x, y, z;
	if (!source) return;
	jrand_set_seed(&rand, ((u64)hash3(source->chunk_x, 0, source->chunk_z, 760) << 32) | hash3(source->chunk_z, 0, source->chunk_x, 770));
	if (jrand_next_int(&rand, 4) != 0) return;
	x = jrand_next_int(&rand, CHUNK_SIZE);
	y = jrand_next_int(&rand, CHUNK_HEIGHT) - VANILLA_Y_OFFSET;
	z = jrand_next_int(&rand, CHUNK_SIZE);
	place_lake(owner, source, &rand, BLOCK_WATER_SOURCE, x, y, z);
}

/* Lava lake sub-step for one source chunk: 1 in 8 sources, and above vanilla y 63 only 1 in 10 of those. */
static void place_lava_lake_source(WorldChunk *owner, int index)
{
	WorldChunk *source = lake_source(owner, index);
	JavaRandom rand;
	int x, vanilla_y, z;
	if (!source) return;
	jrand_set_seed(&rand, ((u64)hash3(source->chunk_x, 0, source->chunk_z, 780) << 32) | hash3(source->chunk_z, 0, source->chunk_x, 790));
	if (jrand_next_int(&rand, 8) != 0) return;
	x = jrand_next_int(&rand, CHUNK_SIZE);
	vanilla_y = jrand_next_int(&rand, jrand_next_int(&rand, 120) + 8);
	z = jrand_next_int(&rand, CHUNK_SIZE);
	if (vanilla_y >= 63 && jrand_next_int(&rand, 10) != 0) return;
	place_lake(owner, source, &rand, BLOCK_LAVA_SOURCE, x, vanilla_y - VANILLA_Y_OFFSET, z);
}

/* The two block high plants of a column, from the biome decorators of 1.7.10: sunflowers and tall grass on open ground, and in forests a patch or two of one kind of tall flower in a chunk. */
static int tall_plant_at(int biome, int chunk_x, int chunk_z, int local_x, int local_z, int world_x, int world_z)
{
	u32 roll = hash3(world_x, 0, world_z, 783) & 255u;
	int patches, i;
	switch (biome) {
	case BIOME_SUNFLOWER_PLAINS: return roll < 40 ? BLOCK_SUNFLOWER : roll < 60 ? BLOCK_DOUBLE_TALLGRASS : BLOCK_AIR;
	case BIOME_PLAINS: return roll < 6 ? BLOCK_DOUBLE_TALLGRASS : BLOCK_AIR;
	case BIOME_SAVANNA: case BIOME_SAVANNA_PLATEAU: return roll < 45 ? BLOCK_DOUBLE_TALLGRASS : BLOCK_AIR;
	case BIOME_MEGA_TAIGA: case BIOME_MEGA_TAIGA_HILLS: return roll < 45 ? BLOCK_LARGE_FERN : BLOCK_AIR;
	case BIOME_FOREST: case BIOME_FOREST_HILLS: case BIOME_FLOWER_FOREST: break;
	default: return BLOCK_AIR;
	}
	/* BiomeGenForest: nextInt(5) - 3 patches, two more in the flower forest */
	patches = (int)(hash3(chunk_x, 1, chunk_z, 784) % 5u) - 3 + (biome == BIOME_FLOWER_FOREST ? 2 : 0);
	for (i = 0; i < patches; ++i) {
		u32 r = hash3(chunk_x, 2 + i, chunk_z, 785);
		int dx = local_x - (int)(r & 15u), dz = local_z - (int)((r >> 4) & 15u);
		if (dx * dx + dz * dz <= 36 && roll < 56) return ((r >> 8) % 3u) == 0 ? BLOCK_LILAC : ((r >> 8) % 3u) == 1 ? BLOCK_ROSE_BUSH : BLOCK_PEONY;
	}
	return BLOCK_AIR;
}

/* Surface decorations, at most one per column. Cacti on sand, plants and gourds on land. Cane is placed by place_reed_step. One local x column per decorate step. */
static void place_plant_row(WorldChunk *chunk, const u8 biomes[CHUNK_SIZE][CHUNK_SIZE], const int tops[CHUNK_SIZE][CHUNK_SIZE], const int heights[RING_SIDE][RING_SIDE], int local_x)
{
	int local_z;
	for (local_z = 0; local_z < CHUNK_SIZE; ++local_z) {
		const BiomeDef *rule = biome_def(biomes[local_x][local_z]);
		int top = tops[local_x][local_z];
		int y = top + 1;
		int world_x = chunk->chunk_x * CHUNK_SIZE + local_x, world_z = chunk->chunk_z * CHUNK_SIZE + local_z;
		u32 r = hash3(world_x, 0, world_z, 300);
		u32 roll = r & 255;
		int ground, block = BLOCK_AIR, height = 1;
		int rx = local_x + HEIGHT_RING, rz = local_z + HEIGHT_RING;
		if (top < SEA_LEVEL - 1) {
			/* Lily pad floats on the water surface, in the air cell above sea level (1.7.10 waterlily). */
			if (roll < rule->lily_pad && chunk_block(chunk, local_x, SEA_LEVEL, local_z) == BLOCK_AIR) chunk_set_block(chunk, local_x, SEA_LEVEL, local_z, (u8)BLOCK_LILY_PAD);
			continue;
		}
		if (y >= CHUNK_HEIGHT - 4) continue;
		if (chunk_block(chunk, local_x, y, local_z) != BLOCK_AIR) continue;
		ground = chunk_block(chunk, local_x, top, local_z);
		if (ground == BLOCK_GRASS && chunk_block(chunk, local_x, y + 1, local_z) == BLOCK_AIR) {
			int tall = tall_plant_at(biomes[local_x][local_z], chunk->chunk_x, chunk->chunk_z, local_x, local_z, world_x, world_z);
			if (tall != BLOCK_AIR) {
				chunk_set_block(chunk, local_x, y, local_z, (BlockId)tall);
				chunk_set_block(chunk, local_x, y + 1, local_z, (BlockId)(tall + 1));
				continue;
			}
		}
		if (ground == BLOCK_SNOWY_GRASS && roll >= rule->tall_grass + rule->fern) {
			/* snowy grass gets a partial snow layer on top, as in 1.7.10 (not a full snow block) */
			chunk_set_block(chunk, local_x, y, local_z, (u8)BLOCK_SNOW_LAYER);
			continue;
		}
		if (top >= SEA_LEVEL - 1) {
			if (ground == BLOCK_SAND || ground == BLOCK_RED_SAND) {
				if (hash3(world_x, 5, world_z, 302) % CACTUS_CHANCE_DENOM < rule->cactus) {
					if (cactus_side_free(heights, rx, rz, y)) {
						block = BLOCK_CACTUS;
						height = 1 + (int)((r >> 20) % 3);
					}
				} else if (roll < rule->dead_bush) {
					block = BLOCK_DEAD_BUSH;
				}
			} else if (ground == BLOCK_GRASS || ground == BLOCK_PODZOL || ground == BLOCK_SNOWY_GRASS) {
				int tall = rule->tall_grass, fern = tall + rule->fern, flower = fern + rule->flower, mush = flower + rule->mushroom;
				if (rule->pumpkin && pumpkin_patch_at(world_x, world_z, rule->pumpkin)) block = BLOCK_PUMPKIN;
				else if (roll < tall) block = BLOCK_TALL_GRASS;
				else if (roll < fern) block = BLOCK_FERN;
				else if (roll < flower) block = ((r >> 28) & 1) ? BLOCK_ROSE : BLOCK_DANDELION;
				else if (roll < mush) block = ((r >> 29) & 1) ? BLOCK_RED_MUSHROOM : BLOCK_BROWN_MUSHROOM;
				else if (((r >> 20) & 255) < rule->melon) block = BLOCK_MELON;
			}
		}
		if (block != BLOCK_AIR && !plant_ground_ok(block, ground)) block = BLOCK_AIR;
		if (block != BLOCK_AIR) place_column(chunk, local_x, y, local_z, block, height);
	}
}

/*
 * Decorate steps: eight lake sub-steps (water then lava, one per source chunk in the 2x2) first, then one per ore spec, three water bed steps (sand, clay, gravel), nine ice sub-steps and nine tree sub-steps (one per source chunk in the 3x3, trees then big mushrooms), one reed step, one mushroom step, one plant row per local x, the structure steps, then block edits.
 * Ore and plant steps write only inside their own chunk. Tree steps write only the owner's cells, from trees and big mushrooms rooted in any source chunk.
 */
#define DECORATE_LAKE_STEPS (2 * LAKE_SOURCE_COUNT)
#define DECORATE_ORE_STEP DECORATE_LAKE_STEPS
#define DECORATE_ORE_STEPS (ORE_SPEC_COUNT + ORE_SOURCES)
#define DECORATE_BED_STEP (DECORATE_ORE_STEP + DECORATE_ORE_STEPS)
#define DECORATE_BED_STEPS 3
#define DECORATE_ICE_STEP (DECORATE_BED_STEP + DECORATE_BED_STEPS)
#define DECORATE_ICE_STEPS 9
#define DECORATE_TREE_STEP (DECORATE_ICE_STEP + DECORATE_ICE_STEPS)
#define DECORATE_TREE_STEPS 9
#define DECORATE_REED_STEP (DECORATE_TREE_STEP + DECORATE_TREE_STEPS)
#define DECORATE_MUSHROOM_STEP (DECORATE_REED_STEP + 1)
#define DECORATE_PLANT_STEP (DECORATE_MUSHROOM_STEP + 1)
#define DECORATE_STRUCTURE_STEP (DECORATE_PLANT_STEP + CHUNK_SIZE)
#define DECORATE_EDIT_STEP (DECORATE_STRUCTURE_STEP + STRUCTURE_STEPS)
#define DECORATE_STEP_COUNT (DECORATE_EDIT_STEP + 1)

/* Runs one decorate step. Returns 1 while steps remain. */
int decorate_chunk_step(WorldChunk *chunk)
{
	int step = chunk->decorate_cursor;

	if (step < DECORATE_ORE_STEP) {
		if (step < LAKE_SOURCE_COUNT) place_water_lake_source(chunk, step);
		else place_lava_lake_source(chunk, step - LAKE_SOURCE_COUNT);
	} else if (step < DECORATE_BED_STEP) {
		if (step - DECORATE_ORE_STEP < ORE_SPEC_COUNT) place_ore_spec(chunk, step - DECORATE_ORE_STEP);
		else place_hills(chunk, step - DECORATE_ORE_STEP - ORE_SPEC_COUNT);
	} else if (step < DECORATE_ICE_STEP) {
		place_water_bed_step(chunk, step - DECORATE_BED_STEP);
	} else if (step < DECORATE_TREE_STEP) {
		place_ice_source(chunk, step - DECORATE_ICE_STEP);
	} else if (step < DECORATE_REED_STEP) {
		place_tree_source(chunk, step - DECORATE_TREE_STEP);
	} else if (step == DECORATE_REED_STEP) {
		place_reed_step(chunk);
	} else if (step == DECORATE_MUSHROOM_STEP) {
		place_mushroom_step(chunk);
	} else if (step < DECORATE_STRUCTURE_STEP) {
		place_plant_row(chunk, chunk->biome, chunk->tops, chunk->heights, step - DECORATE_PLANT_STEP);
	} else if (step < DECORATE_EDIT_STEP) {
		structure_step(chunk, step - DECORATE_STRUCTURE_STEP);
	} else {
		apply_block_edits(chunk);
	}

	chunk->decorate_cursor = step + 1;
	return step + 1 < DECORATE_STEP_COUNT;
}

/*
 * A chunk decorated at the load edge lacked part of its ring, so trees rooted beside it were cut where their canopy crossed a missing
 * chunk. Once more of the ring exists the nine tree sources run again. Tree shapes read only intents, and flush writes over air and
 * leaves only, so the replay adds what was missing and leaves the rest. Block edits go on top again. Light is not rebuilt.
 */
#define RETREE_STEP_COUNT 11

/* Runs one replay step. Returns 1 while steps remain. */
int retree_chunk_step(WorldChunk *chunk)
{
	int step = chunk->retree_cursor;
	if (step == 0) {
		chunk_tree_neighbourhood_ready(chunk);
		chunk->tree_level = chunk->tree_gate_level;
		tree_changed_slices = 0;
		tree_changed_border = 0;
	}
	if (step < 9) place_tree_source(chunk, step);
	else if (step == 9) structure_surface_replay(chunk);
	else apply_block_edits(chunk);
	chunk->retree_cursor = step + 1;
	return step + 1 < RETREE_STEP_COUNT;
}

/* Queues the remesh of what the replay changed, and of the neighbours when it touched the border. */
void retree_chunk_finish(WorldChunk *chunk)
{
	chunk->retree_cursor = 0;
	if (!tree_changed_slices) return;
	cave_mark_dirty(chunk);
	mark_chunk_slices(chunk, tree_changed_slices, 0);
	if (tree_changed_border) mark_seams_dirty(chunk->chunk_x, chunk->chunk_z);
}

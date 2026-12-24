#include "genlayer.h"
#include "structures.h"
#include "worldgen.h"
#include "blocks.h"
#include "caves.h"
#include "state.h"
#include "world.h"
#include "world_edit.h"
#include "javarand.h"
#include "mem2.h"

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

static int tree_is_plant(int block);

void apply_block_edits(WorldChunk *chunk)
{
	int i;
	int min_x = chunk->chunk_x * CHUNK_SIZE, min_z = chunk->chunk_z * CHUNK_SIZE;
	for (i = first_chunk_edit(chunk->chunk_x, chunk->chunk_z); i >= 0; i = next_chunk_edit(i)) {
		const BlockEdit *edit = &block_edits[i];
		int local_x = edit->x - min_x, local_z = edit->z - min_z;
		if (local_x < 0 || local_x >= CHUNK_SIZE || local_z < 0 || local_z >= CHUNK_SIZE) continue;
		chunk_set_block(chunk, local_x, edit->y, local_z, edit->block);
		/* a plant the world put here since would hang over ground that was changed before it grew */
		if (edit->y + 1 < CHUNK_HEIGHT) {
			int above = chunk_block(chunk, local_x, edit->y + 1, local_z), tall = above >= BLOCK_SUNFLOWER && above <= BLOCK_PEONY_TOP;
			if (tall && above != edit->block + 1 && (above - BLOCK_SUNFLOWER) % 2) chunk_set_block(chunk, local_x, edit->y + 1, local_z, BLOCK_AIR);
			else if ((tree_is_plant(above) || tall) && above != edit->block + 1 && !plant_ground_holds(above, edit->block)) {
				chunk_set_block(chunk, local_x, edit->y + 1, local_z, BLOCK_AIR);
				if (tall && edit->y + 2 < CHUNK_HEIGHT && chunk_block(chunk, local_x, edit->y + 2, local_z) == above + 1) chunk_set_block(chunk, local_x, edit->y + 2, local_z, BLOCK_AIR);
			}
		}
		if (edit->block == BLOCK_WATER_SOURCE || edit->block == BLOCK_LAVA_SOURCE) queue_fluid_neighbors(fluid_kind(edit->block), edit->x, edit->y, edit->z);
	}
}

/* Biome table, one entry per biome in biome_list.h order. Unset fields are zero. */
/* Universal 1.7.10 counts, overridden per biome: sand 3, gravel 1, clay 1, reeds 10, pumpkin 2 of 256 per 8x8 cell (1 in 32 chunks). */
#define BIOME_DEF(...) { .sand_patches = 3, .gravel_patches = 1, .clay_patches = 1, .flower = 2, .tall_grass = 1, __VA_ARGS__ }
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
	if (in_nether() && box.max_y > 120) box.max_y = 120;
	if (box.min_z < 0) box.min_z = 0;
	if (box.max_z > CHUNK_SIZE) box.max_z = CHUNK_SIZE;
	return box;
}

/* 1.7.10 pre-scan: a carve is skipped when water, or in the Nether lava, touches its box. The shell is checked fully, but interior columns are only checked
 * at their top and bottom, as in vanilla. */
static int carve_box_has_liquid(WorldChunk *chunk, const CarveBox *box)
{
	const int liquid = in_nether() ? BLOCK_LAVA_SOURCE : BLOCK_WATER_SOURCE; /* nothing flows yet */
	int x, y, z, last = box->max_y + 1 < CHUNK_HEIGHT ? box->max_y + 1 : CHUNK_HEIGHT - 1;
	for (y = box->min_y - 1; y <= last && !(chunk->carve_wet[y >> 5] >> (y & 31) & 1); ++y) {}
	if (y > last) return 0; /* none at any of these heights in the whole chunk */
	for (x = box->min_x; x < box->max_x; ++x)
		for (z = box->min_z; z < box->max_z; ++z)
			for (y = box->max_y + 1; y >= box->min_y - 1; --y) {
				if (y >= 0 && y < CHUNK_HEIGHT && chunk->blocks[x][y][z] == liquid) return 1;
				if (y != box->min_y - 1 && x != box->min_x && x != box->max_x - 1 && z != box->min_z && z != box->max_z - 1) y = box->min_y;
			}
	return 0;
}

/* Notes the heights that carve_box_has_liquid has to look at. Carving itself adds nothing to them. */
static void carve_find_liquid(WorldChunk *chunk)
{
	const u32 liquid = (in_nether() ? BLOCK_LAVA_SOURCE : BLOCK_WATER_SOURCE) * 0x01010101u;
	const int levels = in_nether() ? CHUNK_HEIGHT : SEA_LEVEL;
	int x, y, i;
	memset(chunk->carve_wet, 0, sizeof(chunk->carve_wet));
	for (y = 0; y < levels; ++y)
		for (x = 0; x < CHUNK_SIZE; ++x) {
			u32 found = 0;
			for (i = 0; i < CHUNK_SIZE; i += 4) {
				u32 four;
				memcpy(&four, &chunk->blocks[x][y][i], 4);
				four ^= liquid;
				found |= (four - 0x01010101u) & ~four & 0x80808080u;
			}
			if (!found) continue;
			chunk->carve_wet[y >> 5] |= 1u << (y & 31);
			break;
		}
	chunk->carve_begun = 1;
}

/* Cuts one block for loop height y. 1.7.10 indexes one block above its height counter, so the block at y + 1 is the one cut.
 * Grass seen above marks the column, and the dirt below the cut then takes the biome top block. Cuts below CARVE_LAVA_Y fill with lava. */
static inline void carve_cut_block(WorldChunk *chunk, int local_x, int y, int local_z, int *top)
{
	int above = y + 1;
	int block = chunk_block(chunk, local_x, above, local_z);
	if (in_nether()) {
		if (block == BLOCK_NETHERRACK) chunk->blocks[local_x][above][local_z] = BLOCK_AIR;
		return;
	}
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
	f64 up[CHUNK_HEIGHT], across[CHUNK_SIZE]; /* the squares of ny and nz, which every column and every row share */
	int x, y, z;
	if (box->min_x >= box->max_x || box->min_z >= box->max_z) return;
	for (y = box->min_y; y < box->max_y; ++y) {
		f64 ny = ((f64)y + 0.5 - cy) / vr;
		up[y] = ny > -0.7 ? ny * ny : 4.0;
	}
	for (z = box->min_z; z < box->max_z; ++z) {
		f64 nz = ((f64)z + base_z + 0.5 - cz) / hr;
		across[z] = nz * nz;
	}
	for (x = box->min_x; x < box->max_x; ++x) {
		f64 nx = ((f64)x + base_x + 0.5 - cx) / hr;
		nx *= nx;
		for (z = box->min_z; z < box->max_z; ++z) {
			f64 r2 = nx + across[z];
			f64 span, lower;
			int top = 0, first, last;
			if (r2 >= 1.0) continue;
			span = (f64)sqrtf((f32)(1.0 - r2)) * vr; /* roughly will do, the range has a cell to spare */
			lower = 0.7 * vr < span ? 0.7 * vr : span;
			cut_height_range(cy, -lower, span, box, &first, &last);
			for (y = last; y >= first; --y)
				if (nx + up[y] + across[z] < 1.0) carve_cut_block(chunk, x, y, z, &top);
		}
	}
}

/* Ravine cut: the column is inside the circle, and each height is inside the width-scaled disc, using the per-height width table. */
static void carve_ravine_cut(WorldChunk *chunk, f64 cx, f64 cy, f64 cz, f64 hr, f64 vr, const f32 *width, const CarveBox *box)
{
	f64 base_x = (f64)(chunk->chunk_x * CHUNK_SIZE), base_z = (f64)(chunk->chunk_z * CHUNK_SIZE);
	f64 up[CHUNK_HEIGHT], across[CHUNK_SIZE]; /* as for a cave */
	int x, y, z;
	if (box->min_x >= box->max_x || box->min_z >= box->max_z) return;
	for (y = box->min_y; y < box->max_y; ++y) {
		f64 ny = ((f64)y + 0.5 - cy) / vr;
		up[y] = ny * ny / 6.0;
	}
	for (z = box->min_z; z < box->max_z; ++z) {
		f64 nz = ((f64)z + base_z + 0.5 - cz) / hr;
		across[z] = nz * nz;
	}
	for (x = box->min_x; x < box->max_x; ++x) {
		f64 nx = ((f64)x + base_x + 0.5 - cx) / hr;
		nx *= nx;
		for (z = box->min_z; z < box->max_z; ++z) {
			f64 r2 = nx + across[z], span;
			int top = 0, first, last;
			if (r2 >= 1.0) continue;
			/* Widths are at least 1, so this span is never smaller than the exact test needs. */
			span = (f64)sqrtf((f32)(6.0 * (1.0 - r2))) * vr;
			cut_height_range(cy, -span, span, box, &first, &last);
			for (y = last; y >= first; --y)
				if (r2 * (f64)width[y] + up[y] < 1.0) carve_cut_block(chunk, x, y, z, &top);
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

/* The game's sine: 65536 steps to a turn. A worm adds hundreds of them up, so the Nether, which matches the game block for block, takes the same
 * steps. The Overworld keeps the exact sine it was always made with. */
static f32 carve_sin(f32 angle)
{
	if (in_nether()) angle = (f32)((s32)(angle * 10430.378f) & 65535) * (2.0f * PI / 65536.0f);
	return sinf(angle);
}

static f32 carve_cos(f32 angle)
{
	return in_nether() ? sinf((f32)((s32)(angle * 10430.378f + 16384.0f) & 65535) * (2.0f * PI / 65536.0f)) : cosf(angle);
}

/* The part of a cave worm's step that is the same whichever chunk it is for: where it goes, how wide it is there and whether it cuts. At its fork it ends and leaves two others. */
static int carve_cave_move(CarveWorm *worm, f64 *wide, int *cuts, CarveWorm *first, CarveWorm *second)
{
	JavaRandom rand;
	f32 cos_pitch, sin_pitch, a, b, c;
	int step = worm->step;
	rand.seed = worm->rng;
	*wide = 1.5 + (f64)(carve_sin((f32)step * PI / (f32)worm->end) * worm->radius);
	cos_pitch = carve_cos(worm->pitch);
	sin_pitch = carve_sin(worm->pitch);
	worm->x += (f64)(carve_cos(worm->yaw) * cos_pitch);
	worm->y += (f64)sin_pitch;
	worm->z += (f64)(carve_sin(worm->yaw) * cos_pitch);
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
		s64 first_seed = rand_long(&rand);
		f32 first_radius = rand_float(&rand) * 0.5f + 0.5f;
		s64 second_seed = rand_long(&rand);
		f32 second_radius = rand_float(&rand) * 0.5f + 0.5f;
		*first = carve_cave_init(first_seed, worm->x, worm->y, worm->z, first_radius, worm->yaw - 1.5707964f, worm->pitch / 3.0f, step, worm->end, 1.0);
		*second = carve_cave_init(second_seed, worm->x, worm->y, worm->z, second_radius, worm->yaw + 1.5707964f, worm->pitch / 3.0f, step, worm->end, 1.0);
		return WORM_FORKED;
	}
	*cuts = worm->room || jrand_next_int(&rand, 4) != 0;
	worm->rng = rand.seed;
	return WORM_MORE;
}

/* One path step of a cave worm for a chunk. Returns WORM_DONE when the worm ends, WORM_FORKED when it split: the second branch is then in its place and the first on the stack. */
static int carve_cave_path_step(WorldChunk *chunk, CarveWorm *worm, int *work)
{
	f64 mid_x = (f64)(chunk->chunk_x * CHUNK_SIZE + 8), mid_z = (f64)(chunk->chunk_z * CHUNK_SIZE + 8);
	f64 hr, vr;
	CarveBox box;
	CarveWorm first, second;
	int step = worm->step, cut;
	if (step >= worm->end) return WORM_DONE;
	*work -= 1;
	if (carve_cave_move(worm, &hr, &cut, &first, &second) == WORM_FORKED) {
		*worm = second;
		carve_push(chunk, &first);
		return WORM_FORKED;
	}
	vr = hr * worm->y_scale;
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
		if (!carve_box_has_liquid(chunk, &box)) {
			carve_cave_cut(chunk, worm->x, worm->y, worm->z, hr, vr, &box);
			/* A room is one cut in the game. In the Overworld here it runs on, and has to: worlds have been built in those caves. */
			if (worm->room && in_nether()) return WORM_DONE;
		}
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


/* MapGenCavesHell.a for one origin chunk, as above: 1 in 5 of them up to ten worms, wider and flatter than the Overworld's, at any height. */
static int carve_nether_origin(int src_x, int src_z, s64 origin_seed, int which, CarveWorm *out)
{
	JavaRandom rand;
	int count, i, worm = 0;
	jrand_set_seed(&rand, (u64)origin_seed);
	count = jrand_next_int(&rand, 10) + 1;
	count = jrand_next_int(&rand, count) + 1;
	count = jrand_next_int(&rand, count);
	if (jrand_next_int(&rand, 5) != 0) return 0;
	for (i = 0; i < count; ++i) {
		f64 x, y, z;
		int rooms = 1, j;
		x = (f64)(src_x * CHUNK_SIZE + jrand_next_int(&rand, 16));
		y = (f64)jrand_next_int(&rand, 128);
		z = (f64)(src_z * CHUNK_SIZE + jrand_next_int(&rand, 16));
		if (jrand_next_int(&rand, 4) == 0) {
			s64 room_seed = rand_long(&rand);
			f32 room_radius = 1.0f + rand_float(&rand) * 6.0f;
			if (worm++ == which) {
				*out = carve_cave_init(room_seed, x, y, z, room_radius, 0.0f, 0.0f, -1, -1, 0.5);
				return 1;
			}
			rooms += jrand_next_int(&rand, 4);
		}
		for (j = 0; j < rooms; ++j) {
			f32 yaw = rand_float(&rand) * PI * 2.0f;
			f32 pitch = (rand_float(&rand) - 0.5f) * 2.0f / 8.0f;
			f32 a = rand_float(&rand);
			f32 b = rand_float(&rand);
			s64 worm_seed = rand_long(&rand);
			if (worm++ == which) {
				*out = carve_cave_init(worm_seed, x, y, z, (a * 2.0f + b) * 2.0f, yaw, pitch, 0, 0, 0.5);
				return 1;
			}
		}
	}
	return 0;
}

/* The width table of a ravine, drawn from its worm's random stream before the first step. Without a chunk only the stream goes on. */
static void carve_ravine_widths(WorldChunk *chunk, CarveWorm *worm)
{
	JavaRandom rand;
	f32 f = 1.0f;
	int i;
	rand.seed = worm->rng;
	for (i = 0; i < CARVE_WIDTH_COUNT; ++i) {
		if (i == 0 || jrand_next_int(&rand, 3) == 0) {
			f32 a = rand_float(&rand);
			f32 b = rand_float(&rand);
			f = 1.0f + a * b * 1.0f;
		}
		if (chunk) chunk->carve_width[i] = f * f;
	}
	worm->rng = rand.seed;
}

/* MapGenRavine.a, canyon worm setup. The width table is rebuilt for every ravine into the chunk, so walls change width down the canyon. */
static void carve_ravine_init(CarveWorm *worm, s64 seed, f64 x, f64 y, f64 z, f32 radius, f32 yaw, f32 pitch)
{
	JavaRandom rand;
	int end;
	jrand_set_seed(&rand, (u64)seed);
	end = CARVE_END_SPAN - jrand_next_int(&rand, CARVE_END_SPAN / 4);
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

/* The part of a canyon worm's step that is the same for every chunk. The heading and pitch drift by the same random rates as the caves, but with 0.7 and 0.8 decay. */
static void carve_ravine_move(CarveWorm *worm, f64 *wide, f64 *high, int *cuts)
{
	JavaRandom rand;
	f64 hr0, vr0;
	f32 cos_pitch, sin_pitch, a, b, c;
	int step = worm->step;
	rand.seed = worm->rng;
	hr0 = 1.5 + (f64)(sinf((f32)step * PI / (f32)worm->end) * worm->radius);
	vr0 = hr0 * worm->y_scale;
	a = rand_float(&rand);
	*wide = hr0 * ((f64)a * 0.25 + 0.75);
	a = rand_float(&rand);
	*high = vr0 * ((f64)a * 0.25 + 0.75);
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
	*cuts = jrand_next_int(&rand, 4) != 0;
	worm->rng = rand.seed;
}

/* One path step of a canyon worm for a chunk. Each step carves a disc. */
static int carve_ravine_path_step(WorldChunk *chunk, CarveWorm *worm, int *work)
{
	f64 mid_x = (f64)(chunk->chunk_x * CHUNK_SIZE + 8), mid_z = (f64)(chunk->chunk_z * CHUNK_SIZE + 8);
	f64 hr, vr;
	CarveBox box;
	int step = worm->step, cut;
	if (step >= worm->end) return WORM_DONE;
	*work -= 1;
	carve_ravine_move(worm, &hr, &vr, &cut);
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
		if (!carve_box_has_liquid(chunk, &box)) carve_ravine_cut(chunk, worm->x, worm->y, worm->z, hr, vr, chunk->carve_width, &box);
	}
	worm->step = step + 1;
	return WORM_MORE;
}

/* MapGenRavine.a for one origin chunk: a 1 in 50 gate, then one worm starting at y 20 to 59. Returns 1 when the origin has a worm, whose widths come next. */
static int carve_ravine_origin(int src_x, int src_z, s64 origin_seed, CarveWorm *out)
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
	carve_ravine_init(out, worm_seed, x, y, z, radius, yaw, pitch);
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
		found = (in_nether() ? carve_nether_origin : carve_cave_origin)(src_x, src_z, origin_seed, chunk->carve_worm, &worm);
		if (found) ++chunk->carve_worm;
	} else if (chunk->carve_worm == 0) {
		chunk->carve_worm = 1;
		found = carve_ravine_origin(src_x, src_z, origin_seed, &worm);
		if (found) carve_ravine_widths(chunk, &worm);
	}
	if (found) {
		carve_push(chunk, &worm);
		return;
	}
	chunk->carve_cursor = step + 1;
	chunk->carve_worm = 0;
}

/*
 * The paths of the worms, walked once for all the chunks they pass. Every chunk has to know the worms of the 289 origins around it, but only one step
 * in about a hundred of them comes near it, and each step costs five sines and seven draws. So a path is kept in legs of eight steps: where the worm
 * stood before the leg, and which columns the leg can cut. A chunk goes over the legs and takes the steps again only of those that reach it.
 * An origin is its worms in the order they are carved, each a unit of its own and then its legs. The units go round in a ring, and an origin that was
 * written over is simply walked again.
 */
#define PATH_LEG 8
#define PATH_UNITS 16384 /* 1 MB: twice what the origins of the widest view take */
#define PATH_TABLE 32 /* origins kept each way */
#define PATH_WALK_COST 12 /* a step of walking, in cells cut */

typedef struct {
	s16 min_x, max_x, min_z, max_z; /* blocks from the origin's corner */
} PathBounds;

typedef union {
	struct {
		f64 y_scale;
		s64 width_seed; /* of a ravine */
		f32 radius;
		PathBounds own, all; /* of its legs, and with those of its two branches */
		u8 end, fork, wobbly, room, ravine;
		u8 branch; /* one of the two that a worm split into, which stands before it */
		u8 split; /* the two worms after this one are its branches */
		u8 legs;
	} worm;
	struct {
		u64 rng;
		f64 x, y, z;
		f32 yaw, pitch, yaw_rate, pitch_rate;
		PathBounds own;
		u8 step, count;
		u8 cuts; /* any of the steps does */
	} leg;
	u8 room[64];
} PathUnit;
_Static_assert(sizeof(PathUnit) == 64, "a path unit is two cache lines");

typedef struct {
	int x, z;
	u32 start; /* unit, counted on without end */
	u16 ravine, count; /* units before the ravine, and all */
	PathBounds all;
	u8 made;
} PathOrigin;

static PathOrigin path_origins[PATH_TABLE][PATH_TABLE];
static PathUnit *path_units;
static u32 path_head; /* the next unit to be written */
static u32 path_seed;
static u8 path_dimension, path_refused;

/* The origin being walked. */
static struct {
	int x, z;
	int which; /* next worm of the origin */
	u8 active, ravines, walking, branches;
	PathOrigin out;
	CarveWorm worm, branch[2];
	u32 unit; /* of the worm */
	u32 parent; /* unit of the worm that split last */
} path_walk;

static PathUnit *path_unit(u32 at) { return &path_units[at & (PATH_UNITS - 1)]; }

static const PathBounds path_nowhere = { 32767, -32768, 32767, -32768 };

static void path_widen(PathBounds *to, const PathBounds *by)
{
	if (by->min_x < to->min_x) to->min_x = by->min_x;
	if (by->max_x > to->max_x) to->max_x = by->max_x;
	if (by->min_z < to->min_z) to->min_z = by->min_z;
	if (by->max_z > to->max_z) to->max_z = by->max_z;
}

static int path_reaches(const PathBounds *bounds, int x, int z)
{
	return bounds->min_x < x + CHUNK_SIZE && bounds->max_x >= x && bounds->min_z < z + CHUNK_SIZE && bounds->max_z >= z;
}

/* Whether there is a store of paths, cleared for this world. */
static int paths_ready(void)
{
	if (!path_units) {
		if (path_refused) return 0;
		path_units = mem2_alloc(PATH_UNITS * sizeof(PathUnit));
		if (!path_units) {
			path_refused = 1;
			return 0;
		}
	} else if (path_seed == world_seed && path_dimension == world_dimension) return 1;
	memset(path_origins, 0, sizeof(path_origins));
	path_walk.active = 0;
	path_head = 0;
	path_seed = world_seed;
	path_dimension = world_dimension;
	return 1;
}

static PathOrigin *path_origin(int x, int z)
{
	PathOrigin *origin = &path_origins[x & (PATH_TABLE - 1)][z & (PATH_TABLE - 1)];
	return origin->made && origin->x == x && origin->z == z && path_head - origin->start <= PATH_UNITS ? origin : NULL;
}

/* The next worm of the origin being walked. 0 when there is none left. */
static int path_next_worm(void)
{
	JavaRandom base;
	s64 xs, zs, origin_seed;
	PathUnit *unit;
	s64 width_seed = 0;
	int branch = 0;
	if (path_walk.branches) {
		path_walk.worm = path_walk.branch[--path_walk.branches];
		branch = 1;
	} else {
		jrand_set_seed(&base, (u64)world_seed);
		xs = rand_long(&base);
		zs = rand_long(&base);
		origin_seed = carve_origin_seed(path_walk.x, path_walk.z, xs, zs);
		if (!path_walk.ravines) {
			if (!(in_nether() ? carve_nether_origin : carve_cave_origin)(path_walk.x, path_walk.z, origin_seed, path_walk.which++, &path_walk.worm)) {
				path_walk.ravines = 1;
				path_walk.out.ravine = (u16)(path_head - path_walk.out.start);
				if (in_nether() || !carve_ravine_origin(path_walk.x, path_walk.z, origin_seed, &path_walk.worm)) return 0;
				width_seed = (s64)path_walk.worm.rng;
				carve_ravine_widths(NULL, &path_walk.worm);
			}
		} else return 0;
	}
	path_walk.unit = path_head++;
	unit = path_unit(path_walk.unit);
	memset(unit, 0, sizeof(*unit));
	unit->worm.y_scale = path_walk.worm.y_scale;
	unit->worm.width_seed = width_seed;
	unit->worm.radius = path_walk.worm.radius;
	unit->worm.own = unit->worm.all = path_nowhere;
	unit->worm.end = (u8)path_walk.worm.end;
	unit->worm.fork = (u8)path_walk.worm.fork;
	unit->worm.wobbly = (u8)path_walk.worm.wobbly;
	unit->worm.room = (u8)path_walk.worm.room;
	unit->worm.ravine = (u8)path_walk.worm.ravine;
	unit->worm.branch = (u8)branch;
	path_walk.walking = 1;
	return 1;
}

/* Walks a leg of the worm. Ends the worm at its last step or its fork. */
static void path_walk_leg(int *work)
{
	CarveWorm *worm = &path_walk.worm;
	PathUnit *unit = path_unit(path_head), *head = path_unit(path_walk.unit);
	const f64 corner_x = (f64)(path_walk.x * CHUNK_SIZE), corner_z = (f64)(path_walk.z * CHUNK_SIZE);
	unit->leg.rng = worm->rng;
	unit->leg.x = worm->x;
	unit->leg.y = worm->y;
	unit->leg.z = worm->z;
	unit->leg.yaw = worm->yaw;
	unit->leg.pitch = worm->pitch;
	unit->leg.yaw_rate = worm->yaw_rate;
	unit->leg.pitch_rate = worm->pitch_rate;
	unit->leg.own = path_nowhere;
	unit->leg.step = (u8)worm->step;
	unit->leg.count = unit->leg.cuts = 0;
	while (unit->leg.count < PATH_LEG && worm->step < worm->end) {
		f64 wide, high;
		int cuts;
		*work -= PATH_WALK_COST;
		if (worm->ravine) carve_ravine_move(worm, &wide, &high, &cuts);
		else if (carve_cave_move(worm, &wide, &cuts, &path_walk.branch[1], &path_walk.branch[0]) == WORM_FORKED) {
			path_walk.branches = 2; /* the first is carved first */
			path_walk.parent = path_walk.unit;
			head->worm.split = 1;
			worm->step = worm->end;
			break;
		}
		if (cuts) {
			/* the columns of carve_box. A room of the Nether ends at its first step this side of the wider bounds in carve_cave_path_step, so those count for it. */
			const int side = (int)(worm->room && in_nether() ? wide * 2.0 + 10.0 : wide) + 3;
			const int at_x = floor_to_int((f32)(worm->x - corner_x)), at_z = floor_to_int((f32)(worm->z - corner_z));
			PathBounds step;
			step.min_x = (s16)(at_x - side);
			step.max_x = (s16)(at_x + side);
			step.min_z = (s16)(at_z - side);
			step.max_z = (s16)(at_z + side);
			path_widen(&unit->leg.own, &step);
			unit->leg.cuts = 1;
		}
		++worm->step;
		++unit->leg.count;
	}
	if (unit->leg.count) {
		path_widen(&head->worm.own, &unit->leg.own);
		++head->worm.legs;
		++path_head;
	}
	if (worm->step < worm->end) return;
	/* the worm is walked to its end */
	path_widen(&head->worm.all, &head->worm.own);
	if (head->worm.branch) path_widen(&path_unit(path_walk.parent)->worm.all, &head->worm.own);
	path_widen(&path_walk.out.all, &head->worm.own);
	path_walk.walking = 0;
}

/* Walks the paths of an origin, or first those of the one begun before, until the work is used up. */
static void path_make(int x, int z, int *work)
{
	if (!path_walk.active) {
		memset(&path_walk, 0, sizeof(path_walk));
		path_walk.active = 1;
		path_walk.x = path_walk.out.x = x;
		path_walk.z = path_walk.out.z = z;
		path_walk.out.start = path_head;
		path_walk.out.all = path_nowhere;
		path_walk.out.made = 1;
		*work -= CARVE_PLAN_COST;
	}
	while (*work > 0) {
		if (path_walk.walking) {
			path_walk_leg(work);
			continue;
		}
		*work -= CARVE_PLAN_COST;
		if (path_next_worm()) continue;
		path_walk.out.count = (u16)(path_head - path_walk.out.start);
		path_origins[path_walk.x & (PATH_TABLE - 1)][path_walk.z & (PATH_TABLE - 1)] = path_walk.out;
		path_walk.active = 0;
		return;
	}
}

/*
 * Whether a worm gives up on a chunk during a leg: carve_cave_path_step and its like end it at a cutting step too far off to come back, going by
 * squares, and a worm ended that way sometimes could have come back. So this has to be right to the step. A step is at most one block long, which
 * settles nearly every leg from where it began. 0 it does not, 1 it does before it cuts anything here, -1 the steps have to be taken.
 */
static int path_gives_up(const PathUnit *worm, const PathUnit *leg, f64 mid_x, f64 mid_z)
{
	const f32 dx = (f32)(leg->leg.x - mid_x), dz = (f32)(leg->leg.z - mid_z), reach = worm->worm.radius + 2.0f + 16.0f;
	const f32 dist = sqrtf(dx * dx + dz * dz), stray = (f32)leg->leg.count + 0.1f;
	const f32 left_most = (f32)(worm->worm.end - leg->leg.step), left_least = left_most - (f32)(leg->leg.count - 1);
	if (!leg->leg.cuts || (dist + stray) * (dist + stray) - left_least * left_least < reach * reach - 1.0f) return 0;
	if (dist > stray && (dist - stray) * (dist - stray) - left_most * left_most > reach * reach + 1.0f) return 1;
	return -1;
}

/* Takes the steps of a leg again, for a chunk. */
static int path_take_leg(WorldChunk *chunk, const PathUnit *head, const PathUnit *unit, int *work)
{
	CarveWorm worm;
	int i;
	worm.rng = unit->leg.rng;
	worm.x = unit->leg.x;
	worm.y = unit->leg.y;
	worm.z = unit->leg.z;
	worm.y_scale = head->worm.y_scale;
	worm.radius = head->worm.radius;
	worm.yaw = unit->leg.yaw;
	worm.pitch = unit->leg.pitch;
	worm.yaw_rate = unit->leg.yaw_rate;
	worm.pitch_rate = unit->leg.pitch_rate;
	worm.step = unit->leg.step;
	worm.end = head->worm.end;
	worm.fork = head->worm.fork;
	worm.wobbly = head->worm.wobbly;
	worm.room = head->worm.room;
	worm.ravine = head->worm.ravine;
	for (i = 0; i < unit->leg.count; ++i)
		if ((worm.ravine ? carve_ravine_path_step : carve_cave_path_step)(chunk, &worm, work) == WORM_DONE) return WORM_DONE;
	return WORM_MORE;
}

/* Carves what an origin's worms leave in a chunk, the caves or the ravine. Returns 0 when the work is used up before the end; the chunk keeps the place. */
static int path_carve(WorldChunk *chunk, const PathOrigin *origin, int ravine, int *work)
{
	const int x = (chunk->chunk_x - origin->x) * CHUNK_SIZE, z = (chunk->chunk_z - origin->z) * CHUNK_SIZE;
	const f64 mid_x = (f64)(chunk->chunk_x * CHUNK_SIZE + 8), mid_z = (f64)(chunk->chunk_z * CHUNK_SIZE + 8);
	const int end = ravine ? origin->count : origin->ravine;
	if (!path_reaches(&origin->all, x, z)) return 1;
	if (ravine && chunk->carve_worm < origin->ravine) chunk->carve_worm = origin->ravine;
	while (chunk->carve_worm < end) {
		const u32 at = origin->start + (u32)chunk->carve_worm;
		const PathUnit *head = path_unit(at);
		int last = -1, i;
		if (!head->worm.branch && !chunk->carve_leg) chunk->carve_lost = 0;
		if (path_reaches(&head->worm.all, x, z) && !(head->worm.branch && chunk->carve_lost)) {
			/* a branch that comes here needs its whole trunk looked at, in case the trunk ended before the fork */
			for (i = head->worm.legs - 1; last < 0 && i >= 0; --i)
				if (path_reaches(&path_unit(at + 1 + (u32)i)->leg.own, x, z)) last = i;
			if (head->worm.split) {
				const PathUnit *first = path_unit(at + 1 + head->worm.legs), *second = path_unit(at + 2 + head->worm.legs + first->worm.legs);
				if (path_reaches(&first->worm.own, x, z) || path_reaches(&second->worm.own, x, z)) last = head->worm.legs - 1;
			}
			if (ravine && !chunk->carve_leg) {
				CarveWorm widths;
				widths.rng = (u64)head->worm.width_seed;
				carve_ravine_widths(chunk, &widths);
			}
		}
		for (i = chunk->carve_leg; i <= last; ++i) {
			const PathUnit *leg = path_unit(at + 1 + (u32)i);
			const int gives_up = path_gives_up(head, leg, mid_x, mid_z);
			if (gives_up == 1) {
				if (!head->worm.branch) chunk->carve_lost = 1;
				break;
			}
			if (!gives_up && !path_reaches(&leg->leg.own, x, z)) continue;
			if (*work <= 0) {
				chunk->carve_leg = i;
				return 0;
			}
			if (path_take_leg(chunk, head, leg, work) == WORM_DONE) {
				if (!head->worm.branch) chunk->carve_lost = 1;
				break;
			}
		}
		chunk->carve_leg = 0;
		chunk->carve_worm += 1 + head->worm.legs;
	}
	return 1;
}

/* Carving visits every origin in the MAPGEN_RANGE window, caves first and then ravines. Each call goes on
 * until CARVE_WORK_BUDGET cells are used, so one call stays short however large a worm is. The state lives on the chunk, so chunks can
 * interleave. Returns 1 while origins remain. */
int carve_chunk_step(WorldChunk *chunk)
{
	const int steps = in_nether() ? CARVE_ORIGIN_COUNT : CARVE_STEP_COUNT; /* no ravines there */
	int work = CARVE_WORK_BUDGET;
	if (!chunk->carve_begun) carve_find_liquid(chunk);
	if (paths_ready()) {
		while (chunk->carve_cursor < steps && work > 0) {
			const int ravine = chunk->carve_cursor >= CARVE_ORIGIN_COUNT, index = chunk->carve_cursor - (ravine ? CARVE_ORIGIN_COUNT : 0);
			const int x = chunk->chunk_x + index / MAPGEN_SIDE - MAPGEN_RANGE, z = chunk->chunk_z + index % MAPGEN_SIDE - MAPGEN_RANGE;
			const PathOrigin *origin = path_origin(x, z);
			if (!origin) {
				path_make(x, z, &work);
				continue;
			}
			--work;
			if (!path_carve(chunk, origin, ravine, &work)) break;
			++chunk->carve_cursor;
			chunk->carve_worm = 0;
		}
		return chunk->carve_cursor < steps;
	}
	/* without room for the paths, every worm is walked for this chunk alone */
	while (chunk->carve_cursor < steps) {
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
	return chunk->carve_cursor < steps;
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

/* floor() of a number that fits an int. The library's is slow. */
static int floor_int(f64 v)
{
	const int whole = (int)v;
	return whole - (v < (f64)whole);
}

/* How far along its line each part of a vein lies and how much wider than its ends it is there, for each size of vein. */
#define VEIN_MAX 32
typedef struct {
	int size;
	f64 along[VEIN_MAX], wide[VEIN_MAX];
} VeinShape;

static const VeinShape *vein_shape(int size)
{
	static VeinShape shapes[8];
	int i, k;
	for (i = 0; i < 7 && shapes[i].size && shapes[i].size != size; ++i) {}
	if (shapes[i].size == size) return &shapes[i];
	for (k = 0; k < size; ++k) {
		f32 t = (f32)k / (f32)size;
		shapes[i].along[k] = (f64)t;
		shapes[i].wide[k] = (f64)(sinf(PI * t) + 1.0f);
	}
	shapes[i].size = size;
	return &shapes[i];
}

/* WorldGenMinable.generate: a vein is `size` overlapping ellipsoids laid along a random diagonal through the attempt point.
 * Each ellipsoid replaces its host rock only. The line is laid 8 blocks on from the attempt point, so it lands across the chunk it was tried in and
 * the next one each way; local_x and local_z are counted from the chunk being filled, and only the part inside it is written. */
static void place_vein(WorldChunk *chunk, BlockId block, BlockId host, int size, int local_x, int y, int local_z, JavaRandom *rand)
{
	/* most of a neighbour's veins never come near this chunk, and are dropped before any of the work */
	f32 reach = (f32)size * (1.0f / 8.0f + 1.0f / 16.0f) + 0.5f, mid_x = (f32)(local_x + 8), mid_z = (f32)(local_z + 8);
	f32 angle, along_x, along_z;
	const VeinShape *shape;
	if (mid_x + reach < 0.0f || mid_x - reach >= (f32)CHUNK_SIZE || mid_z + reach < 0.0f || mid_z - reach >= (f32)CHUNK_SIZE || y - size / 16 - 3 >= CHUNK_HEIGHT) return;
	angle = rand_float(rand) * PI;
	along_x = sinf(angle) * (f32)size / 8.0f;
	along_z = cosf(angle) * (f32)size / 8.0f;
	f64 x0 = (f64)((f32)(local_x + 8) + along_x);
	f64 x1 = (f64)((f32)(local_x + 8) - along_x);
	f64 z0 = (f64)((f32)(local_z + 8) + along_z);
	f64 z1 = (f64)((f32)(local_z + 8) - along_z);
	f64 y0, y1;
	int i;
	y0 = (f64)(y + jrand_next_int(rand, 3) - 2);
	y1 = (f64)(y + jrand_next_int(rand, 3) - 2);
	shape = vein_shape(size);
	for (i = 0; i < size; ++i) {
		f64 t = shape->along[i];
		f64 cx = x0 + (x1 - x0) * t;
		f64 cy = y0 + (y1 - y0) * t;
		f64 cz = z0 + (z1 - z0) * t;
		f64 spread = jrand_next_double(rand) * (f64)size / 16.0;
		f64 half = (shape->wide[i] * spread + 1.0) / 2.0;
		int min_x = floor_int(cx - half), max_x = floor_int(cx + half);
		int min_y = floor_int(cy - half), max_y = floor_int(cy + half);
		int min_z = floor_int(cz - half), max_z = floor_int(cz + half);
		f64 inside, outside;
		int kx, ky, kz;
		if (min_x < 0) min_x = 0;
		if (max_x > CHUNK_SIZE - 1) max_x = CHUNK_SIZE - 1;
		if (min_z < 0) min_z = 0;
		if (max_z > CHUNK_SIZE - 1) max_z = CHUNK_SIZE - 1;
		if (min_x > max_x || min_z > max_z) continue;
		if (min_y < 0) min_y = 0;
		if (max_y > CHUNK_HEIGHT - 1) max_y = CHUNK_HEIGHT - 1;
		/* the game divides each offset by half and asks whether their squares come to less than 1: the same without a division, but for a hair's breadth about the edge */
		inside = half * half;
		outside = inside * (1.0 + 1e-9);
		inside *= 1.0 - 1e-9;
		for (kx = min_x; kx <= max_x; ++kx) {
			const f64 dx = (f64)kx + 0.5 - cx, dx2 = dx * dx;
			if (dx2 >= outside) continue;
			for (ky = min_y; ky <= max_y; ++ky) {
				const f64 dy = (f64)ky + 0.5 - cy, dxy2 = dx2 + dy * dy;
				u8 *row = chunk->blocks[kx][ky];
				if (dxy2 >= outside) continue;
				for (kz = min_z; kz <= max_z; ++kz) {
					f64 dz, all;
					if (row[kz] != host) continue;
					dz = (f64)kz + 0.5 - cz;
					all = dxy2 + dz * dz;
					if (all >= outside) continue;
					if (all > inside) {
						const f64 nx = dx / half, ny = dy / half, nz = dz / half;
						if (!(nx * nx + ny * ny + nz * nz < 1.0)) continue;
					}
					chunk_set_block(chunk, kx, ky, kz, block);
				}
			}
		}
	}
}

/* A chunk's veins reach into it from the four chunks that try them there: itself, and the ones before it along x, z and both. */
#define ORE_SOURCES 4

/* ChunkProviderHell.populate: sixteen veins of thirteen in netherrack, at 10 to 117. */
void place_nether_quartz(WorldChunk *chunk)
{
	int source, attempt;
	for (source = 0; source < ORE_SOURCES; ++source) {
		const int back_x = source & 1, back_z = source >> 1, cx = chunk->chunk_x - back_x, cz = chunk->chunk_z - back_z;
		for (attempt = 0; attempt < 16; ++attempt) {
			JavaRandom rand;
			int x, y, z;
			jrand_set_seed(&rand, ((u64)hash3(cx, attempt, cz, 130) << 32) | (u64)hash3(cz, attempt, cx, 330));
			x = jrand_next_int(&rand, CHUNK_SIZE);
			y = jrand_next_int(&rand, 108) + 10;
			z = jrand_next_int(&rand, CHUNK_SIZE);
			place_vein(chunk, BLOCK_QUARTZ_ORE, BLOCK_NETHERRACK, 13, x - back_x * CHUNK_SIZE, y, z - back_z * CHUNK_SIZE, &rand);
		}
	}
}

/* No stone lies above this height. */
static int highest_stone(const WorldChunk *chunk)
{
	int x, y, i;
	for (y = CHUNK_HEIGHT - 1; y > 0; --y)
		for (x = 0; x < CHUNK_SIZE; ++x)
			for (i = 0; i < CHUNK_SIZE; i += 4) {
				u32 four;
				memcpy(&four, &chunk->blocks[x][y][i], 4);
				four ^= BLOCK_STONE * 0x01010101u;
				if ((four - 0x01010101u) & ~four & 0x80808080u) return y;
			}
	return 0;
}

/* One ore spec per decorate step. Each attempt has its own JavaRandom, seeded from the chunk that tries it, the attempt and the spec, so every
 * chunk a vein crosses lays the same one. Draw order per attempt: x, then y (one draw, or two for triangular), then z. */
void place_ore_spec(WorldChunk *chunk, int spec)
{
	const OreSpec *ore = &ore_specs[spec];
	int source, attempt, above;
	if (!spec) chunk->rock_top = (u8)highest_stone(chunk);
	above = chunk->rock_top + ore->size / 16 + 5; /* a vein tried from here up is in the air: it lies up to two lower and is size / 16 + 1/2 thick each way */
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
			if (y >= above) continue;
			z = jrand_next_int(&rand, CHUNK_SIZE);
			place_vein(chunk, ore->block, BLOCK_STONE, ore->size, x - back_x * CHUNK_SIZE, y, z - back_z * CHUNK_SIZE, &rand);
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
		place_vein(chunk, BLOCK_STONE_MONSTER_EGG, BLOCK_STONE, 8, x - back_x * CHUNK_SIZE, y, z - back_z * CHUNK_SIZE, &rand);
	}
}

/* The beds of water, WorldGenSand and WorldGenClay: discs of sand, clay or gravel round a spot of the bed itself (the topmost solid block, where that is
 * under water), taking the place of dirt and grass a little above and below it. The biome at the chunk's centre gives the counts. Like ore, a disc is laid
 * 8 blocks on from the chunk that tries it and reaches into the next one each way, so every chunk works out those of the four that can touch it. */
#define BED_KINDS 3

typedef struct { int x, y, z, radius; } BedDisc;

static const struct { u8 block, size, reach; } bed_kinds[BED_KINDS] = { { BLOCK_SAND, 7, 2 }, { BLOCK_CLAY, 4, 1 }, { BLOCK_GRAVEL, 6, 2 } };

static int tree_column_top(const WorldChunk *owner, int x, int z);

static int bed_count(const WorldChunk *source, int kind)
{
	const BiomeDef *rule = biome_def(source->biome[8][8]);
	return kind == 0 ? rule->sand_patches : kind == 1 ? rule->clay_patches : rule->gravel_patches;
}

/* The middle column and the size of one disc, in owner-local cells. */
static void bed_middle(const WorldChunk *owner, const WorldChunk *source, int kind, int attempt, BedDisc *d)
{
	JavaRandom rand;
	jrand_set_seed(&rand, ((u64)hash3(source->chunk_x, attempt, source->chunk_z, 400 + (u32)kind) << 32) | (u64)hash3(source->chunk_z, attempt, source->chunk_x, 410 + (u32)kind));
	d->x = (source->chunk_x - owner->chunk_x) * CHUNK_SIZE + jrand_next_int(&rand, CHUNK_SIZE) + 8;
	d->z = (source->chunk_z - owner->chunk_z) * CHUNK_SIZE + jrand_next_int(&rand, CHUNK_SIZE) + 8;
	d->radius = jrand_next_int(&rand, bed_kinds[kind].size - 2) + 2;
}

/* One disc under the sea or a river. Returns 0 when there is no water over its middle. */
static int bed_disc(const WorldChunk *owner, const WorldChunk *source, int kind, int attempt, BedDisc *d)
{
	int top;
	bed_middle(owner, source, kind, attempt, d);
	top = tree_column_top(owner, d->x, d->z);
	d->y = top + 1;
	return top >= 0 && top + 1 < SEA_LEVEL;
}

/* Lays the part of a disc that is in this chunk. */
static void bed_lay(WorldChunk *chunk, int kind, const BedDisc *d)
{
	const int reach = bed_kinds[kind].reach;
	int x, y, z;
	for (x = d->x - d->radius < 0 ? 0 : d->x - d->radius; x <= d->x + d->radius && x < CHUNK_SIZE; ++x)
		for (z = d->z - d->radius < 0 ? 0 : d->z - d->radius; z <= d->z + d->radius && z < CHUNK_SIZE; ++z) {
			if ((x - d->x) * (x - d->x) + (z - d->z) * (z - d->z) > d->radius * d->radius) continue;
			for (y = d->y - reach < 1 ? 1 : d->y - reach; y <= d->y + reach && y < CHUNK_HEIGHT; ++y) {
				int cur = chunk_block(chunk, x, y, z);
				if (cur == BLOCK_DIRT || (kind != 1 && (cur == BLOCK_GRASS || cur == BLOCK_SNOWY_GRASS))) chunk_set_block(chunk, x, y, z, bed_kinds[kind].block);
			}
		}
}

/* Runs one kind for this chunk. */
static void place_water_bed_step(WorldChunk *chunk, int kind)
{
	int from, attempt;
	for (from = 0; from < 4; ++from) {
		const WorldChunk *source = find_loaded_chunk(chunk->chunk_x - (from & 1), chunk->chunk_z - (from >> 1));
		int count;
		if (!source || !source->terrain_ready) continue;
		count = bed_count(source, kind);
		for (attempt = 0; attempt < count; ++attempt) {
			BedDisc d;
			if (bed_disc(chunk, source, kind, attempt, &d)) bed_lay(chunk, kind, &d);
		}
	}
}

/* Whether a disc took the ground at an owner-local cell. Trees ask this, as their roots go by the ground from before the discs, which is the same for every chunk. */
static int bed_covers(const WorldChunk *owner, int x, int y, int z)
{
	int cx = x >> 4, cz = z >> 4, from, kind, attempt;
	if (y > SEA_LEVEL + 1) return 0; /* the highest a disc under the water reaches */
	for (from = 0; from < 4; ++from) {
		const WorldChunk *source = find_loaded_chunk(owner->chunk_x + cx - (from & 1), owner->chunk_z + cz - (from >> 1));
		if (!source || !source->terrain_ready) continue;
		for (kind = 0; kind < BED_KINDS; ++kind)
			for (attempt = bed_count(source, kind) - 1; attempt >= 0; --attempt) {
				BedDisc d;
				if (bed_disc(owner, source, kind, attempt, &d) && abs(y - d.y) <= bed_kinds[kind].reach && (x - d.x) * (x - d.x) + (z - d.z) * (z - d.z) <= d.radius * d.radius) return 1;
			}
	}
	return 0;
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
	return block == BLOCK_TALL_GRASS || block == BLOCK_FERN || block == BLOCK_DEAD_BUSH || block == BLOCK_ROSE || block == BLOCK_DANDELION || (block >= BLOCK_BLUE_ORCHID && block <= BLOCK_OXEYE_DAISY) || block == BLOCK_RED_MUSHROOM || block == BLOCK_BROWN_MUSHROOM || block == BLOCK_SNOW_LAYER;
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
	return c && c->carve_ready && tree_is_ground(c->root_block[lx][lz]) && !bed_covers(owner, x, c->tops[lx][lz], z);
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

/*
 * The trees of land that is drawn far off, see farland.c. Where a tree stands and how it grows is drawn from the chunk's place alone, so a wood in the
 * distance is made of the trees that will be there. What is left out is what only the finished ground can tell: a neighbour, a cave or a house in the way.
 */
void far_tree_site(int chunk_x, int chunk_z, int cell, int *local_x, int *local_z)
{
	const u32 r = hash3(chunk_x, cell, chunk_z, 201);
	*local_x = (cell & 3) * 4 + (int)(r & 1);
	*local_z = (cell >> 2) * 4 + (int)((r >> 1) & 1);
}

static void far_clump(FarTree *tree, int x0, int z0, int x1, int z1, int low, int high, int nearest, int furthest)
{
	if (tree->count == FAR_CLUMP_MAX || low >= high) return;
	tree->clump[tree->count++] = (FarClump){ (s8)x0, (s8)z0, (s8)x1, (s8)z1, (u8)(low < 0 ? 0 : low), (u8)high, (u8)nearest, (u8)furthest };
}

/* Leaves r blocks out from a trunk of this width. */
static void far_ring(FarTree *tree, int r, int width, int low, int high, int nearest, int furthest)
{
	far_clump(tree, -r, -r, width + r, width + r, low, high, nearest, furthest);
}

/* The same without its corners: two boxes across each other where the detail shows it, one a little smaller further off. */
static void far_round(FarTree *tree, int x, int z, int r, int cut, int width, int low, int high, int furthest)
{
	far_clump(tree, x - r, z - r + cut, x + width + r, z + width + r - cut, low, high, 0, 1);
	far_clump(tree, x - r + cut, z - r, x + width + r - cut, z + width + r, low, high, 0, 1);
	r -= cut > 1;
	far_clump(tree, x - r, z - r, x + width + r, z + width + r, low, high, 2, furthest);
}

#define FAR_ALL 255

int far_tree_grows(int chunk_x, int chunk_z, int cell, int biome)
{
	const BiomeDef *rule = biome_def(biome);
	int tries = rule->tree_attempts;
	if (rule->tree_extra && hash3(chunk_x, 0, chunk_z, 220) % 10 == 0) ++tries;
	if (tries > TREE_CELLS) tries = TREE_CELLS;
	return ((hash3(chunk_x, cell, chunk_z, 201) >> 8) & 255) < rule->tree_chance * tries / TREE_CELLS;
}

int far_tree_at(int chunk_x, int chunk_z, int cell, int biome, int base, FarTree *tree)
{
	const BiomeDef *rule = biome_def(biome);
	const u32 r = hash3(chunk_x, cell, chunk_z, 201);
	int kind, h, a, b, i, d;
	JavaRandom rng;
	kind = pick_tree_kind(rule, (int)((((r >> 16) & 0xFFFF) * TREE_MIX_BASE) >> 16));
	if (kind == TREE_NONE || base < (kind == TREE_SWAMP ? SEA_LEVEL - 3 : SEA_LEVEL - 1) || base + TREE_MAX_HEIGHT >= CHUNK_HEIGHT) return 0;
	jrand_set_seed(&rng, ((u64)r << 32) | hash3(chunk_x, cell + 97, chunk_z, 230));
	tree->count = 0;
	tree->width = 1;
	tree->log = BLOCK_LOG;
	tree->leaves = BLOCK_LEAVES;
	/* the draws of each generator, in its order */
	switch (kind) {
	case TREE_BIRCH: case TREE_OAK: case TREE_JUNGLE:
		a = kind == TREE_JUNGLE ? 4 + jrand_next_int(&rng, 7) : kind == TREE_BIRCH ? 5 : 4;
		h = jrand_next_int(&rng, 3) + a;
		tree->trunk = (u8)(h - 3);
		far_ring(tree, 2, 1, h - 3, h - 1, 0, 1);
		far_ring(tree, 1, 1, h - 1, h + 1, 0, 1);
		far_ring(tree, 2, 1, h - 3, h, 2, FAR_ALL);
		if (kind == TREE_BIRCH) { tree->log = BLOCK_BIRCH_LOG; tree->leaves = BLOCK_BIRCH_LEAVES; }
		if (kind == TREE_JUNGLE) { tree->log = BLOCK_JUNGLE_LOG; tree->leaves = BLOCK_JUNGLE_LEAVES; }
		break;
	case TREE_SWAMP:
		h = jrand_next_int(&rng, 4) + 5;
		if (base + 1 < SEA_LEVEL && h < SEA_LEVEL + 5 - (base + 1)) h = SEA_LEVEL + 5 - (base + 1);
		tree->trunk = (u8)(h - 3);
		far_round(tree, 0, 0, 3, 1, 1, h - 3, h - 1, FAR_ALL);
		far_ring(tree, 2, 1, h - 1, h + 1, 0, 2);
		break;
	case TREE_SPRUCE: /* one layer a radius from the top down, and the last a little less */
		h = jrand_next_int(&rng, 5) + 7;
		a = h - jrand_next_int(&rng, 2) - 3;
		b = 1 + jrand_next_int(&rng, h - a + 1);
		if (b > 3) b = 3;
		tree->trunk = (u8)a;
		if (b > 1) far_ring(tree, 1, 1, h - 1, h, 0, 1);
		far_ring(tree, b, 1, a, b > 1 ? h - 1 : h, 0, 1);
		far_ring(tree, 0, 1, h, h + 1, 0, 1);
		far_ring(tree, b > 2 ? 2 : b, 1, a, h, 2, FAR_ALL);
		tree->log = BLOCK_SPRUCE_LOG;
		tree->leaves = BLOCK_SPRUCE_LEAVES;
		break;
	case TREE_TAIGA_TALL: /* tiers that each narrow upward: three steps have its outline */
		h = jrand_next_int(&rng, 4) + 6;
		a = 1 + jrand_next_int(&rng, 2);
		b = 2 + jrand_next_int(&rng, 2);
		d = (h - a) / 3;
		tree->trunk = (u8)a;
		far_ring(tree, b, 1, a, a + d, 0, 2);
		far_ring(tree, 2, 1, b > 2 ? a + d : a, h - d, 0, 1);
		far_ring(tree, 1, 1, h - d, h, 0, 2);
		far_ring(tree, 0, 1, h, h + 1, 0, 1);
		far_ring(tree, 2, 1, a + d, h - d, 2, 2);
		far_ring(tree, 2, 1, a, h - d, 3, FAR_ALL);
		far_ring(tree, 1, 1, h - d, h + 1, 3, FAR_ALL);
		tree->log = BLOCK_SPRUCE_LOG;
		tree->leaves = BLOCK_SPRUCE_LEAVES;
		break;
	case TREE_ACACIA: {
		int first, top, lean, second, begin, length;
		h = jrand_next_int(&rng, 3);
		h += jrand_next_int(&rng, 3) + 5;
		first = jrand_next_int(&rng, 4);
		top = h - jrand_next_int(&rng, 4) - 1;
		lean = 3 - jrand_next_int(&rng, 3);
		if (lean > h - top) lean = h - top;
		tree->trunk = (u8)(h - 1);
		a = tree_dir_x[first] * lean;
		b = tree_dir_z[first] * lean;
		far_round(tree, a, b, 3, 1, 1, h - 1, h, FAR_ALL);
		far_clump(tree, a - 1, b - 1, a + 2, b + 2, h, h + 1, 0, 1);
		second = jrand_next_int(&rng, 4);
		if (second != first) {
			begin = top - jrand_next_int(&rng, 2) - 1;
			length = 1 + jrand_next_int(&rng, 3);
			if (begin < 1) begin = 1;
			if (length > h - begin) length = h - begin;
			if (length > 0) {
				a = tree_dir_x[second] * length;
				b = tree_dir_z[second] * length;
				far_clump(tree, a - 2, b - 2, a + 3, b + 3, begin + length - 1, begin + length, 0, 2);
				far_clump(tree, a - 1, b - 1, a + 2, b + 2, begin + length, begin + length + 1, 0, 0);
			}
		}
		tree->log = BLOCK_ACACIA_LOG;
		tree->leaves = BLOCK_ACACIA_LEAVES;
		break;
	}
	case TREE_DARK_OAK: {
		int lean, top;
		h = jrand_next_int(&rng, 3);
		h += jrand_next_int(&rng, 2) + 6;
		d = jrand_next_int(&rng, 4);
		top = h - jrand_next_int(&rng, 4);
		lean = 2 - jrand_next_int(&rng, 3);
		if (lean > h - top) lean = h - top;
		a = tree_dir_x[d] * lean;
		b = tree_dir_z[d] * lean;
		tree->trunk = (u8)(h - 2);
		tree->width = 2;
		far_round(tree, a, b, 3, 1, 2, h - 2, h, FAR_ALL);
		far_clump(tree, a - 2, b - 2, a + 4, b + 4, h, h + 1, 0, 2);
		tree->log = BLOCK_DARK_OAK_LOG;
		tree->leaves = BLOCK_DARK_OAK_LEAVES;
		break;
	}
	case TREE_BIG_OAK: { /* a ball of leaves at the end of every branch. Those that lie in one another are left out */
		int spot[FAR_CLUMP_MAX][3], spots = 1, layers;
		h = 5 + jrand_next_int(&rng, 12);
		layers = (int)(1.382 + (h / 13.0) * (h / 13.0));
		if (layers < 1) layers = 1;
		spot[0][0] = spot[0][2] = 0;
		spot[0][1] = h - 5;
		for (a = h - 5; a >= 0; --a) {
			const double out = big_oak_layer(h, a);
			if (out < 0.0) continue;
			for (b = 0; b < layers; ++b) {
				const double away = out * (tree_rand_float(&rng) + 0.328), turn = tree_rand_float(&rng) * 2.0 * 3.14159;
				const int x = (int)floor(away * sin(turn) + 0.5), z = (int)floor(away * cos(turn) + 0.5);
				for (i = 0; i < spots; ++i)
					if (abs(spot[i][0] - x) + abs(spot[i][1] - a) + abs(spot[i][2] - z) < 4) break;
				if (i < spots || spots >= FAR_CLUMP_MAX - 4) continue;
				spot[spots][0] = x;
				spot[spots][1] = a;
				spot[spots++][2] = z;
			}
		}
		a = h;
		for (i = 0; i < spots; ++i) {
			far_clump(tree, spot[i][0] - 2, spot[i][2] - 2, spot[i][0] + 3, spot[i][2] + 3, spot[i][1], spot[i][1] + (i ? 5 : 4), 0, i < 4);
			if (spot[i][1] < a) a = spot[i][1];
		}
		far_ring(tree, 1, 1, h - 1, h, 0, 1);
		far_ring(tree, h > 9 ? 3 : 2, 1, a, h - 2, 2, FAR_ALL);
		far_ring(tree, 2, 1, h - 2, h, 2, 2);
		tree->trunk = (u8)(a > 0 ? a : 0);
		break;
	}
	case TREE_SHRUB:
		tree->trunk = 0;
		far_ring(tree, 2, 1, 0, 1, 0, 1);
		far_ring(tree, 1, 1, 1, 2, 0, 1);
		far_ring(tree, 2, 1, 0, 2, 2, 2); /* past that the ground itself is as uneven */
		tree->log = BLOCK_JUNGLE_LOG;
		break;
	case TREE_MEGA_JUNGLE:
		h = 10 + jrand_next_int(&rng, 3);
		h += jrand_next_int(&rng, 20);
		tree->trunk = (u8)(h - 2);
		tree->width = 2;
		far_round(tree, 0, 0, 5, 2, 2, h - 2, h, FAR_ALL);
		far_ring(tree, 3, 2, h, h + 1, 0, 2);
		a = h - 2 - jrand_next_int(&rng, 4);
		while (a > h / 2) {
			const double turn = tree_rand_float(&rng) * 2.0 * 3.14159;
			const int x = (int)(1.5 + cos(turn) * 4), z = (int)(1.5 + sin(turn) * 4);
			d = 1 + jrand_next_int(&rng, 2);
			far_clump(tree, x - d, z - d, x + d + 1, z + d + 1, a - d, a, 0, 2);
			far_clump(tree, x - 1, z - 1, x + 2, z + 2, a, a + 1, 0, 0);
			a -= 2 + jrand_next_int(&rng, 4);
		}
		tree->log = BLOCK_JUNGLE_LOG;
		tree->leaves = BLOCK_JUNGLE_LEAVES;
		break;
	default: /* the two mega pines: a cone three blocks out at its foot */
		h = 13 + jrand_next_int(&rng, 3);
		h += jrand_next_int(&rng, 15);
		a = jrand_next_int(&rng, 5) + (kind == TREE_MEGA_PINE_BIG ? 13 : 3);
		if (a > h - 1) a = h - 1;
		tree->trunk = (u8)(h - a);
		tree->width = 2;
		far_ring(tree, 3, 2, h - a, h - a * 6 / 7 + 1, 0, 1);
		far_ring(tree, 2, 2, h - a * 6 / 7 + 1, h - a * 4 / 7, 0, 1);
		far_ring(tree, 1, 2, h - a * 4 / 7, h - a * 2 / 7, 0, 1);
		far_ring(tree, 0, 2, h - a * 2 / 7, h + 1, 0, 1);
		far_ring(tree, 3, 2, h - a, h - a / 2, 2, FAR_ALL);
		far_ring(tree, 1, 2, h - a / 2, h + 1, 2, FAR_ALL);
		tree->log = BLOCK_SPRUCE_LOG;
		tree->leaves = BLOCK_SPRUCE_LEAVES;
		break;
	}
	return 1;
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
	/* houses and temples stand before the trees grow, and keep them off by the reach of their leaves */
	if (structure_footprint_hits(owner->chunk_x * CHUNK_SIZE + root_x, owner->chunk_z * CHUNK_SIZE + root_z, kind == TREE_BIG_OAK || kind == TREE_ACACIA || kind == TREE_DARK_OAK || kind >= TREE_MEGA_JUNGLE ? 5 : 3)) return;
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
	if (base < 0 || !mushroom_root_ground(owner, x, z) || structure_footprint_hits(owner->chunk_x * CHUNK_SIZE + x, owner->chunk_z * CHUNK_SIZE + z, 4)) return;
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
/* WorldGenBlockBlob: up to two heaps of mossy cobblestone a chunk in the mega taiga, each of three balls. */
static void place_boulders(WorldChunk *owner, const WorldChunk *source)
{
	JavaRandom rng;
	int n, i, x, y, z, bx, by, bz;
	if (source->biome[8][8] != BIOME_MEGA_TAIGA && source->biome[8][8] != BIOME_MEGA_TAIGA_HILLS) return;
	jrand_set_seed(&rng, ((u64)hash3(source->chunk_x, 0, source->chunk_z, 744) << 32) | hash3(source->chunk_z, 0, source->chunk_x, 754));
	for (n = jrand_next_int(&rng, 3); n > 0; --n) {
		x = (source->chunk_x - owner->chunk_x) * CHUNK_SIZE + jrand_next_int(&rng, CHUNK_SIZE);
		z = (source->chunk_z - owner->chunk_z) * CHUNK_SIZE + jrand_next_int(&rng, CHUNK_SIZE);
		y = tree_column_top(owner, x, z);
		if (y < SEA_LEVEL - 1 || !tree_root_ground(owner, x, z)) continue;
		++y;
		tree_begin(x, y, z);
		for (i = 0; i < 3; ++i) {
			const int rx = jrand_next_int(&rng, 2), ry = jrand_next_int(&rng, 2), rz = jrand_next_int(&rng, 2);
			const f32 reach = (rx + ry + rz) * 0.333f + 0.5f;
			for (bx = -rx; bx <= rx; ++bx)
				for (by = -ry; by <= ry; ++by)
					for (bz = -rz; bz <= rz; ++bz)
						if (bx * bx + by * by + bz * bz <= reach * reach) tree_put(owner, x + bx, y + by, z + bz, BLOCK_MOSSY_COBBLESTONE);
			x += jrand_next_int(&rng, 2) - 1;
			z += jrand_next_int(&rng, 2) - 1;
			y -= jrand_next_int(&rng, 2);
		}
		tree_flush(owner);
	}
}

static void place_tree_source(WorldChunk *owner, int index)
{
	WorldChunk *source = find_loaded_chunk(owner->chunk_x + index % 3 - 1, owner->chunk_z + index / 3 - 1);
	int cell, extra, local_x, local_z;
	u32 r;
	if (!source || !source->terrain_ready) return;
	place_boulders(owner, source);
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

/* The discs of the beds whose middle is in the lake just dug. A lake below ground, or one whose roof held, has none. */
static void lake_beds(WorldChunk *owner, int base_x, int y, int base_z)
{
	const int cx = base_x >> 4, cz = base_z >> 4;
	int kind, sx, sz, attempt, i;
	for (kind = 0; kind < BED_KINDS; ++kind)
		for (sx = cx - 1; sx <= cx + 1; ++sx)
			for (sz = cz - 1; sz <= cz + 1; ++sz) {
				const WorldChunk *source = find_loaded_chunk(owner->chunk_x + sx, owner->chunk_z + sz);
				if (!source || !source->terrain_ready) continue;
				for (attempt = bed_count(source, kind) - 1; attempt >= 0; --attempt) {
					BedDisc d;
					int k, l, top;
					bed_middle(owner, source, kind, attempt, &d);
					k = d.x - base_x;
					l = d.z - base_z;
					if ((unsigned)k >= LAKE_X || (unsigned)l >= LAKE_Z) continue;
					for (i = 0; i < 4 && !lake_filled[LAKE_INDEX(k, l, i)]; ++i) {}
					top = tree_column_top(owner, d.x, d.z);
					if (i == 4 || top < y + 3 || top > y + 7) continue;
					d.y = y + i;
					bed_lay(owner, kind, &d);
				}
			}
}

/* 1.7.10 WorldGenLakes from a source-local origin, written into owner. Cells of unloaded chunks are skipped in the tests, a documented deviation. */
static void place_lake(WorldChunk *owner, WorldChunk *source, JavaRandom *rand, u8 liquid, int x0, int y, int z0)
{
	int blobs = jrand_next_int(rand, 4) + 4;
	int b, k, l, i, dk, dl, di;
	int block, base_x, base_z;
	base_x = (source->chunk_x - owner->chunk_x) * CHUNK_SIZE + x0;
	base_z = (source->chunk_z - owner->chunk_z) * CHUNK_SIZE + z0;
	/* ChunkProviderGenerate.populate: none where a village stands */
	if (structure_village_hits(owner->chunk_x * CHUNK_SIZE + base_x, owner->chunk_z * CHUNK_SIZE + base_z, CHUNK_SIZE)) return;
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
	if (liquid == BLOCK_WATER_SOURCE) lake_beds(owner, base_x, y, base_z);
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
	/* nor any water in a desert, by the biome at the chunk's far corner */
	x = source->biome[CHUNK_SIZE - 1][CHUNK_SIZE - 1];
	if (x == BIOME_DESERT || x == BIOME_DESERT_HILLS) return;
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

/* BiomeGenBase.func_150572_a and those over it: the flower that belongs at a spot. roll is any number, evenly spread over 36. */
static f64 flower_noise(f64 x, f64 z)
{
	static PerlinNoise spread; /* the noise plains and flower forests part their flowers by, from the seed 2345 */
	if (!spread.count) {
		JavaRandom rand;
		jrand_set_seed(&rand, 2345);
		perlin_init(&spread, &rand, 1);
	}
	return perlin_point(&spread, x, z);
}

/* The parts of a plain with tulips, many flowers and little grass. */
static int plains_thick(int x, int z) { return flower_noise(x / 200.0, z / 200.0) < -0.8; }

int biome_freezes(int biome, int x, int y, int z)
{
	static PerlinNoise ripple; /* seed 1234 */
	const f32 base = biome_def(biome)->temperature;
	const int over = y + VANILLA_Y_OFFSET - 64;
	if (over <= 0 || base < 0.1f) return base < 0.15f;
	if (base - (over + 4) * 0.05f / 30.0f >= 0.15f) return 0;
	if (!ripple.count) {
		JavaRandom rand;
		jrand_set_seed(&rand, 1234);
		perlin_init(&ripple, &rand, 1);
	}
	return base - ((f32)perlin_point(&ripple, x / 8.0, z / 8.0) * 4.0f + over) * 0.05f / 30.0f < 0.15f;
}

int biome_flower(int biome, int x, int z, u32 roll)
{
	roll %= 36u;
	if (biome == BIOME_SWAMPLAND) return BLOCK_BLUE_ORCHID;
	if (biome == BIOME_PLAINS || biome == BIOME_SUNFLOWER_PLAINS || biome == BIOME_FLOWER_FOREST) {
		static const u8 kinds[9] = { BLOCK_ROSE, BLOCK_BLUE_ORCHID, BLOCK_ALLIUM, BLOCK_HOUSTONIA, BLOCK_RED_TULIP, BLOCK_ORANGE_TULIP, BLOCK_WHITE_TULIP, BLOCK_PINK_TULIP, BLOCK_OXEYE_DAISY };
		if (biome == BIOME_FLOWER_FOREST) {
			f64 at = (1.0 + flower_noise(x / 48.0, z / 48.0)) / 2.0;
			int k = (int)((at < 0.0 ? 0.0 : at > 0.9999 ? 0.9999 : at) * 9.0);
			return kinds[k == 1 ? 0 : k];
		}
		if (plains_thick(x, z)) return kinds[4 + roll % 4u];
		if (roll % 3u == 0) return BLOCK_DANDELION;
		roll = roll / 3u % 3u;
		return roll == 0 ? BLOCK_ROSE : roll == 1 ? BLOCK_HOUSTONIA : BLOCK_OXEYE_DAISY;
	}
	return roll % 3u ? BLOCK_DANDELION : BLOCK_ROSE;
}

/*
 * What grows on the ground, from BiomeDecorator and the biomes' own additions to it. Everything comes in patches: a middle somewhere in the chunk, 8 blocks on
 * from its corner, and a number of tries round it, each of which takes when the cell is free and the ground right. A patch reaches into the next chunk each way, so
 * every chunk works out those of the four that can touch it. The draws of a patch come from its own number, so all four agree on it.
 */
#define PATCH_SOURCES FAR_PLANT_SOURCES
#define PATCH_KINDS 4 /* flowers and tall plants; two halves of the grass; the rest */

typedef struct { int x, y, z, top; u32 r; } Patch;

/* Where patches go: a chunk, or a tile of distant land, of which only the ground is known. */
typedef struct {
	WorldChunk *chunk;
	FarPlants *far; /* or this */
	int chunk_x, chunk_z;
	int source_x, source_z, biome; /* the chunk whose patches they are, and its middle's biome */
	int low, high; /* no plant that wants daylight finds ground under it below the one and above the other */
} Garden;

static inline u32 patch_next(u32 *r)
{
	u32 v = *r;
	v ^= v << 13;
	v ^= v >> 17;
	v ^= v << 5;
	return *r = v;
}
static inline int patch_roll(u32 *r, int n) { return (int)(((u64)patch_next(r) * (u32)n) >> 32); }

/* A patch's middle: a column and a height, evenly drawn from zero to spare above the height map, or to twice the height map when spare is negative. */
static int patch_middle(const Garden *g, u32 salt, int spare, Patch *p)
{
	int map;
	p->r = hash3(g->source_x, (int)salt, g->source_z, 700) | 1u;
	patch_next(&p->r);
	p->x = (g->source_x - g->chunk_x) * CHUNK_SIZE + 8 + patch_roll(&p->r, CHUNK_SIZE);
	p->z = (g->source_z - g->chunk_z) * CHUNK_SIZE + 8 + patch_roll(&p->r, CHUNK_SIZE);
	p->top = g->far ? g->far->top(g->chunk_x, g->chunk_z, p->x, p->z) : tree_column_top(g->chunk, p->x, p->z);
	if (p->top < 0) return 0;
	map = (p->top + 1 > SEA_LEVEL ? p->top + 1 : SEA_LEVEL) + VANILLA_Y_OFFSET;
	p->y = patch_roll(&p->r, spare < 0 ? map * 2 : map + spare) - VANILLA_Y_OFFSET;
	return 1;
}

/* Lets a patch fall through the air on to the ground or the water. */
static void patch_fall(Patch *p)
{
	int ground = p->top > SEA_LEVEL - 1 ? p->top : SEA_LEVEL - 1;
	if (p->y > ground) p->y = ground;
}

/* The next try of a patch, as a cell of this chunk. 0 when it lands outside. */
static inline int patch_try(const Patch *p, u32 *r, int *x, int *y, int *z)
{
	u32 v = patch_next(r) >> 7;
	*x = p->x + (int)(v & 7u) - (int)(v >> 3 & 7u);
	*z = p->z + (int)(v >> 6 & 7u) - (int)(v >> 9 & 7u);
	*y = p->y + (int)(v >> 12 & 3u) - (int)(v >> 14 & 3u);
	return (unsigned)*x < CHUNK_SIZE && (unsigned)*z < CHUNK_SIZE && *y > 0 && *y < CHUNK_HEIGHT - 4;
}

/* Whether any try of a patch can land where there is ground in daylight: half of the patches of grass and most of the others lie too deep or too high. */
static int patch_reaches(const Garden *g, const Patch *p)
{
	return p->y + 3 >= g->low && p->y - 3 <= g->high && p->x > -8 && p->x < CHUNK_SIZE + 7 && p->z > -8 && p->z < CHUNK_SIZE + 7;
}

/* One plant of distant land. */
static void far_plant(FarPlants *far, int x, int y, int z, int block, int high)
{
	if (y != far->base[x][z] || far->plant[x][z] != BLOCK_AIR || !plant_ground_holds(block, far->ground[x][z])) return;
	far->plant[x][z] = (BlockId)block;
	far->tall[x][z] = (u8)high;
}

/* Tries for one plant. Grass and flowers want daylight, which below the ground there is none of. */
static void patch_scatter(const Garden *g, Patch *p, int block, int tries)
{
	WorldChunk *chunk = g->chunk;
	int x, y, z;
	if (!patch_reaches(g, p)) return;
	while (tries--) {
		if (!patch_try(p, &p->r, &x, &y, &z)) continue;
		if (g->far) {
			far_plant(g->far, x, y, z, block, 1);
			continue;
		}
		if (y < chunk->tops[x][z] || chunk_block(chunk, x, y, z) != BLOCK_AIR) continue;
		if (plant_ground_holds(block, chunk_block(chunk, x, y - 1, z))) chunk_set_block(chunk, x, y, z, (BlockId)block);
	}
}

/* WorldGenDoublePlant. */
static void patch_double(const Garden *g, u32 salt, int block)
{
	WorldChunk *chunk = g->chunk;
	Patch p;
	int tries, x, y, z;
	if (!patch_middle(g, salt, 32, &p) || !patch_reaches(g, &p)) return;
	for (tries = 0; tries < 64; ++tries) {
		if (!patch_try(&p, &p.r, &x, &y, &z)) continue;
		if (g->far) {
			far_plant(g->far, x, y, z, block, 2);
			continue;
		}
		if (y < chunk->tops[x][z] || chunk_block(chunk, x, y, z) != BLOCK_AIR || chunk_block(chunk, x, y + 1, z) != BLOCK_AIR) continue;
		if (!plant_ground_holds(block, chunk_block(chunk, x, y - 1, z))) continue;
		chunk_set_block(chunk, x, y, z, (BlockId)block);
		chunk_set_block(chunk, x, y + 1, z, (BlockId)(block + 1));
	}
}

static int garden_thick(const Garden *g) { return plains_thick(g->source_x * CHUNK_SIZE + 8, g->source_z * CHUNK_SIZE + 8); }

static void place_doubles(const Garden *g)
{
	static const u16 forest[3] = { BLOCK_LILAC, BLOCK_ROSE_BUSH, BLOCK_PEONY };
	int i, n;
	switch (g->biome) {
	case BIOME_SUNFLOWER_PLAINS: case BIOME_PLAINS:
		if (!garden_thick(g)) for (i = 0; i < 7; ++i) patch_double(g, 100 + i, BLOCK_DOUBLE_TALLGRASS);
		if (g->biome == BIOME_SUNFLOWER_PLAINS) for (i = 0; i < 10; ++i) patch_double(g, 110 + i, BLOCK_SUNFLOWER);
		break;
	case BIOME_SAVANNA: case BIOME_SAVANNA_PLATEAU:
		for (i = 0; i < 7; ++i) patch_double(g, 100 + i, BLOCK_DOUBLE_TALLGRASS);
		break;
	case BIOME_TAIGA: case BIOME_TAIGA_HILLS: case BIOME_COLD_TAIGA: case BIOME_COLD_TAIGA_HILLS: case BIOME_MEGA_TAIGA: case BIOME_MEGA_TAIGA_HILLS:
		for (i = 0; i < 7; ++i) patch_double(g, 100 + i, BLOCK_LARGE_FERN);
		break;
	case BIOME_FOREST: case BIOME_FOREST_HILLS: case BIOME_FLOWER_FOREST: case BIOME_BIRCH_FOREST: case BIOME_BIRCH_FOREST_HILLS: case BIOME_ROOFED_FOREST:
		n = (int)(hash3(g->source_x, 1, g->source_z, 784) % 5u) - 3 + (g->biome == BIOME_FLOWER_FOREST ? 2 : 0);
		for (i = 0; i < n; ++i) patch_double(g, 100 + i, forest[hash3(g->source_x, 2 + i, g->source_z, 785) % 3u]);
		break;
	default: break;
	}
}

static void place_flowers(const Garden *g)
{
	int n = biome_def(g->biome)->flower, i;
	const int wx = g->chunk_x * CHUNK_SIZE, wz = g->chunk_z * CHUNK_SIZE;
	Patch p;
	if (g->biome == BIOME_PLAINS || g->biome == BIOME_SUNFLOWER_PLAINS) n = garden_thick(g) ? 15 : 4;
	for (i = 0; i < n; ++i)
		if (patch_middle(g, 200 + i, 32, &p) && patch_reaches(g, &p)) patch_scatter(g, &p, biome_flower(g->biome, wx + p.x, wz + p.z, patch_next(&p.r) >> 8), 64);
}

static void place_grass(const Garden *g, int half)
{
	const BiomeDef *rule = biome_def(g->biome);
	int n = rule->tall_grass, i;
	Patch p;
	if (g->biome == BIOME_PLAINS || g->biome == BIOME_SUNFLOWER_PLAINS) n = garden_thick(g) ? 5 : 10;
	for (i = half; i < n; i += 2) {
		if (!patch_middle(g, 300 + i, -1, &p)) continue;
		patch_fall(&p);
		patch_scatter(g, &p, patch_roll(&p.r, 20) < rule->fern ? BLOCK_FERN : BLOCK_TALL_GRASS, 128);
	}
}

static void place_dead_bushes(const Garden *g)
{
	int i;
	Patch p;
	for (i = 0; i < biome_def(g->biome)->dead_bush; ++i)
		if (patch_middle(g, 400 + i, -1, &p)) {
			patch_fall(&p);
			patch_scatter(g, &p, BLOCK_DEAD_BUSH, 4);
		}
}

/* Mushrooms grow where the light is under 13: beneath the trees and in caves. */
static void place_mushrooms(const Garden *g, u32 salt, int block, int fall)
{
	WorldChunk *chunk = g->chunk;
	Patch p;
	int x, y, z, tries, above;
	if (!patch_middle(g, salt, -1, &p)) return;
	if (fall) p.y = p.top + 1;
	for (tries = 0; tries < 64; ++tries) {
		if (!patch_try(&p, &p.r, &x, &y, &z) || chunk_block(chunk, x, y, z) != BLOCK_AIR || !plant_ground_holds(block, chunk_block(chunk, x, y - 1, z))) continue;
		if (y > chunk->tops[x][z] && chunk_block(chunk, x, y - 1, z) != BLOCK_MYCELIUM && chunk_block(chunk, x, y - 1, z) != BLOCK_PODZOL) {
			for (above = y + 1; above < y + 24 && above < CHUNK_HEIGHT && chunk_block(chunk, x, above, z) == BLOCK_AIR; ++above) {}
			if (above == y + 24 || above == CHUNK_HEIGHT) continue; /* open sky */
		}
		chunk_set_block(chunk, x, y, z, (BlockId)block);
	}
}

static int reed_water(const WorldChunk *chunk, int x, int y, int z) { int block = tree_live(chunk, x, y, z); return is_fluid(block) && fluid_kind(block) == FLUID_WATER; }

static void place_reeds(const Garden *g, int i)
{
	WorldChunk *chunk = g->chunk;
	Patch p;
	int tries;
	if (!patch_middle(g, 500 + i, -1, &p) || p.y < SEA_LEVEL - 1 - 8 || p.y >= CHUNK_HEIGHT - 4) return;
	for (tries = 0; tries < 20; ++tries) {
		u32 v = patch_next(&p.r) >> 7;
		int x = p.x + (int)(v & 3u) - (int)(v >> 2 & 3u), z = p.z + (int)(v >> 4 & 3u) - (int)(v >> 6 & 3u), high = 2 + patch_roll(&p.r, patch_roll(&p.r, 3) + 1), ground;
		if ((unsigned)x >= CHUNK_SIZE || (unsigned)z >= CHUNK_SIZE || chunk_block(chunk, x, p.y, z) != BLOCK_AIR) continue;
		ground = chunk_block(chunk, x, p.y - 1, z);
		if (ground != BLOCK_GRASS && ground != BLOCK_DIRT && ground != BLOCK_SAND) continue;
		if (reed_water(chunk, x - 1, p.y - 1, z) || reed_water(chunk, x + 1, p.y - 1, z) || reed_water(chunk, x, p.y - 1, z - 1) || reed_water(chunk, x, p.y - 1, z + 1)) place_column(chunk, x, p.y, z, BLOCK_SUGAR_CANE, high);
	}
}

static int cactus_blocked(const WorldChunk *chunk, int x, int y, int z) { return is_solid(tree_live(chunk, x, y, z)); }

static void place_cacti(const Garden *g, int i)
{
	WorldChunk *chunk = g->chunk;
	Patch p;
	int tries, x, y, z, k;
	if (!patch_middle(g, 600 + i, -1, &p)) return;
	for (tries = 0; tries < 10; ++tries) {
		int in = patch_try(&p, &p.r, &x, &y, &z), high = 1 + patch_roll(&p.r, patch_roll(&p.r, 3) + 1);
		if (!in) continue;
		if (g->far) {
			FarPlants *far = g->far;
			if (y != far->base[x][z] || far->plant[x][z] != BLOCK_AIR || (far->ground[x][z] != BLOCK_SAND && far->ground[x][z] != BLOCK_RED_SAND)) continue;
			for (k = 0; k < high; ++k)
				if (far->top(g->chunk_x, g->chunk_z, x - 1, z) >= y + k || far->top(g->chunk_x, g->chunk_z, x + 1, z) >= y + k || far->top(g->chunk_x, g->chunk_z, x, z - 1) >= y + k || far->top(g->chunk_x, g->chunk_z, x, z + 1) >= y + k) break;
			if (!k) continue;
			far->plant[x][z] = BLOCK_CACTUS;
			far->tall[x][z] = (u8)k;
			continue;
		}
		if (chunk_block(chunk, x, y, z) != BLOCK_AIR) continue;
		for (k = 0; k < high; ++k) {
			int ground = chunk_block(chunk, x, y + k - 1, z);
			if (ground != BLOCK_SAND && ground != BLOCK_RED_SAND && ground != BLOCK_CACTUS) break;
			if (chunk_block(chunk, x, y + k, z) != BLOCK_AIR || cactus_blocked(chunk, x - 1, y + k, z) || cactus_blocked(chunk, x + 1, y + k, z) || cactus_blocked(chunk, x, y + k, z - 1) || cactus_blocked(chunk, x, y + k, z + 1)) break;
			chunk_set_block(chunk, x, y + k, z, BLOCK_CACTUS);
		}
	}
}

/* Pumpkins and melons lie on grass alone. */
static void place_gourds(const Garden *g, u32 salt, int block)
{
	WorldChunk *chunk = g->chunk;
	Patch p;
	int tries, x, y, z;
	if (!patch_middle(g, salt, -1, &p)) return;
	for (tries = 0; tries < 64; ++tries)
		if (patch_try(&p, &p.r, &x, &y, &z) && chunk_block(chunk, x, y, z) == BLOCK_AIR && chunk_block(chunk, x, y - 1, z) == BLOCK_GRASS) chunk_set_block(chunk, x, y, z, (BlockId)block);
}

static void place_rest(const Garden *g)
{
	WorldChunk *chunk = g->chunk;
	const BiomeDef *rule = biome_def(g->biome);
	Patch p;
	int i, tries, x, y, z;
	place_dead_bushes(g);
	for (i = 0; i < rule->lily_pad; ++i) {
		if (!patch_middle(g, 430 + i, -1, &p)) continue;
		patch_fall(&p);
		if (p.y == SEA_LEVEL - 1) ++p.y; /* it stops in the air over the water */
		for (tries = 0; tries < 10; ++tries)
			if (patch_try(&p, &p.r, &x, &y, &z) && chunk_block(chunk, x, y, z) == BLOCK_AIR && chunk_block(chunk, x, y - 1, z) == BLOCK_WATER_SOURCE) chunk_set_block(chunk, x, y, z, BLOCK_LILY_PAD);
	}
	for (i = 0; i <= rule->mushroom_patches; ++i) { /* one more for every chunk, which may lie at any height */
		u32 r = hash3(g->source_x, i, g->source_z, 720);
		if ((r & 3u) == 0) place_mushrooms(g, 450 + i, BLOCK_BROWN_MUSHROOM, i < rule->mushroom_patches);
		if ((r >> 8 & 7u) == 0) place_mushrooms(g, 470 + i, BLOCK_RED_MUSHROOM, 0);
	}
	for (i = 0; i < rule->reeds + 10; ++i) place_reeds(g, i);
	if (hash3(g->source_x, 0, g->source_z, 730) % 32u == 0) place_gourds(g, 490, BLOCK_PUMPKIN);
	for (i = 0; i < rule->cactus; ++i) place_cacti(g, i);
	if (rule->melon) place_gourds(g, 491, BLOCK_MELON);
}

static void place_patches(WorldChunk *chunk, int step)
{
	const WorldChunk *source = find_loaded_chunk(chunk->chunk_x - (step & 1), chunk->chunk_z - (step >> 1 & 1));
	Garden g = { chunk, NULL, chunk->chunk_x, chunk->chunk_z, 0, 0, 0, CHUNK_HEIGHT, 0 };
	int x, z;
	if (!source || !source->terrain_ready) return;
	g.source_x = source->chunk_x;
	g.source_z = source->chunk_z;
	g.biome = source->biome[8][8];
	for (x = 0; x < CHUNK_SIZE; ++x)
		for (z = 0; z < CHUNK_SIZE; ++z) {
			if (chunk->tops[x][z] < g.low) g.low = chunk->tops[x][z];
			if (chunk->tops[x][z] >= g.high) g.high = chunk->tops[x][z] + 1;
		}
	switch (step / PATCH_SOURCES) {
	case 0:
		place_doubles(&g);
		place_flowers(&g);
		break;
	case 1: place_grass(&g, 0); break;
	case 2: place_grass(&g, 1); break;
	default: place_rest(&g); break;
	}
}

void far_plants(FarPlants *far)
{
	Garden g = { NULL, far, far->chunk_x, far->chunk_z, 0, 0, 0, CHUNK_HEIGHT, 0 };
	int step, i, x, z;
	for (x = 0; x < CHUNK_SIZE; ++x)
		for (z = 0; z < CHUNK_SIZE; ++z) {
			if (!far->base[x][z]) continue;
			if (far->base[x][z] < g.low) g.low = far->base[x][z];
			if (far->base[x][z] > g.high) g.high = far->base[x][z];
		}
	/* in the order the steps of a chunk go */
	for (step = 0; step < PATCH_SOURCES * PATCH_KINDS; ++step) {
		g.source_x = far->chunk_x - (step & 1);
		g.source_z = far->chunk_z - (step >> 1 & 1);
		g.biome = far->biome[step & (PATCH_SOURCES - 1)];
		switch (step / PATCH_SOURCES) {
		case 0:
			place_doubles(&g);
			place_flowers(&g);
			break;
		case 1: place_grass(&g, 0); break;
		case 2: place_grass(&g, 1); break;
		default:
			place_dead_bushes(&g);
			for (i = 0; i < biome_def(g.biome)->cactus; ++i) place_cacti(&g, i);
			break;
		}
	}
}

/* The snow that lies on the land and the ice on its lakes where it is cold enough, which high ground is in some milder biomes too. */
static void place_snow(WorldChunk *chunk)
{
	int x, z, y;
	for (x = 0; x < CHUNK_SIZE; ++x)
		for (z = 0; z < CHUNK_SIZE; ++z) {
			int below, top = chunk->tops[x][z];
			if (biome_def(chunk->biome[x][z])->temperature >= 0.3f) continue; /* too mild at any height the land has */
			for (y = top + 40 < CHUNK_HEIGHT - 2 ? top + 40 : CHUNK_HEIGHT - 2; y > top - 8 && y > 0 && chunk_block(chunk, x, y, z) == BLOCK_AIR; --y) {}
			below = chunk_block(chunk, x, y, z);
			if (y < SEA_LEVEL - 1 || !biome_freezes(chunk->biome[x][z], chunk->chunk_x * CHUNK_SIZE + x, y + 1, chunk->chunk_z * CHUNK_SIZE + z)) continue;
			if (below == BLOCK_WATER_SOURCE) chunk_set_block(chunk, x, y, z, BLOCK_ICE);
			if (!(is_opaque(below) || is_leaves(below)) || below == BLOCK_ICE || below == BLOCK_PACKED_ICE) continue;
			chunk_set_block(chunk, x, y + 1, z, BLOCK_SNOW_LAYER);
			if (below == BLOCK_GRASS) chunk_set_block(chunk, x, y, z, BLOCK_SNOWY_GRASS);
		}
}


/*
 * Decorate steps: mineshafts and strongholds, which 1.7.10 builds before its lakes, eight lake sub-steps (water then lava, one per source chunk in the 2x2) first, then one per ore spec, three water bed steps (sand, clay, gravel), nine ice sub-steps and nine tree sub-steps (one per source chunk in the 3x3, trees then big mushrooms), one reed step, one mushroom step, one plant row per local x, the other structure steps, then block edits.
 * Ore and plant steps write only inside their own chunk. Tree steps write only the owner's cells, from trees and big mushrooms rooted in any source chunk.
 */
#define DECORATE_LAKE_STEP STRUCTURE_UNDER_STEPS
#define DECORATE_LAKE_STEPS (2 * LAKE_SOURCE_COUNT)
#define DECORATE_ORE_STEP (DECORATE_LAKE_STEP + DECORATE_LAKE_STEPS)
#define DECORATE_ORE_STEPS (ORE_SPEC_COUNT + ORE_SOURCES)
#define DECORATE_BED_STEP (DECORATE_ORE_STEP + DECORATE_ORE_STEPS)
#define DECORATE_BED_STEPS BED_KINDS
#define DECORATE_ICE_STEP (DECORATE_BED_STEP + DECORATE_BED_STEPS)
#define DECORATE_ICE_STEPS 9
#define DECORATE_TREE_STEP (DECORATE_ICE_STEP + DECORATE_ICE_STEPS)
#define DECORATE_TREE_STEPS 9
#define DECORATE_PLANT_STEP (DECORATE_TREE_STEP + DECORATE_TREE_STEPS)
#define DECORATE_SNOW_STEP (DECORATE_PLANT_STEP + PATCH_SOURCES * PATCH_KINDS)
#define DECORATE_STRUCTURE_STEP (DECORATE_SNOW_STEP + 1)
#define DECORATE_EDIT_STEP (DECORATE_STRUCTURE_STEP + STRUCTURE_STEPS - STRUCTURE_UNDER_STEPS)
#define DECORATE_STEP_COUNT (DECORATE_EDIT_STEP + 1)

/* Name of the step decorate or its replay runs next, for the debug overlay. */
const char *decorate_step_name(const WorldChunk *chunk)
{
	static const char *const structures[STRUCTURE_STEPS] = { "DECO MINESHAFT", "DECO STRONGHOLD", "DECO VILLAGE", "DECO TEMPLE", "DECO DUNGEON", "DECO WELL" };
	int step = chunk->decorate_cursor;
	if (chunk->data_ready) return chunk->retree_cursor < 9 ? "REPLAY TREES" : chunk->retree_cursor == 9 ? "REPLAY BUILDINGS" : "REPLAY EDITS";
	if (step < DECORATE_LAKE_STEP) return structures[step];
	if (step < DECORATE_ORE_STEP) return "DECO LAKE";
	if (step < DECORATE_BED_STEP) return "DECO ORE";
	if (step < DECORATE_ICE_STEP) return "DECO WATER BED";
	if (step < DECORATE_TREE_STEP) return "DECO ICE";
	if (step < DECORATE_PLANT_STEP) return "DECO TREES";
	if (step < DECORATE_STRUCTURE_STEP) return "DECO PLANTS";
	if (step < DECORATE_EDIT_STEP) return structures[STRUCTURE_UNDER_STEPS + step - DECORATE_STRUCTURE_STEP];
	return "DECO EDITS";
}

/* Runs one decorate step, or a part of a structure step. Returns 1 while steps remain. */
int decorate_chunk_step(WorldChunk *chunk)
{
	int step = chunk->decorate_cursor;

	if (step < DECORATE_LAKE_STEP) {
		/* before the lakes: a piece that touches water or lava is left out, which would cut the rooms beyond it off */
		if (structure_step(chunk, step)) return 1;
	} else if (step < DECORATE_ORE_STEP) {
		int lake = step - DECORATE_LAKE_STEP;
		if (structure_footprint_step(chunk)) return 1;
		if (lake < LAKE_SOURCE_COUNT) place_water_lake_source(chunk, lake);
		else place_lava_lake_source(chunk, lake - LAKE_SOURCE_COUNT);
	} else if (step < DECORATE_BED_STEP) {
		if (step - DECORATE_ORE_STEP < ORE_SPEC_COUNT) place_ore_spec(chunk, step - DECORATE_ORE_STEP);
		else place_hills(chunk, step - DECORATE_ORE_STEP - ORE_SPEC_COUNT);
	} else if (step < DECORATE_ICE_STEP) {
		place_water_bed_step(chunk, step - DECORATE_BED_STEP);
	} else if (step < DECORATE_TREE_STEP) {
		place_ice_source(chunk, step - DECORATE_ICE_STEP);
	} else if (step < DECORATE_PLANT_STEP) {
		if (structure_footprint_step(chunk)) return 1;
		place_tree_source(chunk, step - DECORATE_TREE_STEP);
	} else if (step < DECORATE_SNOW_STEP) {
		place_patches(chunk, step - DECORATE_PLANT_STEP);
	} else if (step == DECORATE_SNOW_STEP) {
		place_snow(chunk);
	} else if (step < DECORATE_EDIT_STEP) {
		if (structure_step(chunk, STRUCTURE_UNDER_STEPS + step - DECORATE_STRUCTURE_STEP)) return 1;
	} else {
		if (structure_footprint_step(chunk)) return 1;
		structure_tidy_plants(chunk);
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
		/* before anything in the chunk changes, so that its blocks are whole again soon after */
		if (structure_surface_prepare(chunk)) return 1;
		chunk_tree_neighbourhood_ready(chunk);
		chunk->tree_level = chunk->tree_gate_level;
		tree_changed_slices = 0;
		tree_changed_border = 0;
	}
	if (step < 9) {
		if (structure_footprint_step(chunk)) return 1;
		place_tree_source(chunk, step);
	} else if (step == 9) structure_surface_replay(chunk);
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

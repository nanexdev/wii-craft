#include "weather.h"
#include "lighting.h"
#include "blocks.h"
#include "state.h"
#include "world.h"

/* Light multiplier per face so the arm, held block and dropped items read as 3D. */
const f32 face_shades[6] = { 1.0f, 0.5f, 0.8f, 0.6f, 0.6f, 0.7f };

GXColor shade_colour(GXColor light, f32 shade, u32 rgb)
{
	GXColor colour;
	colour.r = (u8)(light.r * shade * ((rgb >> 16) & 0xFF) / 255.0f);
	colour.g = (u8)(light.g * shade * ((rgb >> 8) & 0xFF) / 255.0f);
	colour.b = (u8)(light.b * shade * (rgb & 0xFF) / 255.0f);
	colour.a = light.a; /* block light, read by the lit TEV stages */
	return colour;
}

int block_emission(int block)
{
	return block_def(block)->emission;
}

static int is_water_block(int block) { return is_fluid(block) && fluid_kind(block) == FLUID_WATER; }

/* dir is the step taken from the lit cell, index 1 is straight down. target is the cell being lit. */
static int light_spread(int channel, int level, int dir, int target)
{
	if (channel == LIGHT_SKY && dir == 1 && level == 15 && !is_water_block(target)) return 15;
	return level - 1;
}

static int chunk_light(const WorldChunk *chunk, int channel, int local_x, int y, int local_z)
{
	u8 packed = chunk->light[local_x][y][local_z];
	return channel == LIGHT_SKY ? packed >> 4 : packed & 15;
}

/* Returns -1 when the chunk is not loaded. Above the world is open sky. */
int light_level_at(int channel, int world_x, int y, int world_z)
{
	WorldChunk *chunk;
	if (y < 0) return 0;
	if (y >= CHUNK_HEIGHT) return channel == LIGHT_SKY ? 15 : 0;
	chunk = find_chunk(chunk_coordinate(world_x), chunk_coordinate(world_z));
	if (!chunk) return -1;
	return chunk_light(chunk, channel, world_x - chunk->chunk_x * CHUNK_SIZE, y, world_z - chunk->chunk_z * CHUNK_SIZE);
}

u8 light_curve_lut[16];

/* Brightness curve: level 0-15 to 0-255. Steeper near zero, lifted to LIGHT_MIN_BRIGHTNESS at level 0, then raised by the brightness setting. */
void update_light_curve(void)
{
	int level;
	f32 lift = fullbright ? FULLBRIGHT_LIFT : (f32)brightness_level * BRIGHTNESS_LIFT_STEP;
	for (level = 0; level < 16; ++level) {
		f32 x = (f32)level / 15.0f;
		f32 v = LIGHT_MIN_BRIGHTNESS + (1.0f - LIGHT_MIN_BRIGHTNESS) * (x / (4.0f - 3.0f * x));
		v += (1.0f - v) * lift;
		light_curve_lut[level] = (u8)(v * 255.0f + 0.5f);
	}
}

u8 light_curve(int level)
{
	return light_curve_lut[level];
}

/* Light for a face is sampled from the air cell in front of it. rgb = sky curve, a = block curve. */
GXColor light_color_at(int world_x, int y, int world_z)
{
	int sky = light_level_at(LIGHT_SKY, world_x, y, world_z);
	int block = light_level_at(LIGHT_BLOCK, world_x, y, world_z);
	u8 sky_curve = light_curve(sky < 0 ? 0 : sky);
	GXColor light;
	light.r = sky_curve;
	light.g = sky_curve;
	light.b = sky_curve;
	light.a = light_curve(block < 0 ? 0 : block);
	return light;
}

u64 day_epoch;

int sky_subtracted(void)
{
	f32 turn = day_phase() - 0.25f, angle, dim;
	if (turn < 0.0f) turn += 1.0f;
	angle = turn + (1.0f - (cosf(turn * PI) + 1.0f) * 0.5f - turn) / 3.0f;
	dim = 1.0f - (cosf(angle * 2.0f * PI) * 2.0f + 0.5f);
	dim = 1.0f - (dim < 0.0f ? 0.0f : dim > 1.0f ? 1.0f : dim);
	dim *= (1.0f - weather_rain() * 5.0f / 16.0f) * (1.0f - weather_thunder() * 5.0f / 16.0f);
	return (int)((1.0f - dim) * 11.0f);
}

f32 frame_sun_dir[3];

/* Time of day in [0, 1) counted from game start: 0 dawn, 0.25 noon, 0.5 dusk, 0.75 midnight. */
f32 day_phase(void)
{
	u64 ms = ticks_to_millisecs(diff_ticks(day_epoch, gettime())) % DAY_LENGTH_MS;
	return (f32)ms / (f32)DAY_LENGTH_MS;
}

/* Brightness follows the sun's height. Below the horizon it stays at DAYLIGHT_NIGHT. */
f32 daylight_level(f32 phase)
{
	f32 elevation = sinf(2.0f * PI * phase);
	f32 t = (elevation + 0.15f) / 0.3f;
	if (t < 0.0f) t = 0.0f;
	if (t > 1.0f) t = 1.0f;
	return DAYLIGHT_NIGHT + (1.0f - DAYLIGHT_NIGHT) * (t * t * (3.0f - 2.0f * t));
}

GXColor scale_color(GXColor color, f32 scale)
{
	GXColor out = color;
	out.r = (u8)(color.r * scale + 0.5f);
	out.g = (u8)(color.g * scale + 0.5f);
	out.b = (u8)(color.b * scale + 0.5f);
	return out;
}

/* Sets this frame's daylight, sky colour and sun direction. The sun rises at +x and sets at -x. */
void update_daylight(void)
{
	f32 phase = day_phase();
	f32 angle = 2.0f * PI * phase;
	f32 daylight = daylight_level(phase);
	f32 length;
	/* World.getSunBrightness: rain and thunder each take off five sixteenths */
	f32 rain = weather_rain(), storm = weather_thunder();
	f32 wet = daylight * (1.0f - rain * 5.0f / 16.0f) * (1.0f - storm * 5.0f / 16.0f);
	u8 k = (u8)(wet * 255.0f + 0.5f);
	frame_daylight_color = (GXColor){ k, k, k, 255 };
	frame_sky_color = scale_color(SKY_COLOR, daylight);
	/* World.getSkyColor: toward grey in rain, and darker grey in a storm */
	if (rain > 0.0f) {
		f32 grey = ((f32)frame_sky_color.r * 0.3f + (f32)frame_sky_color.g * 0.59f + (f32)frame_sky_color.b * 0.11f), mix = rain * 0.75f, shade = 0.6f - storm * 0.4f;
		frame_sky_color.r = (u8)((f32)frame_sky_color.r * (1.0f - mix) + grey * shade * mix);
		frame_sky_color.g = (u8)((f32)frame_sky_color.g * (1.0f - mix) + grey * shade * mix);
		frame_sky_color.b = (u8)((f32)frame_sky_color.b * (1.0f - mix) + grey * shade * mix);
	}
	if (weather_flash() > 0.0f) {
		frame_sky_color = (GXColor){ 210, 215, 255, frame_sky_color.a };
		frame_daylight_color = (GXColor){ 255, 255, 255, 255 };
	}
	frame_water_fog_color = scale_color(WATER_FOG_COLOR, daylight);
	frame_sun_dir[0] = cosf(angle);
	frame_sun_dir[1] = sinf(angle);
	frame_sun_dir[2] = 0.0f;
	length = sqrtf(frame_sun_dir[0] * frame_sun_dir[0] + frame_sun_dir[1] * frame_sun_dir[1] + frame_sun_dir[2] * frame_sun_dir[2]);
	frame_sun_dir[0] /= length;
	frame_sun_dir[1] /= length;
	frame_sun_dir[2] /= length;
}

/* The eye inside water or lava switches the whole frame to short fog. */
void update_eye_fluid(void)
{
	int eye = block_at(floor_to_int(player_x), floor_to_int(player_y), floor_to_int(player_z));
	frame_underwater = is_fluid(eye) && fluid_kind(eye) == FLUID_WATER;
	frame_in_lava = is_fluid(eye) && fluid_kind(eye) == FLUID_LAVA;
}

/* Water corners and smooth lighting read one cell away, so every slice in the 3x3 area around a change is rebuilt. */
static int light_initializing;

static void mark_neighbourhood_dirty_mode(int world_x, int world_z, int defer)
{
	int dx, dz;
	for (dx = -1; dx <= 1; ++dx)
		for (dz = -1; dz <= 1; ++dz) {
			int x = world_x + dx, z = world_z + dz;
			WorldChunk *chunk = find_chunk(chunk_coordinate(x), chunk_coordinate(z));
			if (chunk) mark_chunk_slices(chunk, 1u << (x - chunk->chunk_x * CHUNK_SIZE), defer);
		}
}

void mark_neighbourhood_dirty(int world_x, int world_z)
{
	mark_neighbourhood_dirty_mode(world_x, world_z, 0);
}

static void light_write(WorldChunk *chunk, int channel, int local_x, int y, int local_z, int level)
{
	u8 *cell = &chunk->light[local_x][y][local_z];
	if (channel == LIGHT_SKY) *cell = (u8)((*cell & 0x0F) | (level << 4));
	else *cell = (u8)((*cell & 0xF0) | level);
}

/* Slice marks depend only on the column, not on y. Interior columns reach their own slice and the two beside it. */
static void light_mark_column(WorldChunk *chunk, int world_x, int world_z)
{
	int local_x = world_x - chunk->chunk_x * CHUNK_SIZE;
	int local_z = world_z - chunk->chunk_z * CHUNK_SIZE;
	if (local_x > 0 && local_x < CHUNK_SIZE - 1 && local_z > 0 && local_z < CHUNK_SIZE - 1) mark_chunk_slices(chunk, 7u << (local_x - 1), light_initializing);
	else mark_neighbourhood_dirty_mode(world_x, world_z, light_initializing);
}

static void light_store(WorldChunk *chunk, int channel, int world_x, int y, int world_z, int level)
{
	light_write(chunk, channel, world_x - chunk->chunk_x * CHUNK_SIZE, y, world_z - chunk->chunk_z * CHUNK_SIZE, level);
	light_mark_column(chunk, world_x, world_z);
}

static void light_push(LightQueue *queue, int channel, int x, int y, int z, int level)
{
	LightNode *node;
	if (queue->count == LIGHT_QUEUE_SIZE) return;
	node = &queue->nodes[(queue->head + queue->count) % LIGHT_QUEUE_SIZE];
	node->x = x;
	node->y = (u8)y;
	node->z = z;
	node->level = (u8)level;
	node->channel = (u8)channel;
	++queue->count;
}

static int light_pop(LightQueue *queue, LightNode *out)
{
	if (!queue->count) return 0;
	*out = queue->nodes[queue->head];
	queue->head = (queue->head + 1) % LIGHT_QUEUE_SIZE;
	--queue->count;
	return 1;
}

/* Chunk holding cell (x, z). Cells inside home skip the grid lookup. home must come from find_chunk, so it is data_ready. */
static WorldChunk *chunk_for_cell(WorldChunk *home, int x, int z)
{
	if (home) {
		int lx = x - home->chunk_x * CHUNK_SIZE, lz = z - home->chunk_z * CHUNK_SIZE;
		if (lx >= 0 && lx < CHUNK_SIZE && lz >= 0 && lz < CHUNK_SIZE) return home;
	}
	return find_chunk(chunk_coordinate(x), chunk_coordinate(z));
}

/* Breadth-first spread from queued cells. Each cell is only written when the new level is brighter. max_nodes 0 spreads all. */
static int light_flood(u32 max_nodes)
{
	LightNode node;
	u32 spread = 0;
	while ((!max_nodes || spread < max_nodes) && light_pop(&light_add_queue, &node)) {
		WorldChunk *home = find_chunk(chunk_coordinate(node.x), chunk_coordinate(node.z));
		int level = (home && node.y >= 0 && node.y < CHUNK_HEIGHT)
			? chunk_light(home, node.channel, node.x - home->chunk_x * CHUNK_SIZE, node.y, node.z - home->chunk_z * CHUNK_SIZE)
			: light_level_at(node.channel, node.x, node.y, node.z);
		int dir;
		++spread;
		if (level <= 1) continue;
		for (dir = 0; dir < 6; ++dir) {
			int x = node.x + neighbour_offsets[dir][0];
			int y = node.y + neighbour_offsets[dir][1];
			int z = node.z + neighbour_offsets[dir][2];
			WorldChunk *chunk;
			int local_x, local_z, next, target;
			if (y < 0 || y >= CHUNK_HEIGHT) continue;
			chunk = chunk_for_cell(home, x, z);
			if (!chunk) continue;
			local_x = x - chunk->chunk_x * CHUNK_SIZE;
			local_z = z - chunk->chunk_z * CHUNK_SIZE;
			target = chunk_block(chunk, local_x, y, local_z);
			if (!light_passable(target)) continue;
			next = light_spread(node.channel, level, dir, target);
			if (next <= chunk_light(chunk, node.channel, local_x, y, local_z)) continue;
			light_store(chunk, node.channel, x, y, z, next);
			light_push(&light_add_queue, node.channel, x, y, z, next);
		}
	}
	return light_add_queue.count > 0;
}

/*
 * Called after a block changes. Clears light that came through the cell, then refills the cell from its brightest
 * neighbour or its own emission and floods outwards again. Dark neighbours that depended on the old light are cleared.
 */
void light_relight_cell(int channel, int world_x, int y, int world_z)
{
	WorldChunk *chunk = find_chunk(chunk_coordinate(world_x), chunk_coordinate(world_z));
	int local_x, local_z, old, derived = 0, dir, block;
	LightNode node;
	if (!chunk || y < 0 || y >= CHUNK_HEIGHT) return;
	local_x = world_x - chunk->chunk_x * CHUNK_SIZE;
	local_z = world_z - chunk->chunk_z * CHUNK_SIZE;
	old = chunk_light(chunk, channel, local_x, y, local_z);
	if (old) {
		light_store(chunk, channel, world_x, y, world_z, 0);
		light_push(&light_remove_queue, channel, world_x, y, world_z, old);
	}
	while (light_pop(&light_remove_queue, &node)) {
		for (dir = 0; dir < 6; ++dir) {
			int x = node.x + neighbour_offsets[dir][0];
			int ny = node.y + neighbour_offsets[dir][1];
			int z = node.z + neighbour_offsets[dir][2];
			WorldChunk *neighbour;
			int nl, cand;
			if (ny < 0 || ny >= CHUNK_HEIGHT) continue;
			neighbour = chunk_for_cell(chunk, x, z);
			if (!neighbour) continue;
			nl = chunk_light(neighbour, channel, x - neighbour->chunk_x * CHUNK_SIZE, ny, z - neighbour->chunk_z * CHUNK_SIZE);
			if (!nl) continue;
			cand = light_spread(channel, node.level, dir, chunk_block(neighbour, x - neighbour->chunk_x * CHUNK_SIZE, ny, z - neighbour->chunk_z * CHUNK_SIZE));
			if (nl <= cand) {
				light_store(neighbour, channel, x, ny, z, 0);
				light_push(&light_remove_queue, channel, x, ny, z, nl);
			} else {
				/* Brighter than the removed light, so it is a source for the refill. */
				light_push(&light_add_queue, channel, x, ny, z, nl);
			}
		}
	}
	/* An emitter lights its own cell even when solid. Light from neighbours only enters passable cells. */
	block = chunk_block(chunk, local_x, y, local_z);
	derived = channel == LIGHT_BLOCK ? block_emission(block) : 0;
	if (light_passable(block)) {
		for (dir = 0; dir < 6; ++dir) {
			int nl = light_level_at(channel, world_x + neighbour_offsets[dir][0], y + neighbour_offsets[dir][1], world_z + neighbour_offsets[dir][2]);
			int cand;
			if (nl <= 0) continue;
			/* dir ^ 1 is the step from the neighbour back into this cell. */
			cand = light_spread(channel, nl, dir ^ 1, block);
			if (cand > derived) derived = cand;
		}
	}
	if (derived > 0) {
		light_store(chunk, channel, world_x, y, world_z, derived);
		light_push(&light_add_queue, channel, world_x, y, world_z, derived);
	}
	light_flood(0);
}

/* True when light at this level would brighten a neighbour, so the cell is worth queueing. edges are the chunks west, east, north and south of chunk, NULL while not loaded. */
static int light_feeds_neighbour(WorldChunk *chunk, WorldChunk *const edges[4], int channel, int local_x, int y, int local_z, int level)
{
	int dir;
	for (dir = 0; dir < 6; ++dir) {
		int lx = local_x + neighbour_offsets[dir][0];
		int ny = y + neighbour_offsets[dir][1];
		int lz = local_z + neighbour_offsets[dir][2];
		WorldChunk *target_chunk = chunk;
		int target;
		if (ny < 0 || ny >= CHUNK_HEIGHT) continue;
		if (lx < 0 || lx >= CHUNK_SIZE || lz < 0 || lz >= CHUNK_SIZE) {
			target_chunk = edges[lx < 0 ? 0 : lx >= CHUNK_SIZE ? 1 : lz < 0 ? 2 : 3];
			if (!target_chunk) continue;
			lx &= CHUNK_SIZE - 1;
			lz &= CHUNK_SIZE - 1;
		}
		target = chunk_block(target_chunk, lx, ny, lz);
		if (!light_passable(target)) continue;
		if (light_spread(channel, level, dir, target) > chunk_light(target_chunk, channel, lx, ny, lz)) return 1;
	}
	return 0;
}

/* light_feeds_neighbour for a cell with all six neighbours in its chunk, for both channels at once. Bit 0: sky light, bit 1: block light. */
static u32 light_feeds_inside(const u8 *light, const u8 *block)
{
	/* neighbour_offsets order */
	static const s16 stride[6] = { CHUNK_SIZE, -CHUNK_SIZE, 1, -1, -CHUNK_HEIGHT * CHUNK_SIZE, CHUNK_HEIGHT * CHUNK_SIZE };
	const int sky = *light >> 4, lamp = *light & 15;
	u32 feeds = 0;
	int dir;
	for (dir = 0; dir < 6; ++dir) {
		const int cell = block[stride[dir]], target = cell < CELL_FIXED ? cell : cell_block(cell), there = light[stride[dir]];
		if (sky - 1 <= there >> 4 && lamp - 1 <= (there & 15) && !(dir == 1 && sky == 15)) continue; /* already as bright, passable or not */
		if (!light_passable(target)) continue;
		if (sky > 1 && light_spread(LIGHT_SKY, sky, dir, target) > there >> 4) feeds |= 1u;
		if (lamp > 1 && lamp - 1 > (there & 15)) feeds |= 2u;
	}
	return feeds;
}

static void light_resolve_edges(const WorldChunk *chunk, WorldChunk *edges[4])
{
	edges[0] = find_chunk(chunk->chunk_x - 1, chunk->chunk_z);
	edges[1] = find_chunk(chunk->chunk_x + 1, chunk->chunk_z);
	edges[2] = find_chunk(chunk->chunk_x, chunk->chunk_z - 1);
	edges[3] = find_chunk(chunk->chunk_x, chunk->chunk_z + 1);
}

/* Chunk lighting runs in bounded steps so no single step scales with the whole flood. */
#define LIGHT_SLAB_HEIGHT 8
#define LIGHT_FEED_STEPS (CHUNK_HEIGHT / LIGHT_SLAB_HEIGHT)
#define LIGHT_SIDE_STEPS 4
#define LIGHT_FLOOD_NODES 1024 /* queued cells spread per step */

/* Clears the chunk's light, then seeds sky columns and emitters. */
static void light_seed_columns(WorldChunk *chunk)
{
	static u8 emission_lut[BLOCK2_FIRST + 512];
	static int emission_lut_ready;
	int base_x = chunk->chunk_x * CHUNK_SIZE, base_z = chunk->chunk_z * CHUNK_SIZE;
	int local_x, local_z, y;
	if (!emission_lut_ready) {
		for (y = 0; y < BLOCK2_FIRST + 512; ++y) emission_lut[y] = (u8)block_emission(y);
		emission_lut_ready = 1;
	}
	memset(chunk->light, 0, sizeof(chunk->light));
	for (local_x = 0; local_x < CHUNK_SIZE; ++local_x)
		for (local_z = 0; local_z < CHUNK_SIZE; ++local_z) {
			int touched = 0;
			chunk->sky_open[local_x][local_z] = CHUNK_HEIGHT;
			for (y = CHUNK_HEIGHT - 1; y >= 0; --y) {
				int block = chunk_block(chunk, local_x, y, local_z);
				if (!light_passable(block) || is_water_block(block)) break;
				light_write(chunk, LIGHT_SKY, local_x, y, local_z, 15);
				chunk->sky_open[local_x][local_z] = (u8)y;
				touched = 1;
			}
			for (y = 0; y < CHUNK_HEIGHT; ++y) {
				int emission = emission_lut[chunk_block(chunk, local_x, y, local_z)];
				if (!emission) continue;
				light_write(chunk, LIGHT_BLOCK, local_x, y, local_z, emission);
				touched = 1;
			}
			/* Marks depend only on the column, so each column is marked once. */
			if (touched) light_mark_column(chunk, base_x + local_x, base_z + local_z);
		}
}

/* Queues cells in levels [y0, y1) that would brighten a neighbour. */
static void light_feed_slab(WorldChunk *chunk, int y0, int y1)
{
	int base_x = chunk->chunk_x * CHUNK_SIZE, base_z = chunk->chunk_z * CHUNK_SIZE;
	int local_x, local_z, y, channel, interior;
	WorldChunk *edges[4];
	light_resolve_edges(chunk, edges);
	for (local_x = 0; local_x < CHUNK_SIZE; ++local_x)
		for (local_z = 0; local_z < CHUNK_SIZE; ++local_z) {
			/* Inside open sky every neighbour is already at 15, so the sky channel feeds nothing at or above this height. */
			int sky_from = CHUNK_HEIGHT;
			if (local_x > 0 && local_x < CHUNK_SIZE - 1 && local_z > 0 && local_z < CHUNK_SIZE - 1) {
				sky_from = chunk->sky_open[local_x][local_z] + 1;
				if (chunk->sky_open[local_x - 1][local_z] > sky_from) sky_from = chunk->sky_open[local_x - 1][local_z];
				if (chunk->sky_open[local_x + 1][local_z] > sky_from) sky_from = chunk->sky_open[local_x + 1][local_z];
				if (chunk->sky_open[local_x][local_z - 1] > sky_from) sky_from = chunk->sky_open[local_x][local_z - 1];
				if (chunk->sky_open[local_x][local_z + 1] > sky_from) sky_from = chunk->sky_open[local_x][local_z + 1];
			}
			interior = local_x > 0 && local_x < CHUNK_SIZE - 1 && local_z > 0 && local_z < CHUNK_SIZE - 1;
			for (y = y0; y < y1; ++y) {
				const u8 *light = &chunk->light[local_x][y][local_z];
				if (!(*light & 0xEEu)) continue; /* both levels at most 1: nothing to pass on */
				if (interior && y > 0 && y < CHUNK_HEIGHT - 1) {
					/* every neighbour lies in this chunk, so both channels are answered in one look around */
					u32 feeds = light_feeds_inside(light, &chunk->blocks[local_x][y][local_z]);
					if ((feeds & 1u) && y < sky_from) light_push(&light_add_queue, LIGHT_SKY, base_x + local_x, y, base_z + local_z, *light >> 4);
					if (feeds & 2u) light_push(&light_add_queue, LIGHT_BLOCK, base_x + local_x, y, base_z + local_z, *light & 15);
					continue;
				}
				for (channel = 0; channel < LIGHT_CHANNEL_COUNT; ++channel) {
					int level;
					if (channel == LIGHT_SKY && y >= sky_from) continue;
					level = chunk_light(chunk, channel, local_x, y, local_z);
					if (level > 1 && light_feeds_neighbour(chunk, edges, channel, local_x, y, local_z, level))
						light_push(&light_add_queue, channel, base_x + local_x, y, base_z + local_z, level);
				}
			}
		}
}

/* Queues light from a loaded neighbour's edge cells that face this chunk. */
static void light_seed_side(WorldChunk *chunk, int side)
{
	static const int sides[4][2] = { {1,0}, {-1,0}, {0,1}, {0,-1} };
	WorldChunk *neighbour = find_chunk(chunk->chunk_x + sides[side][0], chunk->chunk_z + sides[side][1]);
	int y, i, channel;
	WorldChunk *edges[4];
	if (!neighbour) return;
	light_resolve_edges(neighbour, edges);
	for (y = 0; y < CHUNK_HEIGHT; ++y)
		for (i = 0; i < CHUNK_SIZE; ++i) {
			/* Neighbour cells on the edge that faces this chunk. */
			int nlx = sides[side][0] > 0 ? 0 : sides[side][0] < 0 ? CHUNK_SIZE - 1 : i;
			int nlz = sides[side][1] > 0 ? 0 : sides[side][1] < 0 ? CHUNK_SIZE - 1 : i;
			int x = neighbour->chunk_x * CHUNK_SIZE + nlx;
			int z = neighbour->chunk_z * CHUNK_SIZE + nlz;
			for (channel = 0; channel < LIGHT_CHANNEL_COUNT; ++channel) {
				int level = chunk_light(neighbour, channel, nlx, y, nlz);
				if (level > 1 && light_feeds_neighbour(neighbour, edges, channel, nlx, y, nlz, level)) light_push(&light_add_queue, channel, x, y, z, level);
			}
		}
}

/*
 * One step of chunk lighting, run after the chunk's blocks are final. Steps seed columns, feed y slabs, seed the
 * four sides, then flood. Returns 1 while steps remain.
 */
int light_init_step(WorldChunk *chunk)
{
	int step = chunk->light_cursor;
	int pending = 1;
	light_initializing = 1;
	if (step == 0) light_seed_columns(chunk);
	else if (step <= LIGHT_FEED_STEPS) light_feed_slab(chunk, (step - 1) * LIGHT_SLAB_HEIGHT, step * LIGHT_SLAB_HEIGHT);
	else if (step <= LIGHT_FEED_STEPS + LIGHT_SIDE_STEPS) light_seed_side(chunk, step - LIGHT_FEED_STEPS - 1);
	else pending = light_flood(LIGHT_FLOOD_NODES);
	if (step <= LIGHT_FEED_STEPS + LIGHT_SIDE_STEPS) chunk->light_cursor = step + 1;
	light_initializing = 0;
	return pending;
}

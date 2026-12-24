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
	if (y >= CHUNK_HEIGHT) return channel == LIGHT_SKY && has_sky() ? 15 : 0;
	chunk = find_ready_chunk(chunk_coordinate(world_x), chunk_coordinate(world_z));
	if (!chunk) return -1;
	return chunk_light(chunk, channel, world_x - chunk->chunk_x * CHUNK_SIZE, y, world_z - chunk->chunk_z * CHUNK_SIZE);
}

u8 light_curve_lut[16];

/*
 * The End's light once its own 0.22, 0.28 or 0.25 is in: the brightness setting as EntityRenderer.updateLightmap has it, from half (0) to full.
 * The game's own lowest setting leaves the island a quarter lit, too dark for a television.
 */
static f32 end_tone(f32 v)
{
	const f32 gamma = 0.5f + 0.5f * (f32)brightness_level / (f32)(BRIGHTNESS_LEVELS - 1);
	f32 rest;
	v = v > 1.0f ? 1.0f : v;
	rest = (1.0f - v) * (1.0f - v);
	return (v * (1.0f - gamma) + (1.0f - rest * rest) * gamma) * 0.96f + 0.03f;
}

#define END_DARK_SHARE ((0.0115f * 0.96f + 0.03f) * 0.75f) /* what block light 0 brings to that */

/*
 * Brightness curve: level 0-15 to 0-255. Steeper near zero, lifted to LIGHT_MIN_BRIGHTNESS at level 0, then raised by the brightness setting.
 * In the Nether it is the red of EntityRenderer.updateLightmap, which takes block light one and a half times. There is no other light there, and
 * without that the whole place was half as bright as the game's. The End adds a light of its own to all of it, see update_daylight for its hue.
 */
void update_light_curve(void)
{
	int level;
	const f32 least = in_nether() ? NETHER_MIN_BRIGHTNESS : in_end() ? 0.0f : LIGHT_MIN_BRIGHTNESS; /* WorldProviderHell.generateLightBrightnessTable */
	f32 lift = fullbright ? FULLBRIGHT_LIFT : in_end() ? 0.0f : (f32)brightness_level * BRIGHTNESS_LIFT_STEP;
	for (level = 0; level < 16; ++level) {
		f32 x = (f32)level / 15.0f;
		f32 v = least + (1.0f - least) * (x / (4.0f - 3.0f * x));
		if (!has_sky()) {
			v = (v * 1.5f + 0.0115f) * 0.96f + 0.03f;
			if (in_end()) v = end_tone(v * 0.75f + 0.22f);
			else v = v > 1.0f ? 1.0f : v * 0.96f + 0.03f;
		}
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
	if (in_nether()) return 11; /* its sun stands still at midnight */
	if (in_end()) return 0; /* and this one at noon, not that it shines */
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
	if (in_nether()) {
		/* no sky and no day: what is far away fades into the fog's own colour */
		frame_daylight_color = (GXColor){ 26, 26, 26, 255 };
		frame_sky_color = NETHER_FOG_COLOR;
		frame_water_fog_color = scale_color(WATER_FOG_COLOR, 0.2f);
		frame_sun_dir[0] = frame_sun_dir[2] = 0.0f;
		frame_sun_dir[1] = -1.0f;
		return;
	}
	if (in_end()) {
		/* EntityRenderer.updateLightmap adds 0.22, 0.28 and 0.25: the red is in the light curve, and what the others have over it comes by way of the sky's
		 * light, which is at its lowest level everywhere and adds this colour's share of that */
		const f32 dark = (f32)light_curve_lut[0];
		const f32 red = end_tone(END_DARK_SHARE + 0.22f), share = 255.0f * (fullbright ? 1.0f - FULLBRIGHT_LIFT : 1.0f) / dark * 255.0f;
		frame_daylight_color = (GXColor){ 0, (u8)((end_tone(END_DARK_SHARE + 0.28f) - red) * share), (u8)((end_tone(END_DARK_SHARE + 0.25f) - red) * share), 255 };
		frame_sky_color = END_FOG_COLOR;
		frame_water_fog_color = scale_color(WATER_FOG_COLOR, 0.5f);
		frame_sun_dir[0] = frame_sun_dir[2] = 0.0f;
		frame_sun_dir[1] = -1.0f;
		return;
	}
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
			WorldChunk *chunk = find_ready_chunk(chunk_coordinate(x), chunk_coordinate(z));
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
	node->y = (u32)y;
	node->z = z;
	node->level = (u32)level;
	node->channel = (u32)channel;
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
	return find_ready_chunk(chunk_coordinate(x), chunk_coordinate(z));
}

/*
 * What lighting a chunk asks of each of its cells, by cell byte: lets light through, lets the sky's fall on undimmed, and how much it glows.
 * A cell of CELL_EXT has to be looked up on its own.
 */
static u8 cell_passes[256], cell_clears[256], cell_glows[256];

static void light_cell_tables(void)
{
	static int ready;
	int cell;
	if (ready) return;
	for (cell = 0; cell < CELL_EXT; ++cell) {
		const int block = cell < CELL_FIXED ? cell : cell_block(cell);
		cell_passes[cell] = (u8)(light_passable(block) != 0);
		cell_clears[cell] = (u8)(cell_passes[cell] && !is_water_block(block));
		cell_glows[cell] = (u8)block_emission(block);
	}
	ready = 1;
}

/* From a cell to its neighbours in the same chunk, in neighbour_offsets order. */
static const s16 cell_stride[6] = { CHUNK_SIZE, -CHUNK_SIZE, 1, -1, -CHUNK_HEIGHT * CHUNK_SIZE, CHUNK_HEIGHT * CHUNK_SIZE };

/* Lights what a cell with all its neighbours in its own chunk can brighten. */
static void light_flood_inside(WorldChunk *home, const LightNode *node, int level)
{
	const int local_x = node->x & (CHUNK_SIZE - 1), local_z = node->z & (CHUNK_SIZE - 1), down = node->channel == LIGHT_SKY ? 4 : 0;
	const u8 *light = &home->light[local_x][node->y][local_z], *block = &home->blocks[local_x][node->y][local_z];
	int dir;
	for (dir = 0; dir < 6; ++dir) {
		const int there = light[cell_stride[dir]] >> down & 15, falls = dir == 1 && level == 15 && node->channel == LIGHT_SKY;
		int cell, next = level - 1, x, y, z;
		if (next + falls <= there) continue; /* most of them are as bright already */
		x = node->x + neighbour_offsets[dir][0];
		y = node->y + neighbour_offsets[dir][1];
		z = node->z + neighbour_offsets[dir][2];
		cell = block[cell_stride[dir]];
		if (cell == CELL_EXT) {
			const int target = chunk_block(home, x & (CHUNK_SIZE - 1), y, z & (CHUNK_SIZE - 1));
			if (!light_passable(target)) continue;
			next += falls && !is_water_block(target);
		} else {
			if (!cell_passes[cell]) continue;
			next += falls && cell_clears[cell];
		}
		if (next <= there) continue;
		light_store(home, node->channel, x, y, z, next);
		light_push(&light_add_queue, node->channel, x, y, z, next);
	}
}

/* Breadth-first spread from queued cells. Each cell is only written when the new level is brighter. max_nodes 0 spreads all. */
static int light_flood(u32 max_nodes)
{
	LightNode node;
	WorldChunk *home = NULL;
	int home_x = 0, home_z = 0, found = 0;
	u32 spread = 0;
	light_cell_tables();
	while ((!max_nodes || spread < max_nodes) && light_pop(&light_add_queue, &node)) {
		const int local_x = node.x & (CHUNK_SIZE - 1), local_z = node.z & (CHUNK_SIZE - 1);
		int level, dir;
		if (!found || chunk_coordinate(node.x) != home_x || chunk_coordinate(node.z) != home_z) {
			home_x = chunk_coordinate(node.x);
			home_z = chunk_coordinate(node.z);
			home = find_ready_chunk(home_x, home_z);
			found = 1;
		}
		level = home ? chunk_light(home, node.channel, local_x, node.y, local_z) : light_level_at(node.channel, node.x, node.y, node.z);
		++spread;
		if (level <= 1) continue;
		if (home && local_x > 0 && local_x < CHUNK_SIZE - 1 && local_z > 0 && local_z < CHUNK_SIZE - 1 && node.y > 0 && node.y < CHUNK_HEIGHT - 1) {
			light_flood_inside(home, &node, level);
			continue;
		}
		for (dir = 0; dir < 6; ++dir) {
			int x = node.x + neighbour_offsets[dir][0];
			int y = node.y + neighbour_offsets[dir][1];
			int z = node.z + neighbour_offsets[dir][2];
			WorldChunk *chunk;
			int next, target, there;
			if (y < 0 || y >= CHUNK_HEIGHT) continue;
			chunk = chunk_for_cell(home, x, z);
			if (!chunk) continue;
			there = chunk_light(chunk, node.channel, x & (CHUNK_SIZE - 1), y, z & (CHUNK_SIZE - 1));
			if (level <= there) continue;
			target = chunk_block(chunk, x & (CHUNK_SIZE - 1), y, z & (CHUNK_SIZE - 1));
			if (!light_passable(target)) continue;
			next = light_spread(node.channel, level, dir, target);
			if (next <= there) continue;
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
	WorldChunk *chunk = find_ready_chunk(chunk_coordinate(world_x), chunk_coordinate(world_z));
	int local_x, local_z, old, derived = 0, dir, block;
	LightNode node;
	if (!chunk || y < 0 || y >= CHUNK_HEIGHT || (channel == LIGHT_SKY && !has_sky())) return;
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

static int cell_passes_at(const WorldChunk *chunk, int local_x, int y, int local_z)
{
	const int cell = chunk->blocks[local_x][y][local_z];
	return cell == CELL_EXT ? light_passable(chunk_block(chunk, local_x, y, local_z)) : cell_passes[cell];
}

/* Whether light from a cell would brighten a neighbour, so that the cell is worth queueing. Bit 0: sky light, bit 1: block light. dirs has a bit for each neighbour in its chunk. */
static u32 light_feeds_inside(const WorldChunk *chunk, int local_x, int y, int local_z, u32 dirs)
{
	const u8 *light = &chunk->light[local_x][y][local_z], *block = &chunk->blocks[local_x][y][local_z];
	const int sky = *light >> 4, lamp = *light & 15;
	u32 feeds = 0;
	int dir;
	for (dir = 0; dir < 6; ++dir) {
		int cell, there;
		if (!(dirs >> dir & 1)) continue;
		there = light[cell_stride[dir]];
		if (sky - 1 <= there >> 4 && lamp - 1 <= (there & 15) && !(dir == 1 && sky == 15)) continue; /* already as bright, passable or not */
		cell = block[cell_stride[dir]];
		if (cell == CELL_EXT ? !light_passable(chunk_block(chunk, local_x + neighbour_offsets[dir][0], y + neighbour_offsets[dir][1], local_z + neighbour_offsets[dir][2])) : !cell_passes[cell]) continue;
		if (sky > 1 && (dir == 1 && sky == 15 && (cell == CELL_EXT || cell_clears[cell]) ? 15 : sky - 1) > there >> 4) feeds |= 1u;
		if (lamp > 1 && lamp - 1 > (there & 15)) feeds |= 2u;
	}
	return feeds;
}

/* Queues the cells along one side of a chunk, in levels [y0, y1), that would brighten the cell across the border. side: the other chunk is west, east, north or south. */
static void light_feed_across(const WorldChunk *from, const WorldChunk *to, int side, int y0, int y1)
{
	const int from_x = side == 0 ? 0 : side == 1 ? CHUNK_SIZE - 1 : 0, from_z = side == 2 ? 0 : side == 3 ? CHUNK_SIZE - 1 : 0;
	const int to_x = side < 2 ? CHUNK_SIZE - 1 - from_x : 0, to_z = side >= 2 ? CHUNK_SIZE - 1 - from_z : 0;
	const int step = side < 2 ? 1 : CHUNK_HEIGHT * CHUNK_SIZE; /* between the cells of the side */
	const int base_x = from->chunk_x * CHUNK_SIZE + from_x, base_z = from->chunk_z * CHUNK_SIZE + from_z;
	int y, i;
	if (!to) return;
	for (y = y0; y < y1; ++y) {
		const u8 *here = &from->light[from_x][y][from_z], *there = &to->light[to_x][y][to_z];
		for (i = 0; i < CHUNK_SIZE; ++i, here += step, there += step) {
			const int a = *here, b = *there;
			int sky, lamp;
			if (a == b || !(a & 0xEE)) continue;
			sky = (a >> 4) - 1 > b >> 4;
			lamp = (a & 15) - 1 > (b & 15);
			if (!sky && !lamp) continue;
			if (!cell_passes_at(to, side < 2 ? to_x : i, y, side < 2 ? i : to_z)) continue;
			if (sky) light_push(&light_add_queue, LIGHT_SKY, base_x + (side < 2 ? 0 : i), y, base_z + (side < 2 ? i : 0), a >> 4);
			if (lamp) light_push(&light_add_queue, LIGHT_BLOCK, base_x + (side < 2 ? 0 : i), y, base_z + (side < 2 ? i : 0), a & 15);
		}
	}
}

static void light_resolve_edges(const WorldChunk *chunk, WorldChunk *edges[4])
{
	edges[0] = find_ready_chunk(chunk->chunk_x - 1, chunk->chunk_z);
	edges[1] = find_ready_chunk(chunk->chunk_x + 1, chunk->chunk_z);
	edges[2] = find_ready_chunk(chunk->chunk_x, chunk->chunk_z - 1);
	edges[3] = find_ready_chunk(chunk->chunk_x, chunk->chunk_z + 1);
}

/* Chunk lighting runs in bounded steps so no single step scales with the whole flood. */
#define LIGHT_SLAB_HEIGHT 8
#define LIGHT_FEED_STEPS (CHUNK_HEIGHT / LIGHT_SLAB_HEIGHT)
#define LIGHT_SIDE_STEPS 4
#define LIGHT_FLOOD_NODES 1024 /* queued cells spread per step */

/* light_mark_column for many columns of a chunk: bit z of touched[x]. The marks of all of them are put together first. */
static void light_mark_columns(WorldChunk *chunk, const u16 touched[CHUNK_SIZE])
{
	u32 marks[3][3] = { { 0 } };
	int x, z, dx, dz;
	for (x = 0; x < CHUNK_SIZE; ++x)
		for (z = 0; z < CHUNK_SIZE; ++z) {
			if (!(touched[x] >> z & 1)) continue;
			for (dx = x - 1; dx <= x + 1; ++dx) {
				marks[(dx >> 4) + 1][1] |= 1u << (dx & (CHUNK_SIZE - 1));
				if (z == 0) marks[(dx >> 4) + 1][0] |= 1u << (dx & (CHUNK_SIZE - 1));
				if (z == CHUNK_SIZE - 1) marks[(dx >> 4) + 1][2] |= 1u << (dx & (CHUNK_SIZE - 1));
			}
			if (z && z < CHUNK_SIZE - 1) z = touched[x] >> z == 0xFFFF >> z ? CHUNK_SIZE - 2 : z; /* the inner columns of a row all mark the same */
		}
	for (dx = 0; dx < 3; ++dx)
		for (dz = 0; dz < 3; ++dz) {
			WorldChunk *near = marks[dx][dz] ? find_ready_chunk(chunk->chunk_x + dx - 1, chunk->chunk_z + dz - 1) : NULL;
			if (near) mark_chunk_slices(near, marks[dx][dz], light_initializing);
		}
}

/*
 * The Nether has no sky, no more than the End, and much of it glows: the lava sea alone is 256 emitters a chunk. Each one's light is carried straight up and down its
 * column here, a row of sixteen cells at a time. Those cells then hold what the flood would have given them, so it has only the sideways steps left.
 */
static void light_seed_nether(WorldChunk *chunk)
{
	u16 touched[CHUNK_SIZE];
	int x, y, z;
	memset(chunk->sky_open, CHUNK_HEIGHT, sizeof chunk->sky_open);
	for (x = 0; x < CHUNK_SIZE; ++x) {
		u8 carry[CHUNK_SIZE];
		u32 lit = 0;
		int pass;
		for (pass = 0; pass < 2; ++pass) {
			int dark = 1; /* nothing is being carried */
			memset(carry, 0, sizeof carry);
			for (y = pass ? CHUNK_HEIGHT - 1 : 0; pass ? y >= 0 : y < CHUNK_HEIGHT; y += pass ? -1 : 1) {
				const u8 *row = chunk->blocks[x][y];
				u8 *light = chunk->light[x][y];
				u32 four[4];
				memcpy(four, row, sizeof four);
				if (row[0] != CELL_EXT && four[0] == row[0] * 0x01010101u && four[1] == four[0] && four[2] == four[0] && four[3] == four[0]) {
					/* sixteen cells of one kind, which most rows are */
					const int cell = row[0];
					if (cell_glows[cell] == 15) {
						memset(light, 15, CHUNK_SIZE);
						memset(carry, 15, CHUNK_SIZE);
						lit = 0xFFFFu;
						dark = 0;
						continue;
					}
					if (!cell_glows[cell] && (dark || !cell_passes[cell])) {
						if (!dark) memset(carry, 0, sizeof carry);
						dark = 1;
						continue;
					}
				}
				dark = 1;
				for (z = 0; z < CHUNK_SIZE; ++z) {
					int cell = row[z], level = cell_glows[cell], open = cell_passes[cell];
					if (cell == CELL_EXT) {
						const int block = chunk_block(chunk, x, y, z);
						level = block_emission(block);
						open = light_passable(block);
					}
					if (open && carry[z] > level + 1) level = carry[z] - 1;
					carry[z] = (u8)level;
					if (!level) continue;
					dark = 0;
					if (level > light[z]) {
						light[z] = (u8)level;
						lit |= 1u << z;
					}
				}
			}
		}
		touched[x] = (u16)lit;
	}
	light_mark_columns(chunk, touched);
}

#define SKY_LIT ((u8)(15 << 4))

/* Clears the chunk's light, then seeds sky columns and emitters. Rows of nothing but air, and of plain stone under them, are most of a chunk and are settled whole. */
static void light_seed_columns(WorldChunk *chunk)
{
	u16 touched[CHUNK_SIZE];
	int x, y, z;
	light_cell_tables();
	memset(chunk->light, 0, sizeof(chunk->light));
	if (!has_sky()) {
		light_seed_nether(chunk);
		return;
	}
	for (x = 0; x < CHUNK_SIZE; ++x) {
		u32 falling = 0xFFFFu; /* the columns whose sky light has met nothing yet */
		u32 lit = 0;
		for (y = CHUNK_HEIGHT - 1; y >= 0; --y) {
			const u8 *row = chunk->blocks[x][y];
			u8 *light = chunk->light[x][y];
			u32 four[4];
			memcpy(four, row, sizeof(four));
			if (!(four[0] | four[1] | four[2] | four[3])) {
				if (falling == 0xFFFFu) {
					memset(light, SKY_LIT, CHUNK_SIZE);
					lit = 0xFFFFu;
				} else if (falling) {
					for (z = 0; z < CHUNK_SIZE; ++z)
						if (falling >> z & 1) light[z] = SKY_LIT;
					lit |= falling;
				}
				continue;
			}
			if (!falling && four[0] == BLOCK_STONE * 0x01010101u && four[1] == four[0] && four[2] == four[0] && four[3] == four[0]) continue;
			for (z = 0; z < CHUNK_SIZE; ++z) {
				const int cell = row[z];
				int clears = cell_clears[cell], level = cell_glows[cell];
				if (cell == CELL_EXT) {
					const int block = chunk_block(chunk, x, y, z);
					clears = light_passable(block) && !is_water_block(block);
					level = block_emission(block);
				}
				if (falling >> z & 1) {
					if (clears) {
						level |= SKY_LIT;
					} else {
						falling &= ~(1u << z);
						chunk->sky_open[x][z] = (u8)(y + 1);
					}
				}
				if (!level) continue;
				light[z] = (u8)level;
				lit |= 1u << z;
			}
		}
		for (z = 0; z < CHUNK_SIZE; ++z)
			if (falling >> z & 1) chunk->sky_open[x][z] = 0;
		touched[x] = (u16)lit;
	}
	light_mark_columns(chunk, touched);
}

/* Queues cells in levels [y0, y1) that would brighten a neighbour. */
static void light_feed_slab(WorldChunk *chunk, int y0, int y1)
{
	const int base_x = chunk->chunk_x * CHUNK_SIZE, base_z = chunk->chunk_z * CHUNK_SIZE;
	int x, z, y, i;
	WorldChunk *edges[4];
	light_resolve_edges(chunk, edges);
	for (i = 0; i < 4; ++i) light_feed_across(chunk, edges[i], i, y0, y1);
	for (x = 0; x < CHUNK_SIZE; ++x) {
		/* Inside open sky every neighbour is already at 15, so the sky channel feeds nothing in the chunk at or above this height. */
		u8 sky_from[CHUNK_SIZE], sky_from_4[CHUNK_SIZE / 4];
		for (z = 0; z < CHUNK_SIZE; ++z) {
			int from = chunk->sky_open[x][z] + 1;
			if (x > 0 && chunk->sky_open[x - 1][z] > from) from = chunk->sky_open[x - 1][z];
			if (x < CHUNK_SIZE - 1 && chunk->sky_open[x + 1][z] > from) from = chunk->sky_open[x + 1][z];
			if (z > 0 && chunk->sky_open[x][z - 1] > from) from = chunk->sky_open[x][z - 1];
			if (z < CHUNK_SIZE - 1 && chunk->sky_open[x][z + 1] > from) from = chunk->sky_open[x][z + 1];
			sky_from[z] = (u8)from;
			if (!(z & 3) || from > sky_from_4[z >> 2]) sky_from_4[z >> 2] = (u8)from;
		}
		for (y = y0; y < y1; ++y) {
			const u8 *light = chunk->light[x][y];
			for (i = 0; i < CHUNK_SIZE / 4; ++i) {
				u32 four;
				memcpy(&four, &light[i * 4], 4);
				if (!(four & (y < sky_from_4[i] ? 0xEEEEEEEEu : 0x0E0E0E0Eu))) continue; /* levels of at most 1 have nothing to pass on */
				for (z = i * 4; z < i * 4 + 4; ++z) {
					u32 dirs = 0x3Fu, feeds;
					if (!(light[z] & 0xEE)) continue;
					/* neighbour_offsets order: up, down, z + 1, z - 1, x - 1, x + 1 */
					if (y == CHUNK_HEIGHT - 1) dirs &= ~1u;
					if (y == 0) dirs &= ~2u;
					if (z == CHUNK_SIZE - 1) dirs &= ~4u;
					if (z == 0) dirs &= ~8u;
					if (x == 0) dirs &= ~16u;
					if (x == CHUNK_SIZE - 1) dirs &= ~32u;
					feeds = light_feeds_inside(chunk, x, y, z, dirs);
					if ((feeds & 1u) && y < sky_from[z]) light_push(&light_add_queue, LIGHT_SKY, base_x + x, y, base_z + z, light[z] >> 4);
					if (feeds & 2u) light_push(&light_add_queue, LIGHT_BLOCK, base_x + x, y, base_z + z, light[z] & 15);
				}
			}
		}
	}
}

/* Queues light from a loaded neighbour's edge cells that face this chunk. */
static void light_seed_side(WorldChunk *chunk, int side)
{
	WorldChunk *edges[4];
	light_resolve_edges(chunk, edges);
	/* seen from the neighbour this chunk is on the other side */
	if (edges[side]) light_feed_across(edges[side], chunk, side ^ 1, 0, CHUNK_HEIGHT);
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

void light_raise(WorldChunk *chunk, int local_x, int y, int local_z, int level)
{
	const int x = chunk->chunk_x * CHUNK_SIZE + local_x, z = chunk->chunk_z * CHUNK_SIZE + local_z;
	light_initializing = 1;
	light_store(chunk, LIGHT_BLOCK, x, y, z, level);
	light_push(&light_add_queue, LIGHT_BLOCK, x, y, z, level);
	light_initializing = 0;
}

int light_spread_raised(void)
{
	int pending;
	light_initializing = 1;
	pending = light_flood(LIGHT_FLOOD_NODES);
	light_initializing = 0;
	return pending;
}

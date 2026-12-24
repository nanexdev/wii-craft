#include <math.h>
#include "portal.h"
#include "trade.h"
#include "redstone.h"
#include "farming.h"
#include "blockticks.h"
#include "world_edit.h"
#include "devices.h"
#include "signs.h"
#include "blocks.h"
#include "decor.h"
#include "blockdata.h"
#include "caves.h"
#include "gameplay.h"
#include "items.h"
#include "particles.h"
#include "sound.h"
#include "lighting.h"
#include "state.h"
#include "world.h"

static void fluid_mix(int kind, int x, int y, int z);

void water_steams(int x, int y, int z)
{
	int i;
	sound_play_fizz_at((f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f);
	for (i = 0; i < 8; ++i) spawn_smoke((f32)x + (f32)(rand() & 255) / 256.0f, (f32)y + (f32)(rand() & 255) / 256.0f, (f32)z + (f32)(rand() & 255) / 256.0f, 0.0f, 0.0f, 0.0f, 2.5f);
}

void set_fluid_rules(void)
{
	fluid_delay_ms[FLUID_LAVA] = in_nether() ? NETHER_LAVA_FLOW_MS : LAVA_FLOW_MS;
	fluid_drop[FLUID_LAVA] = in_nether() ? NETHER_LAVA_DROP : LAVA_DROP;
}

/* Every change is stored as a world-coordinate edit, whether or not its chunk is loaded, so it survives unloading and fluid flow across chunk borders.
 * An unloaded chunk picks the edit up when it generates. A loaded chunk is updated in place. */
static void write_block(int world_x, int y, int world_z, BlockId block)
{
	int chunk_x, chunk_z, local_x, local_z;
	BlockId old = 0;
	WorldChunk *chunk;
	if (y < 0 || y >= CHUNK_HEIGHT) return;
	chunk_x = chunk_coordinate(world_x);
	chunk_z = chunk_coordinate(world_z);
	local_x = world_x - chunk_x * CHUNK_SIZE;
	local_z = world_z - chunk_z * CHUNK_SIZE;
	chunk = find_ready_chunk(chunk_x, chunk_z);
	if (chunk) {
		old = chunk_block(chunk, local_x, y, local_z);
		if (old == block) return;
	}
	if (!record_block_edit(world_x, y, world_z, block)) return;
	if (!chunk) return;
	chunk_set_block(chunk, local_x, y, local_z, block);
	if (is_opaque(old) || is_opaque(block)) cave_mark_dirty(chunk); /* anything else leaves the air and the occluding walls as they were */
	/* a block that keeps data loses it when it becomes another kind; chests and furnaces spill their contents */
	if (old == BLOCK_JUKEBOX && block != BLOCK_JUKEBOX) jukebox_removed(world_x, y, world_z, bdata_get(world_x, y, world_z));
	if (old == BLOCK_BED && block != BLOCK_BED) {
		/* a bed goes as a pair: the other half follows its partner */
		int data = bdata_get(world_x, y, world_z), dir = data & 7, head = (data >> 3) & 1;
		int sx = dir == 5 ? 1 : dir == 4 ? -1 : 0, sz = dir == 2 ? 1 : dir == 3 ? -1 : 0;
		int ox = world_x + (head ? -sx : sx), oz = world_z + (head ? -sz : sz);
		bdata_set(world_x, y, world_z, 0);
		if (block_at(ox, y, oz) == BLOCK_BED) write_block(ox, y, oz, BLOCK_AIR);
	}
	if (old != block && (is_double_plant(old) || old == BLOCK_FLOWER_POT || old == BLOCK_COCOA)) {
		int data = bdata_get(world_x, y, world_z);
		decor_removed(old, world_x, y, world_z, data);
	}
	if (old == BLOCK_PISTON_HEAD || old == BLOCK_PISTON_BASE || old == BLOCK_STICKY_PISTON_BASE) redstone_removed(old, block, world_x, y, world_z, bdata_get(world_x, y, world_z));
	if (is_vine(old) && (bdata_get(world_x, y, world_z) & VINE_WALLS)) bdata_set(world_x, y, world_z, 0); /* the walls of the vine that was here */
	if ((block_def(old)->flags & BF_DATA) && !(block_def(block)->flags & BF_DATA)) bdata_set(world_x, y, world_z, 0);
	if ((old == BLOCK_DISPENSER || old == BLOCK_DROPPER || old == BLOCK_HOPPER || old == BLOCK_TRAPPED_CHEST || old == BLOCK_BEACON || old == BLOCK_BREWING_STAND) && block != old) tile_block_removed(world_x, y, world_z);
	if ((old == BLOCK_CHEST && block != BLOCK_CHEST) || ((old == BLOCK_FURNACE || old == BLOCK_FURNACE_LIT) && block != BLOCK_FURNACE && block != BLOCK_FURNACE_LIT)) tile_block_removed(world_x, y, world_z);
	if ((old == BLOCK_SIGN_STANDING || old == BLOCK_SIGN_WALL) && block != BLOCK_SIGN_STANDING && block != BLOCK_SIGN_WALL) sign_removed(world_x, y, world_z);
	mark_neighbourhood_dirty(world_x, world_z);
	/* Flow changes between passable fluids do not move light, so only opacity or emission changes relight. */
	if (blocks_light(old) != blocks_light(block) || block_emission(old) != block_emission(block)) {
		light_relight_cell(LIGHT_SKY, world_x, y, world_z);
		light_relight_cell(LIGHT_BLOCK, world_x, y, world_z);
	} else if ((is_fluid(old) && fluid_kind(old) == FLUID_WATER) != (is_fluid(block) && fluid_kind(block) == FLUID_WATER)) {
		/* water dims sky light going down, air does not: a cell that gains or loses water must refill its column */
		light_relight_cell(LIGHT_SKY, world_x, y, world_z);
	}
}

/* Each fluid kind has its own queue. An entry is processed once its delay has passed. */
static void queue_fluid_update(int kind, int x, int y, int z)
{
	FluidQueue *queue = &fluid_queues[kind];
	FluidUpdate *update;
	u32 index;
	u32 back, look;
	if (y < 0 || y >= CHUNK_HEIGHT || queue->count == FLUID_QUEUE_SIZE) return;
	/* A cell already waiting will be read when its turn comes, so a second entry only repeats the work. A change queues its cell and the four around it, and its neighbours then queue the same cells again, so duplicates cluster near the end. */
	look = queue->count < FLUID_DEDUPE_LOOKBACK ? queue->count : FLUID_DEDUPE_LOOKBACK;
	for (back = 1; back <= look; ++back) {
		const FluidUpdate *seen = &queue->entries[(queue->head + queue->count - back) % FLUID_QUEUE_SIZE];
		if (seen->x == x && seen->y == y && seen->z == z) return;
	}
	index = (queue->head + queue->count) % FLUID_QUEUE_SIZE;
	update = &queue->entries[index];
	update->x = x;
	update->y = (u32)y;
	update->z = z;
	update->due = gettime() + millisecs_to_ticks(fluid_delay_ms[kind]);
	++queue->count;
}

void queue_fluid_neighbors(int kind, int x, int y, int z)
{
	queue_fluid_update(kind, x, y, z);
	queue_fluid_update(kind, x - 1, y, z);
	queue_fluid_update(kind, x + 1, y, z);
	queue_fluid_update(kind, x, y - 1, z);
	queue_fluid_update(kind, x, y + 1, z);
	queue_fluid_update(kind, x, y, z - 1);
	queue_fluid_update(kind, x, y, z + 1);
}

static int cactus_sides_clear(int x, int y, int z)
{
	return !is_solid(block_at(x - 1, y, z)) && !is_solid(block_at(x + 1, y, z)) && !is_solid(block_at(x, y, z - 1)) && !is_solid(block_at(x, y, z + 1));
}

static int is_water_at(int x, int y, int z)
{
	int block = block_at(x, y, z);
	return is_fluid(block) && fluid_kind(block) == FLUID_WATER;
}

/* Water beside the ground block, at its own level or one below (the shore bank worldgen uses). */
static int water_beside(int x, int ground_y, int z)
{
	int dy;
	for (dy = 0; dy < 2; ++dy) {
		int level = ground_y - dy;
		if (is_water_at(x - 1, level, z) || is_water_at(x + 1, level, z) || is_water_at(x, level, z - 1) || is_water_at(x, level, z + 1)) return 1;
	}
	return 0;
}

/* Stacked cane and cacti are held by the cell below them. */
int plant_can_stand(int block, int x, int y, int z)
{
	int ground = block_at(x, y - 1, z);
	if (!plant_ground_holds(block, ground)) return 0;
	if (block == BLOCK_CACTUS) return cactus_sides_clear(x, y, z);
	if (block == BLOCK_SUGAR_CANE && ground != BLOCK_SUGAR_CANE) return water_beside(x, y - 1, z);
	return 1;
}

/* A torch needs the block below it. Wall sprites need the wall they hang on. Plants need their ground, cacti also clear sides. */
static int block_supported(int block, int x, int y, int z)
{
	int side = wall_side(block);
	if (device_supported(block, x, y, z) >= 0) return device_supported(block, x, y, z);
	if (decor_supported(block, x, y, z) >= 0) return decor_supported(block, x, y, z);
	if (redstone_supported(block, x, y, z) >= 0) return redstone_supported(block, x, y, z);
	if (block_def(block)->flags & BF_STANDS) return torch_floor_ok(block_at(x, y - 1, z));
	if (block_def(block)->flags & BF_FLOATING) return vine_settle(x, y, z);
	if (is_plant(block) || block == BLOCK_CACTUS) return plant_can_stand(block, x, y, z);
	if (side < 0) return 1;
	return wall_holds(block, block_at(x + wall_dx[side], y, z + wall_dz[side]));
}

/* Breaks torches, wall sprites and plants next to a changed cell that lost their support. A broken plant can hold one above it, so that cell is rechecked. */
static void break_unsupported_blocks(int x, int y, int z)
{
	/* Cane is held by water one or two levels below its side cells, so those cells are checked too. The cell below is checked for a door's upper half. */
	static const int around[14][3] = { {0,1,0}, {-1,0,0}, {1,0,0}, {0,0,-1}, {0,0,1}, {-1,1,0}, {1,1,0}, {0,1,-1}, {0,1,1}, {-1,2,0}, {1,2,0}, {0,2,-1}, {0,2,1}, {0,-1,0} };
	int i;
	for (i = 0; i < 14; ++i) {
		int tx = x + around[i][0], ty = y + around[i][1], tz = z + around[i][2];
		int block = block_at(tx, ty, tz);
		int plant = is_plant(block) || block == BLOCK_CACTUS;
		int door = is_door(block), device = door || block == BLOCK_TRAPDOOR || block == BLOCK_STONE_BUTTON || block == BLOCK_SIGN_STANDING || block == BLOCK_SIGN_WALL;
		if (redstone_is_part(block) && redstone_supported(block, tx, ty, tz) >= 0) {
			if (redstone_supported(block, tx, ty, tz)) continue;
			if (survival_active) spawn_entity_item((f32)tx + 0.5f, (f32)ty + 0.3f, (f32)tz + 0.5f, redstone_item(block), 1);
			write_block(tx, ty, tz, BLOCK_AIR);
			continue;
		}
		if (decor_needs_ground(block)) {
			if (block_supported(block, tx, ty, tz)) continue;
			if (survival_active && decor_unsupported_drop(block) != BLOCK_AIR) spawn_entity_item((f32)tx + 0.5f, (f32)ty + 0.3f, (f32)tz + 0.5f, decor_unsupported_drop(block), 1);
			write_block(tx, ty, tz, BLOCK_AIR);
			continue;
		}
		if (!(is_torch(block) || is_wall_sprite(block) || plant || device) || block_supported(block, tx, ty, tz)) continue;
		/* cane and cactus left without their base fall as items */
		if (survival_active && (block == BLOCK_SUGAR_CANE || block == BLOCK_CACTUS)) spawn_entity_item((f32)tx + 0.5f, (f32)ty + 0.3f, (f32)tz + 0.5f, block, 1);
		/* what hung on a block that went falls as its item; a door drops from its lower half only */
		if (survival_active && device && !(door && (bdata_get(tx, ty, tz) & 1))) spawn_entity_item((f32)tx + 0.5f, (f32)ty + 0.3f, (f32)tz + 0.5f, block == BLOCK_OAK_DOOR ? ITEM_WOODEN_DOOR : block == BLOCK_IRON_DOOR ? ITEM_IRON_DOOR : (block == BLOCK_SIGN_STANDING || block == BLOCK_SIGN_WALL) ? ITEM_SIGN : block, 1);
		if (survival_active && farm_is_crop(block)) farm_harvest(block, tx, ty, tz);
		else if (survival_active && !device && block != BLOCK_SUGAR_CANE && block != BLOCK_CACTUS && block != BLOCK_TALL_GRASS && block != BLOCK_FERN && block != BLOCK_DEAD_BUSH && !is_vine(block) && !(block_def(block)->flags & BF_NO_DROP)) {
			/* torches, ladders and flowers come away as items */
			int drop = block_def(block)->drop ? block_def(block)->drop : block;
			spawn_entity_item((f32)tx + 0.5f, (f32)ty + 0.3f, (f32)tz + 0.5f, drop, 1);
		}
		write_block(tx, ty, tz, BLOCK_AIR);
		if (plant || door || is_vine(block)) break_unsupported_blocks(tx, ty, tz);
	}
}

static void grass_under_change(int x, int y, int z, int block)
{
	int below;
	if (y <= 0) return;
	below = block_at(x, y - 1, z);
	if (below == BLOCK_GRASS) {
		if (block == BLOCK_SNOW_LAYER) write_block(x, y - 1, z, BLOCK_SNOWY_GRASS);
		else if (is_solid(block)) write_block(x, y - 1, z, BLOCK_DIRT);
	} else if (below == BLOCK_SNOWY_GRASS) {
		if (block == BLOCK_AIR) write_block(x, y - 1, z, BLOCK_GRASS);
		else if (is_solid(block)) write_block(x, y - 1, z, BLOCK_DIRT);
	}
}

void set_block(int world_x, int y, int world_z, BlockId block)
{
	int kind, old = block_at(world_x, y, world_z);
	write_block(world_x, y, world_z, block);
	grass_under_change(world_x, y, world_z, block);
	break_unsupported_blocks(world_x, y, world_z);
	for (kind = 0; kind < FLUID_COUNT; ++kind) queue_fluid_neighbors(kind, world_x, y, world_z);
	if (is_fluid(block)) fluid_mix(fluid_kind(block), world_x, y, world_z);
	blockticks_changed(world_x, y, world_z, old, block);
	redstone_changed(world_x, y, world_z, old, block);
	portal_changed(world_x, y, world_z, old, block);
	if (block == BLOCK_MOB_SPAWNER) spawner_register(world_x, y, world_z);
}

/* Amount of one fluid kind in a block. Air, solids and the other fluid give 0. */
int kind_amount(int kind, int block)
{
	return is_fluid(block) && fluid_kind(block) == kind ? fluid_amount(block) : 0;
}

static const int fluid_dx[4] = { 1, -1, 0, 0 };

static const int fluid_dz[4] = { 0, 0, 1, -1 };

static BlockId fluid_view_block[3][FLUID_VIEW_SIDE][FLUID_VIEW_SIDE];

static u32 fluid_view_stamp[3][FLUID_VIEW_SIDE][FLUID_VIEW_SIDE];

static u32 fluid_view_generation;

static int fluid_view_x, fluid_view_y, fluid_view_z;

static void begin_fluid_view(int x, int y, int z)
{
	fluid_view_x = x;
	fluid_view_y = y;
	fluid_view_z = z;
	if (++fluid_view_generation == 0) {
		memset(fluid_view_stamp, 0, sizeof(fluid_view_stamp));
		fluid_view_generation = 1;
	}
}

/* Same answer as block_at. Cells outside the cached box are read directly. */
static int fluid_block(int x, int y, int z)
{
	int dx = x - fluid_view_x + FLUID_VIEW_RADIUS, dy = y - fluid_view_y + 1, dz = z - fluid_view_z + FLUID_VIEW_RADIUS;
	if (dx < 0 || dx >= FLUID_VIEW_SIDE || dy < 0 || dy >= 3 || dz < 0 || dz >= FLUID_VIEW_SIDE) return block_at(x, y, z);
	if (fluid_view_stamp[dy][dx][dz] != fluid_view_generation) {
		fluid_view_block[dy][dx][dz] = block_at(x, y, z);
		fluid_view_stamp[dy][dx][dz] = fluid_view_generation;
	}
	return fluid_view_block[dy][dx][dz];
}

static int fluid_passable(int kind, int x, int y, int z)
{
	int block = fluid_block(x, y, z);
	return block == BLOCK_AIR || is_plant(block) || kind_amount(kind, block) > 0;
}

/* Open cell: not solid, not a snow layer and not already this fluid. */
static int fluid_hole(int kind, int x, int y, int z)
{
	int block = fluid_block(x, y, z);
	return !is_solid(block) && !is_partial(block) && kind_amount(kind, block) == 0;
}

/* Steps to the nearest drop, searched up to fluid_slope_search[kind] cells away. */
static int slope_distance(int kind, int x, int y, int z, int from_dir, int depth)
{
	int best = 1000, dir;
	for (dir = 0; dir < 4; ++dir) {
		int nx, nz, distance;
		if (dir == from_dir) continue;
		nx = x + fluid_dx[dir];
		nz = z + fluid_dz[dir];
		if (!fluid_passable(kind, nx, y, nz)) continue;
		if (fluid_hole(kind, nx, y - 1, nz)) return depth;
		if (depth >= fluid_slope_search[kind]) continue;
		distance = slope_distance(kind, nx, y, nz, dir ^ 1, depth + 1);
		if (distance < best) best = distance;
	}
	return best;
}

static int spread_cost(int kind, int x, int y, int z, int dir)
{
	int nx = x + fluid_dx[dir], nz = z + fluid_dz[dir];
	if (!fluid_passable(kind, nx, y, nz)) return 1000;
	if (fluid_hole(kind, nx, y - 1, nz)) return 0;
	return slope_distance(kind, nx, y, nz, dir ^ 1, 1);
}

/* Bit per direction this fluid may spread to: the ones with the shortest route to a drop. */
static int spread_mask(int kind, int x, int y, int z)
{
	int costs[4], best = 1000, mask = 0, dir;
	for (dir = 0; dir < 4; ++dir) {
		costs[dir] = spread_cost(kind, x, y, z, dir);
		if (costs[dir] < best) best = costs[dir];
	}
	for (dir = 0; dir < 4; ++dir)
		if (costs[dir] == best) mask |= 1 << dir;
	return mask;
}

/* Water between two source neighbours on a solid block or source becomes a source. */
static int should_become_source(int kind, int x, int y, int z)
{
	int sources = 0, dir, below;
	if (kind != FLUID_WATER) return 0;
	below = fluid_block(x, y - 1, z);
	if (!is_solid(below) && below != BLOCK_WATER_SOURCE) return 0;
	for (dir = 0; dir < 4; ++dir)
		if (fluid_block(x + fluid_dx[dir], y, z + fluid_dz[dir]) == BLOCK_WATER_SOURCE) ++sources;
	return sources >= 2;
}

/* Non-source water with nothing solid below only feeds downward, so it does not spread sideways. */
static int unsupported_flow(int kind, int x, int y, int z)
{
	return kind_amount(kind, fluid_block(x, y, z)) < 8 && !is_solid(fluid_block(x, y - 1, z));
}

/* Falling water is at the lowest level; the cell it lands on restarts the flow at 7. */
static int fluid_supply(int kind, int x, int y, int z)
{
	int above = kind_amount(kind, fluid_block(x, y + 1, z));
	int drop = fluid_drop[kind];
	int supply = 0, dir;
	if (above) supply = unsupported_flow(kind, x, y, z) ? 1 : 7;
	for (dir = 0; dir < 4; ++dir) {
		int nx = x + fluid_dx[dir], nz = z + fluid_dz[dir];
		int amount = kind_amount(kind, fluid_block(nx, y, nz));
		if (amount - drop <= supply) continue;
		if (unsupported_flow(kind, nx, y, nz)) continue;
		if (!(spread_mask(kind, nx, y, nz) & (1 << (dir ^ 1)))) continue;
		supply = amount - drop;
	}
	return supply;
}

/* Flowing fluid next to the other kind turns that cell solid. Water on lava gives obsidian (source) or cobblestone. Lava on water gives stone (source) or cobblestone. */
static void fluid_mix(int kind, int x, int y, int z)
{
	static const int around[5][3] = { {1,0,0}, {-1,0,0}, {0,0,1}, {0,0,-1}, {0,-1,0} };
	int i, k;
	begin_fluid_view(x, y, z);
	for (i = 0; i < 5; ++i) {
		int nx = x + around[i][0], ny = y + around[i][1], nz = z + around[i][2];
		int other, other_kind, source, target;
		if (ny < 0 || ny >= CHUNK_HEIGHT) continue;
		other = fluid_block(nx, ny, nz);
		if (!is_fluid(other) || fluid_kind(other) == kind) continue;
		other_kind = fluid_kind(other);
		source = other == fluid_source(other_kind);
		if (other_kind == FLUID_LAVA) target = source ? BLOCK_OBSIDIAN : BLOCK_COBBLESTONE;
		else target = source ? BLOCK_STONE : BLOCK_COBBLESTONE;
		write_block(nx, ny, nz, (u8)target);
		if (block_at(nx, ny, nz) == other) continue; /* the edit list is full */
		{
			/* BlockLiquid.triggerLavaMixEffects */
			f32 dx = (f32)nx + 0.5f - player_x, dy = (f32)ny + 0.5f - player_y, dz = (f32)nz + 0.5f - player_z;
			if (dx * dx + dy * dy + dz * dz < 256.0f) {
				sound_play_fizz_at((f32)nx + 0.5f, (f32)ny + 0.5f, (f32)nz + 0.5f);
				for (k = 0; k < 8; ++k) spawn_smoke((f32)nx + (f32)(rand() & 255) / 256.0f, (f32)ny + 1.2f, (f32)nz + (f32)(rand() & 255) / 256.0f, 0.0f, 0.0f, 0.0f, 2.5f);
			}
		}
		for (k = 0; k < FLUID_COUNT; ++k) queue_fluid_neighbors(k, nx, ny, nz);
		begin_fluid_view(x, y, z);
	}
}

static void update_fluid_cell(int kind, int x, int y, int z)
{
	int block, desired;
	if (!find_chunk(chunk_coordinate(x), chunk_coordinate(z))) return;
	begin_fluid_view(x, y, z);
	block = fluid_block(x, y, z);
	if (block == fluid_source(kind) || is_collidable(block) || is_partial(block) || is_torch(block) || is_wall_sprite(block)) return;
	if (is_fluid(block) && fluid_kind(block) != kind) return;
	if (block == BLOCK_SIGN_STANDING || block == BLOCK_SIGN_WALL || block == BLOCK_NETHER_PORTAL) return; /* these hold back liquid */
	if (should_become_source(kind, x, y, z)) desired = fluid_source(kind);
	else desired = fluid_for_amount(kind, fluid_supply(kind, x, y, z));
	if (is_fluid(desired) && fluid_kind(desired) == kind) fluid_mix(kind, x, y, z);
	if (desired == block || (desired == BLOCK_AIR && (is_plant(block) || block == BLOCK_FIRE || is_model(block) || is_flat(block)))) return; /* only fluid puts a fire out or washes away a button or a lily pad, an empty fluid cell does not erase them */
	write_block(x, y, z, (u8)desired);
	if (block_at(x, y, z) == block) return; /* the edit list is full: queueing the neighbours would repeat this forever. Not fluid_block, whose view still holds the old block. */
	break_unsupported_blocks(x, y, z);
	queue_fluid_neighbors(kind, x, y, z);
}

/* budget_us caps the time spent per frame; leftover updates wait for the next frame. */
/* Chunks whose edge water needs a re-check. Drained inside process_fluid_queues so the scans stay within the fluid budget. */
#define BOUNDARY_QUEUE_SIZE 32
static int boundary_queue_x[BOUNDARY_QUEUE_SIZE], boundary_queue_z[BOUNDARY_QUEUE_SIZE];
static int boundary_queue_count;

/* Queues queue_boundary_water for a later frame. Runs it now only when the queue is full. */
void defer_boundary_water(int chunk_x, int chunk_z)
{
	if (boundary_queue_count == BOUNDARY_QUEUE_SIZE) {
		queue_boundary_water(chunk_x, chunk_z);
		return;
	}
	boundary_queue_x[boundary_queue_count] = chunk_x;
	boundary_queue_z[boundary_queue_count] = chunk_z;
	++boundary_queue_count;
}

void process_fluid_queues(u32 budget_us)
{
	u64 start = gettime();
	int kind;
	while (boundary_queue_count) {
		if (ticks_to_microsecs(diff_ticks(start, gettime())) >= budget_us) break;
		--boundary_queue_count;
		queue_boundary_water(boundary_queue_x[boundary_queue_count], boundary_queue_z[boundary_queue_count]);
	}
	for (kind = 0; kind < FLUID_COUNT; ++kind) {
		FluidQueue *queue = &fluid_queues[kind];
		while (queue->count) {
			FluidUpdate update;
			u64 now = gettime();
			if (ticks_to_microsecs(diff_ticks(start, now)) >= budget_us) return;
			update = queue->entries[queue->head];
			if (update.due > now) break;
			queue->head = (queue->head + 1) % FLUID_QUEUE_SIZE;
			--queue->count;
			update_fluid_cell(kind, update.x, update.y, update.z);
		}
	}
}

/* Re-checks flowing fluid on the edges of loaded neighbours when a chunk appears or disappears. */
void queue_boundary_water(int chunk_x, int chunk_z)
{
	static const int dirs[4][2] = { {-1,0}, {1,0}, {0,-1}, {0,1} };
	int side, i, y;
	for (side = 0; side < 4; ++side) {
		WorldChunk *neighbor = find_chunk(chunk_x + dirs[side][0], chunk_z + dirs[side][1]);
		if (!neighbor) continue;
		/* A flow looks up to five cells about it. Past the edge of what is loaded everything reads as open, and lava would leave its course. */
		if (!find_chunk(chunk_x, chunk_z)) continue;
		/* The springs of the Nether come ready run down, cut off where their square of chunks ends. Only what somebody let loose still has a way to go: left to run on, every new chunk would add its share of block edits. */
		if (in_nether() && first_chunk_edit(neighbor->chunk_x, neighbor->chunk_z) < 0) continue;
		int first = 0, last = CHUNK_SIZE;
		{
			const int ax = dirs[side][1], az = dirs[side][0]; /* along the edge */
			if (!find_chunk(chunk_x - abs(ax), chunk_z - abs(az)) || !find_chunk(neighbor->chunk_x - abs(ax), neighbor->chunk_z - abs(az))) first = 5;
			if (!find_chunk(chunk_x + abs(ax), chunk_z + abs(az)) || !find_chunk(neighbor->chunk_x + abs(ax), neighbor->chunk_z + abs(az))) last = CHUNK_SIZE - 5;
		}
		for (i = first; i < last; ++i)
			for (y = 0; y < CHUNK_HEIGHT; ++y) {
				int local_x = side == 0 ? CHUNK_SIZE - 1 : (side == 1 ? 0 : i);
				int local_z = side == 2 ? CHUNK_SIZE - 1 : (side == 3 ? 0 : i);
				int block = chunk_block(neighbor, local_x, y, local_z);
				if (is_fluid(block) && fluid_amount(block) < 8) {
					const int x = neighbor->chunk_x * CHUNK_SIZE + local_x, z = neighbor->chunk_z * CHUNK_SIZE + local_z;
					if (!in_nether() || block_edited(x, y, z)) queue_fluid_update(fluid_kind(block), x, y, z);
				}
			}
	}
}

/* BlockLiquid.getFlowVector for water: the way it runs at a cell, a unit vector, or nothing where it stands still. */
int water_current(int x, int y, int z, f32 out[3])
{
	static const s8 side[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
	int here = block_at(x, y, z), level, i, above;
	f32 len;
	out[0] = out[1] = out[2] = 0.0f;
	if (!is_fluid(here) || fluid_kind(here) != FLUID_WATER) return 0;
	above = block_at(x, y + 1, z);
	above = is_fluid(above) && fluid_kind(above) == FLUID_WATER; /* falling, which counts as full */
	level = above ? 0 : 8 - fluid_amount(here);
	for (i = 0; i < 4; ++i) {
		int nx = x + side[i][0], nz = z + side[i][1], b = block_at(nx, y, nz), step;
		if (is_fluid(b) && fluid_kind(b) == FLUID_WATER) step = 8 - fluid_amount(b) - level;
		else {
			if (is_solid(b)) continue;
			b = block_at(nx, y - 1, nz);
			if (!is_fluid(b) || fluid_kind(b) != FLUID_WATER) continue;
			step = 8 - fluid_amount(b) - (level - 8);
		}
		out[0] += (f32)(side[i][0] * step);
		out[2] += (f32)(side[i][1] * step);
	}
	len = sqrtf(out[0] * out[0] + out[2] * out[2]);
	if (len > 0.001f) { out[0] /= len; out[2] /= len; }
	if (above && here != BLOCK_WATER_SOURCE) {
		/* a fall along a wall drags down */
		for (i = 0; i < 4 && !is_solid(block_at(x + side[i][0], y, z + side[i][1])); ++i);
		if (i < 4) out[1] = -6.0f;
	}
	len = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
	if (len < 0.001f) return 0;
	for (i = 0; i < 3; ++i) out[i] /= len;
	return 1;
}

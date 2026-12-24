#include "relics.h"
#include "redstone.h"
#include "structures.h"
#include "ambience.h"
#include "arrows.h"
#include "blast.h"
#include "blockdata.h"
#include "blocks.h"
#include "container.h"
#include "devices.h"
#include "farming.h"
#include "gameplay.h"
#include "hand.h"
#include "items.h"
#include "lighting.h"
#include "mesh.h"
#include "mobs.h"
#include "particles.h"
#include "projectiles.h"
#include "rails.h"
#include "carts.h"
#include "sound.h"
#include "state.h"
#include "world.h"
#include "world_edit.h"
#include "weather.h"
#include "sky.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define QUEUE_MAX 1024
#define TICKS_MAX 512
#define LIST_MAX 192
#define NET_MAX 256
#define PUSH_LIMIT 12
#define UP 0
#define DOWN 1
#define LEVER_CEILING 6 /* a lever under a block: face 0 would leave its data empty */

typedef struct { s32 x, z; u8 y; } Cell;
typedef struct { Cell c; u32 due; u8 used; } Timer; /* used: 1 the part's own tick, 2 a look at it after loading */

static Cell queue[QUEUE_MAX];
static int queue_head, queue_count;
static Timer timers[TICKS_MAX];
static Cell sensors[LIST_MAX]; /* daylight sensors, hoppers and plates that are down: looked at every few ticks */
static int sensor_count;
static u32 now;
static f32 owed;
static struct { Cell c; u32 at; } burnt[32]; /* torch toggles of the last 60 ticks */

static const int step[6][3] = { {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}, {-1,0,0}, {1,0,0} };
/* the horizontal side numbers of wall_dx as face numbers, and back */
static const int side_face[4] = { 4, 5, 3, 2 };
static const int face_side[6] = { -1, -1, 3, 2, 0, 1 };

static int opposite(int d) { return d ^ 1; }

static int is_plate(int b) { return b >= BLOCK_STONE_PLATE && b <= BLOCK_IRON_PLATE; }
static int is_repeater(int b) { return b == BLOCK_REPEATER_OFF || b == BLOCK_REPEATER_ON; }
static int is_comparator(int b) { return b == BLOCK_COMPARATOR_OFF || b == BLOCK_COMPARATOR_ON; }
static int is_diode(int b) { return is_repeater(b) || is_comparator(b); }
static int is_button(int b) { return b == BLOCK_STONE_BUTTON || b == BLOCK_WOOD_BUTTON; }
static int is_piston(int b) { return b == BLOCK_PISTON || b == BLOCK_STICKY_PISTON; }
static int is_piston_base(int b) { return b == BLOCK_PISTON_BASE || b == BLOCK_STICKY_PISTON_BASE; }

int redstone_is_part(int b) { return is_rail(b) || (b >= BLOCK_REDSTONE_WIRE && b <= BLOCK_TRAPPED_CHEST) || b == BLOCK_REDSTONE_LAMP_OFF || b == BLOCK_REDSTONE_LAMP_ON; }

/* A full opaque cube carries power through itself. A block of redstone is a source instead. */
static int conducting(int b)
{
	return is_opaque(b) && b != BLOCK_REDSTONE_BLOCK && !is_leaves(b) && !is_piston(b) && !is_piston_base(b) && b != BLOCK_PISTON_HEAD;
}

/* The face of a lever, button, torch or hook that is against its block. */
static int mount_face(int b, int data)
{
	if (is_button(b) || b == BLOCK_TRIPWIRE_HOOK) return side_face[data & 3];
	return (data & 7) == LEVER_CEILING ? UP : data & 7;
}

int redstone_item(int b)
{
	if (b == BLOCK_REDSTONE_WIRE) return ITEM_REDSTONE;
	if (is_repeater(b)) return ITEM_REPEATER;
	if (is_comparator(b)) return ITEM_COMPARATOR;
	if (b == BLOCK_TRIPWIRE) return ITEM_STRING;
	if (b == BLOCK_PISTON_HEAD) return BLOCK_AIR;
	return block_def(b)->drop ? block_def(b)->drop : b;
}

/* ---- wire ---- */

/* The wire one step to side d of the wire at p, level, up or down the edge of a block. Returns 1 and its cell. */
static int wire_step(int x, int y, int z, int side, int *ny)
{
	int nx = x + wall_dx[side], nz = z + wall_dz[side], b = block_at(nx, y, nz);
	if (b == BLOCK_REDSTONE_WIRE) { *ny = y; return 1; }
	if (conducting(b)) {
		if (!conducting(block_at(x, y + 1, z)) && block_at(nx, y + 1, nz) == BLOCK_REDSTONE_WIRE) { *ny = y + 1; return 1; }
	} else if (block_at(nx, y - 1, nz) == BLOCK_REDSTONE_WIRE) { *ny = y - 1; return 1; }
	return 0;
}

/* Whether the wire reaches toward side: to wire, or to a part that gives or takes power there. */
static int wire_connects(int x, int y, int z, int side)
{
	int ny, b = block_at(x + wall_dx[side], y, z + wall_dz[side]);
	if (wire_step(x, y, z, side, &ny)) return 1;
	if (is_repeater(b)) return (side_face[bdata_get(x + wall_dx[side], y, z + wall_dz[side]) & 3] >> 1) == (side_face[side] >> 1);
	return b == BLOCK_REDSTONE_TORCH_ON || b == BLOCK_REDSTONE_TORCH_OFF || b == BLOCK_LEVER || is_button(b) || is_plate(b) || is_comparator(b) ||
		b == BLOCK_REDSTONE_BLOCK || b == BLOCK_DAYLIGHT_SENSOR || b == BLOCK_TRIPWIRE_HOOK || b == BLOCK_TRAPPED_CHEST || b == BLOCK_DETECTOR_RAIL;
}

/* BlockRedstoneWire.isProvidingWeakPower: the block below always, a side only when the wire points at it and does not turn away. */
static int wire_points(int x, int y, int z, int d)
{
	int mask = 0, side, want;
	if (d == DOWN) return 1;
	if (d == UP) return 0;
	for (side = 0; side < 4; ++side)
		if (wire_connects(x, y, z, side)) mask |= 1 << side;
	if (!mask) return 1;
	want = face_side[d];
	if (!(mask & (1 << want)) && !(mask & (1 << (want ^ 1)))) return 0;
	return !(mask & (want < 2 ? 12 : 3));
}

/* ---- power ---- */

static int viewers(int x, int y, int z)
{
	const TileEntity *t = container_tile();
	return t && inventory_open && t->x == x && t->y == y && t->z == z;
}

/* The power the block at x, y, z gives its neighbour in direction to. strong asks only for what goes on through a solid block. */
static int emit(int x, int y, int z, int to, int strong, int with_wire)
{
	int b = block_at(x, y, z), data;
	if (b == BLOCK_REDSTONE_BLOCK) return strong ? 0 : 15;
	if (is_button(b)) {
		data = bdata_get(x, y, z);
		return (data & 8) && (!strong || to == mount_face(b, data)) ? 15 : 0;
	}
	if (b >= BLOCK2_FIRST) {
		data = bdata_get(x, y, z);
		if (b == BLOCK_REDSTONE_WIRE) return with_wire && (data & 15) && wire_points(x, y, z, to) ? data & 15 : 0;
		if (b == BLOCK_REDSTONE_TORCH_ON) return strong ? (to == UP ? 15 : 0) : (to == mount_face(b, data) ? 0 : 15);
		if (b == BLOCK_LEVER) return (data & 8) && (!strong || to == mount_face(b, data)) ? 15 : 0;
		if (is_plate(b)) return !strong || to == DOWN ? data & 15 : 0;
		if (b == BLOCK_REPEATER_ON) return to == side_face[data & 3] ? 15 : 0;
		if (b == BLOCK_COMPARATOR_ON) return to == side_face[data & 3] ? data >> 4 : 0;
		if (b == BLOCK_DAYLIGHT_SENSOR) return strong ? 0 : data & 15;
		if (b == BLOCK_TRIPWIRE_HOOK) return (data & 4) && (!strong || to == mount_face(b, data)) ? 15 : 0;
		if (b == BLOCK_TRAPPED_CHEST) return (!strong || to == DOWN) && viewers(x, y, z) ? 1 : 0;
		if (b == BLOCK_DETECTOR_RAIL) return (data & RAIL_POWERED) && (!strong || to == DOWN) ? 15 : 0;
	}
	return 0;
}

/* What a solid block has been given, World.getBlockPowerInput. */
static int block_power(int x, int y, int z, int with_wire)
{
	int d, best = 0, p;
	for (d = 0; d < 6; ++d) {
		p = emit(x + step[d][0], y + step[d][1], z + step[d][2], opposite(d), 1, with_wire);
		if (p > best) best = p;
	}
	return best;
}

/* The power arriving at x, y, z from the neighbour in direction d. */
static int from_side(int x, int y, int z, int d, int with_wire)
{
	int nx = x + step[d][0], ny = y + step[d][1], nz = z + step[d][2];
	if (conducting(block_at(nx, ny, nz))) return block_power(nx, ny, nz, with_wire);
	return emit(nx, ny, nz, opposite(d), 0, with_wire);
}

int powered_at(int x, int y, int z)
{
	int d, best = 0, p;
	for (d = 0; d < 6; ++d) {
		p = from_side(x, y, z, d, 1);
		if (p > best) best = p;
	}
	return best;
}

/* ---- queue and timers ---- */

static void push(int x, int y, int z)
{
	int i, b;
	if (y < 0 || y >= CHUNK_HEIGHT) return;
	b = block_at(x, y, z);
	if (!redstone_is_part(b) && b != BLOCK_TNT && !is_door(b) && b != BLOCK_TRAPDOOR && b != BLOCK_FENCE_GATE && b != BLOCK_NOTEBLOCK) return;
	for (i = 0; i < queue_count; ++i) {
		const Cell *c = &queue[(queue_head + i) % QUEUE_MAX];
		if (c->x == x && c->z == z && c->y == y) return;
	}
	if (queue_count >= QUEUE_MAX) return;
	queue[(queue_head + queue_count++) % QUEUE_MAX] = (Cell){ x, z, (u8)y };
}

/* Everything within two steps: a solid block passes power on to its own neighbours. */
void redstone_notify(int x, int y, int z)
{
	int dx, dy, dz;
	for (dy = -2; dy <= 2; ++dy)
		for (dx = -2; dx <= 2; ++dx)
			for (dz = -2; dz <= 2; ++dz)
				if (abs(dx) + abs(dy) + abs(dz) <= 2) push(x + dx, y + dy, z + dz);
}

static int loaded(int x, int z) { return find_chunk(chunk_coordinate(x), chunk_coordinate(z)) != NULL; }

static void schedule_as(int x, int y, int z, int delay, int as)
{
	int i, slot = -1;
	for (i = 0; i < TICKS_MAX; ++i) {
		if (timers[i].used && timers[i].c.x == x && timers[i].c.z == z && timers[i].c.y == y) return;
		if (!timers[i].used && slot < 0) slot = i;
	}
	if (slot < 0) return;
	timers[slot] = (Timer){ { x, z, (u8)y }, now + (u32)delay, (u8)as };
}

static void schedule(int x, int y, int z, int delay) { schedule_as(x, y, z, delay, 1); }

static void watch(int x, int y, int z)
{
	int i;
	for (i = 0; i < sensor_count; ++i)
		if (sensors[i].x == x && sensors[i].z == z && sensors[i].y == y) return;
	if (sensor_count < LIST_MAX) sensors[sensor_count++] = (Cell){ x, z, (u8)y };
}

static void set_data(int x, int y, int z, int data)
{
	bdata_set(x, y, z, (u8)data);
	mark_neighbourhood_dirty(x, z);
	redstone_notify(x, y, z);
}

/* Swaps a part for its other state, keeping its data. */
static void swap(int x, int y, int z, int block)
{
	int data = bdata_get(x, y, z);
	set_block(x, y, z, (BlockId)block);
	bdata_set(x, y, z, (u8)data);
	redstone_notify(x, y, z);
}

/* ---- wire network ---- */

static void solve_wires(int x, int y, int z)
{
	static Cell net[NET_MAX];
	static u8 power[NET_MAX], was[NET_MAX];
	static s16 link[NET_MAX][4];
	int count = 1, i, j, side, level, d;
	net[0] = (Cell){ x, z, (u8)y };
	for (i = 0; i < count; ++i) {
		for (side = 0; side < 4; ++side) {
			int ny, nx = net[i].x + wall_dx[side], nz = net[i].z + wall_dz[side];
			link[i][side] = -1;
			if (!wire_step(net[i].x, net[i].y, net[i].z, side, &ny)) continue;
			for (j = 0; j < count; ++j)
				if (net[j].x == nx && net[j].z == nz && net[j].y == ny) break;
			if (j == count) {
				if (count >= NET_MAX) continue;
				net[count++] = (Cell){ nx, nz, (u8)ny };
			}
			link[i][side] = (s16)j;
		}
	}
	for (i = 0; i < count; ++i) {
		int best = 0;
		for (d = 0; d < 6; ++d) {
			int p;
			if (block_at(net[i].x + step[d][0], net[i].y + step[d][1], net[i].z + step[d][2]) == BLOCK_REDSTONE_WIRE) continue;
			p = from_side(net[i].x, net[i].y, net[i].z, d, 0);
			if (p > best) best = p;
		}
		power[i] = (u8)best;
		was[i] = (u8)(bdata_get(net[i].x, net[i].y, net[i].z) & 15);
	}
	/* a step along the wire loses one */
	for (level = 15; level > 1; --level)
		for (i = 0; i < count; ++i) {
			if (power[i] != level) continue;
			for (side = 0; side < 4; ++side)
				if (link[i][side] >= 0 && power[link[i][side]] < level - 1) power[link[i][side]] = (u8)(level - 1);
		}
	/* the cells solved here need no solving of their own */
	for (i = 0; i < queue_count; ++i) {
		Cell *c = &queue[(queue_head + i) % QUEUE_MAX];
		for (j = 0; j < count; ++j)
			if (net[j].x == c->x && net[j].z == c->z && net[j].y == c->y) { c->y = 255; break; }
	}
	for (i = 0; i < count; ++i) {
		if (power[i] == was[i]) continue;
		bdata_set(net[i].x, net[i].y, net[i].z, power[i]);
		mark_neighbourhood_dirty(net[i].x, net[i].z);
	}
	for (i = 0; i < count; ++i) {
		int dx, dy, dz;
		if (power[i] == was[i]) continue;
		for (dy = -2; dy <= 2; ++dy)
			for (dx = -2; dx <= 2; ++dx)
				for (dz = -2; dz <= 2; ++dz)
					if (abs(dx) + abs(dy) + abs(dz) <= 2 && block_at(net[i].x + dx, net[i].y + dy, net[i].z + dz) != BLOCK_REDSTONE_WIRE)
						push(net[i].x + dx, net[i].y + dy, net[i].z + dz);
	}
}

/* ---- repeaters and comparators ---- */

/* The input behind a diode that sends toward face out, at the full strength of what is there. */
static int diode_rear(int x, int y, int z, int out)
{
	int d = opposite(out), p = from_side(x, y, z, d, 1);
	int nx = x + step[d][0], nz = z + step[d][2];
	if (block_at(nx, y, nz) == BLOCK_REDSTONE_WIRE && (bdata_get(nx, y, nz) & 15) > p) p = bdata_get(nx, y, nz) & 15;
	return p;
}

/* What a side of a diode receives: wire, a block of redstone or another diode facing in. Repeaters take only diodes, as a lock. */
static int diode_side(int x, int y, int z, int out, int diodes_only)
{
	int best = 0, d, p;
	for (d = 2; d < 6; ++d) {
		int nx = x + step[d][0], nz = z + step[d][2], b;
		if ((d >> 1) == (out >> 1)) continue;
		b = block_at(nx, y, nz);
		p = 0;
		if (b == BLOCK_REPEATER_ON || b == BLOCK_COMPARATOR_ON) p = emit(nx, y, nz, opposite(d), 1, 1);
		else if (!diodes_only && b == BLOCK_REDSTONE_WIRE) p = bdata_get(nx, y, nz) & 15;
		else if (!diodes_only && b == BLOCK_REDSTONE_BLOCK) p = 15;
		if (p > best) best = p;
	}
	return best;
}

/* The comparator's reading of a container or block behind it, or -1 when there is nothing to read. */
static int fill_signal(int x, int y, int z)
{
	int b = block_at(x, y, z), i, slots, used = 0;
	const TileEntity *t;
	f32 fill = 0.0f;
	if (b == BLOCK_CAKE) return (6 - bdata_get(x, y, z)) * 2 + 2;
	if (b == BLOCK_DETECTOR_RAIL) return carts_reading(x, y, z);
	if (b == BLOCK_CAULDRON) return bdata_get(x, y, z);
	if (b != BLOCK_CHEST && b != BLOCK_TRAPPED_CHEST && b != BLOCK_FURNACE && b != BLOCK_FURNACE_LIT && b != BLOCK_BREWING_STAND && b != BLOCK_DISPENSER && b != BLOCK_DROPPER && b != BLOCK_HOPPER) return -1;
	t = tile_find(x, y, z);
	if (!t) return 0;
	slots = tile_slot_count(t->type);
	for (i = 0; i < slots; ++i) {
		if (!t->slots[i].count) continue;
		fill += (f32)t->slots[i].count / (f32)item_stack_max(t->slots[i].item);
		++used;
	}
	return (int)floorf(fill / (f32)slots * 14.0f) + (used > 0);
}

static int comparator_output(int x, int y, int z, int data)
{
	int out = side_face[data & 3], d = opposite(out), nx = x + step[d][0], nz = z + step[d][2];
	int rear = fill_signal(nx, y, nz), side = diode_side(x, y, z, out, 0);
	if (rear < 0 && conducting(block_at(nx, y, nz)) && diode_rear(x, y, z, out) < 15) rear = fill_signal(nx + step[d][0], y, nz + step[d][2]);
	if (rear < 0) rear = diode_rear(x, y, z, out);
	if (data & 4) return rear > side ? rear - side : 0;
	return rear >= side ? rear : 0;
}

/* ---- pistons ---- */

static int piston_powered(int x, int y, int z, int facing)
{
	int d;
	/* quasi connectivity: the cell above counts too */
	for (d = 0; d < 6; ++d)
		if (d != facing && from_side(x, y, z, d, 1)) return 1;
	for (d = 0; d < 6; ++d)
		if (d != DOWN && from_side(x, y + 1, z, d, 1)) return 1;
	return 0;
}

/* 0 the piston cannot move it, 1 it goes along, 2 it breaks: Material.getMobilityFlag and the blocks that set their own, with anything that keeps a tile entity held fast. */
static int mobility(int b)
{
	const BlockDef *def = block_def(b);
	switch (b) {
	case BLOCK_OBSIDIAN: case BLOCK_BEDROCK: case BLOCK_CHEST: case BLOCK_TRAPPED_CHEST: case BLOCK_ENDER_CHEST: case BLOCK_FURNACE: case BLOCK_FURNACE_LIT:
	case BLOCK_DISPENSER: case BLOCK_DROPPER: case BLOCK_HOPPER: case BLOCK_BREWING_STAND: case BLOCK_ENCHANTING_TABLE: case BLOCK_JUKEBOX: case BLOCK_NOTEBLOCK:
	case BLOCK_ANVIL: case BLOCK_ANVIL_X: case BLOCK_MOB_SPAWNER: case BLOCK_SIGN_STANDING: case BLOCK_SIGN_WALL: case BLOCK_DAYLIGHT_SENSOR: case BLOCK_BEACON:
	case BLOCK_END_PORTAL_FRAME: case BLOCK_END_PORTAL: case BLOCK_NETHER_PORTAL: case BLOCK_PISTON_HEAD:
		return 0;
	case BLOCK_LEVER: case BLOCK_REDSTONE_WIRE: case BLOCK_REDSTONE_TORCH_ON: case BLOCK_REDSTONE_TORCH_OFF: case BLOCK_TRIPWIRE: case BLOCK_TRIPWIRE_HOOK: case BLOCK_CAKE:
	case BLOCK_FLOWER_POT: case BLOCK_COCOA: case BLOCK_CACTUS: case BLOCK_PUMPKIN: case BLOCK_JACK_O_LANTERN: case BLOCK_MELON: case BLOCK_COBWEB: case BLOCK_BED:
	case BLOCK_SNOW_LAYER: case BLOCK_FIRE: case BLOCK_DRAGON_EGG:
		return 2;
	default: break;
	}
	if (is_piston_base(b)) return 0;
	if (is_piston(b) || is_rail(b)) return 1;
	if (is_fluid(b) || is_leaves(b) || is_door(b) || is_diode(b) || is_plate(b) || is_button(b) || (b >= BLOCK_SKULL_BLOCK_CREEPER && b <= BLOCK_SKULL_BLOCK_ZOMBIE) || is_double_plant(b) ||
		(def->flags & (BF_TORCH | BF_CROSS | BF_WALL | BF_FLAT | BF_PLANT | BF_CROP))) return 2;
	return 1;
}

PistonSlide piston_slides[SLIDE_MAX];
int piston_slide_count;

static void slide_add(int x, int y, int z, int dir, int block, int data, int hide)
{
	int i, slot = -1;
	f32 dx = (f32)x - player_x, dz = (f32)z - player_z;
	if (dx * dx + dz * dz > 32.0f * 32.0f) return; /* too far off to be seen, and each costs a second build of the mesh */
	for (i = 0; i < SLIDE_MAX; ++i) {
		PistonSlide *s = &piston_slides[i];
		if (!s->active) { if (slot < 0) slot = i; }
		else if (s->hide && hide && s->x == x && s->y == y && s->z == z) { slot = i; break; }
	}
	if (slot < 0) return;
	if (!piston_slides[slot].active) ++piston_slide_count;
	piston_slides[slot] = (PistonSlide){ .x = x, .z = z, .y = (u8)y, .active = 1, .hide = (u8)hide, .dir = (u8)dir, .data = (u8)data, .block = (u16)block };
}

static void slides_update(f32 ticks)
{
	int i;
	if (!piston_slide_count) return;
	for (i = 0; i < SLIDE_MAX; ++i) {
		PistonSlide *s = &piston_slides[i];
		int was = s->age < SLIDE_TICKS;
		if (!s->active) continue;
		s->age += ticks;
		if (s->age < SLIDE_TICKS) continue;
		if (s->hide && was) {
			mark_neighbourhood_dirty(s->x, s->z); /* now it goes into the mesh */
			s->block = 0;
			continue;
		}
		if (s->hide && s->age < 40.0f && !mesh_slice_current(s->x, s->z)) continue;
		s->active = 0;
		--piston_slide_count;
	}
}

/* Mobs and dropped things in the way of a moving block go with it, as far as its front face. */
static void shove_things(int x, int y, int z, int d)
{
	const int axis = d < 2 ? 1 : d < 4 ? 2 : 0;
	const f32 way = (f32)step[d][axis], front = (f32)(axis == 0 ? x : axis == 1 ? y : z) + (way > 0.0f ? 1.0f : 0.0f);
	int i;
	for (i = 0; i < MOB_MAX; ++i) {
		Mob *m = &mobs[i];
		f32 hw, h, *at, past;
		if (!m->active || m->seat) continue;
		hw = mobs_half_width(i);
		h = mobs_height(i);
		if (m->x + hw <= (f32)x || m->x - hw >= (f32)(x + 1) || m->z + hw <= (f32)z || m->z - hw >= (f32)(z + 1) || m->y + h <= (f32)y || m->y >= (f32)(y + 1)) continue;
		at = axis == 0 ? &m->x : axis == 1 ? &m->y : &m->z;
		past = axis == 1 ? (way > 0.0f ? 0.0f : -h) : way * hw;
		if (solid_at(floor_to_int(m->x + (f32)step[d][0]), floor_to_int(m->y + 0.1f + (f32)step[d][1]), floor_to_int(m->z + (f32)step[d][2]))) continue;
		*at = front + past + way * 0.01f;
		if (axis == 1) m->fall_peak = m->y;
	}
	for (i = 0; i < ENTITY_MAX; ++i) {
		Entity *e = &entities[i];
		if (!e->active || floor_to_int(e->x) != x || floor_to_int(e->y + 0.05f) != y || floor_to_int(e->z) != z) continue;
		if (solid_at(x + step[d][0], y + step[d][1], z + step[d][2])) continue;
		if (axis == 0) e->x = front + way * 0.13f;
		else if (axis == 1) e->y = front + (way > 0.0f ? 0.01f : -0.3f);
		else e->z = front + way * 0.13f;
		e->ground = 0;
	}
}

static void shove_player(int x, int y, int z, int d)
{
	shove_things(x, y, z, d);
	if (!block_overlaps_player(x, y, z)) return;
	player_x += (f32)step[d][0];
	player_y += (f32)step[d][1];
	player_z += (f32)step[d][2];
}

static void move_block(int x, int y, int z, int d)
{
	int b = block_at(x, y, z), data = bdata_get(x, y, z);
	int nx = x + step[d][0], ny = y + step[d][1], nz = z + step[d][2];
	set_block(x, y, z, BLOCK_AIR);
	set_block(nx, ny, nz, (BlockId)b);
	if (data) bdata_set(nx, ny, nz, (u8)data);
	slide_add(nx, ny, nz, d, 0, 0, 1);
	shove_player(nx, ny, nz, d);
}

static void break_for_piston(int x, int y, int z)
{
	int b = block_at(x, y, z), count = 1, drop;
	if (b == BLOCK_AIR || is_fluid(b)) return;
	if (survival_active && farm_is_crop(b)) farm_harvest(b, x, y, z);
	else if (survival_active && !(is_door(b) && (bdata_get(x, y, z) & 1))) { /* a door drops from its lower half */
		drop = block_natural_drop(b, &count);
		if (drop != BLOCK_AIR && count > 0) spawn_entity_item((f32)x + 0.5f, (f32)y + 0.3f, (f32)z + 0.5f, drop, count);
	}
	set_block(x, y, z, BLOCK_AIR);
}

static int extend(int x, int y, int z, int facing, int sticky)
{
	int n = 0, i, cx = x, cy = y, cz = z, b;
	for (;;) {
		cx += step[facing][0]; cy += step[facing][1]; cz += step[facing][2];
		if (cy <= 0 || cy >= CHUNK_HEIGHT - 1) return 0;
		b = block_at(cx, cy, cz);
		if (b == BLOCK_AIR || mobility(b) == 2) break;
		if (!mobility(b) || n >= PUSH_LIMIT) return 0;
		++n;
	}
	break_for_piston(cx, cy, cz);
	for (i = n; i >= 1; --i) move_block(x + step[facing][0] * i, y + step[facing][1] * i, z + step[facing][2] * i, facing);
	cx = x + step[facing][0]; cy = y + step[facing][1]; cz = z + step[facing][2];
	set_block(cx, cy, cz, BLOCK_PISTON_HEAD);
	bdata_set(cx, cy, cz, (u8)(facing | (sticky ? 8 : 0)));
	slide_add(cx, cy, cz, facing, 0, 0, 1);
	shove_player(cx, cy, cz, facing);
	set_block(x, y, z, sticky ? BLOCK_STICKY_PISTON_BASE : BLOCK_PISTON_BASE);
	bdata_set(x, y, z, (u8)(facing | 8));
	sound_play_piston(1, (f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f);
	redstone_notify(x, y, z);
	return 1;
}

static void retract(int x, int y, int z, int facing, int sticky)
{
	int hx = x + step[facing][0], hy = y + step[facing][1], hz = z + step[facing][2];
	set_block(x, y, z, sticky ? BLOCK_STICKY_PISTON : BLOCK_PISTON);
	bdata_set(x, y, z, (u8)facing);
	if (block_at(hx, hy, hz) == BLOCK_PISTON_HEAD) set_block(hx, hy, hz, BLOCK_AIR);
	/* the arm draws in over the open base */
	slide_add(x, y, z, 6, sticky ? BLOCK_STICKY_PISTON_BASE : BLOCK_PISTON_BASE, facing | 8, 1);
	slide_add(x, y, z, opposite(facing), BLOCK_PISTON_HEAD, facing | (sticky ? 8 : 0), 0);
	if (sticky) {
		int px = hx + step[facing][0], py = hy + step[facing][1], pz = hz + step[facing][2], b = block_at(px, py, pz);
		if (b != BLOCK_AIR && mobility(b) == 1) move_block(px, py, pz, opposite(facing));
	}
	sound_play_piston(0, (f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f);
	redstone_notify(x, y, z);
}

/* ---- dispensers, droppers, hoppers ---- */

/* Adds one of a stack to a container slot range. 1 when it went in. */
static int insert_one(TileEntity *t, int first, int slots, const ItemStack *from)
{
	int i;
	for (i = first; i < first + slots; ++i) {
		ItemStack *s = &t->slots[i];
		if (s->count && s->item == from->item && s->wear == from->wear && s->tag == from->tag && s->name == from->name && s->count < item_stack_max(s->item) && item_stack_max(s->item) > 1) {
			++s->count;
			return 1;
		}
	}
	for (i = first; i < first + slots; ++i) {
		if (t->slots[i].count) continue;
		t->slots[i] = *from;
		t->slots[i].count = 1;
		return 1;
	}
	return 0;
}

static int container_type(int b)
{
	if (b == BLOCK_CHEST || b == BLOCK_TRAPPED_CHEST) return TILE_CHEST;
	if (b == BLOCK_FURNACE || b == BLOCK_FURNACE_LIT) return TILE_FURNACE;
	if (b == BLOCK_BREWING_STAND) return TILE_BREWING;
	if (b == BLOCK_DISPENSER || b == BLOCK_DROPPER) return TILE_DISPENSER;
	if (b == BLOCK_HOPPER) return TILE_HOPPER;
	return 0;
}

/* Puts one item of from into the container at x, y, z, entering through face side. Furnaces take fuel from the sides and input from above. */
static int give_container(int x, int y, int z, const ItemStack *from, int side)
{
	int type = container_type(block_at(x, y, z));
	TileEntity *t;
	if (!type) return 0;
	t = tile_open(x, y, z, type);
	if (!t) return 0;
	if (type == TILE_FURNACE) return insert_one(t, side == UP ? 0 : 1, 1, from);
	return insert_one(t, 0, tile_slot_count(type), from);
}

static void throw_item(int x, int y, int z, int d, const ItemStack *s)
{
	ItemStack one = *s;
	one.count = 1;
	spawn_entity_flung((f32)(x + step[d][0]) + 0.5f, (f32)(y + step[d][1]) + 0.3f, (f32)(z + step[d][2]) + 0.5f, &one, step[d][0] * 0.1f, 0.1f, step[d][2] * 0.1f);
}

/* BlockDispenser.func_149941_e with the behaviours of Bootstrap: one item of a random filled slot. */
static void dispense(int x, int y, int z, int dropper)
{
	TileEntity *t = tile_find(x, y, z);
	int i, n = 0, pick = -1, d = bdata_get(x, y, z) & 7;
	int fx = x + step[d][0], fy = y + step[d][1], fz = z + step[d][2], front, egg;
	f32 cx = (f32)x + 0.5f + 0.7f * (f32)step[d][0], cy = (f32)y + 0.5f + 0.7f * (f32)step[d][1], cz = (f32)z + 0.5f + 0.7f * (f32)step[d][2];
	f32 dx = (f32)step[d][0], dy = (f32)step[d][1] + 0.1f, dz = (f32)step[d][2];
	ItemStack *s, one;
	if (!t && structure_loot_waiting(x, y, z)) t = tile_open(x, y, z, TILE_DISPENSER);
	if (t)
		for (i = 0; i < 9; ++i)
			if (t->slots[i].count && rand() % ++n == 0) pick = i;
	if (pick < 0) {
		sound_play_click_at((f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f, 1.0f, 1.2f); /* level event 1001, nothing in it */
		return;
	}
	s = &t->slots[pick];
	one = *s;
	one.count = 1;
	front = block_at(fx, fy, fz);
	if (!dropper || !container_type(front)) {
		/* what flies is loosed as from a bow (1002), the rest clicks out (1000) */
		if (!dropper && (s->item == ITEM_SNOWBALL || s->item == ITEM_EGG || s->item == ITEM_SPLASH_POTION || s->item == ITEM_EXPERIENCE_BOTTLE || s->item == ITEM_FIREWORKS)) sound_play_bow(1.2f);
		else if (dropper || (s->item != ITEM_ARROW && s->item != ITEM_FIRE_CHARGE)) sound_play_click_at((f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f, 1.0f, 1.0f);
		else if (s->item == ITEM_FIRE_CHARGE) sound_play_mob_at(MOB_GHAST, SOUND_MOB_ATTACK, cx, cy, cz);
		spawn_dispenser_smoke(x, y, z, step[d][0], step[d][2]);
	}
	if (dropper) {
		if (container_type(front)) {
			if (!give_container(fx, fy, fz, &one, opposite(d))) return;
		} else throw_item(x, y, z, d, &one);
	} else if (s->item == ITEM_ARROW) {
		arrow_shoot_block(cx, cy, cz, dx, dy, dz);
	} else if (s->item == ITEM_SNOWBALL || s->item == ITEM_EGG || s->item == ITEM_SPLASH_POTION || s->item == ITEM_EXPERIENCE_BOTTLE) {
		Projectile *p = projectile_throw(PROJECTILE_NO_SHOOTER, cx, cy, cz, dx, dy, dz, s->item == ITEM_SPLASH_POTION || s->item == ITEM_EXPERIENCE_BOTTLE ? 1.375f : 1.1f, 6.0f);
		if (p) {
			p->kind = s->item == ITEM_EGG ? PROJ_EGG : s->item == ITEM_SPLASH_POTION ? PROJ_POTION : s->item == ITEM_EXPERIENCE_BOTTLE ? PROJ_XP_BOTTLE : PROJ_SNOWBALL;
			p->potion = (u8)s->wear;
		}
	} else if (s->item == ITEM_FIREWORKS) {
		rocket_launch(cx, cy, cz, s);
	} else if (s->item == ITEM_FIRE_CHARGE) {
		projectile_fireball(PROJ_SMALL_FIREBALL, PROJECTILE_NO_SHOOTER, cx, cy, cz, dx, (f32)step[d][1], dz);
	} else if (s->item == BLOCK_TNT) {
		tnt_prime((f32)fx + 0.5f, (f32)fy, (f32)fz + 0.5f, 80);
	} else if (s->item == ITEM_WATER_BUCKET || s->item == ITEM_LAVA_BUCKET) {
		if (!replaceable_block(front)) { throw_item(x, y, z, d, &one); }
		else {
			if (s->item == ITEM_WATER_BUCKET && in_nether()) water_steams(fx, fy, fz);
			else set_block(fx, fy, fz, s->item == ITEM_WATER_BUCKET ? BLOCK_WATER_SOURCE : BLOCK_LAVA_SOURCE);
			s->item = ITEM_BUCKET;
			return;
		}
	} else if (s->item == ITEM_BUCKET && (front == BLOCK_WATER_SOURCE || front == BLOCK_LAVA_SOURCE)) {
		ItemStack full = one;
		full.item = front == BLOCK_WATER_SOURCE ? ITEM_WATER_BUCKET : ITEM_LAVA_BUCKET;
		set_block(fx, fy, fz, BLOCK_AIR);
		if (s->count == 1) { *s = full; return; }
		if (!insert_one(t, 0, 9, &full)) throw_item(x, y, z, d, &full);
	} else if (s->item == ITEM_FLINT_AND_STEEL) {
		if (front == BLOCK_TNT) {
			set_block(fx, fy, fz, BLOCK_AIR);
			tnt_prime((f32)fx + 0.5f, (f32)fy, (f32)fz + 0.5f, 80);
		} else if (front == BLOCK_AIR) fire_light(fx, fy, fz);
		if (++s->wear >= item_def(ITEM_FLINT_AND_STEEL)->durability) s->count = 0;
		return;
	} else if (s->item == ITEM_DYE_WHITE && farm_bonemeal(fx, fy, fz)) {
		/* used up below */
	} else if ((egg = item_egg_kind(s->item)) >= 0) {
		mobs_use_egg(egg, s->name, (f32)fx + 0.5f, (f32)fy, (f32)fz + 0.5f);
	} else if (item_def(s->item)->armor_slot && block_overlaps_player(fx, fy, fz) && !armor[item_def(s->item)->armor_slot - 1].count) {
		armor[item_def(s->item)->armor_slot - 1] = one;
	} else {
		throw_item(x, y, z, d, &one);
	}
	if (--s->count == 0) memset(s, 0, sizeof *s);
}

/* TileEntityHopper.updateHopper: one item out, one item in, then eight ticks of rest. */
static void hopper_tick(int x, int y, int z)
{
	int data = bdata_get(x, y, z), d = data & 7, i, moved = 0, above = block_at(x, y + 1, z);
	TileEntity *t = tile_open(x, y, z, TILE_HOPPER);
	if (!t || (data & 8)) return;
	for (i = 0; i < 5; ++i) {
		if (!t->slots[i].count) continue;
		if (!give_container(x + step[d][0], y + step[d][1], z + step[d][2], &t->slots[i], opposite(d))) continue;
		if (--t->slots[i].count == 0) memset(&t->slots[i], 0, sizeof t->slots[i]);
		moved = 1;
		break;
	}
	if (container_type(above)) {
		TileEntity *src = tile_find(x, y + 1, z);
		int first = 0, last = src ? tile_slot_count(src->type) : 0;
		/* only the output leaves a furnace through the bottom */
		if (src && src->type == TILE_FURNACE) first = 2;
		for (i = first; src && i < last; ++i) {
			if (!src->slots[i].count || !insert_one(t, 0, 5, &src->slots[i])) continue;
			if (--src->slots[i].count == 0) memset(&src->slots[i], 0, sizeof src->slots[i]);
			moved = 1;
			break;
		}
	} else if (!conducting(above)) {
		for (i = 0; i < ENTITY_MAX; ++i) {
			Entity *e = &entities[i];
			ItemStack s;
			if (!e->active || e->kind != ENTITY_ITEM || floor_to_int(e->x) != x || floor_to_int(e->z) != z || e->y < (f32)y + 0.6f || e->y >= (f32)y + 2.0f) continue;
			memset(&s, 0, sizeof s);
			s.item = e->item;
			s.wear = e->wear;
			s.count = 1;
			memcpy(s.ench, e->ench, sizeof s.ench);
			s.repair = e->repair;
			s.name = e->name;
			while (e->count && insert_one(t, 0, 5, &s)) { --e->count; moved = 1; }
			if (!e->count) e->active = 0;
			break;
		}
	}
	if (moved) redstone_notify(x, y, z);
}

/* ---- updates and ticks ---- */

static int burnt_out(int x, int y, int z, int add)
{
	int i, n = 0, slot = 0;
	for (i = 0; i < 32; ++i) {
		if (burnt[i].at && now - burnt[i].at <= 60 && burnt[i].c.x == x && burnt[i].c.z == z && burnt[i].c.y == y) ++n;
		if (burnt[i].at < burnt[slot].at) slot = i;
	}
	if (add) {
		burnt[slot].c = (Cell){ x, z, (u8)y };
		burnt[slot].at = now ? now : 1;
		++n;
	}
	return n >= 8;
}

static int torch_wanted(int x, int y, int z)
{
	return !from_side(x, y, z, bdata_get(x, y, z) & 7, 1);
}

/* A neighbour of x, y, z changed: react at once or set a time to. */
static void react(int x, int y, int z)
{
	int b = block_at(x, y, z), data = bdata_get(x, y, z), on;
	switch (b) {
	case BLOCK_REDSTONE_WIRE:
		solve_wires(x, y, z);
		break;
	case BLOCK_REDSTONE_TORCH_ON: case BLOCK_REDSTONE_TORCH_OFF:
		if (torch_wanted(x, y, z) != (b == BLOCK_REDSTONE_TORCH_ON)) schedule(x, y, z, 2);
		break;
	case BLOCK_REPEATER_OFF: case BLOCK_REPEATER_ON: {
		int out = side_face[data & 3], locked = diode_side(x, y, z, out, 1) > 0;
		if (locked != !!(data & 16)) set_data(x, y, z, data ^ 16);
		if (!locked && (diode_rear(x, y, z, out) > 0) != (b == BLOCK_REPEATER_ON)) schedule(x, y, z, (((data >> 2) & 3) + 1) * 2);
		break;
	}
	case BLOCK_COMPARATOR_OFF: case BLOCK_COMPARATOR_ON:
		if (comparator_output(x, y, z, data) != (data >> 4)) schedule(x, y, z, 2);
		break;
	case BLOCK_REDSTONE_LAMP_OFF:
		if (powered_at(x, y, z)) swap(x, y, z, BLOCK_REDSTONE_LAMP_ON);
		break;
	case BLOCK_REDSTONE_LAMP_ON:
		if (!powered_at(x, y, z)) schedule(x, y, z, 4);
		break;
	case BLOCK_PISTON: case BLOCK_STICKY_PISTON:
		if (piston_powered(x, y, z, data & 7)) schedule(x, y, z, 1);
		break;
	case BLOCK_PISTON_BASE: case BLOCK_STICKY_PISTON_BASE:
		if (!piston_powered(x, y, z, data & 7)) schedule(x, y, z, 2);
		break;
	case BLOCK_DISPENSER: case BLOCK_DROPPER:
		on = powered_at(x, y, z) > 0 || powered_at(x, y + 1, z) > 0;
		if (on && !(data & 8)) { bdata_set(x, y, z, (u8)(data | 8)); schedule(x, y, z, 4); }
		else if (!on && (data & 8)) bdata_set(x, y, z, (u8)(data & ~8));
		break;
	case BLOCK_HOPPER:
		on = powered_at(x, y, z) > 0;
		if (on != !!(data & 8)) bdata_set(x, y, z, (u8)(data ^ 8));
		break;
	case BLOCK_TNT:
		if (powered_at(x, y, z)) {
			set_block(x, y, z, BLOCK_AIR);
			tnt_prime((f32)x + 0.5f, (f32)y, (f32)z + 0.5f, 80);
		}
		break;
	case BLOCK_RAIL: case BLOCK_POWERED_RAIL: case BLOCK_ACTIVATOR_RAIL:
		rail_react(x, y, z);
		break;
	case BLOCK_NOTEBLOCK:
		/* TileEntityNote: sounds as the power comes on. The pitch is in the low bits. */
		on = powered_at(x, y, z) > 0;
		if (on != !!(data & 32)) {
			bdata_set(x, y, z, (u8)(data ^ 32));
			if (on) play_note(x, y, z);
		}
		break;
	default:
		/* doors, trapdoors and gates follow a change of power, and remember it in bit 4 of their data */
		if (is_door(b)) {
			int low = data & 1 ? y - 1 : y;
			on = powered_at(x, low, z) > 0 || powered_at(x, low + 1, z) > 0;
		} else if (b == BLOCK_TRAPDOOR || b == BLOCK_FENCE_GATE) on = powered_at(x, y, z) > 0;
		else break;
		if (on != !!(data & 16)) {
			bdata_set(x, y, z, (u8)(data ^ 16));
			device_set_open(x, y, z, on);
		}
		break;
	}
}

static void tick(int x, int y, int z)
{
	int b = block_at(x, y, z), data = bdata_get(x, y, z);
	switch (b) {
	case BLOCK_REDSTONE_TORCH_ON:
		if (torch_wanted(x, y, z)) break;
		if (burnt_out(x, y, z, 1)) {
			int i;
			sound_play_fizz_at((f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f);
			for (i = 0; i < 5; ++i) spawn_smoke((f32)x + 0.2f + (f32)(rand() % 100) * 0.006f, (f32)y + 0.2f + (f32)(rand() % 100) * 0.006f, (f32)z + 0.2f + (f32)(rand() % 100) * 0.006f, 0.0f, 0.0f, 0.0f, 1.0f);
		}
		swap(x, y, z, BLOCK_REDSTONE_TORCH_OFF);
		break;
	case BLOCK_REDSTONE_TORCH_OFF:
		if (!torch_wanted(x, y, z)) break;
		if (burnt_out(x, y, z, 0)) { schedule(x, y, z, 160); break; }
		swap(x, y, z, BLOCK_REDSTONE_TORCH_ON);
		break;
	case BLOCK_REPEATER_OFF: case BLOCK_REPEATER_ON: {
		int out = side_face[data & 3], in = diode_rear(x, y, z, out) > 0;
		if (data & 16) break;
		if (b == BLOCK_REPEATER_ON && !in) swap(x, y, z, BLOCK_REPEATER_OFF);
		else if (b == BLOCK_REPEATER_OFF) {
			swap(x, y, z, BLOCK_REPEATER_ON);
			/* a pulse shorter than the delay is stretched to it */
			if (!in) schedule(x, y, z, (((data >> 2) & 3) + 1) * 2);
		}
		break;
	}
	case BLOCK_COMPARATOR_OFF: case BLOCK_COMPARATOR_ON: {
		int level = comparator_output(x, y, z, data), want = level ? BLOCK_COMPARATOR_ON : BLOCK_COMPARATOR_OFF;
		bdata_set(x, y, z, (u8)((data & 15) | (level << 4)));
		if (want != b) swap(x, y, z, want);
		else redstone_notify(x, y, z);
		break;
	}
	case BLOCK_REDSTONE_LAMP_ON:
		if (!powered_at(x, y, z)) swap(x, y, z, BLOCK_REDSTONE_LAMP_OFF);
		break;
	case BLOCK_PISTON: case BLOCK_STICKY_PISTON:
		if (piston_powered(x, y, z, data & 7)) extend(x, y, z, data & 7, b == BLOCK_STICKY_PISTON);
		break;
	case BLOCK_PISTON_BASE: case BLOCK_STICKY_PISTON_BASE:
		if (!piston_powered(x, y, z, data & 7)) retract(x, y, z, data & 7, b == BLOCK_STICKY_PISTON_BASE);
		break;
	case BLOCK_DISPENSER: case BLOCK_DROPPER:
		dispense(x, y, z, b == BLOCK_DROPPER);
		redstone_notify(x, y, z);
		break;
	default:
		if (is_button(b) && (data & 8)) {
			sound_play_click_at((f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f, 0.3f, 0.5f);
			set_data(x, y, z, data & ~8);
		}
		break;
	}
}

/* ---- plates, tripwire and sensors ---- */

/* kind: 1 the player or a mob, 2 a dropped thing or arrow */
static void press(f32 x, f32 y, f32 z, int kind)
{
	int bx = floor_to_int(x), by = floor_to_int(y + 0.05f), bz = floor_to_int(z), b = block_at(bx, by, bz), data;
	if (b < BLOCK2_FIRST) return;
	data = bdata_get(bx, by, bz);
	if (is_plate(b)) {
		/* stone answers only to the living */
		if (b == BLOCK_STONE_PLATE && kind != 1) return;
		if (!data) {
			set_data(bx, by, bz, b == BLOCK_STONE_PLATE || b == BLOCK_WOOD_PLATE ? 15 : 1);
			sound_play_click_at((f32)bx + 0.5f, (f32)by + 0.1f, (f32)bz + 0.5f, 0.3f, 0.6f);
		}
		watch(bx, by, bz);
	} else if (b == BLOCK_TRIPWIRE && !(data & 1)) {
		set_data(bx, by, bz, data | 1);
		watch(bx, by, bz);
	} else if (b == BLOCK_WOOD_BUTTON && kind == 2 && !(data & 8)) {
		redstone_press_button(bx, by, bz, 30);
	}
}

/* How many things stand in the cell, for the weighted plates. */
static int weight_on(int x, int y, int z, int living_only)
{
	int i, n = 0;
#define ON_CELL(px, py, pz) (floor_to_int(px) == x && floor_to_int((py) + 0.05f) == y && floor_to_int(pz) == z)
	if (ON_CELL(player_x, player_y - PLAYER_EYE_HEIGHT, player_z)) ++n;
	for (i = 0; i < MOB_MAX; ++i)
		if (mobs[i].active && ON_CELL(mobs[i].x, mobs[i].y, mobs[i].z)) ++n;
	if (living_only) return n;
	for (i = 0; i < ENTITY_MAX; ++i)
		if (entities[i].active && ON_CELL(entities[i].x, entities[i].y, entities[i].z)) n += (int)entities[i].count;
	for (i = 0; i < ARROW_MAX; ++i)
		if (arrows[i].active && ON_CELL(arrows[i].x, arrows[i].y, arrows[i].z)) ++n;
#undef ON_CELL
	return n;
}

/* The two hooks of a line of string: facing each other, up to 40 blocks apart, with string all the way. */
static void hook_update(int x, int y, int z)
{
	int data = bdata_get(x, y, z), d = opposite(side_face[data & 3]), i, tripped = 0, on;
	for (i = 1; i <= 41; ++i) {
		int cx = x + step[d][0] * i, cz = z + step[d][2] * i, b = block_at(cx, y, cz);
		if (b == BLOCK_TRIPWIRE) { tripped |= bdata_get(cx, y, cz) & 1; continue; }
		on = b == BLOCK_TRIPWIRE_HOOK && side_face[bdata_get(cx, y, cz) & 3] == d && i > 1;
		if (on && tripped && !(data & 4)) {
			set_data(x, y, z, data | 4);
			set_data(cx, y, cz, bdata_get(cx, y, cz) | 4);
			sound_play_click_at((f32)x + 0.5f, (f32)y + 0.1f, (f32)z + 0.5f, 0.4f, 0.6f);
		} else if (!(on && tripped) && (data & 4)) set_data(x, y, z, data & ~4);
		return;
	}
	if (data & 4) set_data(x, y, z, data & ~4);
}

/* TileEntityDaylightDetector.updateEntity: the sky's light on it, less what the hour and weather take, times the height of the sun. */
static int daylight_power(int x, int y, int z)
{
	f32 phase = day_phase(), angle = 6.2831853f * (phase - 0.25f), bright;
	int level;
	bright = daylight_level(phase) * (1.0f - weather_rain() * 5.0f / 16.0f) * (1.0f - weather_thunder() * 5.0f / 16.0f);
	level = light_level_at(LIGHT_SKY, x, y, z) - (int)((1.0f - bright) * 11.0f);
	if (angle < 0.0f) angle += 6.2831853f;
	angle += ((angle < 3.14159265f ? 0.0f : 6.2831853f) - angle) * 0.2f;
	level = (int)floorf((f32)level * cosf(angle) + 0.5f);
	return level < 0 ? 0 : level > 15 ? 15 : level;
}

/* Looks at the watched cells: plates and string let go, hooks check their line. */
static void watched_tick(void)
{
	int i;
	for (i = 0; i < sensor_count; ++i) {
		Cell c = sensors[i];
		int b, data, keep = 1;
		if (!loaded(c.x, c.z)) continue;
		b = block_at(c.x, c.y, c.z);
		data = bdata_get(c.x, c.y, c.z);
		if (b == BLOCK_HOPPER) {
			if (now % 8 == 0) hopper_tick(c.x, c.y, c.z);
		} else if (b == BLOCK_DAYLIGHT_SENSOR) {
			if (now % 20 == 0) {
				int level = daylight_power(c.x, c.y, c.z);
				if (level != data) set_data(c.x, c.y, c.z, level);
			}
		} else if (is_plate(b)) {
			if (now % 10 == 0 && data) {
				int n = weight_on(c.x, c.y, c.z, b == BLOCK_STONE_PLATE), level;
				if (b == BLOCK_IRON_PLATE) level = (n + 9) / 10;
				else if (b == BLOCK_GOLD_PLATE) level = n;
				else level = n ? 15 : 0;
				if (level > 15) level = 15;
				if (level != data) {
					set_data(c.x, c.y, c.z, level);
					if (!level) sound_play_click_at((f32)c.x + 0.5f, (f32)c.y + 0.1f, (f32)c.z + 0.5f, 0.3f, 0.5f);
				}
				keep = level > 0;
			}
		} else if (b == BLOCK_TRIPWIRE) {
			if (now % 10 == 0 && (data & 1) && !weight_on(c.x, c.y, c.z, 0)) {
				set_data(c.x, c.y, c.z, data & ~1);
				keep = 0;
			}
		} else if (b == BLOCK_TRIPWIRE_HOOK) {
			if (now % 2 == 0) hook_update(c.x, c.y, c.z);
		} else if (b == BLOCK_DETECTOR_RAIL) {
			if (now % 20 == 0 && (data & RAIL_POWERED) && !carts_on(c.x, c.y, c.z)) {
				set_data(c.x, c.y, c.z, data & ~RAIL_POWERED);
				keep = 0;
			}
		} else if (b == BLOCK_TRAPPED_CHEST) {
			int on = viewers(c.x, c.y, c.z);
			if (on != !!(data & 64)) set_data(c.x, c.y, c.z, data ^ 64);
		} else keep = 0;
		if (!keep) sensors[i--] = sensors[--sensor_count];
	}
}

void redstone_update(f32 ticks)
{
	int i, budget;
	slides_update(ticks);
	owed += ticks;
	if (owed > 6.0f) owed = 6.0f;
	while (owed >= 1.0f) {
		owed -= 1.0f;
		++now;
		for (i = 0; i < MOB_MAX; ++i)
			if (mobs[i].active) press(mobs[i].x, mobs[i].y, mobs[i].z, 1);
		press(player_x, player_y - PLAYER_EYE_HEIGHT, player_z, 1);
		for (i = 0; i < ENTITY_MAX; ++i)
			if (entities[i].active) press(entities[i].x, entities[i].y, entities[i].z, 2);
		for (i = 0; i < ARROW_MAX; ++i)
			if (arrows[i].active && arrows[i].in_ground) press(arrows[i].x, arrows[i].y, arrows[i].z, 2);
		watched_tick();
		for (i = 0; i < TICKS_MAX; ++i) {
			int as = timers[i].used;
			if (!as || (s32)(now - timers[i].due) < 0) continue;
			if (!loaded(timers[i].c.x, timers[i].c.z)) { timers[i].due = now + 20; continue; }
			timers[i].used = 0;
			if (as == 2) react(timers[i].c.x, timers[i].c.y, timers[i].c.z);
			else tick(timers[i].c.x, timers[i].c.y, timers[i].c.z);
		}
		/* a bounded number of reactions a tick, so a clock cannot hold the frame */
		for (budget = 256; budget > 0 && queue_count; --budget) {
			Cell c = queue[queue_head];
			queue_head = (queue_head + 1) % QUEUE_MAX;
			--queue_count;
			if (c.y != 255) react(c.x, c.y, c.z);
		}
	}
}

static int watched_block(int b)
{
	return b == BLOCK_HOPPER || b == BLOCK_DAYLIGHT_SENSOR || is_plate(b) || b == BLOCK_TRIPWIRE || b == BLOCK_TRIPWIRE_HOOK || b == BLOCK_TRAPPED_CHEST || b == BLOCK_DETECTOR_RAIL;
}

void redstone_changed(int x, int y, int z, int old, int block)
{
	if (watched_block(block)) watch(x, y, z);
	if (redstone_is_part(old) || redstone_is_part(block) || block == BLOCK_REDSTONE_BLOCK || old == BLOCK_REDSTONE_BLOCK || block == BLOCK_TNT || is_door(block) || block == BLOCK_TRAPDOOR || block == BLOCK_FENCE_GATE || block == BLOCK_NOTEBLOCK || is_button(old) ||
		conducting(old) != conducting(block) || container_type(old) || container_type(block))
		redstone_notify(x, y, z);
}

void redstone_removed(int old, int block, int x, int y, int z, int data)
{
	int d = data & 7;
	if (old == BLOCK_PISTON_HEAD) {
		/* breaking the arm takes the piston with it; drawing it in has already put the base back */
		int bx = x - step[d][0], by = y - step[d][1], bz = z - step[d][2];
		if (is_piston_base(block_at(bx, by, bz))) {
			if (survival_active) spawn_entity_item((f32)bx + 0.5f, (f32)by + 0.3f, (f32)bz + 0.5f, (data & 8) ? BLOCK_STICKY_PISTON : BLOCK_PISTON, 1);
			set_block(bx, by, bz, BLOCK_AIR);
		}
	} else if (is_piston_base(old) && !is_piston(block)) {
		int hx = x + step[d][0], hy = y + step[d][1], hz = z + step[d][2];
		if (block_at(hx, hy, hz) == BLOCK_PISTON_HEAD) set_block(hx, hy, hz, BLOCK_AIR);
	}
}

void redstone_press_button(int x, int y, int z, int ticks)
{
	int data = bdata_get(x, y, z);
	if (data & 8) return;
	sound_play_click_at((f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f, 0.3f, 0.6f);
	set_data(x, y, z, data | 8);
	schedule(x, y, z, ticks);
}

void redstone_reset(void)
{
	int i;
	queue_head = queue_count = sensor_count = 0;
	memset(piston_slides, 0, sizeof piston_slides);
	piston_slide_count = 0;
	now = 0;
	owed = 0.0f;
	for (i = 0; i < TICKS_MAX; ++i) timers[i].used = 0;
	for (i = 0; i < 32; ++i) burnt[i].at = 0;
}

void redstone_rescan(void)
{
	u32 i;
	redstone_reset();
	for (i = 0; i < block_edit_count; ++i) {
		int b = block_edits[i].block, x = block_edits[i].x, y = block_edits[i].y, z = block_edits[i].z;
		if (watched_block(b)) watch(x, y, z);
		/* what was waiting on a time when the world was saved gets one again, once its chunk is there */
		if (is_button(b)) schedule(x, y, z, 20);
		else if (redstone_is_part(b)) schedule_as(x, y, z, 2, 2);
	}
}

void redstone_detector(int x, int y, int z)
{
	int data = bdata_get(x, y, z);
	watch(x, y, z);
	if (!(data & RAIL_POWERED)) set_data(x, y, z, data | RAIL_POWERED);
}

/* ---- the player ---- */

int redstone_usable(int b)
{
	return b == BLOCK_LEVER || b == BLOCK_WOOD_BUTTON || is_repeater(b) || is_comparator(b) || b == BLOCK_DISPENSER || b == BLOCK_DROPPER || b == BLOCK_HOPPER || b == BLOCK_TRAPPED_CHEST;
}

void redstone_use(int x, int y, int z)
{
	int b = block_at(x, y, z), data = bdata_get(x, y, z);
	TileEntity *t;
	if (b == BLOCK_LEVER) {
		sound_play_click_at((f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f, 0.3f, data & 8 ? 0.5f : 0.6f);
		set_data(x, y, z, data ^ 8);
	} else if (b == BLOCK_WOOD_BUTTON) redstone_press_button(x, y, z, 30);
	else if (is_repeater(b)) set_data(x, y, z, (data & ~12) | ((data + 4) & 12));
	else if (is_comparator(b)) { sound_play_click_at((f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f, 0.3f, data & 4 ? 0.5f : 0.55f); set_data(x, y, z, data ^ 4); }
	else if (b == BLOCK_DISPENSER || b == BLOCK_DROPPER) {
		if ((t = tile_open(x, y, z, TILE_DISPENSER))) container_open(UI_DISPENSER, t);
	} else if (b == BLOCK_HOPPER) {
		if ((t = tile_open(x, y, z, TILE_HOPPER))) container_open(UI_HOPPER, t);
	} else if (b == BLOCK_TRAPPED_CHEST) {
		if (!is_opaque(block_at(x, y + 1, z)) && (t = tile_open(x, y, z, TILE_CHEST))) { container_open(UI_CHEST, t); redstone_notify(x, y, z); }
	}
}

/* ---- placing ---- */

/* The face of the placed cell that touches the block clicked. */
static int clicked_face(void)
{
	int d;
	for (d = 0; d < 6; ++d)
		if (place_x + step[d][0] == target_x && place_y + step[d][1] == target_y && place_z + step[d][2] == target_z) return d;
	return DOWN;
}

static int sturdy(int x, int y, int z) { int b = block_at(x, y, z); return is_opaque(b) || b == BLOCK_REDSTONE_BLOCK || b == BLOCK_GLOWSTONE || b == BLOCK_HOPPER || is_piston(b); }

/* The horizontal side the player looks toward. */
static int look_dir(void)
{
	f32 dx = sinf(yaw), dz = cosf(yaw);
	if (fabsf(dx) >= fabsf(dz)) return dx > 0.0f ? 1 : 0;
	return dz > 0.0f ? 3 : 2;
}

/* BlockPistonBase.determineOrientation: the face turned to the player, up or down when looking steeply. */
static int face_player(void)
{
	if (pitch > 0.87f) return DOWN;
	if (pitch < -0.87f) return UP;
	return facing_to_player();
}

int redstone_place(int item)
{
	int b, data = 0, face = clicked_face();
	if (item == ITEM_REDSTONE) b = BLOCK_REDSTONE_WIRE;
	else if (item == ITEM_REPEATER) b = BLOCK_REPEATER_OFF;
	else if (item == ITEM_COMPARATOR) b = BLOCK_COMPARATOR_OFF;
	else if (item == ITEM_STRING) b = BLOCK_TRIPWIRE;
	else if (item >= BLOCK2_FIRST && redstone_is_part(item)) b = item;
	else return 0;
	if (place_y < 0 || place_y >= CHUNK_HEIGHT || !replaceable_block(block_at(place_x, place_y, place_z)) || block_at(place_x, place_y, place_z) == BLOCK_REDSTONE_WIRE) return 1;
	if (b == BLOCK_REDSTONE_WIRE || is_diode(b) || is_plate(b)) {
		if (!sturdy(place_x, place_y - 1, place_z)) return 1;
		if (is_diode(b)) data = look_dir();
	} else if (b == BLOCK_REDSTONE_TORCH_ON || b == BLOCK_LEVER) {
		if ((face == UP && b != BLOCK_LEVER) || !sturdy(target_x, target_y, target_z)) return 1;
		data = face == UP ? LEVER_CEILING : face;
	} else if (b == BLOCK_WOOD_BUTTON || b == BLOCK_TRIPWIRE_HOOK) {
		if (face < 2 || !sturdy(target_x, target_y, target_z)) return 1;
		data = face_side[face];
	} else if (b == BLOCK_HOPPER) {
		data = face == UP ? DOWN : face;
	} else if (is_piston(b) || b == BLOCK_DISPENSER || b == BLOCK_DROPPER) {
		data = face_player() | 16;
	} else if (b == BLOCK_TRAPPED_CHEST) {
		data = facing_to_player();
	}
	if (is_collidable(b) && block_overlaps_player(place_x, place_y, place_z)) return 1;
	bdata_set(place_x, place_y, place_z, (u8)data);
	set_block(place_x, place_y, place_z, (BlockId)b);
	bdata_set(place_x, place_y, place_z, (u8)data);
	mark_neighbourhood_dirty(place_x, place_z);
	redstone_notify(place_x, place_y, place_z);
	if (b != BLOCK_REDSTONE_WIRE) sound_play_place(b); /* ItemRedstone is silent */
	hand_swing();
	if (survival_active) consume_hand_item();
	return 1;
}

int redstone_supported(int b, int x, int y, int z)
{
	int data = bdata_get(x, y, z), d;
	if (is_rail(b)) return rail_supported(x, y, z);
	if (b == BLOCK_REDSTONE_WIRE || is_diode(b) || is_plate(b)) return sturdy(x, y - 1, z);
	if (b == BLOCK_REDSTONE_TORCH_ON || b == BLOCK_REDSTONE_TORCH_OFF || b == BLOCK_LEVER || b == BLOCK_WOOD_BUTTON || b == BLOCK_TRIPWIRE_HOOK) {
		d = mount_face(b, data);
		return sturdy(x + step[d][0], y + step[d][1], z + step[d][2]);
	}
	return -1;
}

/* ---- shapes ---- */

unsigned redstone_links(int b, int x, int y, int z)
{
	unsigned links = 0;
	int side, ny;
	if (b != BLOCK_REDSTONE_WIRE) return bdata_get(x, y, z);
	for (side = 0; side < 4; ++side) {
		if (!wire_connects(x, y, z, side)) continue;
		links |= 1u << side;
		if (wire_step(x, y, z, side, &ny) && ny > y) links |= 16u << side;
	}
	return links | (unsigned)(bdata_get(x, y, z) & 15) << 8;
}

/* A box given with its front toward -z and turned to face f. Vertical faces tip it onto its back or face. */
static void orient(ModelBox *m, int f, int x0, int y0, int z0, int x1, int y1, int z1)
{
	int lo[3], hi[3];
	switch (f) {
	case 3: lo[0] = x0; lo[1] = y0; lo[2] = z0; hi[0] = x1; hi[1] = y1; hi[2] = z1; break;
	case 2: lo[0] = 16 - x1; lo[1] = y0; lo[2] = 16 - z1; hi[0] = 16 - x0; hi[1] = y1; hi[2] = 16 - z0; break;
	case 4: lo[0] = z0; lo[1] = y0; lo[2] = 16 - x1; hi[0] = z1; hi[1] = y1; hi[2] = 16 - x0; break;
	case 5: lo[0] = 16 - z1; lo[1] = y0; lo[2] = x0; hi[0] = 16 - z0; hi[1] = y1; hi[2] = x1; break;
	case 0: lo[0] = x0; lo[1] = 16 - z1; lo[2] = y0; hi[0] = x1; hi[1] = 16 - z0; hi[2] = y1; break;
	default: lo[0] = x0; lo[1] = z0; lo[2] = 16 - y1; hi[0] = x1; hi[1] = z1; hi[2] = 16 - y0; break;
	}
	for (f = 0; f < 3; ++f) { m->min[f] = (u8)lo[f]; m->max[f] = (u8)hi[f]; }
}

/* A point given as for orient. */
static void orient_point(int f, f32 x, f32 y, f32 z, f32 out[3])
{
	switch (f) {
	case 3: out[0] = x; out[1] = y; out[2] = z; break;
	case 2: out[0] = 16.0f - x; out[1] = y; out[2] = 16.0f - z; break;
	case 4: out[0] = z; out[1] = y; out[2] = 16.0f - x; break;
	case 5: out[0] = 16.0f - z; out[1] = y; out[2] = x; break;
	case 0: out[0] = x; out[1] = 16.0f - z; out[2] = y; break;
	default: out[0] = x; out[1] = z; out[2] = 16.0f - y; break;
	}
}

/* The eight corners of a lever's stick in block units, corner x + 2 y + 4 z, its tip at y 1. Off it leans up its wall, on down. Texels are as near as the mesh's sixteenths get to the 40 degrees. */
void lever_stick(unsigned links, f32 at[8][3])
{
	static const s8 along[2][2] = { { 0, 2 }, { 6, 8 } }, away[2][2] = { { 2, 1 }, { 10, 9 } };
	int f = (int)(links & 7u), i, k;
	f = !links ? DOWN : f == LEVER_CEILING ? UP : f;
	for (i = 0; i < 8; ++i) {
		int tip = (i >> 1) & 1, side = (i >> 2) & 1;
		f32 lean = (f32)along[tip][side];
		orient_point(f, (i & 1) ? 9.0f : 7.0f, (links & 8u) ? 8.0f - lean : 8.0f + lean, (f32)away[tip][side], at[i]);
		for (k = 0; k < 3; ++k) at[i][k] /= 16.0f;
	}
}

static void box(ModelBox *m, int x0, int y0, int z0, int x1, int y1, int z1, int tile)
{
	memset(m, 0, sizeof *m);
	m->min[0] = x0; m->min[1] = y0; m->min[2] = z0;
	m->max[0] = x1; m->max[1] = y1; m->max[2] = z1;
	m->tile[0] = m->tile[1] = m->tile[2] = (u16)tile;
}

/* BlockLever.setBlockBoundsBasedOnState: one box round base and stick. */
int lever_bounds(unsigned links, ModelBox *out)
{
	int f = (int)(links & 7u);
	box(out, 4, 0, 4, 12, 10, 12, LEVER_TILE);
	if (f == LEVER_CEILING) orient(out, UP, 4, 4, 0, 12, 12, 10);
	else if (f > DOWN) orient(out, f, 5, 3, 0, 11, 13, 6);
	return 1;
}

/* A flat part on the floor: the picture seen from above, its sides too thin to matter. */
static int flat(ModelBox *out, int tile)
{
	box(out, 0, 0, 0, 16, 2, 16, tile);
	return 1;
}

/* The six tiles of a piston: its plate, its back, and sides whose picture points to the plate. */
static const u16 *piston_faces(int facing, int sticky)
{
	static u16 faces[2][6][6];
	/* where the top and the right of a picture point on each face, as model_face_texels lays them out */
	static const u8 up[6] = { 3, 2, 0, 0, 0, 0 }, right[6] = { 5, 5, 5, 5, 2, 2 };
	int kind, f, d;
	if (!faces[0][0][0])
		for (kind = 0; kind < 2; ++kind)
			for (f = 0; f < 6; ++f)
				for (d = 0; d < 6; ++d) {
					int turn = f == up[d] ? 0 : f == right[d] ? 1 : f == opposite(up[d]) ? 2 : 3;
					faces[kind][f][d] = (u16)(d == f ? (kind ? PISTON_STICKY_TILE : PISTON_TOP_TILE) : d == opposite(f) ? PISTON_BOTTOM_TILE : PISTON_SIDE_TILE + turn);
				}
	return faces[sticky][facing];
}

static const u16 *machine_faces(int facing, int dropper)
{
	static u16 faces[2][6][6];
	int kind, f, d;
	if (!faces[0][0][0])
		for (kind = 0; kind < 2; ++kind)
			for (f = 0; f < 6; ++f)
				for (d = 0; d < 6; ++d) {
					int front = (kind ? DROPPER_FRONT_TILE : DISPENSER_FRONT_TILE) + (f < 2);
					int plain = f < 2 || d < 2 ? FURNACE_TOP_TILE : FURNACE_SIDE_TILE;
					faces[kind][f][d] = (u16)(d == f ? front : plain);
				}
	return faces[dropper][facing];
}

int redstone_boxes(int b, unsigned links, ModelBox *out)
{
	int data = (int)links, f, i;
	if (is_rail(b)) return rail_boxes(b, links, out);
	switch (b) {
	case BLOCK_REDSTONE_WIRE: {
		/* GuiRedstone shades: off, weak, strong and full */
		int level = (int)(links >> 8) & 15, shade = !level ? 0 : level < 8 ? 1 : level < 15 ? 2 : 3;
		int mask = (int)links & 15, n = 0;
		int tile = DUST_TILE + shade;
		if (mask && !(mask & 3)) box(&out[n++], 0, 0, 0, 16, 1, 16, DUST_LINE_TILE + shade * 2 + 1);
		else if (mask && !(mask & 12)) box(&out[n++], 0, 0, 0, 16, 1, 16, DUST_LINE_TILE + shade * 2);
		else {
			int x0 = !mask || (mask & 1) ? 0 : 5, x1 = !mask || (mask & 2) ? 16 : 11;
			int z0 = !mask || (mask & 4) ? 0 : 5, z1 = !mask || (mask & 8) ? 16 : 11;
			box(&out[n++], x0, 0, z0, x1, 1, z1, tile);
		}
		if (links & 16u) box(&out[n++], 0, 0, 0, 1, 16, 16, DUST_LINE_TILE + shade * 2 + 1);
		if (links & 32u) box(&out[n++], 15, 0, 0, 16, 16, 16, DUST_LINE_TILE + shade * 2 + 1);
		if (links & 64u) box(&out[n++], 0, 0, 0, 16, 16, 1, DUST_LINE_TILE + shade * 2 + 1);
		if (links & 128u) box(&out[n++], 0, 0, 15, 16, 16, 16, DUST_LINE_TILE + shade * 2 + 1);
		return n;
	}
	case BLOCK_REDSTONE_TORCH_ON: case BLOCK_REDSTONE_TORCH_OFF: {
		int tile = b == BLOCK_REDSTONE_TORCH_ON ? RS_TORCH_ON_TILE : RS_TORCH_OFF_TILE;
		f = data & 7;
		box(out, 7, 0, 7, 9, 10, 9, tile);
		if (f >= 2) {
			/* a wall torch stands off its wall, a little up */
			int dx = step[f][0] * 6, dz = step[f][2] * 6;
			box(out, 7 + dx, 3, 7 + dz, 9 + dx, 13, 9 + dz, tile);
		}
		return 1;
	}
	case BLOCK_LEVER: {
		f = mount_face(b, data);
		/* the base sits on the block, the handle leans one way or the other */
		box(&out[0], 0, 0, 0, 0, 0, 0, COBBLESTONE_TILE);
		box(&out[1], 0, 0, 0, 0, 0, 0, LEVER_TILE);
		if (f == DOWN || !links) {
			box(&out[0], 5, 0, 4, 11, 3, 12, COBBLESTONE_TILE);
			box(&out[1], 7, 1, (data & 8) ? 9 : 5, 9, 11, (data & 8) ? 11 : 7, LEVER_TILE);
		} else {
			orient(&out[0], f, 5, 4, 0, 11, 12, 3);
			orient(&out[1], f, 7, (data & 8) ? 4 : 10, 3, 9, (data & 8) ? 6 : 12, 10);
		}
		return 2;
	}
	case BLOCK_WOOD_BUTTON:
		box(out, 0, 0, 0, 0, 0, 0, PLANKS_OAK_TILE);
		orient(out, side_face[data & 3], 5, 6, 0, 11, 10, (data & 8) ? 1 : 2);
		return 1;
	case BLOCK_STONE_PLATE: case BLOCK_WOOD_PLATE: case BLOCK_GOLD_PLATE: case BLOCK_IRON_PLATE:
		*out = block_def(b)->model[0];
		if (data & 15) { out->min[1] = 0; out->max[1] = 1; out->min[0] = out->min[2] = 1; out->max[0] = out->max[2] = 15; }
		else out->max[1] = 2;
		return 1;
	case BLOCK_REPEATER_OFF: case BLOCK_REPEATER_ON:
		f = data & 3;
		/* face order west, east, north, south to the picture order north, east, south, west */
		flat(out, (b == BLOCK_REPEATER_ON ? REPEATER_ON_TILE : REPEATER_OFF_TILE) + (f == 0 ? 3 : f == 1 ? 1 : f == 2 ? 0 : 2));
		/* one torch at the output; the other slides back a step for each tick of delay, and is a bar of bedrock while the repeater is locked */
		i = 6 + 2 * ((data >> 2) & 3);
		box(&out[1], 0, 0, 0, 0, 0, 0, b == BLOCK_REPEATER_ON ? RS_TORCH_ON_TILE : RS_TORCH_OFF_TILE);
		out[1].flip = 128;
		out[2] = out[1];
		orient(&out[1], side_face[f], 7, 2, 2, 9, 7, 4);
		if (data & 16) {
			box(&out[2], 0, 0, 0, 0, 0, 0, BEDROCK_TILE);
			orient(&out[2], side_face[f], 2, 2, i, 14, 4, i + 2);
		} else orient(&out[2], side_face[f], 7, 2, i, 9, 7, i + 2);
		return 3;
	case BLOCK_COMPARATOR_OFF: case BLOCK_COMPARATOR_ON:
		f = data & 3;
		flat(out, (b == BLOCK_COMPARATOR_ON ? COMPARATOR_ON_TILE : COMPARATOR_OFF_TILE) + (f == 0 ? 3 : f == 1 ? 1 : f == 2 ? 0 : 2));
		box(&out[1], 0, 0, 0, 0, 0, 0, (data & 4) ? RS_TORCH_ON_TILE : RS_TORCH_OFF_TILE);
		out[1].flip = 128;
		orient(&out[1], side_face[f], 7, 2, 2, 9, (data & 4) ? 7 : 4, 4);
		/* the two at the back burn with its power */
		box(&out[2], 0, 0, 0, 0, 0, 0, b == BLOCK_COMPARATOR_ON ? RS_TORCH_ON_TILE : RS_TORCH_OFF_TILE);
		out[2].flip = 128;
		out[3] = out[2];
		orient(&out[2], side_face[f], 4, 2, 11, 6, 7, 13);
		orient(&out[3], side_face[f], 10, 2, 11, 12, 7, 13);
		return 4;
	case BLOCK_PISTON: case BLOCK_STICKY_PISTON:
		box(out, 0, 0, 0, 16, 16, 16, PISTON_BOTTOM_TILE);
		out->faces = piston_faces(data & 7, b == BLOCK_STICKY_PISTON);
		return 1;
	case BLOCK_PISTON_BASE: case BLOCK_STICKY_PISTON_BASE:
		f = data & 7;
		box(out, 0, 0, 0, 0, 0, 0, PISTON_BOTTOM_TILE);
		orient(out, f, 0, 0, 4, 16, 16, 16);
		out->faces = piston_faces(f, b == BLOCK_STICKY_PISTON_BASE);
		return 1;
	case BLOCK_PISTON_HEAD:
		f = data & 7;
		box(&out[0], 0, 0, 0, 0, 0, 0, (data & 8) ? PISTON_STICKY_TILE : PISTON_TOP_TILE);
		box(&out[1], 0, 0, 0, 0, 0, 0, PISTON_INNER_TILE);
		orient(&out[0], f, 0, 0, 0, 16, 16, 4);
		orient(&out[1], f, 6, 6, 4, 10, 10, 16);
		out[0].faces = piston_faces(f, (data & 8) != 0);
		return 2;
	case BLOCK_DISPENSER: case BLOCK_DROPPER:
		box(out, 0, 0, 0, 16, 16, 16, FURNACE_SIDE_TILE);
		out->faces = machine_faces((data & 16) ? data & 7 : 2, b == BLOCK_DROPPER);
		return 1;
	case BLOCK_HOPPER:
		for (i = 0; i < 3; ++i) out[i] = block_def(b)->model[i];
		f = data & 7;
		if (f >= 2) { box(&out[2], 0, 0, 0, 0, 0, 0, HOPPER_OUTSIDE_TILE); orient(&out[2], f, 6, 4, 0, 10, 8, 4); }
		return 3;
	case BLOCK_TRIPWIRE_HOOK:
		f = side_face[data & 3];
		box(&out[0], 0, 0, 0, 0, 0, 0, PLANKS_OAK_TILE);
		box(&out[1], 0, 0, 0, 0, 0, 0, TRIPWIRE_HOOK_TILE);
		/* the plate is against the wall, which is behind */
		orient(&out[0], f, 6, 1, 0, 10, 9, 2);
		orient(&out[1], f, 7, (data & 4) ? 4 : 6, 2, 9, (data & 4) ? 6 : 8, 7);
		return 2;
	case BLOCK_TRIPWIRE:
		box(out, 0, 1, 0, 16, 2, 16, TRIPWIRE_TILE);
		return 1;
	}
	return 0;
}

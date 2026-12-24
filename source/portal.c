#include "portal.h"
#include "achievements.h"
#include "ambience.h"
#include "blockdata.h"
#include "blocks.h"
#include "arrows.h"
#include "boats.h"
#include "carts.h"
#include "chunks.h"
#include "effects.h"
#include "gameplay.h"
#include "gui.h"
#include "items.h"
#include "lighting.h"
#include "menu.h"
#include "mesh.h"
#include "mobs.h"
#include "save.h"
#include "spawn.h"
#include "sound.h"
#include "state.h"
#include "survival.h"
#include "container.h"
#include "world.h"
#include "world_edit.h"

#define FRAME_MAX 21
#define STAND_TICKS 80.0f /* EntityPlayer.getMaxInPortalTime; a creative player goes at once */
#define COOLDOWN_TICKS 10.0f /* EntityPlayer.getPortalCooldown */
#define SEARCH_REACH 128
#define BUILD_REACH 16
#define WORLD_REACH 29999872 /* past this the game clamps an arrival */

s32 portal_cells[PORTAL_MAX][3];
int portal_cell_count;
s32 end_portal_cells[END_PORTAL_MAX][3];
int end_portal_cell_count;

static f32 standing, cooldown, view, spin;
static int turned; /* the way the player walked in, as a Direction: 0 +z, 1 -x, 2 -z, 3 +x */
static f32 last_x, last_z;

/* Direction.offsetX and offsetZ */
static const s8 way_x[4] = { 0, -1, 0, 1 }, way_z[4] = { 1, 0, -1, 0 };

/* ---- the frame, BlockPortal.Size ---- */

typedef struct {
	int x, y, z; /* the lowest corner, at the frame's near side */
	int width, height, filled;
	int along; /* the direction the frame runs from the corner */
	int axis;
} Frame;

static int may_fill(int block) { return block == BLOCK_AIR || block == BLOCK_FIRE || block == BLOCK_NETHER_PORTAL; }

/* Cells from here to the obsidian that way, over a floor of obsidian. 0 when there is none. */
static int run_to_side(int x, int y, int z, int way)
{
	int i;
	for (i = 0; i < 22; ++i) {
		int ax = x + way_x[way] * i, az = z + way_z[way] * i;
		if (!may_fill(block_at(ax, y, az)) || block_at(ax, y - 1, az) != BLOCK_OBSIDIAN) break;
	}
	return block_at(x + way_x[way] * i, y, z + way_z[way] * i) == BLOCK_OBSIDIAN ? i : 0;
}

static int frame_height(Frame *f)
{
	const int back = (f->along + 2) & 3;
	int h, i;
	for (h = 0; h < FRAME_MAX; ++h) {
		for (i = 0; i < f->width; ++i) {
			int x = f->x + way_x[f->along] * i, z = f->z + way_z[f->along] * i, block = block_at(x, f->y + h, z);
			if (!may_fill(block)) goto top;
			if (block == BLOCK_NETHER_PORTAL) ++f->filled;
			if (i == 0) {
				if (block_at(x + way_x[back], f->y + h, z + way_z[back]) != BLOCK_OBSIDIAN) goto top;
			} else if (i == f->width - 1 && block_at(x + way_x[f->along], f->y + h, z + way_z[f->along]) != BLOCK_OBSIDIAN) goto top;
		}
	}
top:
	for (i = 0; i < f->width; ++i)
		if (block_at(f->x + way_x[f->along] * i, f->y + h, f->z + way_z[f->along] * i) != BLOCK_OBSIDIAN) return 0;
	return h >= 3 && h <= FRAME_MAX ? h : 0;
}

/* The frame about a cell, looked for along one axis. 0 when it is not whole. */
static int find_frame(Frame *f, int x, int y, int z, int axis)
{
	const int first = axis == 1 ? 3 : 2, low = y - FRAME_MAX;
	int n;
	f->axis = axis;
	f->along = axis == 1 ? 1 : 0;
	f->filled = 0;
	while (y > low && y > 0 && may_fill(block_at(x, y - 1, z))) --y;
	n = run_to_side(x, y, z, first) - 1;
	if (n < 0) return 0;
	f->x = x + way_x[first] * n;
	f->y = y;
	f->z = z + way_z[first] * n;
	f->width = run_to_side(f->x, y, f->z, f->along);
	if (f->width < 2 || f->width > FRAME_MAX) return 0;
	f->height = frame_height(f);
	return f->height != 0;
}

static int busy; /* the cells of one portal change together */

int portal_light(int x, int y, int z)
{
	Frame f;
	int i, h;
	if (in_end()) return 0; /* BlockFire.onBlockAdded: only a world numbered 0 or less takes one */
	if (!(find_frame(&f, x, y, z, 1) && !f.filled) && !(find_frame(&f, x, y, z, 2) && !f.filled)) return 0;
	busy = 1;
	for (i = 0; i < f.width; ++i)
		for (h = 0; h < f.height; ++h) {
			int px = f.x + way_x[f.along] * i, pz = f.z + way_z[f.along] * i;
			set_block(px, f.y + h, pz, BLOCK_NETHER_PORTAL);
			if (block_at(px, f.y + h, pz) == BLOCK_NETHER_PORTAL) bdata_set(px, f.y + h, pz, (u8)f.axis);
		}
	busy = 0;
	return 1;
}

static int frame_holds(int x, int y, int z)
{
	Frame f;
	const int axis = bdata_get(x, y, z) == 2 ? 2 : 1;
	return find_frame(&f, x, y, z, axis) && f.filled >= f.width * f.height;
}

/* Every cell joined to this one goes: once one is out, no neighbour's count is full any more. */
static void put_out(int x, int y, int z)
{
	static s32 stack[FRAME_MAX * FRAME_MAX * 4][3];
	const int axis = bdata_get(x, y, z) == 2 ? 2 : 1, dx = axis == 1, dz = axis == 2;
	int n = 0;
	stack[n][0] = x; stack[n][1] = y; stack[n][2] = z;
	++n;
	while (n) {
		int k;
		--n;
		x = stack[n][0]; y = stack[n][1]; z = stack[n][2];
		if (block_at(x, y, z) != BLOCK_NETHER_PORTAL) continue;
		set_block(x, y, z, BLOCK_AIR);
		if (block_at(x, y, z) == BLOCK_NETHER_PORTAL) continue; /* the edit list is full */
		for (k = 0; k < 4; ++k) {
			int nx = x + (k == 0 ? dx : k == 1 ? -dx : 0), nz = z + (k == 0 ? dz : k == 1 ? -dz : 0), ny = y + (k == 2) - (k == 3);
			if (n >= (int)(sizeof stack / sizeof stack[0]) || block_at(nx, ny, nz) != BLOCK_NETHER_PORTAL) continue;
			stack[n][0] = nx; stack[n][1] = ny; stack[n][2] = nz;
			++n;
		}
	}
}

void portal_changed(int x, int y, int z, int old, int block)
{
	int k;
	if (busy || old == block || !(old == BLOCK_OBSIDIAN || old == BLOCK_NETHER_PORTAL)) return; /* nothing else can open a frame */
	busy = 1;
	for (k = 0; k < 6; ++k) {
		int nx = x + neighbour_offsets[k][0], ny = y + neighbour_offsets[k][1], nz = z + neighbour_offsets[k][2];
		if (block_at(nx, ny, nz) == BLOCK_NETHER_PORTAL && !frame_holds(nx, ny, nz)) put_out(nx, ny, nz);
	}
	busy = 0;
}

void portal_register(int x, int y, int z)
{
	int i;
	for (i = 0; i < portal_cell_count; ++i)
		if (portal_cells[i][0] == x && portal_cells[i][1] == y && portal_cells[i][2] == z) return;
	if (portal_cell_count >= PORTAL_MAX) return;
	portal_cells[i][0] = x;
	portal_cells[i][1] = y;
	portal_cells[i][2] = z;
	++portal_cell_count;
}

void end_portal_register(int x, int y, int z)
{
	int i;
	for (i = 0; i < end_portal_cell_count; ++i)
		if (end_portal_cells[i][0] == x && end_portal_cells[i][1] == y && end_portal_cells[i][2] == z) return;
	if (end_portal_cell_count >= END_PORTAL_MAX) return;
	end_portal_cells[i][0] = x;
	end_portal_cells[i][1] = y;
	end_portal_cells[i][2] = z;
	++end_portal_cell_count;
}

/* ---- the other side, Teleporter ---- */

/* Heights are compared as the game has them: the Overworld here lies 15 lower than its own. */
static f32 dimension_shift(int dimension) { return dimension == DIM_OVERWORLD ? (f32)VANILLA_Y_OFFSET : 0.0f; }

/* The nearest portal within 128 blocks each way, at its lowest cell. Every portal was built, so all of them are among the block edits. */
static int find_portal(f32 x, f32 feet, f32 z, int out[3])
{
	const int cx = floor_to_int(x), cz = floor_to_int(z);
	f32 best = -1.0f;
	u32 i;
	for (i = 0; i < block_edit_count; ++i) {
		const BlockEdit *e = &block_edits[i];
		f32 dx, dy, dz, d;
		if (e->block != BLOCK_NETHER_PORTAL || abs(e->x - cx) > SEARCH_REACH || abs(e->z - cz) > SEARCH_REACH) continue;
		dx = (f32)e->x + 0.5f - x;
		dy = (f32)e->y + 0.5f - feet;
		dz = (f32)e->z + 0.5f - z;
		d = dx * dx + dy * dy + dz * dz;
		if ((best >= 0.0f && d >= best) || block_edit_at(e->x, e->y - 1, e->z) == BLOCK_NETHER_PORTAL) continue; /* only the lowest of a stack counts */
		best = d;
		out[0] = e->x;
		out[1] = e->y;
		out[2] = e->z;
	}
	return best >= 0.0f;
}

static int is_air(int x, int y, int z) { return y >= 0 && y < CHUNK_HEIGHT && block_at(x, y, z) == BLOCK_AIR; }

/* Material.isSolid of what a portal would stand on */
static int is_ground(int x, int y, int z)
{
	int block = block_at(x, y, z);
	return y >= 0 && (block_def(block)->flags & (BF_SOLID | BF_COLLIDE | BF_CLEAR)) != 0;
}

/* Room for a portal whose ground lies at the cell: four wide and, on the first go, three deep. */
static int has_room(int x, int y, int z, int dx, int dz, int deep)
{
	int side, along, up;
	for (side = 0; side < deep; ++side)
		for (along = 0; along < 4; ++along)
			for (up = -1; up < 4; ++up) {
				int px = x + (along - 1) * dx + (deep == 3 ? side * dz : 0), pz = z + (along - 1) * dz - (deep == 3 ? side * dx : 0);
				if (up < 0 ? !is_ground(px, y + up, pz) : !is_air(px, y + up, pz)) return 0;
			}
	return 1;
}

/* Builds the portal of a player who comes where there is none, as near as there is room for it, and gives its lowest cell. */
static void build_portal(f32 x, f32 feet, f32 z, int out[3])
{
	const int cx = floor_to_int(x), cz = floor_to_int(z), turn = rand() & 3;
	const int low = 70 - (int)dimension_shift(world_dimension);
	int px, pz, y, k, pass, i, h, bx = cx, by = floor_to_int(feet), bz = cz, dir = 0, dx, dz;
	f32 best = -1.0f;
	for (pass = 0; pass < 2 && best < 0.0f; ++pass)
		for (px = cx - BUILD_REACH; px <= cx + BUILD_REACH; ++px)
			for (pz = cz - BUILD_REACH; pz <= cz + BUILD_REACH; ++pz)
				for (y = CHUNK_HEIGHT - 1; y >= 0; --y) {
					if (!is_air(px, y, pz)) continue;
					while (y > 0 && is_air(px, y - 1, pz)) --y;
					for (k = turn; k < turn + (pass ? 2 : 4); ++k) {
						f32 ax = (f32)px + 0.5f - x, ay = (f32)y + 0.5f - feet, az = (f32)pz + 0.5f - z, d = ax * ax + ay * ay + az * az;
						int ox = k & 1, oz = 1 - ox;
						if (!pass && (k & 3) >= 2) { ox = -ox; oz = -oz; }
						if (best >= 0.0f && d >= best) continue;
						if (!has_room(px, y, pz, ox, oz, pass ? 1 : 3)) continue;
						best = d;
						bx = px; by = y; bz = pz;
						dir = pass ? k & 1 : k & 3;
					}
				}
	dx = dir & 1;
	dz = 1 - dx;
	if (dir >= 2) { dx = -dx; dz = -dz; }
	busy = 1;
	if (best < 0.0f) {
		/* nowhere: a ledge of its own, in a hollow cut for it */
		int side, along, up;
		if (by < low) by = low;
		if (by > CHUNK_HEIGHT - 10) by = CHUNK_HEIGHT - 10;
		for (side = -1; side <= 1; ++side)
			for (along = 1; along < 3; ++along)
				for (up = -1; up < 3; ++up) set_block(bx + (along - 1) * dx + side * dz, by + up, bz + (along - 1) * dz - side * dx, up < 0 ? BLOCK_OBSIDIAN : BLOCK_AIR);
	}
	for (i = 0; i < 4; ++i)
		for (h = -1; h < 4; ++h)
			if (i == 0 || i == 3 || h == -1 || h == 3) set_block(bx + (i - 1) * dx, by + h, bz + (i - 1) * dz, BLOCK_OBSIDIAN);
	for (i = 1; i < 3; ++i)
		for (h = 0; h < 3; ++h) {
			const int ax = bx + (i - 1) * dx, az = bz + (i - 1) * dz;
			set_block(ax, by + h, az, BLOCK_NETHER_PORTAL);
			if (block_at(ax, by + h, az) == BLOCK_NETHER_PORTAL) bdata_set(ax, by + h, az, dx ? 1 : 2);
		}
	busy = 0;
	out[0] = bx;
	out[1] = by;
	out[2] = bz;
}

/* Steps the player out in front of the portal, on the side with room, turned as they were to the one they left by. */
static void step_out(const int at[3])
{
	int x = at[0], y = at[1], z = at[2], way = -1;
	f32 px = x + 0.5f, pz = z + 0.5f;
	while (y > 0 && block_at(x, y - 1, z) == BLOCK_NETHER_PORTAL) --y;
	if (block_at(x - 1, y, z) == BLOCK_NETHER_PORTAL) way = 2;
	if (block_at(x + 1, y, z) == BLOCK_NETHER_PORTAL) way = 0;
	if (block_at(x, y, z - 1) == BLOCK_NETHER_PORTAL) way = 3;
	if (block_at(x, y, z + 1) == BLOCK_NETHER_PORTAL) way = 1;
	if (way >= 0) {
		int left = (way + 3) & 3, side_shut, front_shut;
		f32 aside = 0.5f, ahead = 0.5f;
#define SHUT(ax, az) (!is_air((ax), y, (az)) || !is_air((ax), y + 1, (az)))
		side_shut = SHUT(x + way_x[way] + way_x[left], z + way_z[way] + way_z[left]);
		front_shut = SHUT(x + way_x[way], z + way_z[way]);
		if (side_shut && front_shut) {
			way = (way + 2) & 3;
			left = (left + 2) & 3;
			x -= way_x[left];
			z -= way_z[left];
			px -= way_x[left];
			pz -= way_z[left];
			side_shut = SHUT(x + way_x[way] + way_x[left], z + way_z[way] + way_z[left]);
			front_shut = SHUT(x + way_x[way], z + way_z[way]);
		}
#undef SHUT
		if (!side_shut && front_shut) aside = 1.0f;
		else if (side_shut && !front_shut) aside = 0.0f;
		else if (side_shut && front_shut) ahead = 0.0f;
		px += way_x[left] * aside + ahead * way_x[way];
		pz += way_z[left] * aside + ahead * way_z[way];
		yaw += (f32)(turned - way) * PI * 0.5f; /* this yaw turns the other way than the game's */
	}
	player_x = px;
	player_z = pz;
	player_y = (f32)y + 0.5f + PLAYER_EYE_HEIGHT;
}

/* The rest of a journey, wherever it led. */
static void arrived(void)
{
	player_arrive();
	music_play_game(survival_active); /* each dimension has its own */
	cooldown = COOLDOWN_TICKS;
	standing = view = 0.0f;
	last_x = player_x;
	last_z = player_z;
}

static int leave_for(int to, const char *text)
{
	if (inventory_open) close_inventory();
	bow_cancel();
	show_loading_screen(text, 0);
	if (switch_dimension(to, 0)) return 1;
	show_status(sd_ready ? "Could not save: the portal stays shut" : "No SD card: the portal stays shut");
	cooldown = 200.0f;
	standing = view = 0.0f;
	return 0;
}

static void travel(void)
{
	const int to = in_nether() ? DIM_OVERWORLD : DIM_NETHER;
	const char *text = to == DIM_NETHER ? "Entering the Nether" : "Leaving the Nether";
	const f32 feet = player_y - PLAYER_EYE_HEIGHT + dimension_shift(world_dimension) - dimension_shift(to), scale = to == DIM_NETHER ? 0.125f : 8.0f;
	f32 x = player_x * scale, z = player_z * scale;
	int at[3] = { 0, 0, 0 }, found;
	if (!leave_for(to, text)) return;
	x = (f32)(int)fmaxf(-(f32)WORLD_REACH, fminf((f32)WORLD_REACH, x));
	z = (f32)(int)fmaxf(-(f32)WORLD_REACH, fminf((f32)WORLD_REACH, z));
	found = find_portal(x, feet, z, at);
	player_x = found ? at[0] + 0.5f : x;
	player_z = found ? at[2] + 0.5f : z;
	player_y = (found ? (f32)at[1] : feet) + PLAYER_EYE_HEIGHT;
	load_chunk_window();
	wait_for_world_chunks(text);
	load_world_near(SPAWN_LOAD_DISTANCE_SQ);
	if (!found) build_portal(x, feet, z, at);
	step_out(at);
	arrived();
	if (to == DIM_NETHER) achievement_unlock(ACH_PORTAL);
}

/* EntityPlayerMP.travelToDimension(1) and the first branch of Teleporter.placeInPortal: always the same spot at the island's edge, on a floor of obsidian
 * with room over it, both made anew each time. */
#define END_ARRIVAL_X 100
#define END_ARRIVAL_Y 49
static void enter_the_end(void)
{
	static const char *const text = "Entering the End";
	int dx, dy, dz;
	if (!leave_for(DIM_END, text)) return;
	player_x = (f32)END_ARRIVAL_X;
	player_z = 0.0f;
	player_y = (f32)END_ARRIVAL_Y + PLAYER_EYE_HEIGHT;
	load_chunk_window();
	wait_for_world_chunks(text);
	load_world_near(SPAWN_LOAD_DISTANCE_SQ);
	for (dx = -2; dx <= 2; ++dx)
		for (dz = -2; dz <= 2; ++dz)
			for (dy = -1; dy < 3; ++dy) set_block(END_ARRIVAL_X + dx, END_ARRIVAL_Y + dy, dz, dy < 0 ? BLOCK_OBSIDIAN : BLOCK_AIR);
	yaw = -PI * 0.5f; /* west, to where the island is */
	pitch = 0.0f;
	player_reset_motion();
	arrived();
	achievement_unlock(ACH_THE_END);
}

/* The fountain left by the dragon. The game rolls its credits and then has the player wake as after a death, but with all they carried. */
static void leave_the_end(void)
{
	if (!leave_for(DIM_OVERWORLD, "Leaving the End")) return;
	respawn_player();
	arrived();
	achievement_unlock(ACH_THE_END2);
	show_status("The End. You wake up at home");
}

int portal_wake_in_overworld(void)
{
	if (world_dimension == DIM_OVERWORLD) return 1;
	show_loading_screen(in_nether() ? "Leaving the Nether" : "Leaving the End", 0);
	cooldown = standing = view = 0.0f;
	if (!switch_dimension(DIM_OVERWORLD, 1)) return 0;
	music_play_game(survival_active);
	return 1;
}

/* ---- standing in it ---- */

static int in_portal(int kind)
{
	const f32 half = 0.299f, feet = player_y - PLAYER_EYE_HEIGHT;
	const int x0 = floor_to_int(player_x - half), x1 = floor_to_int(player_x + half), z0 = floor_to_int(player_z - half), z1 = floor_to_int(player_z + half);
	const int y0 = floor_to_int(feet + 0.001f), y1 = floor_to_int(feet + PLAYER_HEIGHT - 0.001f);
	int x, y, z;
	for (x = x0; x <= x1; ++x)
		for (z = z0; z <= z1; ++z)
			for (y = y0; y <= y1; ++y)
				if (block_at(x, y, z) == kind) return 1;
	return 0;
}

/* BlockPortal.updateTick: in the Overworld a zombie pigman steps out now and then. Each cell has three random ticks in 4096 a tick, and one in two thousand of those counts for each step of difficulty. */
static void send_pigman(f32 ticks)
{
	const f32 chance = (f32)portal_cell_count * ticks * (3.0f / 4096.0f / 2000.0f) * (f32)world_settings.difficulty;
	int x, y, z, k;
	if ((f32)rand() >= chance * ((f32)RAND_MAX + 1.0f)) return;
	k = rand() % portal_cell_count;
	x = portal_cells[k][0]; y = portal_cells[k][1]; z = portal_cells[k][2];
	if (block_at(x, y, z) != BLOCK_NETHER_PORTAL) return;
	while (y > 0 && !is_opaque(block_at(x, y, z))) --y;
	if (y > 0 && !is_opaque(block_at(x, y + 1, z))) mobs_spawn_egg(MOB_PIGZOMBIE, x + 0.5f, y + 1.1f, z + 0.5f);
}

void portal_update(f32 ticks)
{
	int inside = 0;
	spin += (effect_amp(FX_NAUSEA) >= 0 ? 7.0f : 20.0f) * ticks;
	if (spin >= 360.0f) spin -= 360.0f;
	if (end_portal_cell_count && cooldown <= 0.0f && !spectator_mode && health > 0.0f && !boats_riding() && !carts_riding() && !mobs_riding() && in_portal(BLOCK_END_PORTAL)) {
		/* BlockEndPortal.onEntityCollidedWithBlock: there is no waiting in this one */
		if (in_end()) leave_the_end();
		else enter_the_end();
		return;
	}
	if (portal_cell_count) {
		sound_mob_prefetch(SOUND_KIND_PORTAL); /* its long clips are in by the time anyone is there */
		if (!spectator_mode && health > 0.0f && !boats_riding() && !carts_riding() && !mobs_riding()) inside = in_portal(BLOCK_NETHER_PORTAL);
		if (has_sky() && world_settings.difficulty) send_pigman(ticks);
	}
	if (inside) {
		if (standing <= 0.0f && cooldown <= 0.0f) {
			/* Direction.getMovementDirection of the last step */
			f32 dx = last_x - player_x, dz = last_z - player_z;
			turned = fabsf(dx) > fabsf(dz) ? (dx > 0.0f ? 1 : 3) : (dz > 0.0f ? 2 : 0);
		}
		if (inventory_open) close_inventory();
		if (view <= 0.0f) sound_play_portal(1, player_x, player_y, player_z);
		view = fminf(view + 0.0125f * ticks, 1.0f);
	} else if (effects[FX_NAUSEA].ticks > 60) view = fminf(view + 0.0066666667f * ticks, 1.0f);
	else view = fmaxf(view - 0.05f * ticks, 0.0f);
	last_x = player_x;
	last_z = player_z;
	if (cooldown > 0.0f) {
		cooldown = inside ? COOLDOWN_TICKS : cooldown - ticks;
		inside = 0;
	}
	if (!inside) {
		standing = fmaxf(standing - 4.0f * ticks, 0.0f);
		return;
	}
	standing += ticks;
	if (standing >= STAND_TICKS || world_settings.game_mode == GAME_MODE_CREATIVE) travel();
}

f32 portal_view(void) { return view; }

/* EntityRenderer.setupCameraTransform: turned about (0, 1, 1), widened along x, turned back. */
int portal_warp(f32 axis[3], f32 *stretch)
{
	const f32 half = 0.70710678f;
	f32 narrow, c, s;
	if (view <= 0.0f) return 0;
	narrow = 5.0f / (view * view + 5.0f) - view * 0.04f;
	narrow *= narrow;
	c = cosf(spin * PI / 180.0f);
	s = sinf(spin * PI / 180.0f);
	axis[0] = c;
	axis[1] = half * s;
	axis[2] = -half * s;
	*stretch = 1.0f / narrow;
	return 1;
}

/* ---- what waits on the other side ---- */

static Entity *waiting[DIM_COUNT];
static int waiting_count[DIM_COUNT];

void portal_put_away(int dimension)
{
	int i, n = 0;
	free(waiting[dimension]);
	waiting[dimension] = NULL;
	waiting_count[dimension] = 0;
	for (i = 0; i < ENTITY_MAX; ++i) n += entities[i].active != 0;
	if (!n) return;
	waiting[dimension] = malloc((size_t)n * sizeof(Entity));
	if (!waiting[dimension]) return;
	for (i = 0; i < ENTITY_MAX; ++i)
		if (entities[i].active) waiting[dimension][waiting_count[dimension]++] = entities[i];
}

void portal_bring_back(int dimension)
{
	if (waiting[dimension]) memcpy(entities, waiting[dimension], (size_t)waiting_count[dimension] * sizeof(Entity));
	free(waiting[dimension]);
	waiting[dimension] = NULL;
	waiting_count[dimension] = 0;
}

void portal_forget(void)
{
	int i;
	for (i = 0; i < DIM_COUNT; ++i) {
		free(waiting[i]);
		waiting[i] = NULL;
		waiting_count[i] = 0;
	}
	cooldown = standing = view = 0.0f;
}

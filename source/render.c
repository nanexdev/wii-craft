#include "portal.h"
#include "redstone.h"
#include "blockticks.h"
#include "mobs.h"
#include "render.h"
#include "end_draw.h"
#include "arrows.h"
#include "blast.h"
#include "blocks.h"
#include "effects.h"
#include "worldgen.h"
#include "blockdata.h"
#include "caves.h"
#include "chest.h"
#include "flat_item.h"
#include "gameplay.h"
#include "items.h"
#include "lighting.h"
#include "menu.h"
#include "mesh.h"
#include "particles.h"
#include "projectiles.h"
#include "sky.h"
#include "state.h"
#include "farland.h"
#include "world.h"

static void draw_falling_blocks(void);
static void draw_piston_slides(void);
/* view * translate(chunk origin), written out so no paired-single matrix routine is involved */
void load_corner_matrix(f32 x, f32 z)
{
	Mtx chunk_view;
	const f32 ox = x - draw_origin[0], oy = -draw_origin[1], oz = z - draw_origin[2];
	int i, j;
	for (i = 0; i < 3; ++i) {
		for (j = 0; j < 3; ++j) chunk_view[i][j] = world_matrix[i][j];
		chunk_view[i][3] = world_matrix[i][0] * ox + world_matrix[i][1] * oy + world_matrix[i][2] * oz + world_matrix[i][3];
	}
	GX_LoadPosMtxImm(chunk_view, GX_PNMTX0);
}

static void load_chunk_matrix(const WorldChunk *chunk)
{
	load_corner_matrix((f32)(chunk->chunk_x * CHUNK_SIZE), (f32)(chunk->chunk_z * CHUNK_SIZE));
}

/* Set once per frame in render_world so each pass skips the view test. */
u8 chunk_drawable[CHUNK_SLOT_COUNT];

/* Drawable slots sorted nearest first, rebuilt each frame. */
static u8 draw_order[CHUNK_SLOT_COUNT];
static int draw_count;
static f32 slot_distance[CHUNK_SLOT_COUNT];
static u16 slice_visible[CHUNK_SLOT_COUNT]; /* bit per x slice, set when the slice box is in view */
static u8 slice_bands[CHUNK_SLOT_COUNT][CHUNK_SIZE]; /* per slice, bit per cave band that is also in view */
static u16 band_slices[CHUNK_SLOT_COUNT][CAVE_BANDS]; /* the same the other way round: per band, bit per slice */
/* Per drawable slot and MeshGroup, bit per slice that has bands to draw and whose faces of that group can face the camera. Set once per frame in render_world. */
static u16 group_slices[CHUNK_SLOT_COUNT][MESH_GROUP_COUNT];
/* Bands of a group whose faces can face the camera. A band holds cells of one 16-high range, so its faces lie inside that range: canopies and rock tops above the eye drop out here. */
static u8 group_bands[MESH_GROUP_COUNT];

/* Back faces are culled after the GPU has transformed them, so a direction group that faces away is not submitted. The pad covers camera bob. */
#define GROUP_CULL_PAD 1.0f

static void compute_group_bands(void)
{
	int group, band;
	for (group = 0; group < MESH_GROUP_COUNT; ++group) group_bands[group] = 0xFFu;
	for (band = 0; band < CAVE_BANDS; ++band) {
		const int floor_y = band * CAVE_BAND_HEIGHT, ceil_y = floor_y + CAVE_BAND_HEIGHT - 1;
		if (!(player_y > (f32)floor_y - GROUP_CULL_PAD)) group_bands[MESH_GROUP_UP] &= (u8)~(1u << band);
		if (!(player_y < (f32)ceil_y + GROUP_CULL_PAD)) group_bands[MESH_GROUP_DOWN] &= (u8)~(1u << band);
	}
}

static void compute_slice_groups(int slot)
{
	const WorldChunk *chunk = chunk_slots[slot];
	f32 base_x = (f32)(chunk->chunk_x * CHUNK_SIZE), base_z = (f32)(chunk->chunk_z * CHUNK_SIZE);
	u32 drawn = 0, up = 0, down = 0, east = 0, west = 0;
	int slice;
	for (slice = 0; slice < CHUNK_SIZE; ++slice) {
		f32 plane = base_x + (f32)slice; /* -x faces lie here, +x faces one block on */
		u32 bit = 1u << slice;
		if (!slice_bands[slot][slice]) continue;
		drawn |= bit;
		if (player_x > plane + 1.0f - GROUP_CULL_PAD) east |= bit;
		if (player_x < plane + GROUP_CULL_PAD) west |= bit;
		/* Up faces lie at or above the lowest geometry of the slice and bottom faces at or below its highest. The bounds come from the same build as the lists. */
		if (player_y > (f32)chunk->slice_y_lo[slice] - GROUP_CULL_PAD) up |= bit;
		if (player_y < (f32)chunk->slice_y_hi[slice] + GROUP_CULL_PAD) down |= bit;
	}
	group_slices[slot][MESH_GROUP_OTHER] = (u16)drawn;
	group_slices[slot][MESH_GROUP_UP] = (u16)up;
	group_slices[slot][MESH_GROUP_DOWN] = (u16)down;
	group_slices[slot][MESH_GROUP_XP] = (u16)east;
	group_slices[slot][MESH_GROUP_XN] = (u16)west;
	/* +z faces lie at z0+1 to z0+16 and -z faces at z0 to z0+15; a face is seen from the side its normal points to */
	group_slices[slot][MESH_GROUP_ZP] = (u16)(player_z > base_z + 1.0f - GROUP_CULL_PAD ? drawn : 0);
	group_slices[slot][MESH_GROUP_ZN] = (u16)(player_z < base_z + (CHUNK_SIZE - 1) + GROUP_CULL_PAD ? drawn : 0);
}

static void index_band_slices(int slot)
{
	const u8 *bands = slice_bands[slot];
	u16 *out = band_slices[slot];
	int slice = 0;
	memset(out, 0, sizeof(band_slices[0]));
	while (slice < CHUNK_SIZE) {
		const u32 same = bands[slice];
		u32 run = 0, left;
		for (; slice < CHUNK_SIZE && bands[slice] == same; ++slice) run |= 1u << slice; /* neighbours mostly show the same bands */
		for (left = same; left; left &= left - 1) out[__builtin_ctz(left)] |= (u16)run;
	}
}

static void sort_drawable_chunks(void)
{
	int slot, i;
	draw_count = 0;
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		const WorldChunk *chunk = chunk_slots[slot];
		f32 dx, dz;
		if (!chunk_drawable[slot]) continue;
		dx = (f32)(chunk->chunk_x * CHUNK_SIZE + CHUNK_SIZE / 2) - player_x;
		dz = (f32)(chunk->chunk_z * CHUNK_SIZE + CHUNK_SIZE / 2) - player_z;
		slot_distance[slot] = dx * dx + dz * dz;
		for (i = draw_count; i > 0 && slot_distance[draw_order[i - 1]] > slot_distance[slot]; --i)
			draw_order[i] = draw_order[i - 1];
		draw_order[i] = (u8)slot;
		++draw_count;
	}
}

/* Pieces that are adjacent in memory are drawn by one display list call. */
typedef struct {
	u8 *start;
	u32 size;
} DrawRun;

static void flush_run(const WorldChunk *chunk, int layer, DrawRun *run, int *matrix_loaded)
{
	if (!run->size) return;
	if (!*matrix_loaded) {
		load_chunk_matrix(chunk);
		*matrix_loaded = 1;
	}
	GX_CallDispList(run->start, run->size);
	++debug_dl_calls;
	debug_dl_kb += run->size / 1024;
	++debug_layer_calls[layer];
	debug_layer_kb[layer] += run->size / 1024;
	run->start = NULL;
	run->size = 0;
}

static void add_piece(const WorldChunk *chunk, int layer, DrawRun *run, u8 *piece, u32 size, int *matrix_loaded)
{
	if (run->size && run->start + run->size == piece) {
		run->size += size;
		return;
	}
	flush_run(chunk, layer, run, matrix_loaded);
	run->start = piece;
	run->size = size;
}

/* Bits 0 to 15 in the other order. */
static u32 reverse_slices(u32 v)
{
	v = ((v >> 1) & 0x5555u) | ((v & 0x5555u) << 1);
	v = ((v >> 2) & 0x3333u) | ((v & 0x3333u) << 2);
	v = ((v >> 4) & 0x0F0Fu) | ((v & 0x0F0Fu) << 4);
	return (v >> 8) | ((v & 0xFFu) << 8);
}

/* Draws the wanted slices of a list out of its arena. A band wanted whole is one run, and it joins the band above it when that was whole too. */
static void draw_arena_bands(const WorldChunk *chunk, int slot, int layer, int list, u32 wanted, u32 bands, DrawRun *run, int *matrix_loaded)
{
	const int cube = mesh_is_cube_layer(layer);
	const ArenaTable *table = mesh_arena_table(chunk, list);
	u8 *arena = chunk->cube_arena[list];
	while (bands) {
		const int band = 31 - __builtin_clz(bands); /* the arena holds the highest band first */
		const u32 have = table->have[band];
		u32 left = have & wanted;
		bands &= ~(1u << band);
		if (cube) left &= band_slices[slot][band];
		if (!left) continue;
		if (left == have) {
			const u32 start = table->start[band], end = band ? table->start[band - 1] : chunk->cube_arena_size[list] / MESH_UNIT;
			add_piece(chunk, layer, run, arena + start * MESH_UNIT, (end - start) * MESH_UNIT, matrix_loaded);
			continue;
		}
		if (table->descends) left = reverse_slices(left);
		while (left) {
			const u16 *at = &table->at[(CAVE_BANDS - 1 - band) * CHUNK_SIZE + __builtin_ctz(left)];
			left &= left - 1;
			add_piece(chunk, layer, run, arena + at[0] * MESH_UNIT, (u32)(at[1] - at[0]) * MESH_UNIT, matrix_loaded);
		}
	}
}

/* reverse walks farthest first, which blended water needs. Slices run from the side nearer the camera. */
static void draw_world_pass(int layer, int reverse)
{
	int n, group;
	const int cube = mesh_is_cube_layer(layer);
	const int groups = cube ? MESH_GROUP_COUNT : 1, first_list = mesh_list(layer, 0);
	for (n = 0; n < draw_count; ++n) {
		const int slot = draw_order[reverse ? draw_count - 1 - n : n];
		const u16 *slices = &mesh_list_slices[slot][first_list], *joined = &mesh_arena_slices[slot][first_list];
		const WorldChunk *chunk = chunk_slots[slot];
		int matrix_loaded = 0;
		for (group = 0; group < groups; ++group) {
			/* Cube layers draw only the bands the cave search reached and the frustum admits. Other layers have one band, always drawn. */
			u32 left = slices[group] & (cube ? group_slices[slot][group] : slice_visible[slot]);
			const u32 ready = left & joined[group];
			int descending;
			DrawRun run = { NULL, 0 };
			if (!left) continue;
			descending = chunk_slices_descend(chunk) != (reverse != 0);
			/* The order matters only to blended water, which takes the arena when all of it is there and laid out the right way. */
			if (ready && (!reverse || (ready == left && mesh_arena_table(chunk, first_list + group)->descends == descending))) {
				draw_arena_bands(chunk, slot, layer, first_list + group, ready, cube ? group_bands[group] : 1u, &run, &matrix_loaded);
				left &= ~ready;
			}
			/* Slices rebuilt since the arena was joined, one by one. */
			while (left) {
				const int slice = descending ? 31 - __builtin_clz(left) : __builtin_ctz(left);
				const SliceMesh *mesh = &chunk->slice_mesh[first_list + group][slice];
				u32 bands = mesh->bands & (cube ? slice_bands[slot][slice] & group_bands[group] : 1u);
				left &= ~(1u << slice);
				while (bands) {
					const int band = __builtin_ctz(bands);
					bands &= bands - 1;
					add_piece(chunk, layer, &run, (u8 *)mesh_band_piece(chunk, first_list + group, slice, band), (u32)(mesh->band_at[band + 1] - mesh->band_at[band]) * MESH_UNIT, &matrix_loaded);
				}
			}
			flush_run(chunk, layer, &run, &matrix_loaded);
		}
	}
}

/* Scrolls the animation strip so the given frame is shown. */
static void draw_fluid_pass(int layer, u32 frame, u32 frame_count, int reverse)
{
	Mtx scroll = { {1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f / frame_count, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f} };
	scroll[1][3] = (f32)frame / frame_count;
	GX_LoadTexMtxImm(scroll, GX_TEXMTX0, GX_MTX2x4);
	draw_world_pass(layer, reverse);
}

/* Plays frames 0 to count-1, then back down to 0, repeating. */
static u32 ping_pong_frame(u32 tick, u32 count)
{
	u32 period = 2 * (count - 1), phase = tick % period;
	return phase < count ? phase : period - phase;
}

/* With the debug overlay on, a token marks the end of each pass in the GPU's own queue. Nothing waits for it, so the overlay does not slow the frame it measures. */
void mark_gpu_pass(int pass)
{
	if (option_on[OPT_DEBUG_OVERLAY]) present_mark_pass(pass);
}

/* Range of a set of screen points. What lies inside a quad lies inside its range too, so comparing ranges settles most tests. */
typedef struct {
	f32 u0, u1, v0, v1;
} ScreenBox;

static ScreenBox screen_box(const f32 *u, const f32 *v, int count)
{
	ScreenBox box = { u[0], u[0], v[0], v[0] };
	int i;
	for (i = 1; i < count; ++i) {
		if (u[i] < box.u0) box.u0 = u[i];
		if (u[i] > box.u1) box.u1 = u[i];
		if (v[i] < box.v0) box.v0 = v[i];
		if (v[i] > box.v1) box.v1 = v[i];
	}
	return box;
}

static inline int box_within(const ScreenBox *inner, const ScreenBox *outer)
{
	return inner->u0 >= outer->u0 && inner->u1 <= outer->u1 && inner->v0 >= outer->v0 && inner->v1 <= outer->v1;
}

/* One outer wall that can hide chunks: a solid rectangle from y = 0 up to a height, in the plane coord on axis. */
typedef struct {
	f32 coord;
	f32 u[4], v[4]; /* screen corners in winding order */
	f32 sign; /* +1 or -1, the winding of the corners on screen */
	ScreenBox box;
	u8 axis; /* 0 for x, 1 for z */
	u8 positive; /* the eye must lie past the plane on the high side */
} WallOccluder;

#define WALL_OCCLUDER_MAX (CHUNK_PLAY_COUNT * 4)
static WallOccluder wall_occluders[WALL_OCCLUDER_MAX];
static int wall_occluder_count;

/* Screen position of a world point. Returns 0 when the point is not in front of the eye. */
static int project_point(const ViewFrustum *frustum, f32 x, f32 y, f32 z, f32 *u, f32 *v)
{
	const f32 *fwd = frustum->fwd, *right = frustum->right, *up = frustum->up;
	f32 dx = x - player_x, dy = y - player_y, dz = z - player_z;
	f32 depth = dx * fwd[0] + dy * fwd[1] + dz * fwd[2];
	if (depth <= 0.0f) return 0;
	*u = (dx * right[0] + dy * right[1] + dz * right[2]) / depth;
	*v = (dx * up[0] + dy * up[1] + dz * up[2]) / depth;
	return 1;
}

/* Screen position of a wall corner at a distance along the wall and a height. */
static int project_wall(const WallOccluder *o, const ViewFrustum *frustum, f32 along, f32 y, f32 *u, f32 *v)
{
	if (o->axis == 0) return project_point(frustum, o->coord, y, along, u, v);
	return project_point(frustum, along, y, o->coord, u, v);
}

/* Pulls a projected quad's corners toward its centre. The occluder tests assume the eye is exactly where the camera is, but the view bobs and the quad edges are only as exact as the float projection, so a chunk that sits right on a wall's edge could be culled while still showing through: flickering holes in the world. Shrinking the occluder trades a little culling for never dropping a visible chunk. */
#define OCCLUDER_INSET 0.9f
static void inset_quad(f32 *qu, f32 *qv)
{
	f32 cu = (qu[0] + qu[1] + qu[2] + qu[3]) * 0.25f, cv = (qv[0] + qv[1] + qv[2] + qv[3]) * 0.25f;
	int i;
	for (i = 0; i < 4; ++i) {
		qu[i] = cu + (qu[i] - cu) * OCCLUDER_INSET;
		qv[i] = cv + (qv[i] - cv) * OCCLUDER_INSET;
	}
}

/* Strictly inside a projected convex quad, so a ray that only grazes an edge never counts as blocked. */
static int inside_quad(const f32 *qu, const f32 *qv, f32 sign, f32 u, f32 v)
{
	int i;
	for (i = 0; i < 4; ++i) {
		int j = (i + 1) & 3;
		f32 cross = (qu[j] - qu[i]) * (v - qv[i]) - (qv[j] - qv[i]) * (u - qu[i]);
		if (cross * sign <= 0.0f) return 0;
	}
	return 1;
}

static int inside_wall(const WallOccluder *o, f32 u, f32 v)
{
	return inside_quad(o->u, o->v, o->sign, u, v);
}

/* Collects the outer walls facing the eye, from chunks whose cave search is current so the wall data is final. */
static void build_wall_occluders(const ViewFrustum *frustum)
{
	int slot, face;
	wall_occluder_count = 0;
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		const WorldChunk *chunk = chunk_slots[slot];
		f32 x0 = (f32)(chunk->chunk_x * CHUNK_SIZE), z0 = (f32)(chunk->chunk_z * CHUNK_SIZE);
		if (!chunk->valid || !chunk->cave_ready || chunk->cave_dirty || chunk_far[slot]) continue; /* far walls hide little and every chunk is held against each */
		for (face = 0; face < 4; ++face) {
			WallOccluder o;
			const int top = chunk->wall_min[face];
			f32 along0, along1, cross, eye;
			if (top == 0) continue;
			o.axis = (u8)(face < 2 ? 0 : 1);
			o.positive = (u8)(face == 0 || face == 2);
			if (face == 0) o.coord = x0 + CHUNK_SIZE;
			else if (face == 1) o.coord = x0;
			else if (face == 2) o.coord = z0 + CHUNK_SIZE;
			else o.coord = z0;
			eye = o.axis == 0 ? player_x : player_z;
			if (o.positive ? eye <= o.coord : eye >= o.coord) continue;
			along0 = o.axis == 0 ? z0 : x0;
			along1 = along0 + CHUNK_SIZE;
			if (!project_wall(&o, frustum, along0, 0.0f, &o.u[0], &o.v[0]) ||
				!project_wall(&o, frustum, along1, 0.0f, &o.u[1], &o.v[1]) ||
				!project_wall(&o, frustum, along1, (f32)top, &o.u[2], &o.v[2]) ||
				!project_wall(&o, frustum, along0, (f32)top, &o.u[3], &o.v[3])) continue;
			cross = (o.u[1] - o.u[0]) * (o.v[2] - o.v[0]) - (o.v[1] - o.v[0]) * (o.u[2] - o.u[0]);
			if (cross == 0.0f) continue;
			o.sign = cross > 0.0f ? 1.0f : -1.0f;
			inset_quad(o.u, o.v);
			o.box = screen_box(o.u, o.v, 4);
			/* a wall off the screen has none of the chunks left behind it */
			if (o.box.u1 < -frustum->tan_h || o.box.u0 > frustum->tan_h || o.box.v1 < -frustum->tan_v || o.box.v0 > frustum->tan_v) continue;
			wall_occluders[wall_occluder_count++] = o;
		}
	}
}

/*
 * Drops drawable chunks that lie entirely past a wall's plane, on the far side from the eye, and project inside the wall.
 * Every such ray meets solid before the chunk, so nothing of the chunk can show.
 */
static void cull_chunks_behind_walls(const ViewFrustum *frustum)
{
	int slot, k;
	build_wall_occluders(frustum);
	if (!wall_occluder_count) return;
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		const WorldChunk *chunk = chunk_slots[slot];
		f32 u[8] = { 0.0f }, v[8] = { 0.0f };
		ScreenBox box = { 0.0f, 0.0f, 0.0f, 0.0f };
		f32 x0, x1, z0, z1, y0, y1;
		int lo = chunk->mesh_y_lo, hi = chunk->mesh_y_hi, corner, projected = 0, behind = 0;
		if (!chunk_drawable[slot]) continue;
		if (hi < lo) continue;
		x0 = (f32)(chunk->chunk_x * CHUNK_SIZE);
		x1 = x0 + CHUNK_SIZE;
		z0 = (f32)(chunk->chunk_z * CHUNK_SIZE);
		z1 = z0 + CHUNK_SIZE;
		y0 = (f32)lo;
		y1 = (f32)(hi + 1);
		for (k = 0; k < wall_occluder_count; ++k) {
			const WallOccluder *o = &wall_occluders[k];
			f32 lo_a = o->axis == 0 ? x0 : z0, hi_a = o->axis == 0 ? x1 : z1;
			int hidden = 1;
			if (o->positive ? hi_a >= o->coord : lo_a <= o->coord) continue;
			if (!projected) {
				projected = 1;
				for (corner = 0; corner < 8 && !behind; ++corner) {
					f32 x = (corner & 1) ? x1 : x0, y = (corner & 2) ? y1 : y0, z = (corner & 4) ? z1 : z0;
					if (!project_point(frustum, x, y, z, &u[corner], &v[corner])) behind = 1;
				}
				if (behind) break;
				box = screen_box(u, v, 8);
			}
			if (!box_within(&box, &o->box)) continue;
			for (corner = 0; corner < 8 && hidden; ++corner) hidden = inside_wall(o, u[corner], v[corner]);
			if (hidden) {
				chunk_drawable[slot] = 0;
				break;
			}
		}
	}
}

/* A chunk's solid layer seen from above: its projected footprint, valid while the eye is above it. */
typedef struct {
	f32 u[4], v[4];
	f32 sign;
	f32 top;
	ScreenBox box;
} SheetOccluder;

static SheetOccluder sheet_occluders[CHUNK_PLAY_COUNT + 1]; /* the one being made is written before it is known to count */
static int sheet_occluder_count;
static u8 band_covered[CHUNK_SLOT_COUNT]; /* bit per cave band whose whole footprint lies below a solid layer */

/* Collects the solid layers of chunks whose cave search is current, with the eye above them. */
static void build_sheet_occluders(const ViewFrustum *frustum)
{
	int slot, k;
	sheet_occluder_count = 0;
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		const WorldChunk *chunk = chunk_slots[slot];
		SheetOccluder *s = &sheet_occluders[sheet_occluder_count];
		f32 x0 = (f32)(chunk->chunk_x * CHUNK_SIZE), z0 = (f32)(chunk->chunk_z * CHUNK_SIZE);
		f32 x1 = x0 + CHUNK_SIZE, z1 = z0 + CHUNK_SIZE, cross;
		f32 cx[4] = { x0, x1, x1, x0 }, cz[4] = { z0, z0, z1, z1 };
		int ok = 1;
		if (!chunk->valid || !chunk->cave_ready || chunk->cave_dirty || !chunk->sheet_top || chunk_far[slot]) continue;
		s->top = (f32)chunk->sheet_top;
		if (player_y <= s->top) continue;
		for (k = 0; k < 4; ++k)
			if (!project_point(frustum, cx[k], s->top, cz[k], &s->u[k], &s->v[k])) ok = 0;
		if (!ok) continue;
		cross = (s->u[1] - s->u[0]) * (s->v[2] - s->v[0]) - (s->v[1] - s->v[0]) * (s->u[2] - s->u[0]);
		if (cross == 0.0f) continue;
		s->sign = cross > 0.0f ? 1.0f : -1.0f;
		inset_quad(s->u, s->v);
		s->box = screen_box(s->u, s->v, 4);
		++sheet_occluder_count;
	}
}

/*
 * Marks cave bands that lie entirely below a solid layer and project inside it. The band's footprint is its chunk's,
 * so every ray to the band crosses the layer's footprint first and meets solid. A band that reaches the layer's top
 * face is never marked, since that face is visible from above.
 */
static void cover_chunk_bands(const ViewFrustum *frustum)
{
	const f32 *fwd = frustum->fwd, *right = frustum->right, *up = frustum->up;
	f32 highest = 0.0f;
	int slot, band, s, corner, level;
	memset(band_covered, 0, sizeof(band_covered));
	for (s = 0; s < sheet_occluder_count; ++s) if (sheet_occluders[s].top > highest) highest = sheet_occluders[s].top;
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		const WorldChunk *chunk = chunk_slots[slot];
		f32 u[CAVE_BANDS + 1][4], v[CAVE_BANDS + 1][4];
		ScreenBox box;
		u8 front[CAVE_BANDS + 1]; /* 1: every corner at this level is in front of the eye, so u and v are set */
		int next_level = 0;
		u32 bands;
		if (!chunk_drawable[slot] || !sheet_occluder_count) continue;
		bands = cave_visible_bands(slot); /* the others are not drawn anyway */
		for (band = 0; band < CAVE_BANDS; ++band) {
			f32 y1 = (f32)((band + 1) * CAVE_BAND_HEIGHT);
			if (y1 >= highest) break;
			if (!(bands & (1u << band))) continue;
			if (next_level < band) next_level = band;
			/* the corners between two bands belong to both */
			for (level = next_level; level <= band + 1; ++level) {
				f32 dy = (f32)(level * CAVE_BAND_HEIGHT) - player_y;
				front[level] = 1;
				for (corner = 0; corner < 4; ++corner) {
					f32 dx = (f32)((chunk->chunk_x + (corner & 1)) * CHUNK_SIZE) - player_x, dz = (f32)((chunk->chunk_z + (corner >> 1)) * CHUNK_SIZE) - player_z;
					f32 depth = dx * fwd[0] + dy * fwd[1] + dz * fwd[2];
					if (depth <= 0.0f) {
						front[level] = 0;
						break;
					}
					u[level][corner] = (dx * right[0] + dy * right[1] + dz * right[2]) / depth;
					v[level][corner] = (dx * up[0] + dy * up[1] + dz * up[2]) / depth;
				}
			}
			next_level = band + 2;
			if (!front[band] || !front[band + 1]) continue;
			box = screen_box(&u[0][0] + band * 4, &v[0][0] + band * 4, 8); /* the corners at the foot of the band, then those at its top */
			for (s = 0; s < sheet_occluder_count; ++s) {
				const SheetOccluder *sheet = &sheet_occluders[s];
				int inside = y1 < sheet->top && box_within(&box, &sheet->box);
				for (corner = 0; corner < 8 && inside; ++corner)
					inside = inside_quad(sheet->u, sheet->v, sheet->sign, u[band + (corner >> 2)][corner & 3], v[band + (corner >> 2)][corner & 3]);
				if (inside) {
					band_covered[slot] |= (u8)(1u << band);
					break;
				}
			}
		}
	}
}

static u32 band_count(u8 bands)
{
	u32 n = bands - ((bands >> 1) & 0x55u);
	n = (n & 0x33u) + ((n >> 2) & 0x33u);
	return (n + (n >> 4)) & 0x0Fu;
}

static void setup_block_cube_pipeline(void);
static void draw_blast(int sprites);
static void draw_flames(void);
static void draw_chest_lids(void);
static void draw_shadows(void);

/* One vertex of the fire being built: a position and which corner of the frame it takes (0 min, 1 max). */
typedef struct { f32 x, y, z; u8 su, sv, layer; } FireVertex;
static FireVertex fire_vertices[96];
static int fire_vertex_count;

static void fire_push(f32 x, f32 y, f32 z, int su, int sv, int layer, int flip)
{
	FireVertex *v = &fire_vertices[fire_vertex_count++];
	v->x = x; v->y = y; v->z = z;
	v->su = (u8)(flip ? 1 - su : su);
	v->sv = (u8)sv;
	v->layer = (u8)layer;
}

/* Four corners of a plane. c holds x, y, z, su and sv for each. */
static void fire_plane(const f32 c[4][5], int layer, int flip)
{
	int k;
	for (k = 0; k < 4; ++k) fire_push(c[k][0], c[k][1], c[k][2], (int)c[k][3], (int)c[k][4], layer, flip);
}

/* RenderBlocks.renderBlockFire. Fire on a floor, or on something that burns, is eight slanted planes in two layers of the animation; with nothing under it, it climbs the sides of the flammable blocks around it and hangs from one above. */
static void build_floor_fire(int x, int y, int z)
{
	const f32 H = 1.4f, X = x + 0.5f, Z = z + 0.5f, fx = (f32)x, fy = (f32)y, fz = (f32)z;
	fire_vertex_count = 0;
	{
		const f32 q[32][5] = {
			{X - 0.3f, fy + H, fz + 1, 1, 0}, {X + 0.2f, fy, fz + 1, 1, 1}, {X + 0.2f, fy, fz, 0, 1}, {X - 0.3f, fy + H, fz, 0, 0},
			{X + 0.3f, fy + H, fz, 1, 0}, {X - 0.2f, fy, fz, 1, 1}, {X - 0.2f, fy, fz + 1, 0, 1}, {X + 0.3f, fy + H, fz + 1, 0, 0},
			{fx + 1, fy + H, Z + 0.3f, 1, 0}, {fx + 1, fy, Z - 0.2f, 1, 1}, {fx, fy, Z - 0.2f, 0, 1}, {fx, fy + H, Z + 0.3f, 0, 0},
			{fx, fy + H, Z - 0.3f, 1, 0}, {fx, fy, Z + 0.2f, 1, 1}, {fx + 1, fy, Z + 0.2f, 0, 1}, {fx + 1, fy + H, Z - 0.3f, 0, 0},
			{X - 0.4f, fy + H, fz, 0, 0}, {X - 0.5f, fy, fz, 0, 1}, {X - 0.5f, fy, fz + 1, 1, 1}, {X - 0.4f, fy + H, fz + 1, 1, 0},
			{X + 0.4f, fy + H, fz + 1, 0, 0}, {X + 0.5f, fy, fz + 1, 0, 1}, {X + 0.5f, fy, fz, 1, 1}, {X + 0.4f, fy + H, fz, 1, 0},
			{fx, fy + H, Z + 0.4f, 0, 0}, {fx, fy, Z + 0.5f, 0, 1}, {fx + 1, fy, Z + 0.5f, 1, 1}, {fx + 1, fy + H, Z + 0.4f, 1, 0},
			{fx + 1, fy + H, Z - 0.4f, 0, 0}, {fx + 1, fy, Z - 0.5f, 0, 1}, {fx, fy, Z - 0.5f, 1, 1}, {fx, fy + H, Z - 0.4f, 1, 0},
		};
		static const u8 layer_of[8] = { 0, 0, 1, 1, 1, 1, 0, 0 };
		int k;
		for (k = 0; k < 8; ++k) fire_plane(&q[k * 4], layer_of[k], 0);
	}
}

static void build_fire(int x, int y, int z)
{
	const f32 H = 1.4f, fx = (f32)x, fy = (f32)y, fz = (f32)z;
	fire_vertex_count = 0;
	{
		const f32 T = fy + H + 0.0625f, B = fy + 0.0625f;
		int layer = ((x + y + z) & 1) ? 1 : 0, flip = ((x / 2 + y / 2 + z / 2) & 1);
		if (block_flammable(block_at(x - 1, y, z))) { const f32 c[4][5] = { {fx + 0.2f, T, fz + 1, 0, 0}, {fx, B, fz + 1, 0, 1}, {fx, B, fz, 1, 1}, {fx + 0.2f, T, fz, 1, 0} }; fire_plane(c, layer, flip); }
		if (block_flammable(block_at(x + 1, y, z))) { const f32 c[4][5] = { {fx + 0.8f, T, fz, 1, 0}, {fx + 1, B, fz, 1, 1}, {fx + 1, B, fz + 1, 0, 1}, {fx + 0.8f, T, fz + 1, 0, 0} }; fire_plane(c, layer, flip); }
		if (block_flammable(block_at(x, y, z - 1))) { const f32 c[4][5] = { {fx, T, fz + 0.2f, 0, 0}, {fx, B, fz, 0, 1}, {fx + 1, B, fz, 1, 1}, {fx + 1, T, fz + 0.2f, 1, 0} }; fire_plane(c, layer, flip); }
		if (block_flammable(block_at(x, y, z + 1))) { const f32 c[4][5] = { {fx + 1, T, fz + 0.8f, 1, 0}, {fx + 1, B, fz + 1, 1, 1}, {fx, B, fz + 1, 0, 1}, {fx, T, fz + 0.8f, 0, 0} }; fire_plane(c, layer, flip); }
		if (block_flammable(block_at(x, y + 1, z))) {
			const f32 top = fy + 1.0f;
			if (((x + y + z) & 1) == 0) {
				const f32 a[4][5] = { {fx, top - 0.2f, fz, 1, 0}, {fx + 1, top, fz, 1, 1}, {fx + 1, top, fz + 1, 0, 1}, {fx, top - 0.2f, fz + 1, 0, 0} };
				const f32 b[4][5] = { {fx + 1, top - 0.2f, fz + 1, 1, 0}, {fx, top, fz + 1, 1, 1}, {fx, top, fz, 0, 1}, {fx + 1, top - 0.2f, fz, 0, 0} };
				fire_plane(a, layer, 0);
				fire_plane(b, 1 - layer, 0);
			} else {
				const f32 a[4][5] = { {fx, top - 0.2f, fz + 1, 1, 0}, {fx, top, fz, 1, 1}, {fx + 1, top, fz, 0, 1}, {fx + 1, top - 0.2f, fz + 1, 0, 0} };
				const f32 b[4][5] = { {fx + 1, top - 0.2f, fz, 1, 0}, {fx + 1, top, fz + 1, 1, 1}, {fx, top, fz + 1, 0, 1}, {fx, top - 0.2f, fz, 0, 0} };
				fire_plane(a, layer, 0);
				fire_plane(b, 1 - layer, 0);
			}
		}
	}
}

/* The loaded chunk of a cell when the cell can be on screen this frame. *chunk is the one of the cell before, or 0: neighbours in the lists mostly share it. */
static int cell_on_screen(const WorldChunk **chunk, int x, int y, int z)
{
	const int chunk_x = chunk_coordinate(x), chunk_z = chunk_coordinate(z);
	int slot, slice;
	if (!*chunk || (*chunk)->chunk_x != chunk_x || (*chunk)->chunk_z != chunk_z) *chunk = find_loaded_chunk(chunk_x, chunk_z);
	if (!*chunk) return 0;
	slot = (*chunk)->slot;
	slice = x - chunk_x * CHUNK_SIZE;
	return chunk_drawable[slot] && slice_visible[slot] & 1u << slice && slice_bands[slot][slice] & 1u << (y / CAVE_BAND_HEIGHT);
}

/* Fire on a floor is the same everywhere, so it is one display list, laid down once at the origin. Its two layers show frames half a turn of the strip apart. */
#define FLOOR_FIRE_VERTICES 32
static u32 floor_fire_list(const void **list)
{
	static u8 bytes[352] ATTRIBUTE_ALIGN(32); /* 3 for the head, 10 a vertex, then padding to a multiple of 32 */
	static int ready;
	if (!ready) {
		u8 *out = bytes;
		int k;
		build_floor_fire(0, 0, 0);
		*out++ = GX_QUADS | GX_VTXFMT7;
		*out++ = 0;
		*out++ = FLOOR_FIRE_VERTICES;
		for (k = 0; k < FLOOR_FIRE_VERTICES; ++k) {
			const FireVertex *v = &fire_vertices[k];
			s16 at[5];
			at[0] = (s16)(v->x * 1024.0f + 0.5f);
			at[1] = (s16)(v->y * 1024.0f + 0.5f);
			at[2] = (s16)(v->z * 1024.0f + 0.5f);
			at[3] = (s16)((v->layer * 0.5f + 0.002f + v->su * 0.496f) * 16384.0f + 0.5f);
			at[4] = (s16)(((v->layer ? 0.0f : 16.0f) + 0.01f + v->sv * 0.98f) * 512.0f + 0.5f);
			memcpy(out, at, sizeof at);
			out += sizeof at;
		}
		DCFlushRange(bytes, sizeof bytes);
		ready = 1;
	}
	*list = bytes;
	return sizeof bytes;
}

static void draw_clinging_fire(const s32 *cell, u32 tick)
{
	int k;
	build_fire(cell[0], cell[1], cell[2]);
	if (!fire_vertex_count) return;
	GX_Begin(GX_QUADS, GX_VTXFMT3, (u16)fire_vertex_count);
	for (k = 0; k < fire_vertex_count; ++k) {
		const FireVertex *v = &fire_vertices[k];
		u32 frame = v->layer ? tick % 32u : (tick + 16u) % 32u;
		world_vertex(v->x, v->y, v->z);
		GX_Color4u8(255, 255, 255, 255);
		GX_TexCoord2f32(v->layer * 0.5f + 0.002f + v->su * 0.496f, ((f32)frame + 0.01f + v->sv * 0.98f) / 32.0f);
	}
	GX_End();
}

static void fire_state(void)
{
	setup_block_cube_pipeline();
	GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_GREATER, 0);
	GX_SetZCompLoc(GX_FALSE); /* depth only where the flame is opaque, or the clear texels would hide the water behind */
	GX_LoadTexObj(&fire_texture, GX_TEXMAP0);
}

/*
 * Fire blocks, animated like the water: one frame of the 32 a tick for each of the two layers, drawn full bright. The list is kept by the mesher;
 * a cell that is no longer fire leaves it here. The Nether has hundreds, most of them out of sight: those cost a look at the visibility of their
 * slice, and only a sixteenth of them is checked for still burning each frame.
 */
static void draw_fires(void)
{
	static u16 clinging[FIRE_MAX];
	const u32 tick = (u32)(ticks_to_millisecs(gettime()) / 50u);
	const f32 reach = in_nether() ? NETHER_FOG_END : fmaxf(FOG_END, 80.0f);
	const WorldChunk *chunk = NULL;
	const void *list = NULL;
	u32 list_bytes = 0;
	int i, clinging_count = 0, dropped = 0;
	if (!fire_cell_count) return;
	for (i = 0; i < fire_cell_count;) {
		const int x = fire_cells[i][0], y = fire_cells[i][1], z = fire_cells[i][2];
		const f32 dx = x + 0.5f - player_x, dz = z + 0.5f - player_z;
		const int shown = dx * dx + dz * dz <= reach * reach && cell_on_screen(&chunk, x, y, z);
		int below;
		if ((shown || ((u32)i & 15u) == (video_frames & 15u)) && block_at(x, y, z) != BLOCK_FIRE) {
			fire_drop(i);
			dropped = 1;
			continue;
		}
		++i;
		if (!shown) continue;
		below = block_at(x, y - 1, z);
		if (!is_solid(below) && !block_flammable(below)) {
			clinging[clinging_count++] = (u16)(i - 1);
			continue;
		}
		if (!list) {
			Mtx frame;
			list_bytes = floor_fire_list(&list);
			fire_state();
			GX_ClearVtxDesc();
			GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
			GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
			GX_SetVtxAttrFmt(GX_VTXFMT7, GX_VA_POS, GX_POS_XYZ, GX_S16, 10);
			GX_SetVtxAttrFmt(GX_VTXFMT7, GX_VA_TEX0, GX_TEX_ST, GX_S16, 14);
			GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_REG, GX_SRC_REG, 0, GX_DF_NONE, GX_AF_NONE);
			GX_SetChanMatColor(GX_COLOR0A0, (GXColor){ 255, 255, 255, 255 });
			memset(frame, 0, sizeof frame);
			frame[0][0] = frame[1][1] = frame[2][2] = 1.0f;
			frame[1][3] = (f32)(tick % 32u) / 32.0f;
			GX_LoadTexMtxImm(frame, GX_TEXMTX0, GX_MTX2x4);
			GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
		}
		{
			const f32 ox = (f32)x - draw_origin[0], oy = (f32)y - draw_origin[1], oz = (f32)z - draw_origin[2];
			Mtx at;
			int r;
			for (r = 0; r < 3; ++r) {
				at[r][0] = world_matrix[r][0];
				at[r][1] = world_matrix[r][1];
				at[r][2] = world_matrix[r][2];
				at[r][3] = world_matrix[r][0] * ox + world_matrix[r][1] * oy + world_matrix[r][2] * oz + world_matrix[r][3];
			}
			GX_LoadPosMtxImm(at, GX_PNMTX0);
			GX_CallDispList((void *)list, list_bytes);
		}
	}
	if (list) GX_LoadPosMtxImm(world_matrix, GX_PNMTX0);
	if (clinging_count) {
		fire_state();
		for (i = 0; i < clinging_count; ++i) draw_clinging_fire(fire_cells[clinging[i]], tick);
	}
	if (dropped) fire_dropped();
	if (list || clinging_count) {
		GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
		GX_SetZCompLoc(GX_TRUE);
		GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, 0, GX_DF_NONE, GX_AF_NONE);
		GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
	}
}

/* The surface of the Nether portals: of the two faces of a cell, a quarter of a block apart, the one turned to the eye. All of them go out in one batch. */
static void draw_portals(void)
{
	static struct { s32 x, y, z; u8 axis, far_side, lit; } quads[PORTAL_MAX];
	const f32 frame = (f32)((u32)(ticks_to_millisecs(gettime()) / 50u) % 32u);
	const WorldChunk *chunk = NULL;
	int i, k, count = 0;
	for (i = 0; i < portal_cell_count;) {
		const int x = portal_cells[i][0], y = portal_cells[i][1], z = portal_cells[i][2];
		int axis, level;
		f32 depth;
		if (block_at(x, y, z) != BLOCK_NETHER_PORTAL) {
			--portal_cell_count;
			memcpy(portal_cells[i], portal_cells[portal_cell_count], sizeof portal_cells[i]);
			continue;
		}
		++i;
		if (!cell_on_screen(&chunk, x, y, z)) continue;
		axis = bdata_get(x, y, z) == 2 ? 2 : 1;
		depth = axis == 1 ? player_z - (f32)z : player_x - (f32)x;
		if (depth >= 0.375f && depth <= 0.625f) continue;
		level = light_curve(light_level_at(LIGHT_BLOCK, x, y, z));
		quads[count].x = x;
		quads[count].y = y;
		quads[count].z = z;
		quads[count].axis = (u8)axis;
		quads[count].far_side = depth > 0.625f;
		quads[count++].lit = (u8)(axis == 1 ? level * 8 / 10 : level * 6 / 10);
	}
	if (!count) return;
	setup_block_cube_pipeline();
	GX_LoadPosMtxImm(world_matrix, GX_PNMTX0); /* the water and glass before it are each placed by their own chunk */
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_LoadTexObj(&portal_texture, GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT3, (u16)(count * 4));
	for (i = 0; i < count; ++i) {
		const f32 face = quads[i].far_side ? 0.625f : 0.375f;
		const int mirrored = quads[i].axis == 1 ? !quads[i].far_side : quads[i].far_side;
		for (k = 0; k < 4; ++k) {
			const int across = k == 1 || k == 2, down = k >= 2;
			const f32 a = (f32)across, x = (f32)quads[i].x, y = (f32)quads[i].y + (down ? 0.0f : 1.0f), z = (f32)quads[i].z;
			if (quads[i].axis == 1) world_vertex(x + a, y, z + face);
			else world_vertex(x + face, y, z + a);
			GX_Color4u8(0, 0, 0, quads[i].lit);
			GX_TexCoord2f32(across != mirrored ? 0.998f : 0.002f, (frame + (down ? 0.99f : 0.01f)) / 32.0f);
		}
	}
	GX_End();
}

/* Opaque, then tint and cutout (alpha-tested), then lava (opaque), then blended water with z writes off. */
void render_world(void)
{
	const int overlay = option_on[OPT_DEBUG_OVERLAY];
	int slot;
	u32 water_frame = (video_frames / WATER_FRAME_TICKS) % WATER_FRAME_COUNT;
	u32 lava_frame = ping_pong_frame(video_frames / LAVA_FRAME_TICKS, LAVA_FRAME_COUNT);
	ViewFrustum frustum;
	mark_gpu_pass(GPU_PASS_START);
	build_view_frustum(&frustum);
	compute_group_bands();
	cave_update_visibility(player_x, player_y, player_z, &frustum);
	debug_dl_calls = 0;
	debug_dl_kb = 0;
	debug_bands_before = 0;
	debug_bands_after = 0;
	memset(debug_layer_calls, 0, sizeof(debug_layer_calls));
	memset(debug_layer_kb, 0, sizeof(debug_layer_kb));
	for (slot = 0; slot < chunk_slot_count; ++slot)
		/* a chunk no open air leads to shows nothing, whatever the layer */
		chunk_drawable[slot] = (u8)(chunk_slots[slot]->valid && chunk_slots[slot]->mesh_ready && cave_visible_bands(slot) ? chunk_in_frustum(&frustum, chunk_slots[slot]) : 0);
	cull_chunks_behind_walls(&frustum);
	build_sheet_occluders(&frustum);
	cover_chunk_bands(&frustum);
	debug_sheet_chunks = (u32)sheet_occluder_count;
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		int slice;
		slice_visible[slot] = 0;
		if (!chunk_drawable[slot]) continue;
		slice_visible[slot] = (u16)chunk_slices_in_frustum(&frustum, chunk_slots[slot], chunk_drawable[slot], cave_visible_bands(slot), slice_bands[slot]);
		if (overlay) for (slice = 0; slice < CHUNK_SIZE; ++slice) debug_bands_before += band_count(slice_bands[slot][slice]);
		if (band_covered[slot]) for (slice = 0; slice < CHUNK_SIZE; ++slice) slice_bands[slot][slice] &= (u8)~band_covered[slot];
		if (overlay) for (slice = 0; slice < CHUNK_SIZE; ++slice) debug_bands_after += band_count(slice_bands[slot][slice]);
		index_band_slices(slot);
		compute_slice_groups(slot);
	}
	sort_drawable_chunks();
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_SetFog(GX_FOG_NONE, 0.0f, 0.0f, PROJECTION_NEAR, PROJECTION_FAR, frame_sky_color);
	{
		/* Fog goes by depth, which at the sides of the picture is a good deal less than the distance, and the end of the land would show there. This
		 * makes it go by the distance, as the game asks of the cards that can (GL_EYE_RADIAL_NV). */
		GXFogAdjTbl sides;
		GX_InitFogAdjTable(&sides, (u16)viewport_width, projection_matrix);
		GX_SetFogRangeAdj(GX_ENABLE, (u16)(viewport_x + viewport_width / 2), &sides);
	}
	set_world_fog(0);
	setup_tint_opaque_pipeline();
	GX_SetCullMode(GX_CULL_FRONT);
	if (RENDER_PASS_MASK & (1u << 1)) draw_world_pass(LAYER_TINT_OPAQUE, 0); /* grass tops first: they are the nearest surface, so early Z rejects what lies under them */
	mark_gpu_pass(GPU_PASS_OPAQUE);
	setup_textured_pipeline();
	setup_lit_stages(0);
	GX_SetCullMode(GX_CULL_FRONT); /* cube winding is opposite to GX's default front face */
	if (RENDER_PASS_MASK & (1u << 0)) draw_world_pass(LAYER_OPAQUE, 0);
	mark_gpu_pass(GPU_PASS_OPAQUE);
	setup_tint_pipeline();
	GX_SetCullMode(GX_CULL_FRONT); /* leaf and grass side faces are closed shells, so back faces are never seen */
	if (RENDER_PASS_MASK & (1u << 1)) draw_world_pass(LAYER_TINT, 0);
	GX_SetCullMode(GX_CULL_NONE); /* tall grass, ferns, vines and lily pads are single or crossed quads */
	if (RENDER_PASS_MASK & (1u << 7)) draw_world_pass(LAYER_VINE, 0); /* same tint pipeline: alpha tested, tinted by foliage colour */
	mark_gpu_pass(GPU_PASS_TINT);
	setup_cutout_pipeline();
	if (RENDER_PASS_MASK & (1u << 2)) draw_world_pass(LAYER_CUTOUT, 0);
	if (RENDER_PASS_MASK & (1u << 6)) draw_world_pass(LAYER_WALL, 0);
	GX_SetCullMode(GX_CULL_FRONT); /* the far side of a pane must not show through the holes of the near one */
	if (RENDER_PASS_MASK & (1u << 6)) draw_world_pass(LAYER_PANE, 0);
	GX_SetCullMode(GX_CULL_NONE);
	mark_gpu_pass(GPU_PASS_CUTOUT);
	setup_fluid_pipeline(&lava_texture, 0);
	if (RENDER_PASS_MASK & (1u << 3)) draw_fluid_pass(LAYER_LAVA, lava_frame, LAVA_FRAME_COUNT, 0);
	if (RENDER_PASS_MASK & (1u << 4)) draw_fluid_pass(LAYER_LAVA_FLOW, lava_frame, LAVA_FRAME_COUNT, 0);
	mark_gpu_pass(GPU_PASS_LAVA);
	far_land_draw(&frustum);
	draw_sky();
	if (option_on[OPT_CLOUDS]) draw_clouds(&frustum);
	mark_gpu_pass(GPU_PASS_SKY);
	/* Mobs are drawn before the water: the water layer does not write depth, so a mob drawn after it would show through the surface at full brightness. */
	GX_LoadPosMtxImm(world_matrix, GX_PNMTX0);
	draw_shadows();
	mobs_draw();
	draw_fires();
	draw_flames();
	draw_chest_lids();
	draw_falling_blocks();
	if (piston_slide_count) draw_piston_slides();
	draw_blast(0);
	set_world_fog(1);
	setup_fluid_pipeline(&water_texture, 1);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	if (RENDER_PASS_MASK & (1u << 5)) draw_fluid_pass(LAYER_WATER, water_frame, WATER_FRAME_COUNT, 1);
	/* stained glass: the cutout pipeline, blended by the texture's own alpha and drawn far to near */
	setup_cutout_pipeline();
	GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetCullMode(GX_CULL_FRONT); /* only the near faces of a block, as cubes wind */
	draw_world_pass(LAYER_BLEND, 1);
	GX_SetCullMode(GX_CULL_NONE);
	if (portal_cell_count) draw_portals();
	if (end_portal_cell_count) {
		draw_end_portals();
		GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
		GX_SetNumChans(1);
	}
	mark_gpu_pass(GPU_PASS_WATER);
	GX_LoadPosMtxImm(world_matrix, GX_PNMTX0);
	draw_blast(1);
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	GX_SetFog(GX_FOG_NONE, 0.0f, 0.0f, PROJECTION_NEAR, PROJECTION_FAR, frame_sky_color);
	GX_LoadPosMtxImm(world_matrix, GX_PNMTX0);
}

/* Outline box of a non-model block in block units from the cell corner: x0, x1, y0, y1, z0, z1. Plants are narrower and shorter than a block, as in Minecraft. Lily pads and snow layers follow their height. Ladders and vines are thin boxes on their walls. */
static void target_bounds(int block, unsigned links, f32 box[6])
{
	f32 inset = 0.0f, height = 1.0f;
	if (is_wall_sprite(block)) {
		/* a ladder is an eighth of a block thick, a vine a sixteenth. The box of a vine goes round all its walls (BlockVine.setBlockBoundsBasedOnState). */
		const int vine = is_vine(block), walls = vine ? vine_walls(block, target_x, target_y, target_z) : 1 << wall_side(block);
		const f32 thick = vine ? 0.0625f : 0.125f;
		int side;
		box[0] = box[2] = box[4] = 1.0f;
		box[1] = box[3] = box[5] = 0.0f;
		for (side = 0; side < 4; ++side) {
			if (!(walls & (1 << side))) continue;
			box[0] = fminf(box[0], side == 1 ? 1.0f - thick : 0.0f);
			box[1] = fmaxf(box[1], side == 0 ? thick : 1.0f);
			box[4] = fminf(box[4], side == 3 ? 1.0f - thick : 0.0f);
			box[5] = fmaxf(box[5], side == 2 ? thick : 1.0f);
		}
		box[2] = 0.0f; box[3] = 1.0f;
		if (!walls) { box[0] = box[4] = 0.0f; box[1] = box[5] = 1.0f; box[2] = 1.0f - thick; }
		return;
	}
	if (is_plant(block) || is_cross(block)) {
		inset = 0.1f;
		height = 0.8f;
	} else if (is_partial(block) || is_flat(block)) {
		height = block_height(block);
	}
	box[0] = inset; box[1] = 1.0f - inset;
	box[2] = 0.0f; box[3] = height;
	box[4] = inset; box[5] = 1.0f - inset;
}

/* One outline box per model part, so stairs and slabs outline their real shape. Non-model blocks use one box. Returns the box count. */
static int target_boxes(int block, unsigned links, f32 boxes[FENCE_MAX_BOXES][6])
{
	ModelBox model[FENCE_MAX_BOXES];
	f32 lo[3], hi[3];
	int i, count;
	if (!is_model(block)) {
		target_bounds(block, links, boxes[0]);
		return 1;
	}
	count = model_bound_boxes(block, links, model);
	for (i = 0; i < count; ++i) {
		model_bounds(block, &model[i], lo, hi);
		boxes[i][0] = lo[0]; boxes[i][1] = hi[0];
		boxes[i][2] = lo[1]; boxes[i][3] = hi[1];
		boxes[i][4] = lo[2]; boxes[i][5] = hi[2];
	}
	return count;
}

/* The box round all the parts of the block aimed at. */
void target_extent(f32 box[6])
{
	f32 boxes[FENCE_MAX_BOXES][6];
	int block = block_at(target_x, target_y, target_z), i, k, count = target_boxes(block, model_links(block, target_x, target_y, target_z), boxes);
	for (k = 0; k < 6; ++k) box[k] = count ? boxes[0][k] : (f32)(k & 1);
	for (i = 1; i < count; ++i)
		for (k = 0; k < 6; k += 2) {
			if (boxes[i][k] < box[k]) box[k] = boxes[i][k];
			if (boxes[i][k + 1] > box[k + 1]) box[k + 1] = boxes[i][k + 1];
		}
}

void draw_target_outline(void)
{
	static const u8 edges[12][2] = {
		{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7}
	};
	f32 boxes[FENCE_MAX_BOXES][6];
	f32 corners[8][3];
	GXColor color = { 0, 0, 0, 102 };
	int block, count, part, edge;
	f32 dx, dy, dz, pad;
	if (!target_valid) return;
	block = block_at(target_x, target_y, target_z);
	count = target_boxes(block, model_links(block, target_x, target_y, target_z), boxes);
	/* A pixel covers more of a surface the farther and flatter it is, so a fixed gap lets the face hide the line. */
	dx = target_x + 0.5f - player_x;
	dy = target_y + 0.5f - player_y;
	dz = target_z + 0.5f - player_z;
	pad = 0.004f + 0.004f * sqrtf(dx * dx + dy * dy + dz * dz);
	setup_color_pipeline();
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_SetLineWidth(12, GX_TO_ZERO);
	GX_Begin(GX_LINES, GX_VTXFMT2, 24 * count);
	for (part = 0; part < count; ++part) {
		f32 *box = boxes[part];
		f32 x0 = target_x + box[0] - pad, x1 = target_x + box[1] + pad;
		f32 y0 = target_y + box[2] - pad, y1 = target_y + box[3] + pad;
		f32 z0 = target_z + box[4] - pad, z1 = target_z + box[5] + pad;
		corners[0][0]=x0; corners[0][1]=y0; corners[0][2]=z0;
		corners[1][0]=x1; corners[1][1]=y0; corners[1][2]=z0;
		corners[2][0]=x1; corners[2][1]=y0; corners[2][2]=z1;
		corners[3][0]=x0; corners[3][1]=y0; corners[3][2]=z1;
		corners[4][0]=x0; corners[4][1]=y1; corners[4][2]=z0;
		corners[5][0]=x1; corners[5][1]=y1; corners[5][2]=z0;
		corners[6][0]=x1; corners[6][1]=y1; corners[6][2]=z1;
		corners[7][0]=x0; corners[7][1]=y1; corners[7][2]=z1;
		for (edge = 0; edge < 12; ++edge) {
			int start = edges[edge][0], end = edges[edge][1];
			vertex(corners[start][0], corners[start][1], corners[start][2], color);
			vertex(corners[end][0], corners[end][1], corners[end][2], color);
		}
	}
	GX_End();
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
}

static void setup_destroy_pipeline(void)
{
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT3, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT3, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
	GX_SetNumChans(0);
	GX_SetNumTexGens(1);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);
	GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
	/* Vanilla crack pass: alpha test above 0.2, then 2 * crack * framebuffer. */
	GX_SetAlphaCompare(GX_GREATER, 51, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_DSTCLR, GX_BL_SRCCLR, GX_LO_CLEAR);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetFog(GX_FOG_NONE, 0.0f, 0.0f, PROJECTION_NEAR, PROJECTION_FAR, frame_sky_color);
	GX_LoadTexObj(&destroy_stages_texture, GX_TEXMAP0);
}

static void crack_vertex(const f32 *p, f32 u, f32 v)
{
	world_vertex(p[0], p[1], p[2]);
	GX_TexCoord2f32(u, v);
}

static void crack_face(const f32 *a, const f32 *b, const f32 *c, const f32 *d, f32 v0, f32 v1)
{
	crack_vertex(a, 0.0f, v0);
	crack_vertex(b, 1.0f, v0);
	crack_vertex(c, 1.0f, v1);
	crack_vertex(d, 0.0f, v1);
}

void draw_break_overlay(void)
{
	f32 corners[8][3];
	f32 x0, x1, y0, y1, z0, z1, v0, v1;
	int stage;
	if (!survival_active || !target_valid || break_total <= 0.0f || break_progress <= 0.0f) return;
	stage = (int)(break_progress / break_total * 10.0f);
	if (stage < 0) stage = 0;
	if (stage > 9) stage = 9;
	v0 = stage / 10.0f;
	v1 = (stage + 1) / 10.0f;
	x0 = target_x - BREAK_OVERLAY_OFFSET; x1 = target_x + 1.0f + BREAK_OVERLAY_OFFSET;
	y0 = target_y - BREAK_OVERLAY_OFFSET; y1 = target_y + 1.0f + BREAK_OVERLAY_OFFSET;
	z0 = target_z - BREAK_OVERLAY_OFFSET; z1 = target_z + 1.0f + BREAK_OVERLAY_OFFSET;
	corners[0][0]=x0; corners[0][1]=y0; corners[0][2]=z0;
	corners[1][0]=x1; corners[1][1]=y0; corners[1][2]=z0;
	corners[2][0]=x1; corners[2][1]=y0; corners[2][2]=z1;
	corners[3][0]=x0; corners[3][1]=y0; corners[3][2]=z1;
	corners[4][0]=x0; corners[4][1]=y1; corners[4][2]=z0;
	corners[5][0]=x1; corners[5][1]=y1; corners[5][2]=z0;
	corners[6][0]=x1; corners[6][1]=y1; corners[6][2]=z1;
	corners[7][0]=x0; corners[7][1]=y1; corners[7][2]=z1;
	setup_destroy_pipeline();
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
	GX_Begin(GX_QUADS, GX_VTXFMT3, 24);
	crack_face(corners[0], corners[1], corners[5], corners[4], v0, v1);
	crack_face(corners[2], corners[3], corners[7], corners[6], v0, v1);
	crack_face(corners[3], corners[0], corners[4], corners[7], v0, v1);
	crack_face(corners[1], corners[2], corners[6], corners[5], v0, v1);
	crack_face(corners[0], corners[1], corners[2], corners[3], v0, v1);
	crack_face(corners[4], corners[5], corners[6], corners[7], v0, v1);
	GX_End();
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

/* Corner offsets of a unit cube. Face order matches layer_tile: 0 top, 1 bottom, 2 to 5 sides. */
static const u8 entity_faces[6][4][3] = {
	{{0,1,0},{0,1,1},{1,1,1},{1,1,0}}, {{0,0,1},{0,0,0},{1,0,0},{1,0,1}},
	{{0,0,1},{1,0,1},{1,1,1},{0,1,1}}, {{1,0,0},{0,0,0},{0,1,0},{1,1,0}},
	{{0,0,0},{0,0,1},{0,1,1},{0,1,0}}, {{1,0,1},{1,0,0},{1,1,0},{1,1,1}}
};

static const f32 entity_uvs[6][4][2] = {
	{{0,0},{0,1},{1,1},{1,0}}, {{0,0},{0,1},{1,1},{1,0}},
	{{0,1},{1,1},{1,0},{0,0}}, {{0,1},{1,1},{1,0},{0,0}},
	{{0,1},{1,1},{1,0},{0,0}}, {{0,1},{1,1},{1,0},{0,0}}
};

/* Centre height of a drawn entity cube: resting height plus a slow sway. */
static f32 entity_draw_y(const Entity *e, f32 size)
{
	return e->y + size * 0.5f + ENTITY_HOVER + (option_on[OPT_ENTITY_BOB] ? ENTITY_BOB_AMPLITUDE * sinf(e->age * ENTITY_BOB_SPEED + e->spin * 0.0174533f) : 0.0f);
}

/* Block cube pipeline: textured from the block atlas and lit like the world. */
static void setup_block_cube_pipeline(void)
{
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT3, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT3, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT3, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
	GX_SetNumChans(1);
	GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, 0, GX_DF_NONE, GX_AF_NONE);
	GX_SetNumTexGens(1);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
	setup_lit_stages(0);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	set_world_fog(0);
	GX_LoadTexObj(&block_atlas_texture, GX_TEXMAP0);
}

/* Spinning cube of a block item, textured per face and lit like the world. */
/* Chest lids: the lid and latch of each chest that is opening, open or closing, as boxes turned about the hinge at the back edge, 9/16 up. Coordinates are 1/16 of a block in the chest's own frame, facing south (+z); the facing turns them about the middle. */
static void draw_chest_lids(void)
{
	/* the lid is 14 wide and deep from 1 to 15 and 5 tall from 9 to 14, the latch 2 wide, 4 tall and 1 deep on the front */
	static const struct { u8 lo[3], hi[3], chest; } part[2] = {
		{ {1, 9, 1}, {15, 14, 15}, CHEST_PART_LID },
		{ {7, 7, 15}, {9, 11, 16}, CHEST_PART_LATCH }
	};
	int n, p, face, c;
	if (!chest_lid_count) return;
	setup_block_cube_pipeline();
	GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_GREATER, 0);
	for (n = 0; n < chest_lid_count; ++n) {
		const ChestLid *lid = &chest_lids[n];
		int facing = bdata_get(lid->x, lid->y, lid->z) & 7;
		f32 t = lid->progress, eased = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t), angle = eased * (PI * 0.5f), sn = sinf(angle), cs = cosf(angle);
		GXColor light = light_color_at(lid->x, lid->y, lid->z);
		if (lid->progress <= 0.0f) continue;
		for (p = 0; p < 2; ++p) {
			GX_Begin(GX_QUADS, GX_VTXFMT3, 24);
			for (face = 0; face < 6; ++face) {
				ModelBox box = { .chest = part[p].chest, .turn = 2 }; /* the texels come from the unturned, shut model */
				/* shaded like the meshed body's faces, from the normal as the swing and the facing leave it */
				static const s8 normal[6][3] = { {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {-1, 0, 0}, {1, 0, 0} };
				f32 ny = normal[face][1] * cs + normal[face][2] * sn, nz = normal[face][2] * cs - normal[face][1] * sn, nx = normal[face][0];
				f32 along_x = facing >= 4 ? nz : nx, along_z = facing >= 4 ? nx : nz;
				f32 shade = along_x * along_x * 0.6f + along_z * along_z * 0.8f + ny * ny * (ny > 0.0f ? 1.0f : 0.5f);
				u8 sky = (u8)(light.r * shade + 0.5f);
				for (c = 0; c < 4; ++c) {
					f32 local[3], at[3], u, v, cx, cz, py, pz, ry, rz, lx;
					int k, tile;
					for (k = 0; k < 3; ++k) {
						local[k] = (f32)(box_face_corners[face][c][k] ? part[p].hi[k] : part[p].lo[k]);
						at[k] = local[k] / 16.0f;
					}
					tile = chest_texel(&box, face, at, &u, &v);
					/* swing about the hinge */
					lx = local[0] - 8.0f;
					py = local[1] - 9.0f;
					pz = local[2] - 1.0f;
					ry = py * cs + pz * sn;
					rz = pz * cs - py * sn;
					cx = lx;
					cz = rz + 1.0f - 8.0f;
					if (facing == 3) { cx = -cx; cz = -cz; }
					else if (facing == 4) { f32 tmp = cx; cx = -cz; cz = tmp; }
					else if (facing == 5) { f32 tmp = cx; cx = cz; cz = -tmp; }
					world_vertex((f32)lid->x + 0.5f + cx / 16.0f, (f32)lid->y + (ry + 9.0f) / 16.0f, (f32)lid->z + 0.5f + cz / 16.0f);
					GX_Color4u8(sky, sky, sky, light.a);
					GX_TexCoord2f32(atlas_u(tile, u, &block_grid), atlas_v(tile, v, &block_grid));
				}
			}
			GX_End();
		}
	}
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
}

#define FLAME_PLANES 12

/* What burns wears flames, as Render.renderEntityOnFire: planes as wide as 1.4 times the body, facing the camera, stacked up its height 0.45 apart and shrinking 10% each, alternating the two fire layers and mirroring in pairs. The caller sets the pipeline up. */
static void flame_planes(f32 x, f32 y, f32 z_at, f32 width, f32 height, u32 tick)
{
	static const int sx[4] = { 1, -1, -1, 1 };
	static const int top[4] = { 0, 0, 1, 1 };
	const f32 right[3] = { cosf(yaw), 0.0f, -sinf(yaw) }, forward[3] = { sinf(yaw), 0.0f, cosf(yaw) };
	const f32 scale = width * 1.4f;
	f32 half = 0.5f, bottom_up = 0.0f, z = -0.3f + (f32)(int)(height / scale) * 0.02f;
	int planes = (int)ceilf(height / scale / 0.45f), plane, k;
	if (planes > FLAME_PLANES) planes = FLAME_PLANES;
	if (planes < 1) return;
	GX_Begin(GX_QUADS, GX_VTXFMT3, (u16)(4 * planes));
	for (plane = 0; plane < planes; ++plane) {
		const int layer = plane & 1, flip = ((plane / 2) & 1) == 0;
		const u32 frame = layer ? tick % 32u : (tick + 16u) % 32u;
		const f32 y0 = y + bottom_up * scale, y1 = y + (1.4f + bottom_up) * scale;
		const f32 px = x + forward[0] * z * scale, pz = z_at + forward[2] * z * scale;
		const f32 u_lo = layer * 0.5f + 0.002f, u_hi = layer * 0.5f + 0.498f, v_hi = ((f32)frame + 0.01f) / 32.0f, v_lo = ((f32)frame + 0.99f) / 32.0f;
		const f32 ul = flip ? u_hi : u_lo, ur = flip ? u_lo : u_hi;
		for (k = 0; k < 4; ++k) {
			const f32 off = sx[k] * half * scale;
			world_vertex(px + right[0] * off, top[k] ? y1 : y0, pz + right[2] * off);
			GX_Color4u8(255, 255, 255, 255);
			GX_TexCoord2f32(sx[k] > 0 ? ur : ul, top[k] ? v_hi : v_lo);
		}
		bottom_up += 0.45f;
		half *= 0.9f;
		z += 0.03f;
	}
	GX_End();
}

/* Mobs, arrows and fireballs that burn. */
static void draw_flames(void)
{
	const u32 tick = (u32)(ticks_to_millisecs(gettime()) / 50u);
	int i, started = 0;
	for (i = 0; i < MOB_MAX + ARROW_MAX + PROJECTILE_MAX; ++i) {
		f32 x, y, z, width, height;
		if (i < MOB_MAX) {
			const Mob *m = &mobs[i];
			/* a blaze winding up its volley counts as alight */
			if (!m->active || (m->burn <= 0.0f && !(m->kind == MOB_BLAZE && m->shots >= 1 && m->shots <= 4))) continue;
			x = m->x; y = m->y; z = m->z;
			width = mobs_half_width(i) * 2.0f;
			height = mobs_height(i);
		} else if (i < MOB_MAX + ARROW_MAX) {
			const Arrow *a = &arrows[i - MOB_MAX];
			if (!a->active || !a->flame) continue;
			x = a->x; y = a->y; z = a->z;
			width = height = 0.5f;
		} else {
			/* EntityFireball keeps itself alight; the wither's skull does not */
			const Projectile *p = &projectiles[i - MOB_MAX - ARROW_MAX];
			if (!p->active || (p->kind != PROJ_LARGE_FIREBALL && p->kind != PROJ_SMALL_FIREBALL)) continue;
			x = p->x; y = p->y; z = p->z;
			width = height = p->kind == PROJ_LARGE_FIREBALL ? 1.0f : 0.3125f;
		}
		if ((x - player_x) * (x - player_x) + (z - player_z) * (z - player_z) > 48.0f * 48.0f) continue;
		if (!started) {
			setup_block_cube_pipeline();
			GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_GREATER, 0);
			GX_SetZCompLoc(GX_FALSE);
			GX_LoadTexObj(&fire_texture, GX_TEXMAP0);
			started = 1;
		}
		flame_planes(x, y, z, width, height, tick);
	}
	if (started) {
		GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
		GX_SetZCompLoc(GX_TRUE);
	}
}

/* Blob shadows under mobs and dropped items, as Render.renderShadow on fancy graphics: a square of the shadow texture on each solid block below, clipped to the block, darker the closer to the feet and fading out over 16 blocks. */
typedef struct { f32 x0, z0, x1, z1, y, u0, v0, u1, v1; u8 alpha; } ShadowQuad;
#define SHADOW_QUAD_MAX 256
static ShadowQuad shadow_quads[SHADOW_QUAD_MAX];
static int shadow_quad_count;

static void shadow_add(f32 cx, f32 feet, f32 cz, f32 size, f32 opaque)
{
	f32 dx = cx - player_x, dz = cz - player_z, dy = feet - player_y, dist_sq = dx * dx + dy * dy + dz * dz, opacity = (1.0f - dist_sq / 256.0f) * opaque;
	int x_lo = floor_to_int(cx - size), x_hi = floor_to_int(cx + size), z_lo = floor_to_int(cz - size), z_hi = floor_to_int(cz + size);
	int x, z, y_top = floor_to_int(feet), y_bottom = floor_to_int(feet - size);
	if (opacity <= 0.0f) return;
	for (x = x_lo; x <= x_hi; ++x)
		for (z = z_lo; z <= z_hi; ++z) {
			int y;
			for (y = y_top; y >= y_bottom && y >= 0; --y) {
				if (solid_at(x, y - 1, z) && !solid_at(x, y, z)) {
					f32 a = (opacity - (feet - (f32)y) * 0.5f) * 0.5f, lit;
					f32 x0 = x < cx - size ? cx - size : (f32)x, x1 = x + 1 > cx + size ? cx + size : (f32)(x + 1);
					f32 z0 = z < cz - size ? cz - size : (f32)z, z1 = z + 1 > cz + size ? cz + size : (f32)(z + 1);
					GXColor light;
					ShadowQuad *q;
					if (shadow_quad_count >= SHADOW_QUAD_MAX) return;
					light = light_color_at(x, y, z);
					lit = (f32)(light.r * (int)frame_daylight_color.r / 255);
					if ((f32)light.a > lit) lit = (f32)light.a;
					a *= lit / 255.0f;
					if (a <= 0.0f) break;
					if (a > 1.0f) a = 1.0f;
					q = &shadow_quads[shadow_quad_count++];
					q->x0 = x0; q->x1 = x1; q->z0 = z0; q->z1 = z1;
					q->y = (f32)y + 0.015625f;
					q->u0 = (x0 - cx) / (size * 2.0f) + 0.5f;
					q->u1 = (x1 - cx) / (size * 2.0f) + 0.5f;
					q->v0 = (z0 - cz) / (size * 2.0f) + 0.5f;
					q->v1 = (z1 - cz) / (size * 2.0f) + 0.5f;
					q->alpha = (u8)(a * 255.0f);
					break;
				}
			}
		}
}

/* shadowSize of each mob renderer. Ghasts, dragons and withers cast none here. */
static f32 mob_shadow_size(const Mob *m)
{
	f32 size;
	switch (m->kind) {
	case MOB_PIG: case MOB_COW: case MOB_SHEEP: case MOB_MUSHROOM_COW: case MOB_SQUID: case MOB_CAVE_SPIDER: size = 0.7f; break;
	case MOB_CHICKEN: case MOB_SILVERFISH: size = 0.3f; break;
	case MOB_SPIDER: size = 1.0f; break;
	case MOB_OCELOT: size = 0.4f; break;
	case MOB_BAT: size = 0.25f; break;
	case MOB_SLIME: case MOB_MAGMA_CUBE: size = 0.25f * (f32)m->size; break;
	case MOB_HORSE: size = 0.75f; break;
	case MOB_GIANT: size = 3.0f; break;
	case MOB_GHAST: case MOB_WITHER: case MOB_ENDER_DRAGON: return 0.0f;
	default: size = 0.5f; break;
	}
	return mobs_is_baby(m) ? size * 0.5f : size;
}

static void draw_shadows(void)
{
	int i, k;
	shadow_quad_count = 0;
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *m = &mobs[i];
		f32 size, dx, dz;
		if (!m->active) continue;
		dx = m->x - player_x;
		dz = m->z - player_z;
		if (dx * dx + dz * dz > 256.0f) continue;
		size = mob_shadow_size(m);
		if (size > 0.0f) shadow_add(m->x, m->y, m->z, size, 1.0f);
	}
	for (i = 0; i < ENTITY_MAX; ++i) {
		const Entity *e = &entities[i];
		f32 dx = e->x - player_x, dz = e->z - player_z;
		if (!e->active || dx * dx + dz * dz > 256.0f || entity_def(e->kind)->draw == DRAW_COLOR_CUBE) continue;
		shadow_add(e->x, e->y, e->z, 0.15f, 0.75f);
	}
	if (!shadow_quad_count) return;
	setup_block_cube_pipeline();
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
	GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
	GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
	GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
	GX_LoadTexObj(&shadow_texture, GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT3, (u16)(shadow_quad_count * 4));
	for (k = 0; k < shadow_quad_count; ++k) {
		const ShadowQuad *q = &shadow_quads[k];
		world_vertex(q->x0, q->y, q->z0); GX_Color4u8(255, 255, 255, q->alpha); GX_TexCoord2f32(q->u0, q->v0);
		world_vertex(q->x0, q->y, q->z1); GX_Color4u8(255, 255, 255, q->alpha); GX_TexCoord2f32(q->u0, q->v1);
		world_vertex(q->x1, q->y, q->z1); GX_Color4u8(255, 255, 255, q->alpha); GX_TexCoord2f32(q->u1, q->v1);
		world_vertex(q->x1, q->y, q->z0); GX_Color4u8(255, 255, 255, q->alpha); GX_TexCoord2f32(q->u1, q->v0);
	}
	GX_End();
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

/* Sand, gravel and anvils on the way down, drawn as the block they are (RenderFallingBlock). white: 1 for the flash of a primed charge, 2 for full light. */
void draw_cargo_block(int block, f32 x, f32 y, f32 z, f32 size, f32 heading, int white)
{
	static const f32 shade[6] = { 1.0f, 0.5f, 0.8f, 0.8f, 0.6f, 0.6f };
	ModelBox boxes[FENCE_MAX_BOXES];
	int model = block_item_boxes(block, boxes), count = model ? model : 1, b, face, c, k;
	f32 sn = sinf(heading), cs = cosf(heading);
	GXColor light = white ? (GXColor){ 255, 255, 255, 255 } : light_color_at(floor_to_int(x), floor_to_int(y), floor_to_int(z));
	setup_block_cube_pipeline();
	GX_Begin(GX_QUADS, GX_VTXFMT3, (u16)(24 * count));
	for (b = 0; b < count; ++b) {
		f32 lo[3] = { 0.0f, 0.0f, 0.0f }, hi[3] = { 1.0f, 1.0f, 1.0f };
		if (model) model_bounds(block, &boxes[b], lo, hi);
		for (face = 0; face < 6; ++face) {
			int tile = model ? model_face_tile(&boxes[b], face) : layer_tile(block, face, LAYER_OPAQUE);
			f32 st[4] = { 0.0f, 16.0f, 0.0f, 16.0f };
			if (model) model_face_texels(lo, hi, face, boxes[b].flip, st);
			for (c = 0; c < 4; ++c) {
				f32 o[3], s, t;
				for (k = 0; k < 3; ++k) o[k] = ((box_face_corners[face][c][k] ? hi[k] : lo[k]) - 0.5f) * size;
				s = (st[0] + box_face_tc[face][c][0] * (st[1] - st[0])) / 16.0f;
				t = (st[2] + box_face_tc[face][c][1] * (st[3] - st[2])) / 16.0f;
				world_vertex(x + o[0] * cs + o[2] * sn, y + o[1], z - o[0] * sn + o[2] * cs);
				GX_Color4u8((u8)(light.r * (white == 1 ? 1.0f : shade[face])), (u8)(light.g * (white == 1 ? 1.0f : shade[face])), (u8)(light.b * (white == 1 ? 1.0f : shade[face])), light.a);
				GX_TexCoord2f32(atlas_u(tile, s, &block_grid), atlas_v(tile, t, &block_grid));
			}
		}
	}
	GX_End();
}

static void draw_falling_blocks(void)
{
	static const ModelBox cube;
	/* RenderBlocks.renderBlockSandFalling: top, bottom, the z sides, the x sides */
	static const f32 shade[6] = { 1.0f, 0.5f, 0.8f, 0.8f, 0.6f, 0.6f };
	int i, b, face, c, k, ready = 0;
	for (i = 0; i < FALL_MAX; ++i) {
		const FallingBlock *f = &falling_blocks[i];
		ModelBox boxes[FENCE_MAX_BOXES];
		int count, model;
		GXColor light;
		if (!f->active) continue;
		if (!ready) { setup_block_cube_pipeline(); ready = 1; }
		model = is_model(f->block);
		count = model ? model_boxes(f->block, 0, boxes) : 1;
		if (!model) boxes[0] = cube;
		light = light_color_at(f->x, floor_to_int(f->y + 0.5f), f->z);
		GX_Begin(GX_QUADS, GX_VTXFMT3, (u16)(24 * count));
		for (b = 0; b < count; ++b) {
			f32 lo[3] = { 0.0f, 0.0f, 0.0f }, hi[3] = { 1.0f, 1.0f, 1.0f };
			if (model) model_bounds(f->block, &boxes[b], lo, hi);
			for (face = 0; face < 6; ++face) {
				int tile = model ? model_face_tile(&boxes[b], face) : layer_tile(f->block, face, LAYER_OPAQUE);
				f32 st[4] = { 0.0f, 16.0f, 0.0f, 16.0f };
				if (model) model_face_texels(lo, hi, face, boxes[b].flip, st);
				for (c = 0; c < 4; ++c) {
					f32 o[3], s, t;
					for (k = 0; k < 3; ++k) o[k] = box_face_corners[face][c][k] ? hi[k] : lo[k];
					s = (st[0] + box_face_tc[face][c][0] * (st[1] - st[0])) / 16.0f;
					t = (st[2] + box_face_tc[face][c][1] * (st[3] - st[2])) / 16.0f;
					world_vertex((f32)f->x + o[0], f->y + o[1], (f32)f->z + o[2]);
					GX_Color4u8((u8)(light.r * shade[face]), (u8)(light.g * shade[face]), (u8)(light.b * shade[face]), light.a);
					GX_TexCoord2f32(atlas_u(tile, s, &block_grid), atlas_v(tile, t, &block_grid));
				}
			}
		}
		GX_End();
	}
}

/* TileEntityRendererPiston: what a piston moves, on its way for two ticks. Each face is lit by the cell in front of it, as the mesh has it, so nothing jumps when the block joins the mesh. */
static void draw_piston_slides(void)
{
	static const u8 axis_ends[3] = { 0x03, 0x30, 0x0C }; /* the faces a log shows its rings on: upright, along x, along z */
	const GXTexObj *bound = NULL;
	int i, b, face, layer, c, k;
	setup_block_cube_pipeline();
	GX_SetAlphaCompare(GX_GREATER, 127, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZCompLoc(GX_FALSE);
	for (i = 0; i < SLIDE_MAX; ++i) {
		const PistonSlide *s = &piston_slides[i];
		ModelBox boxes[FENCE_MAX_BOXES];
		u8 faces_of[FENCE_MAX_BOXES];
		int block, model, count = 1, rise = 0, axis = 0;
		f32 left, at[3];
		const WorldChunk *chunk;
		if (!s->active) continue;
		block = s->block ? s->block : block_at(s->x, s->y, s->z);
		if (block == BLOCK_AIR || is_fluid(block)) continue;
		left = s->dir < 6 && s->age < SLIDE_TICKS ? 1.0f - s->age / SLIDE_TICKS : 0.0f;
		at[0] = (f32)s->x; at[1] = (f32)s->y; at[2] = (f32)s->z;
		if (s->dir < 6) for (k = 0; k < 3; ++k) at[k] -= (f32)neighbour_offsets[s->dir][k] * left;
		model = is_model(block);
		if (s->block) {
			count = model_boxes(block, s->data, boxes);
			for (b = 0; b < count; ++b) faces_of[b] = 0x3F;
		} else if (model) {
			count = mesh_cell_boxes(block, s->x, s->y, s->z, boxes, faces_of, &rise);
			/* on the move every side of a box can be seen */
			for (b = 0; b < count; ++b)
				if (boxes[b].min[0] != boxes[b].max[0] && boxes[b].min[1] != boxes[b].max[1] && boxes[b].min[2] != boxes[b].max[2]) faces_of[b] = 0x3F;
		} else if (block_def(block)->flags & BF_AXIS) axis = bdata_get(s->x, s->y, s->z) % 3;
		chunk = find_ready_chunk(chunk_coordinate(s->x), chunk_coordinate(s->z));
		for (face = 0; face < 6; ++face) {
			GXColor light = light_color_at(s->x + neighbour_offsets[face][0], s->y + neighbour_offsets[face][1], s->z + neighbour_offsets[face][2]);
			for (b = 0; b < count; ++b) {
				f32 lo[3] = { 0.0f, 0.0f, 0.0f }, hi[3] = { 1.0f, 1.0f, 1.0f };
				if (model) {
					if (!(faces_of[b] & (1u << face))) continue;
					model_bounds(block, &boxes[b], lo, hi);
				}
				for (layer = 0; layer < LAYER_COUNT; ++layer) {
					const AtlasGrid *grid = &block_grid;
					const GXTexObj *texture = &block_atlas_texture;
					f32 st[4] = { 0.0f, 16.0f, 0.0f, 16.0f };
					int tile, turned = 0;
					u32 rgb = 0xFFFFFF;
					GXColor colour;
					if (model) {
						if (layer) break;
						tile = model_face_tile(&boxes[b], face);
						model_face_texels(lo, hi, face, boxes[b].flip, st);
					} else {
						if (!face_in_layer(block, face, layer)) continue;
						tile = layer_tile(block, face, layer);
						if (axis) {
							const int end = (axis_ends[axis] >> face) & 1;
							tile = block_def(block)->tile[end ? 0 : 1];
							turned = axis == 1 ? face < 4 : face >= 4;
						}
						if (is_tinted_layer(layer)) {
							grid = &tint_grid;
							texture = &tint_texture;
							rgb = biome_tint(chunk ? chunk->biome[s->x & (CHUNK_SIZE - 1)][s->z & (CHUNK_SIZE - 1)] : BIOME_PLAINS, tint_kind(block));
						}
					}
					colour = shade_colour(light, face_shades[face], rgb);
					colour.a = light.a;
					if (texture != bound) {
						GX_LoadTexObj((GXTexObj *)texture, GX_TEXMAP0);
						bound = texture;
					}
					GX_Begin(GX_QUADS, GX_VTXFMT3, 4);
					for (c = 0; c < 4; ++c) {
						const u8 *corner = box_face_corners[face][c];
						f32 tc0 = box_face_tc[face][c][0], tc1 = box_face_tc[face][c][1], o[3], u, v;
						if (turned) { f32 was = tc0; tc0 = tc1; tc1 = 1.0f - was; }
						for (k = 0; k < 3; ++k) o[k] = corner[k] ? hi[k] : lo[k];
						if (rise && (rise <= 3 ? corner[0] == (rise == 2) : corner[2] == (rise == 5))) o[1] += 1.0f;
						u = (st[0] + tc0 * (st[1] - st[0])) / 16.0f;
						v = (st[2] + tc1 * (st[3] - st[2])) / 16.0f;
						world_vertex(at[0] + o[0], at[1] + o[1], at[2] + o[2]);
						GX_Color4u8(colour.r, colour.g, colour.b, colour.a);
						GX_TexCoord2f32(atlas_u(tile, u, grid), atlas_v(tile, v, grid));
					}
					GX_End();
				}
			}
		}
	}
	GX_SetZCompLoc(GX_TRUE);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
}

/* Primed TNT and the explosion sprites. TNT is a textured block that swells over its last ten ticks and flashes white every other five, as RenderTntPrimed does. The blast is the 4 by 4 sheet of explosion.png, billboards that run through their 16 frames. */
static void draw_blast(int sprites)
{
	const f32 *right = view_matrix[0], *up = view_matrix[1];
	static const f32 shade[6] = { 1.0f, 0.5f, 0.8f, 0.8f, 0.6f, 0.6f };
	int i, face, corner, count = 0, flashing = 0, shown = 0;
	if (!sprites) for (i = 0; i < TNT_MAX; ++i) if (primed_tnts[i].active) ++count;
	if (count) {
		setup_block_cube_pipeline();
		for (i = 0; i < TNT_MAX; ++i) {
			const PrimedTnt *t = &primed_tnts[i];
			f32 f = t->fuse + 1.0f, scale = 1.0f;
			GXColor light;
			if (!t->active) continue;
			light = light_color_at(floor_to_int(t->x), floor_to_int(t->y), floor_to_int(t->z));
			if (f < 10.0f) {
				f32 g = 1.0f - f / 10.0f;
				if (g < 0.0f) g = 0.0f;
				scale = 1.0f + g * g * g * g * 0.3f;
			}
			if (((int)(t->fuse / 5.0f) & 1) == 0) ++flashing;
			GX_Begin(GX_QUADS, GX_VTXFMT3, 24);
			for (face = 0; face < 6; ++face) {
				int tile = layer_tile(BLOCK_TNT, face, LAYER_OPAQUE);
				const u8 r = (u8)(light.r * shade[face]), g = (u8)(light.g * shade[face]), b = (u8)(light.b * shade[face]);
				for (corner = 0; corner < 4; ++corner) {
					world_vertex(t->x + ((f32)entity_faces[face][corner][0] - 0.5f) * scale, t->y + ((f32)entity_faces[face][corner][1] - 0.5f) * scale, t->z + ((f32)entity_faces[face][corner][2] - 0.5f) * scale);
					GX_Color4u8(r, g, b, light.a);
					GX_TexCoord2f32(atlas_u(tile, entity_uvs[face][corner][0], &block_grid), atlas_v(tile, entity_uvs[face][corner][1], &block_grid));
				}
			}
			GX_End();
		}
		if (flashing) {
			/* the white flash: the same cubes again, untextured, added on */
			GX_SetNumTevStages(1);
			GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
			GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
			GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);
			GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
			for (i = 0; i < TNT_MAX; ++i) {
				const PrimedTnt *t = &primed_tnts[i];
				f32 f = t->fuse + 1.0f, scale = 1.0f, alpha = (1.0f - f / 100.0f) * 0.8f;
				if (!t->active || ((int)(t->fuse / 5.0f) & 1) != 0) continue;
				if (f < 10.0f) {
					f32 g = 1.0f - f / 10.0f;
					if (g < 0.0f) g = 0.0f;
					scale = 1.0f + g * g * g * g * 0.3f;
				}
				scale *= 1.002f; /* a hair larger, so it lies over the textured cube */
				if (alpha < 0.0f) alpha = 0.0f;
				GX_Begin(GX_QUADS, GX_VTXFMT3, 24);
				for (face = 0; face < 6; ++face)
					for (corner = 0; corner < 4; ++corner) {
						world_vertex(t->x + ((f32)entity_faces[face][corner][0] - 0.5f) * scale, t->y + ((f32)entity_faces[face][corner][1] - 0.5f) * scale, t->z + ((f32)entity_faces[face][corner][2] - 0.5f) * scale);
						GX_Color4u8(255, 255, 255, (u8)(alpha * 255.0f));
						GX_TexCoord2f32(0.0f, 0.0f);
					}
				GX_End();
			}
			GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
			GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
		}
	}
	if (!sprites) return; /* the sprites do not write depth, so they are drawn after the water, which would otherwise cover them */
	for (i = 0; i < BLAST_SPRITE_MAX; ++i) if (blast_sprites[i].active) ++shown;
	if (!shown) return;
	setup_block_cube_pipeline();
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
	GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
	GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
	GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
	GX_LoadTexObj(&explosion_texture, GX_TEXMAP0);
	for (i = 0; i < BLAST_SPRITE_MAX; ++i) {
		const BlastSprite *p = &blast_sprites[i];
		static const f32 corner_uv[4][4] = { {-1, -1, 0, 1}, {1, -1, 1, 1}, {1, 1, 1, 0}, {-1, 1, 0, 0} };
		int frame;
		f32 u0, v0, half;
		u8 grey;
		if (!p->active) continue;
		frame = (int)(p->age * 15.0f / p->life);
		if (frame > 15) continue;
		u0 = (f32)(frame % 4) * 0.25f + 0.00025f;
		v0 = (f32)(frame / 4) * 0.25f + 0.00025f;
		half = 2.0f * p->scale;
		grey = (u8)(p->grey * 255.0f);
		GX_Begin(GX_QUADS, GX_VTXFMT3, 4);
		for (corner = 0; corner < 4; ++corner) {
			f32 a = corner_uv[corner][0] * half, h = corner_uv[corner][1] * half;
			world_vertex(p->x + right[0] * a + up[0] * h, p->y + right[1] * a + up[1] * h, p->z + right[2] * a + up[2] * h);
			GX_Color4u8(grey, grey, grey, 255);
			GX_TexCoord2f32(u0 + corner_uv[corner][2] * 0.2495f, v0 + corner_uv[corner][3] * 0.2495f);
		}
		GX_End();
	}
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

/* A dropped chest keeps its model's shape and latch, as vanilla draws it through the chest renderer. */
static void draw_chest_drop(const Entity *e, const EntityDef *def, GXColor light)
{
	ModelBox boxes[FENCE_MAX_BOXES];
	int count = model_boxes(BLOCK_CHEST, 0, boxes), i, face, c, k;
	f32 angle = e->spin * 0.0174533f + e->age * ENTITY_SPIN_SPEED, sin_a = sinf(angle), cos_a = cosf(angle);
	f32 cy = entity_draw_y(e, def->size);
	GX_LoadTexObj(&block_atlas_texture, GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT3, (u16)(24 * count));
	for (i = 0; i < count; ++i) {
		f32 lo[3], hi[3];
		model_bounds(BLOCK_CHEST, &boxes[i], lo, hi);
		for (face = 0; face < 6; ++face) {
			int tile = model_face_tile(&boxes[i], face);
			f32 st[4];
			model_face_texels(lo, hi, face, boxes[i].flip, st);
			for (c = 0; c < 4; ++c) {
				f32 o[3], s, t;
				for (k = 0; k < 3; ++k) o[k] = ((box_face_corners[face][c][k] ? hi[k] : lo[k]) - 0.5f) * def->size;
				s = (st[0] + box_face_tc[face][c][0] * (st[1] - st[0])) / 16.0f;
				t = (st[2] + box_face_tc[face][c][1] * (st[3] - st[2])) / 16.0f;
				world_vertex(e->x + o[0] * cos_a + o[2] * sin_a, cy + o[1], e->z - o[0] * sin_a + o[2] * cos_a);
				GX_Color4u8(light.r, light.g, light.b, light.a);
				GX_TexCoord2f32(atlas_u(tile, s, &block_grid), atlas_v(tile, t, &block_grid));
			}
		}
	}
	GX_End();
}

/* The light on a dropped item: its own cell or the one above, whichever is brighter, so one resting in a slab's cell does not go black. */
static GXColor entity_light(const Entity *e)
{
	int x = floor_to_int(e->x), z = floor_to_int(e->z);
	GXColor here = light_color_at(x, floor_to_int(e->y + 0.5f), z), above = light_color_at(x, floor_to_int(e->y + 1.0f), z);
	if (above.r > here.r) here.r = here.g = here.b = above.r;
	if (above.a > here.a) here.a = above.a;
	return here;
}

/* A dropped block as RenderItem has it: its own shape, each face from the atlas and tint it has in the world. Each face binds its texture, since the flat items drawn between leave theirs bound. */
static void draw_block_cube(const Entity *e, const EntityDef *def, GXColor light)
{
	ModelBox boxes[FENCE_MAX_BOXES];
	int model = block_item_boxes(e->item, boxes), count, b, face, c, k, layer;
	f32 angle = e->spin * 0.0174533f + e->age * ENTITY_SPIN_SPEED, sn = sinf(angle), cs = cosf(angle), cy;
	if (e->item == BLOCK_CHEST) {
		draw_chest_drop(e, def, light);
		return;
	}
	count = model ? model : 1;
	cy = entity_draw_y(e, def->size);
	GX_SetAlphaCompare(GX_GREATER, 127, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZCompLoc(GX_FALSE);
	for (b = 0; b < count; ++b) {
		f32 lo[3] = { 0.0f, 0.0f, 0.0f }, hi[3] = { 1.0f, 1.0f, 1.0f };
		if (model) model_bounds(e->item, &boxes[b], lo, hi);
		for (face = 0; face < 6; ++face) {
			for (layer = 0; layer <= LAYER_VINE; ++layer) {
				int tile, tinted = 0;
				u32 rgb = 0xFFFFFF;
				const AtlasGrid *grid;
				GXColor colour;
				f32 st[4] = { 0.0f, 16.0f, 0.0f, 16.0f };
				if (model) {
					if (layer) break;
					tile = model_face_tile(&boxes[b], face);
					model_face_texels(lo, hi, face, boxes[b].flip, st);
				} else {
					if (!face_in_layer(e->item, face, layer)) continue;
					tile = layer_tile(e->item, face, layer);
					tinted = is_tinted_layer(layer);
					if (tinted) rgb = biome_tint(BIOME_PLAINS, tint_kind(e->item));
				}
				grid = tinted ? &tint_grid : &block_grid;
				colour = shade_colour(light, 1.0f, rgb);
				GX_LoadTexObj(tinted ? &tint_texture : &block_atlas_texture, GX_TEXMAP0);
				GX_Begin(GX_QUADS, GX_VTXFMT3, 4);
				for (c = 0; c < 4; ++c) {
					f32 o[3], s, t;
					for (k = 0; k < 3; ++k) o[k] = ((box_face_corners[face][c][k] ? hi[k] : lo[k]) - 0.5f) * def->size;
					s = (st[0] + box_face_tc[face][c][0] * (st[1] - st[0])) / 16.0f;
					t = (st[2] + box_face_tc[face][c][1] * (st[3] - st[2])) / 16.0f;
					world_vertex(e->x + o[0] * cs + o[2] * sn, cy + o[1], e->z - o[0] * sn + o[2] * cs);
					GX_Color4u8(colour.r, colour.g, colour.b, colour.a);
					GX_TexCoord2f32(atlas_u(tile, s, grid), atlas_v(tile, t, grid));
				}
				GX_End();
			}
		}
	}
	GX_SetZCompLoc(GX_TRUE);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
}

/* Block items that are full cubes are drawn as boxes; other items are flat, as vanilla renderItemIn2D. */
int entity_item_is_cube(int item)
{
	return is_block_item(item) && !block_item_flat(item);
}

/* Flat item placement: footprint centred at (cx, cy, cz), turned around Y by the given sine and cosine. */
typedef struct {
	f32 cx, cy, cz, size, sin_a, cos_a;
} EntityFlatXf;

/* Maps a flat item point to world space, with the same turn and centre as the cube. */
static void entity_flat_point(const void *ctx, const f32 in[3], f32 out[3])
{
	const EntityFlatXf *t = ctx;
	f32 ox = (in[0] - 0.5f) * t->size;
	f32 oy = (in[1] - 0.5f) * t->size;
	f32 oz = (in[2] + FLAT_ITEM_THICKNESS * 0.5f) * t->size;
	out[0] = t->cx + ox * t->cos_a + oz * t->sin_a;
	out[1] = t->cy + oy;
	out[2] = t->cz - ox * t->sin_a + oz * t->cos_a;
}

#define FLAT_ENTITY_SCALE 2.0f /* RenderItem scales flat items by 0.5 and blocks by 0.25 */

/* Spinning flat item or sprite of a non-cube block or item, extruded like a held flat item. */
static void draw_flat_entity(const Entity *e, const EntityDef *def, GXColor light)
{
	FlatItem src;
	EntityFlatXf xf;
	f32 angle = e->spin * 0.0174533f + e->age * ENTITY_SPIN_SPEED;
	flat_item_source(&src, e->item, light);
	xf.cx = e->x;
	xf.cy = entity_draw_y(e, def->size * FLAT_ENTITY_SCALE);
	xf.cz = e->z;
	xf.size = def->size * FLAT_ENTITY_SCALE;
	xf.sin_a = sinf(angle);
	xf.cos_a = cosf(angle);
	flat_item_stack(&src, e->item, e->wear, e->tag, e->ench, GX_VTXFMT3, entity_flat_point, &xf, 0);
}

typedef struct {
	f32 cx, cy, cz, size, sin_a, cos_a, sin_t, cos_t;
} FrameXf;

static void frame_flat_point(const void *ctx, const f32 in[3], f32 out[3])
{
	const FrameXf *f = (const FrameXf *)ctx;
	f32 u = (in[0] - 0.5f) * f->size, v = (in[1] - 0.5f) * f->size, d = in[2] * f->size;
	f32 across = u * f->cos_t - v * f->sin_t, up = u * f->sin_t + v * f->cos_t;
	out[0] = f->cx + across * f->cos_a + d * f->sin_a;
	out[1] = f->cy + up;
	out[2] = f->cz - across * f->sin_a + d * f->cos_a;
}

void draw_framed_item(const ItemStack *stack, f32 x, f32 y, f32 z, f32 heading, int turns)
{
	GXColor light = light_color_at(floor_to_int(x), floor_to_int(y), floor_to_int(z));
	FrameXf xf = { x, y, z, 0.5128f, sinf(heading), cosf(heading), sinf(-turns * PI * 0.5f), cosf(-turns * PI * 0.5f) };
	FlatItem src;
	if (entity_item_is_cube(stack->item)) {
		draw_cargo_block(stack->item, x, y, z, 0.3125f, heading, 0); /* a dropped block a quarter larger */
		return;
	}
	setup_block_cube_pipeline();
	flat_item_source(&src, stack->item, light);
	flat_item_stack(&src, stack->item, stack->wear, stack->tag, stack->ench, GX_VTXFMT3, frame_flat_point, &xf, 0);
}

/* Copies of a stack drawn, as RenderItem: for blocks 2, 3, 4 and 5 for a count above 1, 5, 20 and 40, for flat items 2, 3 and 4 from a count of 2, 16 and 32. */
static int entity_copies(u32 count, int cube)
{
	if (!cube) return count < 2 ? 1 : count < 16 ? 2 : count < 32 ? 3 : 4;
	return count > 40 ? 5 : count > 20 ? 4 : count > 5 ? 3 : count > 1 ? 2 : 1;
}

/* Icon of the 4 by 4 sheet for an orb of the given value, as RenderXPOrb.getTextureByXP. */
static int xp_icon(u32 xp)
{
	static const u16 limits[10] = { 2477, 1237, 617, 307, 149, 73, 37, 17, 7, 3 };
	int i;
	for (i = 0; i < 10; ++i)
		if (xp >= limits[i]) return 10 - i;
	return 0;
}

/* Orbs: camera-facing quads from the orb sheet, tinted from yellow-green through green as they age, half see-through, lit like the world. */
static void draw_xp_orbs(void)
{
	const f32 *right = view_matrix[0], *up = view_matrix[1];
	int i, k, count = 0;
	for (i = 0; i < ENTITY_MAX; ++i) if (entities[i].active && entity_def(entities[i].kind)->draw == DRAW_COLOR_CUBE) ++count;
	if (!count) return;
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
	GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
	GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
	GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
	GX_LoadTexObj(&xp_orb_texture, GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT3, (u16)(count * 4));
	for (i = 0; i < ENTITY_MAX; ++i) {
		const Entity *e = &entities[i];
		static const f32 corner[4][4] = { {-1, -0.25f, 0, 1}, {1, -0.25f, 1, 1}, {1, 0.75f, 1, 0}, {-1, 0.75f, 0, 0} };
		f32 phase, cx = e->x, cy = e->y + 0.25f, cz = e->z, lit, u0, v0;
		GXColor light;
		u8 r, g, b;
		if (!e->active || entity_def(e->kind)->draw != DRAW_COLOR_CUBE) continue;
		phase = e->age * 10.0f; /* (ticks) / 2 */
		r = (u8)((sinf(phase) + 1.0f) * 0.5f * 255.0f);
		g = 255;
		b = (u8)((sinf(phase + 4.1887903f) + 1.0f) * 0.1f * 255.0f);
		light = light_color_at(floor_to_int(cx), floor_to_int(cy), floor_to_int(cz));
		lit = (f32)(light.r * (int)frame_daylight_color.r / 255);
		{
			/* EntityXPOrb.getBrightnessForRender lifts the block light by half a scale, so an orb never goes fully dark */
			f32 boosted = (f32)light.a + 127.0f;
			if (boosted > 255.0f) boosted = 255.0f;
			if (boosted > lit) lit = boosted;
		}
		lit /= 255.0f;
		u0 = (f32)(xp_icon(e->xp) % 4) * 0.25f;
		v0 = (f32)(xp_icon(e->xp) / 4) * 0.25f;
		for (k = 0; k < 4; ++k) {
			f32 a = corner[k][0] * 0.15f, h = corner[k][1] * 0.3f;
			world_vertex(cx + right[0] * a + up[0] * h, cy + right[1] * a + up[1] * h, cz + right[2] * a + up[2] * h);
			GX_Color4u8((u8)(r * lit), (u8)(g * lit), (u8)(b * lit), 128);
			GX_TexCoord2f32(u0 + corner[k][2] * 0.25f, v0 + corner[k][3] * 0.25f);
		}
	}
	GX_End();
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

/* Draws every active entity by its table entry: block items on the block pipeline, then the orbs. */
void draw_entities(void)
{
	int i;
	setup_block_cube_pipeline();
	for (i = 0; i < ENTITY_MAX; ++i) {
		const Entity *e = &entities[i];
		const EntityDef *def = entity_def(e->kind);
		int n, c, cube;
		GXColor light;
		if (!e->active || def->draw != DRAW_ITEM) continue;
		cube = entity_item_is_cube(e->item);
		light = entity_light(e); /* one reading for the stack: a copy spread into a wall would be black */
		n = entity_copies(e->count, cube);
		for (c = 0; c < n; ++c) {
			Entity copy = *e;
			if (!cube && n > 1) {
				/* flat items lie one behind the other, 0.022 of their size apart, and turn together */
				f32 angle = e->spin * 0.0174533f + e->age * ENTITY_SPIN_SPEED, behind = ((f32)c - (f32)(n - 1) * 0.5f) * 0.084375f * FLAT_ENTITY_SCALE * def->size;
				copy.x += behind * sinf(angle);
				copy.z += behind * cosf(angle);
			} else if (c) {
				/* the other blocks of a stack sit a little apart, the same way every frame */
				u32 h = (u32)i * 2654435761u + (u32)c * 40503u;
				const f32 spread = 0.4f; /* up to 0.2 of a block each way */
				copy.x += ((f32)(h & 255u) / 255.0f - 0.5f) * spread;
				copy.z += ((f32)((h >> 8) & 255u) / 255.0f - 0.5f) * spread;
				copy.y += ((f32)((h >> 16) & 255u) / 255.0f - 0.5f) * spread;
			}
			if (cube) draw_block_cube(&copy, def, light);
			else draw_flat_entity(&copy, def, light);
		}
	}
	/* RenderEnderman.renderEquippedItems: the block in an enderman's arms, half size */
	for (i = 0; i < MOB_MAX; ++i) {
		f32 at[3], facing;
		int block = mobs_carried(i, at, &facing);
		Entity held;
		EntityDef def;
		if (!block) continue;
		memset(&held, 0, sizeof held);
		held.item = block;
		def = *entity_def(0);
		def.size = 0.5f;
		held.x = at[0]; held.z = at[2];
		held.spin = facing / 0.0174533f;
		held.y = at[1] - (entity_draw_y(&held, def.size));
		draw_block_cube(&held, &def, entity_light(&held));
	}
	draw_xp_orbs();
}

/* Corner of a chip quad: sign along camera right and up, and the 0 or 1 offset into its sub-square. */
static const f32 chip_corners[4][4] = {
	{-1.0f, -1.0f, 0.0f, 0.0f}, {1.0f, -1.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {-1.0f, 1.0f, 0.0f, 1.0f}
};

/* Draws the chips from one atlas: the block atlas for untinted faces, the tint atlas for tinted ones. */
static void draw_particle_chips(const f32 *right, const f32 *up, int tinted)
{
	const AtlasGrid *grid = tinted ? &tint_grid : &block_grid;
	int i, k, count = 0;
	for (i = 0; i < particle_end; ++i) if (particles[i].active && particles[i].type == PT_CHIP && particles[i].tinted == tinted) ++count;
	if (!count) return;
	GX_LoadTexObj(tinted ? &tint_texture : &block_atlas_texture, GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT3, (u16)(count * 4));
	for (i = 0; i < particle_end; ++i) {
		const Particle *p = &particles[i];
		if (!p->active || p->type != PT_CHIP || p->tinted != tinted) continue;
		for (k = 0; k < 4; ++k) {
			const f32 *c = chip_corners[k];
			f32 a = c[0] * p->half, b = c[1] * p->half;
			world_vertex(p->x + right[0] * a + up[0] * b, p->y + right[1] * a + up[1] * b, p->z + right[2] * a + up[2] * b);
			GX_Color4u8(p->light.r, p->light.g, p->light.b, p->light.a);
			GX_TexCoord2f32(atlas_u(p->tile, (p->cell_u + c[2]) * 0.25f, grid), atlas_v(p->tile, (p->cell_v + c[3]) * 0.25f, grid));
		}
	}
	GX_End();
}

/* Crumbs of eaten food: chips cut from the item atlas. */
static void draw_particle_items(const f32 *right, const f32 *up)
{
	int i, k, count = 0;
	for (i = 0; i < particle_end; ++i) if (particles[i].active && particles[i].type == PT_ITEM) ++count;
	if (!count) return;
	GX_LoadTexObj(&item_atlas_texture, GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT3, (u16)(count * 4));
	for (i = 0; i < particle_end; ++i) {
		const Particle *p = &particles[i];
		if (!p->active || p->type != PT_ITEM) continue;
		for (k = 0; k < 4; ++k) {
			const f32 *c = chip_corners[k];
			f32 a = c[0] * p->half, b = c[1] * p->half;
			world_vertex(p->x + right[0] * a + up[0] * b, p->y + right[1] * a + up[1] * b, p->z + right[2] * a + up[2] * b);
			GX_Color4u8(p->light.r, p->light.g, p->light.b, p->light.a);
			GX_TexCoord2f32(atlas_u(p->tile, (p->cell_u + c[2]) * 0.25f, &item_grid), atlas_v(p->tile, (p->cell_v + c[3]) * 0.25f, &item_grid));
		}
	}
	GX_End();
}

/* Sprite particles: camera-facing quads cut from the 16 by 16 particle sheet. */
static void draw_particle_sprites(const f32 *right, const f32 *up)
{
	const int night_vision = effect_amp(FX_NIGHT_VISION) >= 0;
	int i, k, count = 0;
	for (i = 0; i < particle_end; ++i) if (particles[i].active && particles[i].type != PT_CHIP && particles[i].type != PT_ITEM) ++count;
	if (!count) return;
	GX_LoadTexObj(&particle_texture, GX_TEXMAP0);
	/* a sprite has a colour and an alpha of its own, so its light is worked out here and the texture is only multiplied by the vertex colour */
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
	GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_Begin(GX_QUADS, GX_VTXFMT3, (u16)(count * 4));
	for (i = 0; i < particle_end; ++i) {
		const Particle *p = &particles[i];
		const f32 span = p->type == PT_FLASH ? 0.25f : 0.0625f;
		f32 u0, v0;
		int lit = 255, red, green, blue;
		if (!p->active || p->type == PT_CHIP || p->type == PT_ITEM) continue;
		if (!p->glow) {
			lit = p->light.r * frame_daylight_color.r / 255 + p->light.a + (night_vision ? 128 : 0);
			if (lit > 255) lit = 255;
		}
		red = p->tint[0] * lit / 255;
		green = p->tint[1] * lit / 255;
		blue = p->tint[2] * lit / 255;
		u0 = (f32)(p->sprite % 16) * 0.0625f;
		v0 = (f32)(p->sprite / 16) * 0.0625f;
		for (k = 0; k < 4; ++k) {
			const f32 *c = chip_corners[k];
			f32 a = c[0] * p->half, b = c[1] * p->half;
			world_vertex(p->x + right[0] * a + up[0] * b, p->y + right[1] * a + up[1] * b, p->z + right[2] * a + up[2] * b);
			GX_Color4u8((u8)red, (u8)green, (u8)blue, p->alpha);
			GX_TexCoord2f32(u0 + c[2] * span, v0 + (1.0f - c[3]) * span);
		}
	}
	GX_End();
}

/* Chips are camera-facing quads. Right and up come from the rows of the view matrix. */
void draw_particles(void)
{
	f32 right[3], up[3];
	right[0] = view_matrix[0][0]; right[1] = view_matrix[0][1]; right[2] = view_matrix[0][2];
	up[0] = view_matrix[1][0]; up[1] = view_matrix[1][1]; up[2] = view_matrix[1][2];
	setup_block_cube_pipeline();
	GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_GREATER, 0);
	draw_particle_chips(right, up, 0);
	draw_particle_chips(right, up, 1);
	draw_particle_items(right, up);
	draw_particle_sprites(right, up);
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
}

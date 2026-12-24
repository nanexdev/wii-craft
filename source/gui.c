#include <string.h>
#include "portal.h"
#include "books.h"
#include "progress.h"
#include "relics.h"
#include "achievements.h"
#include "input.h"
#include "gui.h"
#include "brewing.h"
#include "enchant.h"
#include "sound.h"
#include "mobs.h"
#include "blocks.h"
#include "creative.h"
#include "container.h"
#include "signs.h"
#include "recipes.h"
#include "effects.h"
#include "keyboard.h"
#include "names.h"
#include "glint.h"
#include "survival.h"
#include "gameplay.h"
#include "items.h"
#include "beacon.h"
#include "effects.h"
#include "sd_assets.h"
#include "stack_data.h"
#include "player_view.h"
#include "lighting.h"
#include "menu.h"
#include "mesh.h"
#include "render.h"
#include "save.h"
#include "state.h"
#include "farland.h"
#include "world.h"
#include "worldgen.h"
#include "font_widths.h"
#include "mem2.h"
#include <stdint.h>

/* Textured and alpha blended. The sheet is white, so the texture alone is the glyph colour. */
static void setup_font_pipeline(void)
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
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetFog(GX_FOG_NONE, 0.0f, 0.0f, PROJECTION_NEAR, PROJECTION_FAR, frame_sky_color);
	GX_LoadTexObj(&font_texture, GX_TEXMAP0);
}

/* Advance of a glyph in font pixels. Glyphs with no ink (the space) advance 4, as in vanilla. */
static int font_advance(u8 character)
{
	return font_widths[character] ? font_widths[character] + 1 : 4;
}

static int font_glyph_count(const char *text)
{
	int count = 0;
	for (; *text; ++text) count += font_widths[(u8)*text] != 0;
	return count;
}

/* Width of a line in GUI units. */
int font_text_width(const char *text)
{
	int width = 0;
	for (; *text; ++text) width += font_advance((u8)*text);
	return width;
}

static void overlay_vertex(f32 x, f32 y, GXColor color)
{
	GX_Position3f32(-overlay_half_width + x * overlay_scale_x,
		overlay_half_height - y * overlay_scale_y, -overlay_depth);
	GX_Color4u8(color.r, color.g, color.b, color.a);
}

static void draw_overlay_quad(f32 x, f32 y, f32 width, f32 height, GXColor color)
{
	overlay_vertex(x, y, color);
	overlay_vertex(x + width, y, color);
	overlay_vertex(x + width, y + height, color);
	overlay_vertex(x, y + height, color);
}

/* Compass name and the axis it points along, from the yaw used for the look direction. */
static void facing_names(f32 look_yaw, const char **name, const char **towards)
{
	f32 dx = sinf(look_yaw), dz = cosf(look_yaw);
	if (fabsf(dx) > fabsf(dz)) {
		*name = dx > 0.0f ? "east" : "west";
		*towards = dx > 0.0f ? "positive X" : "negative X";
	} else {
		*name = dz > 0.0f ? "south" : "north";
		*towards = dz > 0.0f ? "positive Z" : "negative Z";
	}
}

/*
 * The overlay's text is made into display lists a few times a second and only called in between, so that watching the frame time costs
 * little of it. Vertices are in GUI units, and a matrix places them on the screen. Each column has two sets of lists: the GPU may still
 * be reading the one before.
 */
#define DEBUG_REFRESH_FRAMES 16
#define DEBUG_POS_SCALE 4.0f /* positions have two fractional bits */
#define DEBUG_LINES_MAX (DEBUG_LEFT_LINES > DEBUG_RIGHT_LINES ? DEBUG_LEFT_LINES : DEBUG_RIGHT_LINES)
#define DEBUG_BOX_BYTES 32u /* four vertices: x, y, colour */
#define DEBUG_GLYPH_BYTES 24u /* four vertices: x, y, u, v */

typedef struct {
	u8 *memory[2];
	u8 *boxes, *glyphs; /* the lists being shown */
	u32 box_bytes, glyph_bytes;
	int set;
} DebugColumn;

static DebugColumn debug_columns[2];

static u8 *debug_put16(u8 *at, int value)
{
	at[0] = (u8)(value >> 8);
	at[1] = (u8)value;
	return at + 2;
}

/* Opens a list of quads. What is left of its last 32 bytes stays zero, which the GPU skips. */
static u8 *debug_open_list(u8 *at, u32 vertices, u32 vertex_bytes, u32 *bytes)
{
	*bytes = (3 + vertices * vertex_bytes + 31) & ~31u;
	memset(at, 0, *bytes);
	at[0] = GX_QUADS | GX_VTXFMT7;
	return debug_put16(at + 1, (int)vertices);
}

/* Lays out one column. Empty lines keep their place but get no box. Right columns align to the right edge. */
static void build_debug_column(DebugColumn *column, char lines[][DEBUG_LINE_LEN], int count, int right_aligned, f32 gui_width)
{
	const u32 room = ((3 + (u32)count * DEBUG_BOX_BYTES + 31) & ~31u) + ((3 + (u32)count * DEBUG_LINE_LEN * DEBUG_GLYPH_BYTES + 31) & ~31u);
	f32 x[DEBUG_LINES_MAX];
	int line, corner, boxes = 0, glyphs = 0;
	u8 *at;
	column->set ^= 1;
	if (!column->memory[column->set]) column->memory[column->set] = mem2_alloc(room);
	column->boxes = column->memory[column->set];
	if (!column->boxes) return;
	for (line = 0; line < count; ++line) {
		x[line] = right_aligned ? gui_width - DEBUG_MARGIN - (f32)font_text_width(lines[line]) : (f32)DEBUG_MARGIN;
		if (!lines[line][0]) continue;
		++boxes;
		glyphs += font_glyph_count(lines[line]);
	}
	at = debug_open_list(column->boxes, (u32)boxes * 4, DEBUG_BOX_BYTES / 4, &column->box_bytes);
	for (line = 0; line < count; ++line) {
		const f32 y = (f32)(DEBUG_MARGIN + line * DEBUG_LINE_STEP) - 1.0f, width = (f32)font_text_width(lines[line]) + 2.0f;
		if (!lines[line][0]) continue;
		for (corner = 0; corner < 4; ++corner) {
			at = debug_put16(at, (int)((x[line] - 1.0f + (corner == 1 || corner == 2 ? width : 0.0f)) * DEBUG_POS_SCALE));
			at = debug_put16(at, (int)((y + (corner >= 2 ? FONT_CELL + 2.0f : 0.0f)) * DEBUG_POS_SCALE));
			at[0] = at[1] = at[2] = 0; /* translucent black behind the text */
			at[3] = 128;
			at += 4;
		}
	}
	column->glyphs = column->boxes + column->box_bytes;
	at = debug_open_list(column->glyphs, (u32)glyphs * 4, DEBUG_GLYPH_BYTES / 4, &column->glyph_bytes);
	for (line = 0; line < count; ++line) {
		const int y = DEBUG_MARGIN + line * DEBUG_LINE_STEP;
		const char *text;
		int left = (int)(x[line] * DEBUG_POS_SCALE);
		for (text = lines[line]; *text; ++text) {
			const u8 character = (u8)*text;
			const int width = font_widths[character];
			if (width) for (corner = 0; corner < 4; ++corner) {
				const int right = corner == 1 || corner == 2, below = corner >= 2;
				at = debug_put16(at, left + (right ? width * (int)DEBUG_POS_SCALE : 0));
				at = debug_put16(at, (y + (below ? FONT_CELL : 0)) * (int)DEBUG_POS_SCALE);
				*at++ = (u8)((character & 15) * FONT_CELL + (right ? width : 0));
				*at++ = (u8)((character >> 4) * FONT_CELL + (below ? FONT_CELL : 0));
			}
			left += font_advance(character) * (int)DEBUG_POS_SCALE;
		}
	}
	DCStoreRange(column->boxes, column->box_bytes + column->glyph_bytes);
}

static void draw_debug_columns(void)
{
	Mtx place = { { 0.0f } };
	int i;
	place[0][0] = GUI_SCALE * overlay_scale_x;
	place[0][3] = -overlay_half_width;
	place[1][1] = -GUI_SCALE * overlay_scale_y;
	place[1][3] = overlay_half_height;
	place[2][3] = -overlay_depth;
	GX_LoadPosMtxImm(place, GX_PNMTX0);
	GX_SetVtxAttrFmt(GX_VTXFMT7, GX_VA_POS, GX_POS_XY, GX_S16, 2);
	GX_SetVtxAttrFmt(GX_VTXFMT7, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT7, GX_VA_TEX0, GX_TEX_ST, GX_U8, 7); /* the font is 128 texels across */
	setup_color_pipeline();
	for (i = 0; i < 2; ++i)
		if (debug_columns[i].boxes) GX_CallDispList(debug_columns[i].boxes, debug_columns[i].box_bytes);
	setup_font_pipeline();
	for (i = 0; i < 2; ++i)
		if (debug_columns[i].boxes) GX_CallDispList(debug_columns[i].glyphs, debug_columns[i].glyph_bytes);
}
_Static_assert(FONT_SIZE == 128, "overlay texture coordinates count texels of 128");

/* Wii memory regions: MEM1 is 24 MB, MEM2 is 64 MB. Arena space that libogc reserves is counted as used. */
#define MEM1_BASE 0x80000000u
#define MEM1_BYTES 0x01800000u
#define MEM2_BASE 0x90000000u
#define MEM2_BYTES 0x04000000u

/* MEM1 use: heap and program image below the heap break, plus arena space above the arena top. */
static u32 mem1_bytes_used(void)
{
	u32 heap_top = (u32)(uintptr_t)SYS_GetArena1Lo(); /* not sbrk(0): that is in MEM2 once MEM1 is full */
	u32 arena_hi = (u32)(uintptr_t)SYS_GetArena1Hi();
	return (heap_top - MEM1_BASE) + (MEM1_BASE + MEM1_BYTES - arena_hi);
}

/* MEM2 use: everything outside the free arena, less what is free inside the MEM2 pool. */
static u32 mem2_bytes_used(void)
{
	u32 arena_lo = (u32)(uintptr_t)SYS_GetArena2Lo();
	u32 arena_hi = (u32)(uintptr_t)SYS_GetArena2Hi();
	return (arena_lo - MEM2_BASE) + (MEM2_BASE + MEM2_BYTES - arena_hi) - (u32)(mem2_pool_size() - mem2_pool_used());
}

static void write_debug_left(f32 gui_width)
{
	static char left[DEBUG_LEFT_LINES][DEBUG_LINE_LEN];
	u32 loaded = 0, rendered = 0, mem1 = mem1_bytes_used(), mem2 = mem2_bytes_used();
	int slot;
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		if (chunk_slots[slot]->valid) ++loaded;
		if (chunk_drawable[slot]) ++rendered;
	}
	snprintf(left[0], DEBUG_LINE_LEN, "Minecraft " MINECRAFT_VERSION);
	snprintf(left[1], DEBUG_LINE_LEN, "%u fps, %u chunk updates", debug_fps, debug_chunk_updates);
	snprintf(left[2], DEBUG_LINE_LEN, "C: %u/%u. VIEW %u/%u FAR %u %uKB ROOM %u", rendered, loaded, (unsigned)view_fog_end, far_view ? (unsigned)(far_view * CHUNK_SIZE) : (unsigned)VIEW_CLEAR(load_radius()), (unsigned)debug_far_tiles, (unsigned)debug_far_kb, world_far_budget_us);
	snprintf(left[3], DEBUG_LINE_LEN, "GEN MS/S P:%u T:%u", debug_job_ms_per_sec[JOB_PREFETCH], debug_job_ms_per_sec[JOB_TERRAIN]);
	snprintf(left[4], DEBUG_LINE_LEN, "RAM: %uKB of %uKB", (unsigned)((mem1 + mem2) / 1024), (unsigned)((MEM1_BYTES + MEM2_BYTES) / 1024));
	snprintf(left[5], DEBUG_LINE_LEN, "MEM1 %u/%uKB MEM2 %u/%uKB", (unsigned)(mem1 / 1024), (unsigned)(MEM1_BYTES / 1024), (unsigned)(mem2 / 1024), (unsigned)(MEM2_BYTES / 1024));
	snprintf(left[6], DEBUG_LINE_LEN, "GEN MS/S C:%u D:%u", debug_job_ms_per_sec[JOB_CARVE], debug_job_ms_per_sec[JOB_DECORATE]);
	snprintf(left[7], DEBUG_LINE_LEN, "Display: %ux%u (GX)", (unsigned)viewport_width, (unsigned)viewport_height);
	snprintf(left[8], DEBUG_LINE_LEN, "Renderer: GX (Flipper)");
	snprintf(left[9], DEBUG_LINE_LEN, "GEN MS/S L:%u M:%u R:%u", debug_job_ms_per_sec[JOB_LIGHT], debug_job_ms_per_sec[JOB_MESH], debug_remesh_ms_per_sec);
	snprintf(left[10], DEBUG_LINE_LEN, "CPU %u PCT", debug_cpu_busy);
	snprintf(left[11], DEBUG_LINE_LEN, "WORLD %u US (MAX %u) ROOM %u", debug_world_us, debug_world_peak_us, debug_world_budget_us);
	snprintf(left[12], DEBUG_LINE_LEN, "UPDATE %u US (MAX %u)", debug_update_us, debug_update_peak_us);
	snprintf(left[13], DEBUG_LINE_LEN, "RENDER CPU %u US (MAX %u) OVERLAY %u", debug_render_us, debug_render_peak_us, debug_overlay_us);
	snprintf(left[14], DEBUG_LINE_LEN, "GPU %u US (MAX %u) WAIT %u (MAX %u)", debug_gpu_us, debug_gpu_peak_us, debug_gpu_wait_us, debug_gpu_wait_peak_us);
	snprintf(left[15], DEBUG_LINE_LEN, "FALL %.2f", (double)velocity_y);
	snprintf(left[16], DEBUG_LINE_LEN, "STEP MAX %u US (%s)", debug_step_peak_us, debug_step_peak_stage);
	snprintf(left[17], DEBUG_LINE_LEN, "NEW CHUNKS/S %u.%u", debug_first_chunks_tenths / 10, debug_first_chunks_tenths % 10);
	snprintf(left[18], DEBUG_LINE_LEN, "DL %u CALLS %u KB OPQ %u FAIL %u NULL %u", debug_dl_calls, debug_dl_kb, debug_layer_calls[LAYER_OPAQUE], debug_mesh_fail, debug_mesh_null);
	snprintf(left[19], DEBUG_LINE_LEN, "GPU PASS US O:%u T:%u C:%u L:%u S:%u W:%u", debug_gpu_pass_us[GPU_PASS_OPAQUE], debug_gpu_pass_us[GPU_PASS_TINT], debug_gpu_pass_us[GPU_PASS_CUTOUT], debug_gpu_pass_us[GPU_PASS_LAVA], debug_gpu_pass_us[GPU_PASS_SKY], debug_gpu_pass_us[GPU_PASS_WATER]);
	snprintf(left[21], DEBUG_LINE_LEN, "UPD ENT:%u MOB:%u PATH:%u SHOT:%u", debug_update_stage_us[UPD_ENTITIES], debug_update_stage_us[UPD_MOBS], debug_update_stage_us[UPD_PATH], debug_update_stage_us[UPD_SHOTS]);
	snprintf(left[22], DEBUG_LINE_LEN, "UPD PART:%u AMB:%u FIRE:%u FLUID:%u", debug_update_stage_us[UPD_PARTICLES], debug_update_stage_us[UPD_AMBIENCE], debug_update_stage_us[UPD_FIRE], debug_update_stage_us[UPD_FLUID]);
	snprintf(left[23], DEBUG_LINE_LEN, "MAX ENT:%u MOB:%u PATH:%u SHOT:%u", debug_update_stage_peak_us[UPD_ENTITIES], debug_update_stage_peak_us[UPD_MOBS], debug_update_stage_peak_us[UPD_PATH], debug_update_stage_peak_us[UPD_SHOTS]);
	snprintf(left[24], DEBUG_LINE_LEN, "MAX PART:%u AMB:%u FIRE:%u FLUID:%u", debug_update_stage_peak_us[UPD_PARTICLES], debug_update_stage_peak_us[UPD_AMBIENCE], debug_update_stage_peak_us[UPD_FIRE], debug_update_stage_peak_us[UPD_FLUID]);
	snprintf(left[25], DEBUG_LINE_LEN, "SPIKE %u US: %s %u US", debug_spike_us, debug_spike_name, debug_spike_part_us);
	snprintf(left[20], DEBUG_LINE_LEN, "GPU POST US P:%u G:%u COPY:%u", debug_gpu_pass_us[GPU_PASS_POST], debug_gpu_pass_us[GPU_PASS_GUI], debug_gpu_pass_us[GPU_PASS_COPY]);
	build_debug_column(&debug_columns[0], left, DEBUG_LEFT_LINES, 0, gui_width);
}

static void write_debug_right(f32 gui_width)
{
	static char right[DEBUG_RIGHT_LINES][DEBUG_LINE_LEN];
	f32 feet_y = player_y - PLAYER_EYE_HEIGHT;
	int block_x = floor_to_int(player_x), block_y = floor_to_int(feet_y), block_z = floor_to_int(player_z);
	int chunk_x = chunk_coordinate(block_x), chunk_z = chunk_coordinate(block_z);
	const WorldChunk *column = find_chunk(chunk_x, chunk_z);
	int sky = light_level_at(LIGHT_SKY, block_x, block_y, block_z);
	int block_light = light_level_at(LIGHT_BLOCK, block_x, block_y, block_z);
	int light;
	const char *facing, *towards, *biome = "None";
	u32 days = (u32)(ticks_to_millisecs(diff_ticks(day_epoch, gettime())) / DAY_LENGTH_MS);
	if (sky < 0) sky = 0;
	if (block_light < 0) block_light = 0;
	light = sky > block_light ? sky : block_light;
	if (column) biome = biome_def(column_biome(column, block_x, block_z))->name;
	facing_names(yaw, &facing, &towards);
	snprintf(right[0], DEBUG_LINE_LEN, "XYZ: %.3f / %.3f / %.3f", (double)player_x, (double)feet_y, (double)player_z);
	snprintf(right[1], DEBUG_LINE_LEN, "Block: %d %d %d", block_x, block_y, block_z);
	snprintf(right[2], DEBUG_LINE_LEN, "Chunk: %d %d %d in %d %d", block_x - chunk_x * CHUNK_SIZE, block_y, block_z - chunk_z * CHUNK_SIZE, chunk_x, chunk_z);
	snprintf(right[3], DEBUG_LINE_LEN, "Facing: %s (Towards %s) (%.1f / %.1f)", facing, towards, (double)(yaw * 180.0f / PI), (double)(pitch * 180.0f / PI));
	snprintf(right[4], DEBUG_LINE_LEN, "Light: %d (%d sky, %d block)", light, sky, block_light);
	snprintf(right[5], DEBUG_LINE_LEN, "Biome: %s", biome);
	snprintf(right[6], DEBUG_LINE_LEN, "Day: %u", (unsigned)days);
	snprintf(right[7], DEBUG_LINE_LEN, "Seed: %d", (int)world_seed);
	if (target_valid) snprintf(right[8], DEBUG_LINE_LEN, "TARGET %d %d %d", target_x, target_y, target_z);
	else snprintf(right[8], DEBUG_LINE_LEN, "TARGET NONE");
	snprintf(right[9], DEBUG_LINE_LEN, "HELD %s", placeable_block_name(selected_block));
	snprintf(right[10], DEBUG_LINE_LEN, "SHEETS %u BANDS %u KEPT %u", debug_sheet_chunks, debug_bands_before, debug_bands_after);
	build_debug_column(&debug_columns[1], right, DEBUG_RIGHT_LINES, 1, gui_width);
}

void draw_debug_overlay(void)
{
	static u32 last_left, last_right;
	const f32 gui_width = (f32)viewport_width / GUI_SCALE;
	/* the two columns are redone in different frames */
	if (!debug_columns[0].boxes || video_frames - last_left >= DEBUG_REFRESH_FRAMES) {
		write_debug_left(gui_width);
		last_left = video_frames;
	} else if (!debug_columns[1].boxes || video_frames - last_right >= DEBUG_REFRESH_FRAMES) {
		write_debug_right(gui_width);
		last_right = video_frames;
	}
	overlay_depth = 2.0f;
	overlay_half_height = overlay_depth * tanf(view_fov * PI / 360.0f);
	overlay_half_width = overlay_half_height * display_aspect;
	overlay_scale_x = 2.0f * overlay_half_width / viewport_width;
	overlay_scale_y = 2.0f * overlay_half_height / viewport_height;
	GX_SetCurrentMtx(GX_PNMTX0);
	GX_LoadProjectionMtx(projection_matrix, GX_PERSPECTIVE);
	GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
	GX_SetColorUpdate(GX_TRUE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	draw_debug_columns();
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_LoadPosMtxImm(view_matrix, GX_PNMTX0);
	GX_SetCurrentMtx(GX_PNMTX0);
	GX_LoadProjectionMtx(projection_matrix, GX_PERSPECTIVE);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

static u32 span_us(u64 start, u64 end)
{
	return (u32)ticks_to_microsecs(diff_ticks(start, end));
}

/* Keeps the largest value seen. The peaks on the overlay start over every 300 frames. */
static void track_peak(u32 value, u32 *peak)
{
	if (value > *peak) *peak = value;
}

/* Smoothed CPU time of the frame outside the world jobs. It rises at once and falls slowly, so one light frame does not raise the budget. */
static u32 nonworld_avg_us;

/*
 * Hands the world jobs what the frame has left after its other CPU work, minus a margin for one overrunning step. The GPU
 * wait is not CPU work and the world jobs run before it, so it does not cut the budget. Urgent loads get the whole room
 * above a small keepalive. A frame whose other work fills the budget leaves the world only the keepalive.
 */
static u32 next_world_budget(u32 nonworld_us)
{
	static u32 margin_us = WORLD_STEP_MARGIN_US;
	static u32 budget_us = WORLD_JOB_BUDGET_US;
	int urgent = world_load_urgent();
	u32 floor_us = urgent ? WORLD_JOB_KEEPALIVE_US : WORLD_JOB_BUDGET_US;
	u32 max_us = urgent ? WORLD_JOB_URGENT_MAX_US : WORLD_JOB_BUDGET_MAX_US;
	u32 wanted = debug_world_call_peak_us + 500;
	s32 room_us;
	u32 target_us;
	if (nonworld_us > nonworld_avg_us) nonworld_avg_us = nonworld_us;
	else nonworld_avg_us -= (nonworld_avg_us - nonworld_us) / 8;
	if (wanted > margin_us) margin_us = wanted;
	else margin_us -= (margin_us - wanted) / 16;
	if (margin_us > WORLD_STEP_MARGIN_US) margin_us = WORLD_STEP_MARGIN_US;
	if (margin_us < WORLD_STEP_MARGIN_MIN_US) margin_us = WORLD_STEP_MARGIN_MIN_US;
	room_us = (s32)frame_budget_us - (s32)nonworld_avg_us - (s32)margin_us;
	target_us = room_us < 0 ? 0 : (u32)room_us;
	{
		u32 far_us = target_us > WORLD_JOB_FAR_SPARE_US ? target_us - WORLD_JOB_FAR_SPARE_US : 0;
		if (far_us > WORLD_JOB_FAR_MAX_US) far_us = WORLD_JOB_FAR_MAX_US;
		if (world_far_budget_us + WORLD_JOB_STEP_UP_US < far_us) far_us = world_far_budget_us + WORLD_JOB_STEP_UP_US;
		world_far_budget_us = far_us;
	}
	if (target_us > max_us) target_us = max_us;
	if (target_us < floor_us) target_us = floor_us;
	/* falls at once so a heavy frame is cut in the next frame, rises by one step per frame */
	if (target_us < budget_us) budget_us = target_us;
	else if (budget_us + WORLD_JOB_STEP_UP_US < target_us) budget_us += WORLD_JOB_STEP_UP_US;
	else budget_us = target_us;
	return budget_us;
}

void update_debug_stats(u64 frame_start, u64 update_start, u64 world_start, u64 render_start, u64 wait_start, u64 gpu_done, u64 flip_done, u64 frame_end)
{
	/* CPU time excludes the GPU wait and the vsync wait, which are idle time for the CPU */
	u32 nonworld_us, cpu_us;
	u64 elapsed_us;
	int job;
	/* the update is everything that moves the world each frame: entities, mobs and their paths, arrows, particles, ambience, fire and fluid */
	debug_update_us = span_us(update_start, world_start);
	{
		static u32 peak_frames;
		int stage;
		u32 stage_us[UPD_COUNT];
		for (stage = 0; stage < UPD_COUNT; ++stage) stage_us[stage] = (u32)ticks_to_microsecs(update_stage_ticks[stage]);
		/* mobs include their path searches and ambience includes fire, so those are taken out to show each once */
		stage_us[UPD_MOBS] = stage_us[UPD_MOBS] > stage_us[UPD_PATH] ? stage_us[UPD_MOBS] - stage_us[UPD_PATH] : 0;
		stage_us[UPD_AMBIENCE] = stage_us[UPD_AMBIENCE] > stage_us[UPD_FIRE] ? stage_us[UPD_AMBIENCE] - stage_us[UPD_FIRE] : 0;
		if (++peak_frames >= 300) {
			peak_frames = 0;
			memset(debug_update_stage_peak_us, 0, sizeof(debug_update_stage_peak_us));
			debug_update_peak_us = debug_world_peak_us = debug_render_peak_us = 0;
			debug_gpu_wait_peak_us = debug_gpu_peak_us = 0;
		}
		for (stage = 0; stage < UPD_COUNT; ++stage) {
			debug_update_stage_us[stage] = stage_us[stage];
			track_peak(stage_us[stage], &debug_update_stage_peak_us[stage]);
			update_stage_ticks[stage] = 0;
		}
	}
	debug_world_us = span_us(world_start, render_start);
	debug_gpu_wait_us = span_us(wait_start, gpu_done);
	debug_render_us = span_us(render_start, wait_start) + span_us(flip_done, frame_end);
	debug_render_us -= debug_overlay_us < debug_render_us ? debug_overlay_us : debug_render_us;
	nonworld_us = span_us(frame_start, world_start) + span_us(render_start, wait_start) + span_us(flip_done, frame_end);
	cpu_us = nonworld_us + debug_world_us;
	debug_cpu_busy = cpu_us * 100 / frame_budget_us;
	/* A frame over one and a half budgets is a hitch: note which part of it took longest, and keep the note for a while so it can be read */
	{
		static u32 spike_age;
		if (++spike_age > 1200) {
			spike_age = 0;
			debug_spike_us = debug_spike_part_us = 0;
			debug_spike_name = "NONE";
		}
		if (cpu_us > frame_budget_us + frame_budget_us / 2 && cpu_us > debug_spike_us / 2) {
			static const char *const names[UPD_COUNT] = { "ENTITIES", "MOBS", "PATHS", "SHOTS", "PARTICLES", "AMBIENCE", "FIRE", "FLUID" };
			const char *worst = "OTHER";
			u32 worst_us = 0;
			int stage;
			for (stage = 0; stage < UPD_COUNT; ++stage)
				if (debug_update_stage_us[stage] > worst_us) {
					worst_us = debug_update_stage_us[stage];
					worst = names[stage];
				}
			if (sound_last_work_us() > worst_us) { worst_us = sound_last_work_us(); worst = "SOUND"; }
			{
				/* everything before the update: the player, crops, weather, chunks coming and going */
				u32 player_us = span_us(frame_start, update_start), sound_us = sound_last_work_us();
				player_us -= sound_us < player_us ? sound_us : player_us;
				if (player_us > worst_us) { worst_us = player_us; worst = "PLAYER"; }
			}
			if (debug_world_us > worst_us) { worst_us = debug_world_us; worst = debug_world_call_peak_us > debug_world_us / 2 ? debug_world_call_peak_stage : "WORLD JOBS"; }
			if (debug_render_us > worst_us) { worst_us = debug_render_us; worst = "RENDER"; }
			debug_spike_us = cpu_us;
			debug_spike_part_us = worst_us;
			debug_spike_name = worst;
			spike_age = 0;
		}
	}
	debug_world_budget_us = next_world_budget(nonworld_us);
	{
		/* about half a second's worth, so that one spike does not move the fog */
		static s32 load;
		load += (s32)(nonworld_us + debug_gpu_wait_us) - load / 32; /* 32 times the average */
		view_load_us = (u32)load / 32u;
	}
	track_peak(debug_update_us, &debug_update_peak_us);
	track_peak(debug_world_us, &debug_world_peak_us);
	track_peak(debug_render_us, &debug_render_peak_us);
	track_peak(debug_gpu_wait_us, &debug_gpu_wait_peak_us);
	track_peak(debug_gpu_us, &debug_gpu_peak_us);
	fps_window_frames++;
	elapsed_us = ticks_to_microsecs(diff_ticks(fps_window_start, frame_end));
	if (elapsed_us >= 1000000) {
		for (job = JOB_PREFETCH; job <= JOB_MESH; ++job) {
			debug_job_ms_per_sec[job] = (u32)(ticks_to_microsecs(world_job_ticks[job]) * 1000u / elapsed_us);
			world_job_ticks[job] = 0;
		}
		debug_remesh_ms_per_sec = (u32)(ticks_to_microsecs(remesh_ticks) * 1000u / elapsed_us);
		remesh_ticks = 0;
		debug_fps = (u32)((u64)fps_window_frames * 1000000 / elapsed_us);
		debug_chunk_updates = chunk_update_count;
		chunk_update_count = 0;
		debug_chunks_done = chunk_done_count;
		chunk_done_count = 0;
		fps_window_frames = 0;
		fps_window_start = frame_end;
	}
	if (throughput_window_start) {
		u64 throughput_us = ticks_to_microsecs(diff_ticks(throughput_window_start, frame_end));
		if (throughput_us >= 5000000) {
			debug_first_chunks_tenths = (u32)((u64)first_chunk_count * 10000000u / throughput_us);
			first_chunk_count = 0;
			throughput_window_start = frame_end;
		}
	}
}

void show_status(const char *message)
{
	status_message = message;
	status_time = gettime();
}

/* Screen-space drawing for menus and status text. Restores the 3D state afterwards. */
void begin_gui(void)
{
	Mtx identity;
	overlay_depth = 2.0f;
	overlay_half_height = overlay_depth * tanf(view_fov * PI / 360.0f);
	overlay_half_width = overlay_half_height * display_aspect;
	overlay_scale_x = 2.0f * overlay_half_width / viewport_width;
	overlay_scale_y = 2.0f * overlay_half_height / viewport_height;
	guMtxIdentity(identity);
	GX_LoadPosMtxImm(identity, GX_PNMTX0);
	GX_SetCurrentMtx(GX_PNMTX0);
	GX_LoadProjectionMtx(projection_matrix, GX_PERSPECTIVE);
	GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
}

void end_gui(void)
{
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_LoadPosMtxImm(view_matrix, GX_PNMTX0);
	GX_SetCurrentMtx(GX_PNMTX0);
	GX_LoadProjectionMtx(projection_matrix, GX_PERSPECTIVE);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

static void draw_gui_box(f32 x, f32 y, f32 width, f32 height, GXColor color)
{
	setup_color_pipeline();
	GX_Begin(GX_QUADS, GX_VTXFMT2, 4);
	draw_overlay_quad(x * GUI_SCALE, y * GUI_SCALE, width * GUI_SCALE, height * GUI_SCALE, color);
	GX_End();
}

/* GUI quads are textured and tinted by vertex colour, so white draws the texture unchanged. */
static void gui_bind(GXTexObj *texture)
{
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
	GX_SetNumChans(1);
	GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
	GX_SetNumTexGens(1);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
	GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetFog(GX_FOG_NONE, 0.0f, 0.0f, PROJECTION_NEAR, PROJECTION_FAR, frame_sky_color);
	GX_LoadTexObj(texture, GX_TEXMAP0);
}

/* Rotation and scale applied to GUI vertices until the next gui_set_transform call. */
static f32 gui_origin_x, gui_origin_y, gui_scale = 1.0f, gui_cos = 1.0f, gui_sin;

static void gui_set_transform(f32 x, f32 y, f32 degrees, f32 scale)
{
	f32 radians = degrees * PI / 180.0f;
	gui_origin_x = x;
	gui_origin_y = y;
	gui_scale = scale;
	gui_cos = cosf(radians);
	gui_sin = sinf(radians);
}

/* x and y in GUI units. */
static void gui_vertex(f32 x, f32 y, f32 u, f32 v, GXColor color)
{
	f32 gx = gui_origin_x + gui_scale * (gui_cos * x - gui_sin * y);
	f32 gy = gui_origin_y + gui_scale * (gui_sin * x + gui_cos * y);
	GX_Position3f32(-overlay_half_width + gx * GUI_SCALE * overlay_scale_x,
		overlay_half_height - gy * GUI_SCALE * overlay_scale_y, -overlay_depth);
	GX_Color4u8(color.r, color.g, color.b, color.a);
	GX_TexCoord2f32(u, v);
}

/* Textured quad with texture coordinates from (u0, v0) to (u1, v1). The texture must already be bound. */
static void gui_quad(f32 x, f32 y, f32 w, f32 h, f32 u0, f32 v0, f32 u1, f32 v1, GXColor color)
{
	GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
	gui_vertex(x, y, u0, v0, color);
	gui_vertex(x + w, y, u1, v0, color);
	gui_vertex(x + w, y + h, u1, v1, color);
	gui_vertex(x, y + h, u0, v1, color);
	GX_End();
}

/* Sub-rectangle (tx, ty, tw, th) of a sheet that is sheet_w by sheet_h texels. */
static void gui_sprite(f32 x, f32 y, f32 w, f32 h, f32 tx, f32 ty, f32 tw, f32 th, f32 sheet_w, f32 sheet_h, GXColor color)
{
	gui_quad(x, y, w, h, tx / sheet_w, ty / sheet_h, (tx + tw) / sheet_w, (ty + th) / sheet_h, color);
}

/* Text in the font sheet. The font is bound by this call. */
static void gui_text(const char *text, f32 x, f32 y, GXColor color)
{
	int glyphs = font_glyph_count(text);
	if (!glyphs) return;
	gui_bind(&font_texture);
	GX_Begin(GX_QUADS, GX_VTXFMT1, (u16)(glyphs * 4));
	for (; *text; ++text) {
		u8 character = (u8)*text;
		f32 width = (f32)font_widths[character];
		f32 u0 = (f32)((character & 15) * FONT_CELL) / FONT_SIZE;
		f32 v0 = (f32)((character >> 4) * FONT_CELL) / FONT_SIZE;
		f32 u1 = u0 + width / FONT_SIZE;
		f32 v1 = v0 + (f32)FONT_CELL / FONT_SIZE;
		if (width > 0.0f) {
			gui_vertex(x, y, u0, v0, color);
			gui_vertex(x + width, y, u1, v0, color);
			gui_vertex(x + width, y + FONT_CELL, u1, v1, color);
			gui_vertex(x, y + FONT_CELL, u0, v1, color);
		}
		x += (f32)font_advance(character);
	}
	GX_End();
}

static void gui_text_shadow(const char *text, f32 x, f32 y, GXColor color)
{
	GXColor shadow = { color.r >> 2, color.g >> 2, color.b >> 2, color.a };
	gui_text(text, x + 1.0f, y + 1.0f, shadow);
	gui_text(text, x, y, color);
}

void gui_text_centered(const char *text, f32 center_x, f32 y, GXColor color)
{
	gui_text_shadow(text, center_x - (f32)font_text_width(text) * 0.5f, y, color);
}

void add_slot(f32 x, f32 y, f32 w, f32 h, int row, int col, int kind, int action, int value, const char *label)
{
	MenuSlot *slot;
	if (menu_slot_count >= MENU_MAX_SLOTS) return;
	slot = &menu_slots[menu_slot_count++];
	slot->x = x;
	slot->y = y;
	slot->w = w;
	slot->h = h;
	slot->row = row;
	slot->col = col;
	slot->value = value;
	slot->kind = (u8)kind;
	slot->action = (u8)action;
	snprintf(slot->label, sizeof(slot->label), "%s", label);
}

/* Index of the focused slot. Falls back to the first slot when focus is unset. */
int menu_current_index(void)
{
	int i;
	for (i = 0; i < menu_slot_count; ++i)
		if (menu_slots[i].row == menu_sel_row && menu_slots[i].col == menu_sel_col) return i;
	return 0;
}

/* Keeps the highlighted world inside the visible list rows. */
void ensure_world_visible(void)
{
	if (world_selection < world_scroll) world_scroll = world_selection;
	if (world_selection >= world_scroll + WORLD_VISIBLE_ROWS) world_scroll = world_selection - WORLD_VISIBLE_ROWS + 1;
}

/* Button background: left and right halves of the sheet, so any width works. */
static void draw_button_sprite(f32 x, f32 y, f32 w, f32 v)
{
	f32 left = w * 0.5f;
	f32 right = w - left;
	gui_sprite(x, y, left, 20.0f, 0.0f, v, left, 20.0f, WIDGET_SHEET_W, WIDGET_SHEET_H, MENU_WHITE);
	gui_sprite(x + left, y, right, 20.0f, WIDGET_SHEET_W - right, v, right, 20.0f, WIDGET_SHEET_W, WIDGET_SHEET_H, MENU_WHITE);
}

void draw_slot_sprites(int current)
{
	int i;
	gui_bind(&widgets_texture);
	for (i = 0; i < menu_slot_count; ++i) {
		const MenuSlot *slot = &menu_slots[i];
		int hovered = i == current;
		if (slot->kind == SLOT_GLOBE)
			gui_sprite(slot->x, slot->y, slot->w, slot->h, 0.0f, hovered ? WIDGET_GLOBE_HOVER_V : WIDGET_GLOBE_V,
				slot->w, slot->h, WIDGET_SHEET_W, WIDGET_SHEET_H, MENU_WHITE);
		else if (slot->kind == SLOT_BUTTON)
			draw_button_sprite(slot->x, slot->y, slot->w, hovered ? WIDGET_HOVER_V : WIDGET_NORMAL_V);
		else if (slot->kind == SLOT_DISABLED)
			draw_button_sprite(slot->x, slot->y, slot->w, WIDGET_DISABLED_V);
	}
}

void draw_slot_labels(int current)
{
	int i;
	for (i = 0; i < menu_slot_count; ++i) {
		const MenuSlot *slot = &menu_slots[i];
		if (slot->kind == SLOT_FIELD) {
			/* GuiTextField: black in a grey rim, the text four pixels in */
			GXColor rim = { 160, 160, 160, 255 }, black = { 0, 0, 0, 255 };
			if (i == current) rim = (GXColor){ 255, 255, 255, 255 };
			draw_gui_box(slot->x - 1.0f, slot->y - 1.0f, slot->w + 2.0f, slot->h + 2.0f, rim);
			draw_gui_box(slot->x, slot->y, slot->w, slot->h, black);
			gui_text_shadow(slot->label, slot->x + 4.0f, slot->y + (slot->h - FONT_CELL) * 0.5f, MENU_WHITE);
			continue;
		}
		if ((slot->kind != SLOT_BUTTON && slot->kind != SLOT_DISABLED) || !slot->label[0]) continue;
		gui_text_centered(slot->label, slot->x + slot->w * 0.5f, slot->y + (slot->h - FONT_CELL) * 0.5f,
			slot->kind == SLOT_DISABLED ? MENU_TEXT_DISABLED : i == current ? MENU_TEXT_HOVER : MENU_TEXT);
	}
}

void draw_list_box(const MenuSlot *list)
{
	draw_gui_box(list->x, list->y, list->w, list->h, MENU_LIST_SHADE);
}

/* Saved worlds in the list, with the highlight on the selected one. */
void draw_world_list(const MenuSlot *list)
{
	GXColor grey = { 128, 128, 128, 255 };
	int i, index;
	/* GuiSlot: the chosen row sits in a black box with a grey rim */
	i = world_selection - world_scroll;
	if (saved_world_count && i >= 0 && i < WORLD_VISIBLE_ROWS) {
		GXColor black = { 0, 0, 0, 255 };
		draw_gui_box(list->x, list->y + i * 24.0f, list->w, 24.0f, grey);
		draw_gui_box(list->x + 1.0f, list->y + i * 24.0f + 1.0f, list->w - 2.0f, 22.0f, black);
	}
	for (i = 0; i < WORLD_VISIBLE_ROWS && world_scroll + i < saved_world_count; ++i) {
		char label[MENU_LABEL_LEN];
		index = world_scroll + i;
		gui_text(saved_worlds[index].name, list->x + 4.0f, list->y + i * 24.0f + 3.0f, MENU_WHITE);
		snprintf(label, sizeof(label), "%s Mode, seed %d", game_mode_names[saved_worlds[index].settings.game_mode], (int)saved_worlds[index].seed);
		gui_text(label, list->x + 4.0f, list->y + i * 24.0f + 13.0f, grey);
	}
}

/* Vanilla turn of each cube face in atlas order. Each face sits one unit in front of the view before its turn. */
static const struct { char axis; f32 degrees; } panorama_face_turns[6] = {
	{ 'y', 0.0f }, { 'y', 90.0f }, { 'y', 180.0f }, { 'y', -90.0f }, { 'x', 90.0f }, { 'x', -90.0f },
};

static void panorama_corner(f32 x, f32 y, f32 u, f32 v, GXColor color)
{
	GX_Position3f32(x, y, 1.0f);
	GX_Color4u8(color.r, color.g, color.b, color.a);
	GX_TexCoord2f32(u, v);
}

/* One face of the cube, sampled from its tile in the atlas. Half a texel is trimmed so linear filtering never reads the next tile. */
static void draw_panorama_face(int face, GXColor color)
{
	f32 col = (f32)(face % 3), row = (f32)(face / 3);
	f32 u0 = (col * PANORAMA_FACE_PX + 0.5f) / PANORAMA_ATLAS_W;
	f32 u1 = ((col + 1.0f) * PANORAMA_FACE_PX - 0.5f) / PANORAMA_ATLAS_W;
	f32 v0 = (row * PANORAMA_FACE_PX + 0.5f) / PANORAMA_ATLAS_H;
	f32 v1 = ((row + 1.0f) * PANORAMA_FACE_PX - 0.5f) / PANORAMA_ATLAS_H;
	panorama_corner(-1.0f, -1.0f, u0, v0, color);
	panorama_corner(1.0f, -1.0f, u1, v0, color);
	panorama_corner(1.0f, 1.0f, u1, v1, color);
	panorama_corner(-1.0f, 1.0f, u0, v1, color);
}

/* Vanilla view: base flip and quarter turn, then pitch and yaw, then a quarter turn into screen axes. */
static void panorama_view(f32 pitch, f32 yaw, Mtx out)
{
	Mtx screen = { { 0.0f, -1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 0.0f } };
	Mtx flip, quarter, pitch_turn, yaw_turn, a, b;
	guMtxRotDeg(flip, 'x', 180.0f);
	guMtxRotDeg(quarter, 'z', 90.0f);
	guMtxRotDeg(pitch_turn, 'x', pitch);
	guMtxRotDeg(yaw_turn, 'y', yaw);
	guMtxConcat(screen, flip, a);
	guMtxConcat(a, quarter, b);
	guMtxConcat(b, pitch_turn, a);
	guMtxConcat(a, yaw_turn, out);
}

/* The whole cube seen through one projection, drawn with the alpha of one blur pass. */
static void draw_panorama_pass(Mtx view, Mtx44 projection, u8 alpha)
{
	Mtx face_turn, face_view;
	GXColor color = { 255, 255, 255, alpha };
	int face;
	GX_LoadProjectionMtx(projection, GX_PERSPECTIVE);
	for (face = 0; face < 6; ++face) {
		guMtxRotDeg(face_turn, panorama_face_turns[face].axis, panorama_face_turns[face].degrees);
		guMtxConcat(view, face_turn, face_view);
		GX_LoadPosMtxImm(face_view, GX_PNMTX0);
		GX_SetCurrentMtx(GX_PNMTX0);
		GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
		draw_panorama_face(face, color);
		GX_End();
	}
}

/* Vertical gradient over the whole screen, in GUI units. */
static void draw_gui_gradient(f32 width, f32 height, GXColor top, GXColor bottom)
{
	setup_color_pipeline();
	GX_Begin(GX_QUADS, GX_VTXFMT2, 4);
	overlay_vertex(0.0f, 0.0f, top);
	overlay_vertex(width * GUI_SCALE, 0.0f, top);
	overlay_vertex(width * GUI_SCALE, height * GUI_SCALE, bottom);
	overlay_vertex(0.0f, height * GUI_SCALE, bottom);
	GX_End();
}

/* The shade GuiScreen.drawWorldBackground lays over a running world. */
void draw_world_dim(void)
{
	GXColor top = { 16, 16, 16, 192 }, bottom = { 16, 16, 16, 208 };
	draw_gui_gradient(menu_width, menu_height, top, bottom);
}

/* GuiGameOver: the red shade, "You died!" at twice size and the score. */
void draw_death_screen_text(u32 score)
{
	GXColor top = { 80, 0, 0, 96 }, bottom = { 128, 48, 48, 160 }, yellow = { 255, 255, 85, 255 };
	char number[12];
	f32 cx = menu_width * 0.5f, x;
	draw_gui_gradient(menu_width, menu_height, top, bottom);
	gui_set_transform(cx, 60.0f, 0.0f, 2.0f);
	gui_text_centered("You died!", 0.0f, 0.0f, MENU_WHITE);
	gui_set_transform(0.0f, 0.0f, 0.0f, 1.0f);
	snprintf(number, sizeof number, "%u", (unsigned)score);
	x = floorf(cx - (f32)(font_text_width("Score: ") + font_text_width(number)) * 0.5f);
	gui_text("Score: ", x, 100.0f, MENU_WHITE);
	gui_text(number, x + (f32)font_text_width("Score: "), 100.0f, yellow);
}

/* Ticks since the first call; a float from boot time loses precision and steps the yaw. */
f32 panorama_ticks(void)
{
	static u64 epoch_ms;
	static int started;
	u64 now = ticks_to_millisecs(gettime());
	if (!started) {
		epoch_ms = now;
		started = 1;
	}
	return (f32)(u32)(now - epoch_ms) / PANORAMA_TICK_MS;
}

/* Vanilla title panorama: the square cube view is cropped to the screen with equal scale on both axes, then three passes shifted by one texel and averaged. */
void draw_panorama(void)
{
	f32 ticks = panorama_ticks();
	f32 yaw = fmodf(-ticks * PANORAMA_YAW_DEG_PER_TICK, 360.0f);
	f32 pitch = PANORAMA_PITCH_BASE_DEG + PANORAMA_PITCH_AMP_DEG * sinf(ticks * 2.0f * PI / PANORAMA_PITCH_PERIOD_TICKS);
	f32 crop = PANORAMA_CROP_PX / PANORAMA_FACE_PX;
	f32 half_tan = tanf(PANORAMA_FOV * 0.5f * PI / 180.0f) * crop / display_aspect;
	f32 fovy = 2.0f * atanf(half_tan) * 180.0f / PI;
	f32 step = PANORAMA_BLUR_TEXELS * 2.0f * display_aspect / (PANORAMA_FACE_PX * crop);
	GXColor haze_top = { 255, 255, 255, 128 }, haze_bottom = { 255, 255, 255, 0 };
	GXColor shade_top = { 0, 0, 0, 0 }, shade_bottom = { 0, 0, 0, 128 };
	Mtx44 cube_projection;
	Mtx view, identity;
	int pass;
	guPerspective(cube_projection, fovy, display_aspect, PANORAMA_NEAR, PANORAMA_FAR);
	panorama_view(pitch, yaw, view);
	gui_bind(&panorama_texture);
	for (pass = 0; pass < 3; ++pass) {
		cube_projection[1][2] = -(f32)(pass - 1) * step;
		draw_panorama_pass(view, cube_projection, (u8)(255 / (pass + 1)));
	}
	guMtxIdentity(identity);
	GX_LoadPosMtxImm(identity, GX_PNMTX0);
	GX_SetCurrentMtx(GX_PNMTX0);
	GX_LoadProjectionMtx(projection_matrix, GX_PERSPECTIVE);
	draw_gui_gradient(menu_width, menu_height, haze_top, haze_bottom);
	draw_gui_gradient(menu_width, menu_height, shade_top, shade_bottom);
}

void draw_dirt_background(void)
{
	gui_bind(&options_texture);
	gui_quad(0.0f, 0.0f, menu_width, menu_height, 0.0f, 0.0f, menu_width / 16.0f, menu_height / 16.0f, MENU_DIRT_TINT);
}

/* One row of logo art, centred near the top. */
void draw_logo(void)
{
	f32 w = menu_width * LOGO_WIDTH_RATIO;
	f32 h = w * LOGO_SHEET_H / LOGO_CONTENT_W;
	gui_bind(&logo_texture);
	gui_sprite(menu_width * 0.5f - w * 0.5f + LOGO_OFFSET_X, menu_height * 0.12f, w, h, 0.0f, 0.0f, LOGO_CONTENT_W, LOGO_SHEET_H,
		LOGO_SHEET_W, LOGO_SHEET_H, MENU_WHITE);
}

/* Splash texts. One is picked at random each launch. */
static const char *const splash_texts[] = {
	"extra blocky on the Wii!",
	"60 FPS, please?",
	"Play on the Wii!",
	"trans rights!",
	"brought by NanexDev",
	"88MB of ram is enough",
	"Have fun crafting!",
	"plz don't sue me",
	"Powered by libogc",
	"Crafted with love",
	"mods? good luck!",
	"you are valid",
	"Have a nice day!",
	"Stay hydrated",
	"who needs java?",
	"who needs C++?",
	"made with care for the Wii",
	"yours, truly",
	"#iamwritingthisat3am",
	"have you done your homework?",
	"good luck with IB Physics HL!",
	"good luck with IB Math AA HL!",
	"creepers everywhere!",
	"Have you fed your cat today?",
	"uwu owo uwu owo",
	"never gonna give you up",
	"yes",
	"please don't sue me"
	"'insert inspirational quote'"

	
};

static int splash_index = -1;

/* Yellow splash. It pulses twice a second and scales to its text width, as vanilla does. */
void draw_splash(void)
{
	const char *text;
	u32 ms;
	if (splash_index < 0) splash_index = (int)(make_world_seed() % SPLASH_COUNT);
	text = splash_texts[splash_index];
	ms = (u32)ticks_to_millisecs(gettime()) % 1000u;
	f32 phase = (f32)ms / 1000.0f * 2.0f * PI;
	f32 width = (f32)font_text_width(text);
	f32 scale = (1.8f - fabsf(sinf(phase) * 0.1f)) * 100.0f / (width + 32.0f);
	gui_set_transform(menu_width * 0.5f + 90.0f, 70.0f, -20.0f, scale);
	gui_text_centered(text, 0.0f, -8.0f, MENU_YELLOW);
	gui_set_transform(0.0f, 0.0f, 0.0f, 1.0f);
}

/* Button lists for the controls tab, one entry per action. */
static const char *const wii_control_lines[] = {
	"Nunchuk stick: move", "D-pad: turn and look", "A: destroy, attack", "B: place, use (hold: again)", "1: next hotbar item",
	"2 or C: jump", "2 twice: fly (creative)", "Z: sneak, climb/fly down", "Minus: inventory", "In screens: 1 one or half,", "Z quick move, + drop", "Home: pause menu"
};

static const char *const gc_control_lines[] = {
	"Left stick: move", "C-stick: look", "A: jump; select in menus", "A twice: fly (creative)", "B: sneak; back in menus", "D-pad left/right: hotbar",
	"D-pad up: change view", "X: next item  Y: inventory", "In screens: X one or half,", "Z quick move, hold Start drop", "R (light): destroy, attack", "L (light): place, use; hold", "Start: pause menu"
};

/* Controller photo with its button list for the selected tab. */
void draw_controls_panel(void)
{
	f32 cx = menu_width * 0.5f;
	f32 image_w = controls_tab ? 128.0f : 100.0f;
	const char *const *lines = controls_tab ? gc_control_lines : wii_control_lines;
	int count = controls_tab ? (int)(sizeof(gc_control_lines) / sizeof(gc_control_lines[0])) : (int)(sizeof(wii_control_lines) / sizeof(wii_control_lines[0]));
	int i;
	gui_text_centered("Controls", cx, 10.0f, MENU_WHITE);
	gui_bind(controls_tab ? &controls_gc_texture : &controls_wii_texture);
	gui_quad(12.0f + (128.0f - image_w) * 0.5f, 60.0f, image_w, 100.0f, 0.0f, 0.0f, 1.0f, 1.0f, MENU_WHITE);
	for (i = 0; i < count; ++i)
		gui_text(lines[i], 152.0f, 60.0f + i * 11.0f, MENU_TEXT);
}

void draw_title_footer(void)
{
	const char *copyright = "Copyright Mojang AB. Do not distribute!";
	gui_text("Minecraft " MINECRAFT_VERSION, 2.0f, menu_height - 10.0f, MENU_WHITE);
	gui_text(copyright, menu_width - (f32)font_text_width(copyright) - 2.0f, menu_height - 10.0f, MENU_WHITE);
}

/* Diagnostic line above the title footer. Row 0 is the highest. */
void draw_title_timing(const char *text, u32 row)
{
	gui_text(text, 2.0f, menu_height - 33.0f + (f32)row * 11.0f, MENU_WHITE);
}

/* Dark frame with a green fill. Fraction is clamped to 0 to 1. */
void draw_loading_bar(f32 center_x, f32 y, f32 width, f32 fraction)
{
	GXColor dark = { 0, 0, 0, 255 };
	GXColor back = { 48, 48, 48, 255 };
	GXColor green = { 128, 255, 32, 255 };
	f32 x = center_x - width * 0.5f;
	if (fraction < 0.0f) fraction = 0.0f;
	if (fraction > 1.0f) fraction = 1.0f;
	draw_gui_box(x - 1.0f, y - 1.0f, width + 2.0f, 8.0f, dark);
	draw_gui_box(x, y, width, 6.0f, back);
	if (fraction > 0.0f) draw_gui_box(x, y, width * fraction, 6.0f, green);
}

static void draw_name_tag(void);

static void draw_hud_icon(f32 x, f32 y, f32 u, f32 v)
{
	gui_sprite(x, y, HUD_ICON_SIZE, HUD_ICON_SIZE, u, v, HUD_ICON_SIZE, HUD_ICON_SIZE, HUD_ICONS_SIZE, HUD_ICONS_SIZE, MENU_WHITE);
}

/* Experience needed to go from a level to the next, as in vanilla. */
static u32 xp_to_next_level(u32 level)
{
	if (level < 16) return 2 * level + 7;
	if (level < 31) return 5 * level - 38;
	return 9 * level - 158;
}

/* Splits total experience into a level and the fraction of the bar filled. */
static u32 xp_level_progress(u32 total, f32 *fraction)
{
	u32 level = 0, left = total, need;
	while (left >= (need = xp_to_next_level(level))) {
		left -= need;
		++level;
	}
	*fraction = (f32)left / (f32)xp_to_next_level(level);
	return level;
}

/* Game ticks of the HUD clock: vanilla's updateCounter, 20 a second. */
static u32 hud_tick(void)
{
	return (u32)(ticks_to_millisecs(gettime()) / 50u);
}

/* A repeatable pseudo random number from a tick and an index, standing in for the HUD's per-tick seeded Random. */
static u32 hud_noise(u32 tick, u32 index)
{
	u32 h = tick * 312871u + index * 2654435761u;
	h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
	return h;
}

/* Hearts as GuiIngame.renderPlayerStats: they flash for a second after a hit (the health before it shows white) and for half a second after healing, shake at two hearts or less, bounce in turn under regeneration, and turn green with poison or black with wither. */
static void draw_health_row(f32 x, f32 y, f32 value)
{
	static int shown = -1, last = -1;
	static u32 last_ms, flash_until;
	u32 tick = hud_tick(), now_ms = (u32)ticks_to_millisecs(gettime());
	int health_now = (int)ceilf(value), i, flash, bounce = -1, tint = 0;
	if (shown < 0) { shown = last = health_now; last_ms = now_ms; }
	if (health_now < shown) { flash_until = tick + 20; last_ms = now_ms; }
	else if (health_now > shown) { flash_until = tick + 10; last_ms = now_ms; }
	if (now_ms - last_ms > 1000u) { last = health_now; last_ms = now_ms; }
	shown = health_now;
	flash = flash_until > tick && ((flash_until - tick) / 3u) % 2u == 1u;
	if (effect_amp(FX_REGEN) >= 0) bounce = (int)(tick % 25u);
	if (effect_amp(FX_POISON) >= 0) tint = 36;
	else if (effect_amp(FX_WITHER) >= 0) tint = 72;
	for (i = 0; i < HUD_ICON_COUNT; ++i) {
		f32 ix = x + i * HUD_ICON_STEP, iy = y;
		if (health_now <= 4) iy += (f32)(hud_noise(tick, (u32)i) & 1u);
		if (i == bounce) iy -= 2.0f;
		draw_hud_icon(ix, iy, flash ? 25.0f : 16.0f, HUD_HEART_V);
		if (flash) {
			if (i * 2 + 1 < last) draw_hud_icon(ix, iy, 16.0f + tint + 54.0f, HUD_HEART_V);
			else if (i * 2 + 1 == last) draw_hud_icon(ix, iy, 16.0f + tint + 63.0f, HUD_HEART_V);
		}
		if (i * 2 + 1 < health_now) draw_hud_icon(ix, iy, 16.0f + tint + 36.0f, HUD_HEART_V);
		else if (i * 2 + 1 == health_now) draw_hud_icon(ix, iy, 16.0f + tint + 45.0f, HUD_HEART_V);
	}
}

/* The yellow hearts of absorption sit in their own row over the health. */
static void draw_absorption_row(f32 x, f32 y, int points)
{
	int i;
	for (i = 0; i * 2 < points && i < HUD_ICON_COUNT; ++i) {
		draw_hud_icon(x + i * HUD_ICON_STEP, y, 16.0f, HUD_HEART_V);
		draw_hud_icon(x + i * HUD_ICON_STEP, y, i * 2 + 1 < points ? 160.0f : 169.0f, HUD_HEART_V);
	}
}

/* GuiIngame: while riding, the mount's hearts stand where the food is, ten to a row. */
static void draw_mount_row(f32 right, f32 y, f32 value, int hearts)
{
	int i, now = (int)ceilf(value);
	for (i = 0; i < hearts; ++i) {
		f32 ix = right - (i % 10) * HUD_ICON_STEP, iy = y - (i / 10) * 10.0f;
		draw_hud_icon(ix, iy, 52.0f, HUD_HEART_V);
		if (i * 2 + 1 < now) draw_hud_icon(ix, iy, 88.0f, HUD_HEART_V);
		else if (i * 2 + 1 == now) draw_hud_icon(ix, iy, 97.0f, HUD_HEART_V);
	}
}

/* The horse's jump bar takes the experience bar's place: 182 by 5 from v 84, filled from v 89. */
static void draw_jump_bar(f32 left, f32 bar_y)
{
	f32 fill_w = floorf(mobs_jump_charge() * (HUD_XP_BAR_W + 1.0f));
	if (fill_w > HUD_XP_BAR_W) fill_w = HUD_XP_BAR_W;
	gui_bind(&hud_icons_texture);
	gui_sprite(left, bar_y, HUD_XP_BAR_W, HUD_XP_BAR_H, 0.0f, 84.0f, HUD_XP_BAR_W, HUD_XP_BAR_H, HUD_ICONS_SIZE, HUD_ICONS_SIZE, MENU_WHITE);
	if (fill_w > 0.0f) gui_sprite(left, bar_y, fill_w, HUD_XP_BAR_H, 0.0f, 89.0f, fill_w, HUD_XP_BAR_H, HUD_ICONS_SIZE, HUD_ICONS_SIZE, MENU_WHITE);
}

/* Food from the right: drumsticks shake once the saturation is gone, as often as the bar is short, and go green and dark with hunger. */
static void draw_food_row(f32 right, f32 y, f32 value)
{
	u32 tick = hud_tick();
	int food_now = (int)value, i, hungry = effect_amp(FX_HUNGER) >= 0;
	int shake = saturation <= 0.0f && tick % (u32)(food_now * 3 + 1) == 0;
	for (i = 0; i < HUD_ICON_COUNT; ++i) {
		f32 ix = right - i * HUD_ICON_STEP, iy = y;
		if (shake) iy += (f32)(int)(hud_noise(tick, (u32)i) % 3u) - 1.0f;
		draw_hud_icon(ix, iy, hungry ? 133.0f : 16.0f, HUD_FOOD_V);
		if (i * 2 + 2 <= food_now) draw_hud_icon(ix, iy, hungry ? 88.0f : 52.0f, HUD_FOOD_V);
		else if (i * 2 + 1 == food_now) draw_hud_icon(ix, iy, hungry ? 97.0f : 61.0f, HUD_FOOD_V);
	}
}

/* Armour row above the hearts: an outline per slot of ten, a half or full plate over it for the defence points (hud_icons v 9). */
static void draw_armor_row(f32 x, f32 y, int points)
{
	int i;
	for (i = 0; i < HUD_ICON_COUNT; ++i) {
		f32 u = 16.0f;
		if (i * 2 + 1 < points) u = 34.0f;
		else if (i * 2 + 1 == points) u = 25.0f;
		draw_hud_icon(x + i * HUD_ICON_STEP, y, u, 9.0f);
	}
}

/* Air bubbles above the food while the head is under water: full ones, then a popped one (hud_icons v 18). */
static void draw_air_row(f32 right, f32 y)
{
	int full = (int)ceilf((player_air - 2.0f) * 10.0f / PLAYER_AIR_MAX), total = (int)ceilf(player_air * 10.0f / PLAYER_AIR_MAX), i;
	if (full < 0) full = 0;
	for (i = 0; i < total; ++i) draw_hud_icon(right - i * HUD_ICON_STEP, y, i < full ? 16.0f : 25.0f, 18.0f);
}

/* Experience bar above the hotbar, with the level number over it. */
static void draw_xp_bar(f32 left, f32 bar_y, f32 gui_width)
{
	GXColor green = { 128, 255, 32, 255 };
	GXColor dark = { 0, 0, 0, 255 };
	f32 fraction, fill_w;
	u32 level = xp_level_progress(experience, &fraction);
	char text[12];
	gui_bind(&hud_icons_texture);
	gui_sprite(left, bar_y, HUD_XP_BAR_W, HUD_XP_BAR_H, 0.0f, HUD_XP_EMPTY_V, HUD_XP_BAR_W, HUD_XP_BAR_H, HUD_ICONS_SIZE, HUD_ICONS_SIZE, MENU_WHITE);
	fill_w = floorf(fraction * HUD_XP_BAR_W);
	if (fill_w > 0.0f) gui_sprite(left, bar_y, fill_w, HUD_XP_BAR_H, 0.0f, HUD_XP_FULL_V, fill_w, HUD_XP_BAR_H, HUD_ICONS_SIZE, HUD_ICONS_SIZE, MENU_WHITE);
	if (!level) return;
	snprintf(text, sizeof text, "%u", (unsigned)level);
	gui_text_centered(text, gui_width * 0.5f + 1.0f, bar_y - FONT_CELL + 3.0f, dark);
	gui_text_centered(text, gui_width * 0.5f, bar_y - FONT_CELL + 2.0f, green);
}

/* Tinted icons use the plains biome colour for their tint kind, times the face shade. Icons are drawn for plains. */
static GXColor icon_tint(int block, GXColor shade)
{
	u32 rgb = biome_tint(BIOME_PLAINS, tint_kind(block));
	GXColor colour = { (u8)(shade.r * ((rgb >> 16) & 0xFF) / 255), (u8)(shade.g * ((rgb >> 8) & 0xFF) / 255), (u8)(shade.b * (rgb & 0xFF) / 255), shade.a };
	return colour;
}

/* Flat icon of a block, from the atlas its picture is in. */
static void draw_hud_block(int block, f32 x, f32 y)
{
	int tile, art = block_item_art(block, &tile), tinted = art == ITEM_ART_TINT;
	const AtlasGrid *grid = art == ITEM_ART_ITEM ? &item_grid : tinted ? &tint_grid : &block_grid;
	GXColor colour;
	if (art == ITEM_ART_SHAPE) tile = layer_tile(block, 0, LAYER_OPAQUE);
	gui_bind(art == ITEM_ART_ITEM ? &item_atlas_texture : tinted ? &tint_texture : &block_atlas_texture);
	colour = tinted ? icon_tint(block, MENU_WHITE) : MENU_WHITE;
	gui_quad(x, y, HUD_ITEM_SIZE, HUD_ITEM_SIZE, atlas_u(tile, 0.0f, grid), atlas_v(tile, 0.0f, grid), atlas_u(tile, 1.0f, grid), atlas_v(tile, 1.0f, grid), colour);
}

/* Corners of the visible faces of an isometric cube drawn in a 16 pixel square: top, left and right, which are south and east, or west and south for one turned (see block_item_turned). */
static const f32 iso_top[4][2] = { { 8.0f, 0.0f }, { 16.0f, 4.0f }, { 8.0f, 8.0f }, { 0.0f, 4.0f } };
static const f32 iso_top_turned[4][2] = { { 0.0f, 4.0f }, { 8.0f, 0.0f }, { 16.0f, 4.0f }, { 8.0f, 8.0f } };
static const f32 iso_left[4][2] = { { 0.0f, 4.0f }, { 8.0f, 8.0f }, { 8.0f, 16.0f }, { 0.0f, 12.0f } };
static const f32 iso_right[4][2] = { { 8.0f, 8.0f }, { 16.0f, 4.0f }, { 16.0f, 12.0f }, { 8.0f, 16.0f } };

/* One layer of an isometric face. Tinted layers take the plains tint. */
static void draw_iso_layer(int block, int face, int layer, const f32 corners[4][2], f32 x, f32 y, GXColor shade)
{
	int tile = layer_tile(block, face, layer), tinted = is_tinted_layer(layer), i;
	const AtlasGrid *grid = tinted ? &tint_grid : &block_grid;
	GXColor colour;
	gui_bind(tinted ? &tint_texture : &block_atlas_texture);
	colour = tinted ? icon_tint(block, shade) : shade;
	if (tinted) {
		GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
		GX_SetAlphaCompare(GX_GREATER, 127, GX_AOP_AND, GX_ALWAYS, 0);
	}
	GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
	for (i = 0; i < 4; ++i) {
		f32 s = (i == 1 || i == 2) ? 1.0f : 0.0f;
		f32 t = i >= 2 ? 1.0f : 0.0f;
		gui_vertex(x + corners[i][0], y + corners[i][1], atlas_u(tile, s, grid), atlas_v(tile, t, grid), colour);
	}
	GX_End();
	if (tinted) {
		GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
		GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	}
}

/* One isometric face of a block, with every layer that covers it, lowest first. Corners are in order (0,0), (1,0), (1,1), (0,1) of the face texture. */
static void draw_iso_face(int block, int face, const f32 corners[4][2], f32 x, f32 y, GXColor shade)
{
	int layer;
	for (layer = LAYER_OPAQUE; layer < LAYER_VINE; ++layer) {
		if (face_in_layer(block, face, layer)) draw_iso_layer(block, face, layer, corners, x, y, shade);
	}
}

/* RenderHelper.enableGUIStandardItemLighting: what its two lamps give the top, the left and the right of an icon. */
static const u8 iso_shades[3] = { 255, 162, 111 };
static const u8 iso_faces[2][3] = { { 0, 2, 5 }, { 0, 4, 2 } };

/* Solid block as an isometric cube: bright top, shaded sides. */
static void draw_hud_cube(int block, f32 x, f32 y)
{
	const u8 *faces = iso_faces[block_item_turned(block)];
	int k;
	for (k = 0; k < 3; ++k)
		draw_iso_face(block, faces[k], k == 1 ? iso_left : k == 2 ? iso_right : faces[1] == 4 ? iso_top_turned : iso_top, x, y, ((GXColor){ iso_shades[k], iso_shades[k], iso_shades[k], 255 }));
}

/* Isometric point of a block-space position in the 16 pixel icon square. */
static void iso_point(int turned, f32 px, f32 py, f32 pz, f32 *sx, f32 *sy)
{
	if (turned) {
		f32 west = 1.0f - px;
		px = pz;
		pz = west;
	}
	*sx = 8.0f + 8.0f * (px - pz);
	*sy = 8.0f + 4.0f * (px + pz) - 8.0f * py;
}

/* Sort key of a model box along the view direction, so nearer boxes draw last. */
static int box_depth(const ModelBox *box, int turned)
{
	if (turned) return 32 - box->min[0] - box->max[0] + box->min[1] + box->max[1] + box->min[2] + box->max[2];
	return box->min[0] + box->max[0] + box->min[1] + box->max[1] + box->min[2] + box->max[2];
}

/* One visible face of a model box in an isometric icon, with the same texels as the mesh. */
static void draw_iso_box_face(int turned, const ModelBox *box, const f32 lo[3], const f32 hi[3], int face, u8 shade, f32 x, f32 y)
{
	GXColor colour = { shade, shade, shade, 255 };
	int tile = model_face_tile(box, face), i;
	f32 st[4];
	model_face_texels(lo, hi, face, box->flip, st);
	gui_bind(&block_atlas_texture);
	GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
	for (i = 0; i < 4; ++i) {
		f32 px = box_face_corners[face][i][0] ? hi[0] : lo[0];
		f32 py = box_face_corners[face][i][1] ? hi[1] : lo[1];
		f32 pz = box_face_corners[face][i][2] ? hi[2] : lo[2];
		f32 sx, sy, s, t;
		s = (st[0] + box_face_tc[face][i][0] * (st[1] - st[0])) / 16.0f;
		t = (st[2] + box_face_tc[face][i][1] * (st[3] - st[2])) / 16.0f;
		iso_point(turned, px, py, pz, &sx, &sy);
		gui_vertex(x + sx, y + sy, atlas_u(tile, s, &block_grid), atlas_v(tile, t, &block_grid), colour);
	}
	GX_End();
}

/* Model icon (slabs, stairs, fences and other models): the three faces of each box that show, shaded like the cube icon. */
static void draw_iso_model(int block, const ModelBox *boxes, int count, f32 x, f32 y)
{
	int turned = block_item_turned(block);
	const u8 *faces = iso_faces[turned];
	int order[FENCE_MAX_BOXES];
	int i, j, k;
	for (i = 0; i < count; ++i) order[i] = i;
	for (i = 1; i < count; ++i) {
		int current = order[i];
		for (j = i; j > 0 && box_depth(&boxes[order[j - 1]], turned) > box_depth(&boxes[current], turned); --j) order[j] = order[j - 1];
		order[j] = current;
	}
	for (i = 0; i < count; ++i) {
		const ModelBox *box = &boxes[order[i]];
		f32 lo[3], hi[3];
		model_bounds(block, box, lo, hi);
		for (k = 0; k < 3; ++k) draw_iso_box_face(turned, box, lo, hi, faces[k], iso_shades[k], x, y);
	}
}

/* Hotbar icon: non-block items from the item atlas, models as isometric boxes, solid blocks as cubes, other blocks flat. */
static void draw_hud_item(int item, f32 x, f32 y)
{
	ModelBox boxes[FENCE_MAX_BOXES];
	int tile, count;
	if (!is_block_item(item)) {
			tile = item_icon(item) - ITEM_FIRST;
			gui_bind(&item_atlas_texture);
			gui_quad(x, y, HUD_ITEM_SIZE, HUD_ITEM_SIZE, atlas_u(tile, 0.0f, &item_grid), atlas_v(tile, 0.0f, &item_grid), atlas_u(tile, 1.0f, &item_grid), atlas_v(tile, 1.0f, &item_grid), MENU_WHITE);
			return;
	}
	if (block_item_flat(item)) draw_hud_block(item, x, y);
	else if ((count = block_item_boxes(item, boxes)) > 0) draw_iso_model(item, boxes, count, x, y);
	else if (is_solid(item)) draw_hud_cube(item, x, y);
	else draw_hud_block(item, x, y);
}

/* Legacy UI sheet size and panel layout, in GUI units. Sprite texels are given where the sprites are drawn. */

/* Solid rectangle in the font sheet's white pixel (the '|' glyph's column), tinted by color. */
static void gui_fill(f32 x, f32 y, f32 w, f32 h, GXColor color)
{
	f32 u = (f32)((124 & 15) * FONT_CELL + 0.5f) / FONT_SIZE, v = (f32)((124 >> 4) * FONT_CELL + 1.5f) / FONT_SIZE;
	gui_bind(&font_texture);
	gui_quad(x, y, w, h, u, v, u, v, color);
}

/* RenderItem.renderItemOverlayIntoGUI: a 13 by 2 bar under the icon of a worn item, green when new and red when nearly gone. */
static void draw_wear_bar(const ItemStack *stack, f32 x, f32 y)
{
	int max = item_def(stack->item)->durability;
	int cap = max < 255 ? max : 255;
	int left = (int)(255.0f - 255.0f * (f32)stack->wear / (f32)cap + 0.5f);
	int width = (int)(13.0f * (f32)left / 255.0f + 0.5f);
	GXColor back = { 0, 0, 0, 255 }, bar = { (u8)(255 - left), (u8)left, 0, 255 };
	if (left < 0) left = 0;
	gui_fill(x + 2.0f, y + 13.0f, 13.0f, 2.0f, back);
	if (width > 0) gui_fill(x + 2.0f, y + 13.0f, (f32)width, 1.0f, bar);
}

/* Item icon in a slot, with the stack count when show_count is set and the stack holds two or more. */
/* One tile of the item atlas, tinted. */
static void draw_item_tile(int tile, f32 x, f32 y, GXColor color)
{
	gui_bind(&item_atlas_texture);
	gui_quad(x, y, HUD_ITEM_SIZE, HUD_ITEM_SIZE, atlas_u(tile, 0.0f, &item_grid), atlas_v(tile, 0.0f, &item_grid), atlas_u(tile, 1.0f, &item_grid), atlas_v(tile, 1.0f, &item_grid), color);
}

/* A block or item with what its data makes of it: a tinted tile, one under it and one over. */
static void draw_item_icon(int item, int wear, u8 tag, f32 x, f32 y)
{
	IconLayers l;
	icon_layers(item, wear, tag, &l);
	if (l.under >= 0) draw_item_tile(l.under, x, y, (GXColor){ (u8)(l.under_rgb >> 16), (u8)(l.under_rgb >> 8), (u8)l.under_rgb, 255 });
	if (item == BLOCK_ANVIL && wear) {
		ModelBox boxes[FENCE_MAX_BOXES];
		draw_iso_model(item, boxes, model_boxes(item, wear > 1 ? 2 : 1, boxes), x, y); /* the cracked top */
	} else if (is_block_item(item)) draw_hud_item(item, x, y);
	else draw_item_tile(item_icon(item) - ITEM_FIRST, x, y, (GXColor){ (u8)(l.rgb >> 16), (u8)(l.rgb >> 8), (u8)l.rgb, 255 });
	if (l.over >= 0) draw_item_tile(l.over, x, y, (GXColor){ (u8)(l.over_rgb >> 16), (u8)(l.over_rgb >> 8), (u8)l.over_rgb, 255 });
}

/* The shimmer over a slot's icon, added where the icon (and a potion's liquid) has pixels. */
static void draw_slot_glint(int item, f32 x, f32 y)
{
	int tiles[2], count = 0, i, pass;
	tiles[count++] = item_icon(item) - ITEM_FIRST;
	if (item == ITEM_POTION || item == ITEM_SPLASH_POTION) tiles[count++] = POTION_OVERLAY_ICON;
	gui_bind(&item_atlas_texture);
	glint_bind(1, 0);
	GX_SetAlphaCompare(GX_GREATER, 127, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);
	for (i = 0; i < count; ++i)
		for (pass = 0; pass < 2; ++pass) {
			glint_slot_pass(pass, tiles[i], &item_grid);
			gui_quad(x, y, HUD_ITEM_SIZE, HUD_ITEM_SIZE, atlas_u(tiles[i], 0.0f, &item_grid), atlas_v(tiles[i], 0.0f, &item_grid), atlas_u(tiles[i], 1.0f, &item_grid), atlas_v(tiles[i], 1.0f, &item_grid), MENU_WHITE);
		}
	glint_unbind(1);
}

static void draw_slot_stack(const ItemStack *stack, f32 x, f32 y, int show_count)
{
	char label[4];
	f32 label_x, label_y;
	if (!stack->count) return;
	draw_item_icon(stack->item, stack->wear, stack->tag, x, y);
	if (!is_block_item(stack->item) && item_glints(stack->item, stack->wear, stack->ench)) draw_slot_glint(stack->item, x, y);
	if (stack->wear && item_def(stack->item)->durability) draw_wear_bar(stack, x, y);
	if (!show_count || stack->count < 2) return;
	snprintf(label, sizeof label, "%u", (unsigned)stack->count);
	label_x = x + HUD_ITEM_SIZE - (f32)font_text_width(label);
	label_y = y + HUD_ITEM_SIZE - FONT_CELL + 1.0f;
	gui_text(label, label_x + 1.0f, label_y + 1.0f, ((GXColor){ 63, 63, 63, 255 }));
	gui_text(label, label_x, label_y, MENU_WHITE);
}

/* Hotbar row with the selected slot framed. Stack counts are shown in survival only. */
static void draw_hotbar_row(f32 left, f32 top, int show_counts)
{
	int slot;
	gui_bind(&hud_widgets_texture);
	gui_sprite(left, top, HUD_HOTBAR_W, HUD_HOTBAR_H, 0.0f, 0.0f, HUD_HOTBAR_W, HUD_HOTBAR_H, HUD_WIDGETS_SIZE, HUD_WIDGETS_SIZE, MENU_WHITE);
	gui_sprite(left - 1.0f + hotbar_selection * HUD_SLOT_STEP, top - 1.0f, HUD_SELECT_SIZE, HUD_SELECT_SIZE, 0.0f, 22.0f, HUD_SELECT_SIZE, HUD_SELECT_SIZE, HUD_WIDGETS_SIZE, HUD_WIDGETS_SIZE, MENU_WHITE);
	for (slot = 0; slot < HOTBAR_SLOTS; ++slot)
		draw_slot_stack(&inventory[slot], left + 3.0f + slot * HUD_SLOT_STEP, top + 3.0f, show_counts);
}

/* Vanilla crosshair icon: 15 pixels at the top left of the icon sheet, centred on the screen. */
#define HUD_CROSSHAIR_SIZE 15.0f
#define HUD_CROSSHAIR_CENTRE 7.0f

/* Inverted against the scene, as vanilla: the icon's white pixels show the opposite of what is behind them. */
static void draw_crosshair(f32 gui_width, f32 gui_height)
{
	f32 x = floorf(gui_width * 0.5f) - HUD_CROSSHAIR_CENTRE;
	f32 y = floorf(gui_height * 0.5f) - HUD_CROSSHAIR_CENTRE;
	gui_bind(&hud_icons_texture);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_INVDSTCLR, GX_BL_ZERO, GX_LO_CLEAR);
	GX_SetAlphaCompare(GX_GREATER, 127, GX_AOP_AND, GX_ALWAYS, 0);
	gui_sprite(x, y, HUD_CROSSHAIR_SIZE, HUD_CROSSHAIR_SIZE, 0.0f, 0.0f, HUD_CROSSHAIR_SIZE, HUD_CROSSHAIR_SIZE, HUD_ICONS_SIZE, HUD_ICONS_SIZE, MENU_WHITE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
}

/* Hotbar on screen in both modes. Survival adds hearts, food and the XP bar. The crosshair is hidden in spectator. */
/* ItemRenderer.renderWarpedTextureOverlay: with the eyes under water the screen gets the ripple texture at half strength, sliding as the view turns. */
static void draw_underwater_overlay(f32 gui_width, f32 gui_height)
{
	GXColor tint;
	GXColor light = light_color_at(floor_to_int(player_x), floor_to_int(player_y), floor_to_int(player_z));
	f32 lit = (f32)(light.r * (int)frame_daylight_color.r / 255);
	f32 u = -yaw / 6.2831853f * 4.0f * 0.5f, v = pitch / 6.2831853f * 4.0f * 0.5f;
	if ((f32)light.a > lit) lit = (f32)light.a;
	tint.r = tint.g = tint.b = (u8)lit;
	tint.a = 128;
	gui_bind(&underwater_texture);
	gui_quad(0.0f, 0.0f, gui_width, gui_height, u, v, u + 4.0f, v + 4.0f * gui_height / gui_width, tint);
	gui_bind(&hud_icons_texture);
}

static GXTexObj *achievement_sheet(void)
{
	static LateTexture late = { .name = "achievement.tpl" };
	return sd_late_texture(&late, GX_NEAR);
}

/* GuiAchievement: the panel drops in at the top right, stays, and goes back up over three seconds. */
static void draw_tile(int tile, f32 x, f32 y, f32 w, f32 h, GXColor shade)
{
	gui_bind(&block_atlas_texture);
	gui_quad(x, y, w, h, atlas_u(tile, 0.0f, &block_grid), atlas_v(tile, 0.0f, &block_grid), atlas_u(tile, w / 16.0f, &block_grid), atlas_v(tile, h / 16.0f, &block_grid), shade);
}

/* GuiAchievements: the tree over a ground of blocks that goes from grass down to bedrock, inside the window's frame. */
void draw_achievements_screen(void)
{
	static const int ground[5] = { BLOCK_SAND, BLOCK_DIRT, BLOCK_STONE, BLOCK_STONE, BLOCK_BEDROCK };
	f32 gui_width = (f32)viewport_width / GUI_SCALE, wx = floorf((gui_width - 256.0f) * 0.5f), wy = 2.0f, vx = wx + 16.0f, vy = wy + 17.0f;
	const f32 vw = 224.0f, vh = 155.0f;
	GXColor dim = { 110, 110, 110, 255 }, black = { 0, 0, 0, 255 }, done = { 0, 160, 0, 255 }, open = { 90, 200, 90, 255 }, grey = { 70, 70, 70, 255 }, title = { 64, 64, 64, 255 }, cursor = { 255, 255, 255, 110 }, panel = { 0, 0, 0, 200 }, red = { 255, 128, 128, 255 }, green = { 140, 255, 140, 255 }, light = { 190, 190, 190, 255 };
	const char *name, *about;
	int icon, col, row, parent, i, at_col, at_row;
	f32 ox, oy;
	GXTexObj *sheet = achievement_sheet();
	if (!sheet) return;
	gui_set_transform(0.0f, 0.0f, 0.0f, 1.0f);
	achievement_info(achievement_cursor, &name, &about, &icon, &at_col, &at_row, &parent);
	/* the chosen one is held in the middle */
	ox = vx + vw * 0.5f - 11.0f - (f32)(at_col * 24);
	oy = vy + vh * 0.5f - 11.0f - (f32)(at_row * 24);
	{
		int scroll_x = (at_col + 40) * 24, scroll_y = (at_row + 40) * 24, first_x = scroll_x / 16, first_y = scroll_y / 16, tx, ty;
		for (ty = 0; ty <= (int)vh / 16; ++ty)
			for (tx = 0; tx <= (int)vw / 16; ++tx) {
				f32 x = vx + (f32)(tx * 16 - scroll_x % 16), y = vy + (f32)(ty * 16 - scroll_y % 16);
				int deep = (first_y + ty - 52) / 6, noise = ((first_x + tx) * 7 + (first_y + ty) * 13) % 11;
				deep = deep < 0 ? 0 : deep > 4 ? 4 : deep;
				draw_tile(block_def(noise == 0 && deep >= 2 ? BLOCK_COAL_ORE : ground[deep])->tile[0], x, y, 16.0f, 16.0f, dim);
			}
	}
	/* lines from each to the one it needs, clipped to the view */
	for (i = 0; i < ACH_COUNT; ++i) {
		const char *pname, *pabout;
		int picon, pcol, prow, pparent, k;
		GXColor line;
		achievement_info(i, &name, &about, &icon, &col, &row, &parent);
		if (parent < 0) continue;
		achievement_info(parent, &pname, &pabout, &picon, &pcol, &prow, &pparent);
		line = achievement_earned(i) ? done : achievement_earned(parent) ? open : black;
		for (k = 0; k < 2; ++k) {
			f32 ax = ox + 11.0f + (f32)(pcol * 24), ay = oy + 11.0f + (f32)(prow * 24), bx = ox + 11.0f + (f32)(col * 24), by = oy + 11.0f + (f32)(row * 24);
			f32 x0 = k ? bx : fminf(ax, bx), x1 = k ? bx + 1.0f : fmaxf(ax, bx) + 1.0f, y0 = k ? fminf(ay, by) : ay, y1 = k ? fmaxf(ay, by) + 1.0f : ay + 1.0f;
			x0 = fmaxf(x0, vx); x1 = fminf(x1, vx + vw); y0 = fmaxf(y0, vy); y1 = fminf(y1, vy + vh);
			if (x1 > x0 && y1 > y0) draw_gui_box(x0, y0, x1 - x0, y1 - y0, line);
		}
	}
	for (i = 0; i < ACH_COUNT; ++i) {
		f32 x, y;
		int special;
		achievement_info(i, &name, &about, &icon, &col, &row, &parent);
		x = ox + (f32)(col * 24) - 2.0f;
		y = oy + (f32)(row * 24) - 2.0f;
		if (x < vx - 10.0f || y < vy - 10.0f || x > vx + vw - 16.0f || y > vy + vh - 16.0f) continue;
		special = i == ACH_DIAMONDS || i == ACH_FLY_PIG || i == ACH_SNIPE || i == ACH_ON_A_RAIL || i == ACH_OVERKILL || i == ACH_KILL_WITHER || i == ACH_THE_END || i == ACH_THE_END2;
		gui_bind(sheet);
		gui_sprite(x, y, 26.0f, 26.0f, special ? 26.0f : 0.0f, 202.0f, 26.0f, 26.0f, 256.0f, 256.0f, achievement_earned(i) ? MENU_WHITE : parent < 0 || achievement_earned(parent) ? dim : grey);
		draw_item_icon(icon, 0, 0, x + 5.0f, y + 5.0f);
		if (i == achievement_cursor) draw_gui_box(x + 3.0f, y + 3.0f, 20.0f, 20.0f, cursor);
	}
	gui_bind(sheet);
	gui_sprite(wx, wy, 256.0f, 202.0f, 0.0f, 0.0f, 256.0f, 202.0f, 256.0f, 256.0f, MENU_WHITE);
	gui_text("Achievements", wx + 15.0f, wy + 5.0f, title);
	achievement_info(achievement_cursor, &name, &about, &icon, &col, &row, &parent);
	draw_gui_box(wx + 8.0f, wy + 202.0f, 240.0f, 33.0f, panel);
	gui_text(name, wx + 13.0f, wy + 204.0f, MENU_WHITE);
	gui_text(about, wx + 13.0f, wy + 214.0f, light);
	if (achievement_earned(achievement_cursor)) gui_text("Taken!", wx + 13.0f, wy + 224.0f, green);
	else if (parent >= 0 && !achievement_earned(parent)) {
		char needs[64];
		const char *pname, *pabout;
		int picon, pcol, prow, pparent;
		achievement_info(parent, &pname, &pabout, &picon, &pcol, &prow, &pparent);
		snprintf(needs, sizeof needs, "Requires '%s'", pname);
		gui_text(needs, wx + 13.0f, wy + 224.0f, red);
	}
}

/* GuiStats: General, Blocks, Items and Mobs, with sixteen rows in view. */
void draw_stats_screen(void)
{
	static const char *const tabs[STATS_TABS] = { "General", "Blocks", "Items", "Mobs" };
	static const char *const heads[2] = { "Mined  Crafted  Used", "Crafted  Used  Broke" };
	f32 gui_width = (f32)viewport_width / GUI_SCALE, x = floorf((gui_width - 260.0f) * 0.5f);
	GXColor back = { 0, 0, 0, 180 }, stripe = { 255, 255, 255, 14 }, grey = { 160, 160, 160, 255 }, yellow = { 255, 255, 0, 255 };
	int i, n, rows = stats_rows(stats_tab);
	gui_set_transform(0.0f, 0.0f, 0.0f, 1.0f);
	draw_gui_box(x - 6.0f, 4.0f, 272.0f, 230.0f, back);
	gui_text("Statistics", x, 8.0f, MENU_WHITE);
	for (i = 0; i < STATS_TABS; ++i) gui_text(tabs[i], x + 90.0f + i * 45.0f, 8.0f, i == stats_tab ? yellow : grey);
	if (stats_tab == STATS_BLOCKS || stats_tab == STATS_ITEMS) gui_text(heads[stats_tab == STATS_ITEMS], x + 130.0f, 22.0f, grey);
	if (!rows) gui_text("Nothing yet", x, 40.0f, grey);
	for (n = 0; n < 16 && stats_scroll + n < rows; ++n) {
		f32 y = 34.0f + n * 12.0f;
		char value[24];
		if (n & 1) draw_gui_box(x - 2.0f, y - 2.0f, 264.0f, 12.0f, stripe);
		if (stats_tab == STATS_GENERAL) {
			const char *name = stats_general_row(stats_scroll + n, value, sizeof value);
			gui_text(name, x, y, MENU_WHITE);
			gui_text(value, x + 260.0f - (f32)font_text_width(value), y, MENU_WHITE);
		} else if (stats_tab == STATS_MOBS) {
			int kind = stats_mob_row(stats_scroll + n);
			char line[64];
			snprintf(line, sizeof line, "%s: killed %u, killed you %u", stats_mob_name(kind), (unsigned)progress.killed[kind], (unsigned)progress.killed_by[kind]);
			gui_text(line, x, y, MENU_WHITE);
		} else {
			const ItemStat *s = stats_item_row(stats_tab, stats_scroll + n);
			ItemStack stack;
			char label[64];
			static const u8 columns[2][3] = { { BY_MINED, BY_CRAFTED, BY_USED }, { BY_CRAFTED, BY_USED, BY_BROKEN } };
			memset(&stack, 0, sizeof stack);
			stack.item = s->item;
			stack.count = 1;
			stack_display_name(&stack, label, sizeof label);
			label[20] = 0;
			gui_text(label, x, y, MENU_WHITE);
			for (i = 0; i < 3; ++i) {
				snprintf(value, sizeof value, "%u", (unsigned)s->count[columns[stats_tab == STATS_ITEMS][i]]);
				gui_text(value, x + 160.0f + i * 45.0f - (f32)font_text_width(value), y, MENU_WHITE);
			}
		}
	}
	gui_text("Left/Right: page   Up/Down: scroll   Back: close", x, 226.0f, grey);
}

void draw_achievement_toast(void)
{
	const char *name;
	int icon;
	f32 progress, e, x, y;
	GXColor yellow = { 255, 255, 0, 255 };
	GXTexObj *sheet;
	if (!achievement_toast(&name, &icon, &progress) || !(sheet = achievement_sheet())) return;
	e = progress * 2.0f;
	if (e > 1.0f) e = 2.0f - e;
	e = 1.0f - e * 4.0f;
	if (e < 0.0f) e = 0.0f;
	e *= e;
	e *= e;
	x = (f32)viewport_width / GUI_SCALE - 160.0f;
	y = floorf(-e * 36.0f);
	gui_set_transform(0.0f, 0.0f, 0.0f, 1.0f);
	gui_bind(sheet);
	gui_sprite(x, y, 160.0f, 32.0f, 96.0f, 202.0f, 160.0f, 32.0f, 256.0f, 256.0f, MENU_WHITE);
	gui_text("Achievement get!", x + 30.0f, y + 7.0f, yellow);
	gui_text(name, x + 30.0f, y + 18.0f, MENU_WHITE);
	draw_item_icon(icon, 0, 0, x + 8.0f, y + 8.0f);
}

/* GuiIngame's item highlight: the held item's name over the hotbar for two seconds after it changes, fading at the end. */
static void draw_held_name(f32 gui_width, f32 top)
{
	static int slot = -1, item = -1;
	static u32 until;
	const ItemStack *held = &inventory[hotbar_selection];
	u32 tick = hud_tick();
	char name[64];
	GXColor white = MENU_WHITE;
	if (slot != hotbar_selection || item != (held->count ? held->item : -1)) {
		slot = hotbar_selection;
		item = held->count ? held->item : -1;
		until = tick + 40;
	}
	if (item < 0 || until <= tick) return;
	if (until - tick < 10) white.a = (u8)((until - tick) * 255 / 10);
	stack_display_name(held, name, sizeof name);
	gui_text_centered(name, gui_width * 0.5f, top - (survival_active ? 37.0f : 23.0f), white); /* GuiIngame: 59 up from the bottom, 45 with no bars */
}

void gui_map(GXTexObj *tex, f32 x, f32 y, f32 size, f32 at_x, f32 at_y, f32 heading)
{
	GXColor edge = { 150, 120, 80, 255 }, paper = { 214, 190, 150, 255 }, mark = { 255, 255, 255, 255 }, rim = { 20, 20, 20, 255 };
	f32 mx = x + at_x * size, my = y + at_y * size, dx = sinf(heading), dy = cosf(heading);
	int i;
	gui_set_transform(0.0f, 0.0f, 0.0f, 1.0f);
	draw_gui_box(x - 6.0f, y - 6.0f, size + 12.0f, size + 12.0f, edge);
	draw_gui_box(x - 4.0f, y - 4.0f, size + 8.0f, size + 8.0f, paper);
	gui_bind(tex);
	gui_quad(x, y, size, size, 0.0f, 0.0f, 1.0f, 1.0f, MENU_WHITE);
	if (isnan(heading)) return;
	/* the pointer: a dot with a tail the way the holder faces, north up */
	draw_gui_box(mx - 2.0f, my - 2.0f, 4.0f, 4.0f, rim);
	draw_gui_box(mx - 1.0f, my - 1.0f, 2.0f, 2.0f, mark);
	for (i = 1; i <= 3; ++i) draw_gui_box(mx + dx * (f32)i * 1.5f - 0.75f, my + dy * (f32)i * 1.5f - 0.75f, 1.5f, 1.5f, i == 3 ? rim : mark);
}

/* GuiIngame.renderBossHealth: the bar of the icon sheet at (0, 74), filled from the row below, with the name over it. */
static void draw_boss_bar(f32 gui_width)
{
	f32 share, left = floorf(gui_width * 0.5f) - 91.0f, full;
	const char *name;
	if (!mobs_boss(&share, &name)) return;
	gui_set_transform(0.0f, 0.0f, 0.0f, 1.0f);
	gui_bind(&hud_icons_texture);
	full = floorf(share * 183.0f);
	gui_sprite(left, 12.0f, 182.0f, 5.0f, 0.0f, 74.0f, 182.0f, 5.0f, HUD_ICONS_SIZE, HUD_ICONS_SIZE, MENU_WHITE);
	if (full > 0.0f) gui_sprite(left, 12.0f, full, 5.0f, 0.0f, 79.0f, full, 5.0f, HUD_ICONS_SIZE, HUD_ICONS_SIZE, MENU_WHITE);
	gui_text_shadow(name, floorf((gui_width - (f32)font_text_width(name)) * 0.5f), 2.0f, MENU_WHITE);
}

void draw_hud(void)
{
	f32 gui_width = (f32)viewport_width / GUI_SCALE;
	f32 gui_height = (f32)viewport_height / GUI_SCALE;
	f32 left = floorf((gui_width - HUD_HOTBAR_W) * 0.5f);
	f32 top = gui_height - HUD_HOTBAR_H;
	draw_name_tag();
	if (spectator_mode) return; /* a spectator sees no hotbar, bars or crosshair */
	gui_set_transform(0.0f, 0.0f, 0.0f, 1.0f);
	if (frame_underwater) draw_underwater_overlay(gui_width, gui_height);
	/* GuiIngame.renderPumpkinBlur: stretched over the whole view, first person only */
	if (view_mode == VIEW_FIRST && armor[0].count && armor[0].item == BLOCK_PUMPKIN) {
		static LateTexture blur = { .name = "pumpkinblur.tpl" };
		GXTexObj *texture = sd_late_texture(&blur, GX_LINEAR);
		if (texture) {
			gui_bind(texture);
			gui_quad(0.0f, 0.0f, gui_width, gui_height, 0.0f, 0.0f, 1.0f, 1.0f, MENU_WHITE);
		}
	}
	if (portal_view() > 0.0f && effect_amp(FX_NAUSEA) < 0) {
		/* GuiIngame.renderPortalOverlay: the portal itself over the view, thicker as it takes hold */
		const f32 frame = (f32)((u32)(ticks_to_millisecs(gettime()) / 50u) % 32u);
		f32 thick = portal_view();
		GXColor swirl = MENU_WHITE;
		if (thick < 1.0f) thick = thick * thick * thick * thick * 0.8f + 0.2f;
		swirl.a = (u8)(thick * 255.0f);
		gui_bind(&portal_texture);
		gui_quad(0.0f, 0.0f, gui_width, gui_height, 0.002f, (frame + 0.01f) / 32.0f, 0.998f, (frame + 0.99f) / 32.0f, swirl);
	}
	if (player_in_block()) {
		/* ItemRenderer.renderInsideOfBlock: the block's texture, nearly black, over the view */
		int block = block_at(floor_to_int(player_x), floor_to_int(player_y), floor_to_int(player_z));
		int tile = layer_tile(block, 2, LAYER_OPAQUE);
		GXColor dark = { 28, 28, 28, 255 };
		gui_bind(&block_atlas_texture);
		gui_quad(0.0f, 0.0f, gui_width, gui_height, atlas_u(tile, 0.0f, &block_grid), atlas_v(tile, 0.0f, &block_grid), atlas_u(tile, 1.0f, &block_grid), atlas_v(tile, 1.0f, &block_grid), dark);
	}
	draw_hotbar_row(left, top, survival_active);
	draw_held_name(gui_width, top);
	if (inventory[hotbar_selection].count && inventory[hotbar_selection].item == ITEM_MAP) relics_draw_map(gui_width - 116.0f, floorf(gui_height * 0.5f) - 70.0f, 104.0f);
	gui_set_transform(0.0f, 0.0f, 0.0f, 1.0f);
	if (survival_active) {
		gui_bind(&hud_icons_texture);
		const Mob *horse = mobs_ridden_horse();
		int mount_hearts = horse ? (int)(horse->max_health + 0.5f) / 2 : 0;
		f32 mount_rise = mount_hearts > 10 ? (f32)((mount_hearts - 1) / 10) * 10.0f : 0.0f;
		draw_health_row(left, top - 17.0f, health);
		if (horse) draw_mount_row(left + HUD_HOTBAR_W - HUD_ICON_SIZE, top - 17.0f, horse->health, mount_hearts > 30 ? 30 : mount_hearts);
		else draw_food_row(left + HUD_HOTBAR_W - HUD_ICON_SIZE, top - 17.0f, food);
		if (absorption > 0.0f) draw_absorption_row(left, top - 27.0f, (int)ceilf(absorption));
		if (armor_points() > 0) draw_armor_row(left, top - (absorption > 0.0f ? 37.0f : 27.0f), armor_points());
		if (player_air < PLAYER_AIR_MAX) draw_air_row(left + HUD_HOTBAR_W - HUD_ICON_SIZE, top - 27.0f - mount_rise);
		if (horse && horse->saddled) draw_jump_bar(left, top - HUD_XP_GAP);
		else draw_xp_bar(left, top - HUD_XP_GAP, gui_width);
	} else if (mobs_ridden_horse() && mobs_ridden_horse()->saddled) {
		draw_jump_bar(left, top - HUD_XP_GAP); /* the jump bar shows in creative too */
	}
	if (!player_sleeping()) draw_crosshair(gui_width, gui_height);
	draw_boss_bar(gui_width);
	if (sleep_fade() > 0.0f) {
		GXColor dark = { 0x10, 0x10, 0x20, (u8)(sleep_fade() * 255.0f) };
		draw_gui_box(0.0f, 0.0f, gui_width, gui_height, dark);
	}
	if (player_sleeping()) {
		/* GuiSleepMP: the one button, two hundred wide, forty from the bottom */
		f32 x = gui_width * 0.5f - 100.0f, y = gui_height - 40.0f;
		gui_bind(&widgets_texture);
		draw_button_sprite(x, y, 200.0f, WIDGET_HOVER_V);
		gui_text_centered("Leave Bed", gui_width * 0.5f, y + (20.0f - FONT_CELL) * 0.5f, MENU_WHITE);
	}
}

static void draw_item_tooltip(const ItemStack *stack, f32 x, f32 y, f32 gui_width);

/* The button line under a container screen: what each button does to the slot under the cursor, named for the controller in use. */
static void draw_container_hints(f32 gui_width, f32 gui_height)
{
	const UiSlot *s = &ui_slots[ui_cursor];
	int held = held_stack.count, here = s->stack->count, output = s->type == UT_OUT_CRAFT || s->type == UT_OUT_FURNACE;
	GXColor shade = { 0, 0, 0, 160 };
	char line[96];
	f32 width, x, y = gui_height - 20.0f;
	line[0] = 0;
	if (container_kind == UI_CREATIVE && s->type != UT_NORMAL && s->type != UT_ARMOR) {
		if (s->type == UT_LIST && held) strcat(line, here && s->stack->item == held_stack.item ? (input_gamecube ? "A One More  X One Less  Z Full Stack  " : "A One More  1 One Less  Z Full Stack  ") : "A Put Away  ");
		else if (s->type == UT_LIST && here) strcat(line, "A Take  Z Take Stack  ");
		else if (s->type == UT_TAB) strcat(line, "A Open  ");
		else if (s->type == UT_SEARCH) strcat(line, "A Type  ");
		else if (s->type == UT_DESTROY) strcat(line, held ? "A Destroy  " : "Z Clear Inventory  ");
		strcat(line, input_gamecube ? "L/R Tab  B Exit" : "C Tab  B Exit");
	} else {
	if (held && !output) strcat(line, "A Place  ");
	else if (here) strcat(line, "A Take  ");
	if (held && !output) strcat(line, input_gamecube ? "X Place One  " : "1 Place One  ");
	else if (!held && here > 1 && !output) strcat(line, input_gamecube ? "X Half  " : "1 Half  ");
	if (!held && here) strcat(line, "Z Quick Move  ");
	if (held || (here && s->type != UT_OUT_CRAFT)) strcat(line, input_gamecube ? "Hold Start Drop  " : "+ Drop  ");
	strcat(line, "B Exit");
	}
	width = (f32)font_text_width(line);
	x = floorf((gui_width - width) * 0.5f);
	draw_gui_box(x - 3.0f, y - 2.0f, width + 6.0f, FONT_CELL + 4.0f, shade);
	gui_text(line, x, y, MENU_WHITE);
}

void gui_world_text_begin(void)
{
	gui_bind(&font_texture);
	GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_GREATER, 0);
	GX_SetZCompLoc(GX_FALSE);
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
}

/* Black text on a plane in the world: origin is the top left corner, right and down are one font pixel each way. */
void gui_world_text(const char *text, const f32 origin[3], const f32 right[3], const f32 down[3])
{
	GXColor black = { 0, 0, 0, 255 };
	int glyphs = font_glyph_count(text), k, i;
	f32 x = 0.0f;
	if (!glyphs) return;
	GX_Begin(GX_QUADS, GX_VTXFMT1, (u16)(glyphs * 4));
	for (; *text; ++text) {
		u8 character = (u8)*text;
		f32 width = (f32)font_widths[character];
		f32 u0 = (f32)((character & 15) * FONT_CELL) / FONT_SIZE, v0 = (f32)((character >> 4) * FONT_CELL) / FONT_SIZE;
		if (width > 0.0f) {
			for (i = 0; i < 4; ++i) {
				f32 along = x + ((i == 1 || i == 2) ? width : 0.0f), below = i >= 2 ? (f32)FONT_CELL : 0.0f, p[3];
				for (k = 0; k < 3; ++k) p[k] = origin[k] + right[k] * along + down[k] * below;
				GX_Position3f32(p[0], p[1], p[2]);
				GX_Color4u8(black.r, black.g, black.b, black.a);
				GX_TexCoord2f32(u0 + ((i == 1 || i == 2) ? width : 0.0f) / FONT_SIZE, v0 + (i >= 2 ? (f32)FONT_CELL : 0.0f) / FONT_SIZE);
			}
		}
		x += (f32)font_advance(character);
	}
	GX_End();
}

void gui_world_text_end(void)
{
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZCompLoc(GX_TRUE);
}

/* The sign editor: the four lines as on the board, and a keyboard moved over with the D-pad. */
/* The keyboard with what it is typing into above it, on a board of the given colour. */
static void draw_keyboard(f32 gui_width, f32 gui_height, GXColor board, GXColor ink, const char *done_hint)
{
	static const char *const labels[KEY_ACTION_COUNT] = { "Shift", "Space", "Delete", "Next line", "Done" };
	GXColor key = { 0, 0, 0, 150 }, light = { 255, 255, 255, 110 }, lit = { 90, 90, 200, 220 };
	f32 cx = floorf(gui_width * 0.5f), top = floorf((gui_height - 200.0f) * 0.5f) + 8.0f, keys_x, keys_y, board_w = 120.0f;
	int actions[KEY_ACTION_COUNT], count = keyboard_actions(actions), lines = keyboard_lines(), r, c, line;
	char hint[96];
	/* a long text, a page of a book, shows the lines about the one being typed */
	int first = lines > 8 ? key_line < 4 ? 0 : key_line > lines - 4 ? lines - 8 : key_line - 4 : 0, total = lines;
	if (lines > 8) lines = 8;
	for (line = 0; line < total; ++line)
		if ((f32)font_text_width(keyboard_text(line)) + 30.0f > board_w) board_w = (f32)font_text_width(keyboard_text(line)) + 30.0f;
	draw_gui_box(cx - floorf(board_w * 0.5f), top, board_w, 8.0f + (f32)lines * 11.0f, board);
	for (line = 0; line < lines; ++line) {
		char shown[ITEM_NAME_CHARS + 6];
		snprintf(shown, sizeof shown, line + first == key_line ? "> %s <" : "%s", keyboard_text(line + first));
		gui_text(shown, cx - floorf((f32)font_text_width(shown) * 0.5f), top + 5.0f + (f32)line * 11.0f, ink);
	}
	keys_x = cx - KEY_COLUMNS * 9.0f;
	keys_y = top + 16.0f + (f32)lines * 11.0f;
	for (r = 0; r < KEY_ROWS; ++r)
		for (c = 0; c < KEY_COLUMNS; ++c) {
			char one[2] = { keyboard_key(r, c), 0 };
			f32 x = keys_x + (f32)c * 18.0f, y = keys_y + (f32)r * 18.0f;
			draw_gui_box(x, y, 17.0f, 17.0f, key);
			if (r == key_row && c == key_column) draw_gui_box(x, y, 17.0f, 17.0f, light);
			gui_text(one, x + floorf((17.0f - (f32)font_text_width(one)) * 0.5f), y + 4.0f, MENU_WHITE);
		}
	for (c = 0; c < count; ++c) {
		f32 w = KEY_COLUMNS * 18.0f / (f32)count, x = keys_x + (f32)c * w, y = keys_y + KEY_ROWS * 18.0f + 2.0f;
		draw_gui_box(x, y, w - 1.0f, 17.0f, actions[c] == KEY_SHIFT && key_shift ? lit : key);
		if (key_row == KEY_ROWS && c == key_column) draw_gui_box(x, y, w - 1.0f, 17.0f, light);
		gui_text(labels[actions[c]], x + floorf((w - (f32)font_text_width(labels[actions[c]])) * 0.5f), y + 4.0f, MENU_WHITE);
	}
	snprintf(hint, sizeof hint, "%s  %s", input_gamecube ? "A Type  L Shift  X Delete" : "A Type  2 Shift  1 Delete", done_hint);
	gui_text(hint, cx - floorf((f32)font_text_width(hint) * 0.5f), gui_height - 20.0f, MENU_WHITE);
}

/* A grey caption of a menu screen, from its left edge. */
void draw_menu_caption(const char *text, f32 x, f32 y)
{
	gui_text_shadow(text, x, y, (GXColor){ 160, 160, 160, 255 });
}

void draw_menu_keyboard(f32 gui_width, f32 gui_height)
{
	GXColor field = { 0, 0, 0, 255 };
	draw_keyboard(gui_width, gui_height, field, MENU_WHITE, "B Done");
}

/* GuiScreenBook: the page and its number on paper, or the keyboard over it. */
static void draw_book(f32 gui_width, f32 gui_height)
{
	GXColor paper = { 236, 224, 196, 255 }, ink = { 0, 0, 0, 255 };
	const char (*lines)[BOOK_LINE_CHARS + 1];
	/* GuiScreenBook: the 192 pixel book two down from the top, the text 36 in and 32 down, lines nine apart */
	f32 cx = floorf(gui_width * 0.5f), left = cx - 96.0f, top = 2.0f;
	int mode, page, count, line;
	char text[96];
	static LateTexture book = { .name = "book.tpl" };
	GXTexObj *sheet;
	if (!book_view(&mode, &page, &count, &lines)) return;
	if (mode == BOOK_TYPE || mode == BOOK_SIGN) {
		draw_keyboard(gui_width, gui_height, paper, ink, "B Done");
		if (mode == BOOK_SIGN) gui_text_shadow("Enter Book Title:", cx - floorf((f32)font_text_width("Enter Book Title:") * 0.5f), 6.0f, MENU_WHITE);
		return;
	}
	if (!(sheet = sd_late_texture(&book, GX_NEAR))) return;
	gui_bind(sheet);
	gui_sprite(left, top, 192.0f, 192.0f, 0.0f, 0.0f, 192.0f, 192.0f, 256.0f, 256.0f, MENU_WHITE);
	if (page + 1 < count || (mode == BOOK_VIEW && count < BOOK_PAGES)) gui_sprite(left + 120.0f, top + 154.0f, 23.0f, 13.0f, 0.0f, 192.0f, 23.0f, 13.0f, 256.0f, 256.0f, MENU_WHITE);
	if (page > 0) gui_sprite(left + 38.0f, top + 154.0f, 23.0f, 13.0f, 0.0f, 205.0f, 23.0f, 13.0f, 256.0f, 256.0f, MENU_WHITE);
	snprintf(text, sizeof text, "Page %d of %d", page + 1, count);
	gui_text(text, left + 148.0f - (f32)font_text_width(text), top + 16.0f, ink);
	for (line = 0; line < BOOK_LINES; ++line) gui_text(lines[line], left + 36.0f, top + 32.0f + (f32)line * 9.0f, ink);
	snprintf(text, sizeof text, mode == BOOK_VIEW ? (input_gamecube ? "A Edit  X Sign  B Close" : "A Edit  1 Sign  B Close") : "Left/Right Turn  B Close");
	gui_text_shadow(text, cx - floorf((f32)font_text_width(text) * 0.5f), top + 182.0f, MENU_WHITE);
}

static void draw_sign_editor(f32 gui_width, f32 gui_height)
{
	GXColor board = { 170, 135, 83, 255 }, black = { 0, 0, 0, 255 };
	if (sign_editing()) draw_keyboard(gui_width, gui_height, board, black, "B Done");
}

/* Potion.getName */
static const char *const effect_names[FX_COUNT] = { "", "Speed", "Slowness", "Haste", "Mining Fatigue", "Strength", "Instant Health", "Instant Damage", "Jump Boost", "Nausea",
	"Regeneration", "Resistance", "Fire Resistance", "Water Breathing", "Invisibility", "Blindness", "Night Vision", "Hunger", "Weakness", "Poison", "Wither", "Health Boost", "Absorption" };

/* The colours of EnumChatFormatting that tooltips use. */
static const GXColor TIP_GREY = { 170, 170, 170, 255 }, TIP_BLUE = { 85, 85, 255, 255 }, TIP_RED = { 255, 85, 85, 255 }, TIP_PURPLE = { 170, 0, 170, 255 };

/* Item.getRarity: aqua for records, golden apples and what is enchanted, pink for the notch apple, yellow for an enchanted book. */
static GXColor rarity_colour(const ItemStack *stack)
{
	if (stack->item == ITEM_ENCHANTED_GOLDEN_APPLE) return (GXColor){ 255, 85, 255, 255 };
	if (stack->item == ITEM_ENCHANTED_BOOK && ench_count(stack)) return (GXColor){ 255, 255, 85, 255 };
	if (stack->item == ITEM_GOLDEN_APPLE || (stack->item >= ITEM_RECORD_11 && stack->item <= ITEM_RECORD_WARD) || ench_count(stack)) return (GXColor){ 85, 255, 255, 255 };
	return MENU_WHITE;
}

/* ItemPotion.addInformation: the effect with its strength and length, then what it does to the attributes. */
static int potion_lines(const ItemStack *stack, char lines[][48], GXColor *ink)
{
	int fx, ticks, amp, n = 0, bad;
	char length[24] = "";
	if (POT_KIND(stack->wear) == POT_WATER) return 0;
	if (!potion_effect(stack->wear, &fx, &ticks, &amp)) {
		snprintf(lines[0], 48, "No Effects");
		ink[0] = TIP_GREY;
		return 1;
	}
	if (stack->item == ITEM_SPLASH_POTION) ticks = ticks * 3 / 4;
	if (ticks > 20) snprintf(length, sizeof length, " (%d:%02d)", ticks / 1200, ticks / 20 % 60);
	bad = fx == FX_SLOWNESS || fx == FX_HARM || fx == FX_POISON || fx == FX_WEAKNESS;
	ink[n] = bad ? TIP_RED : TIP_GREY;
	snprintf(lines[n++], 48, "%s%s%s", effect_names[fx], amp ? " II" : "", length);
	if (fx != FX_SPEED && fx != FX_SLOWNESS && fx != FX_STRENGTH && fx != FX_WEAKNESS) return n;
	lines[n++][0] = 0;
	ink[n] = TIP_PURPLE;
	snprintf(lines[n++], 48, "When Applied:");
	ink[n] = bad ? TIP_RED : TIP_BLUE;
	if (fx == FX_WEAKNESS) snprintf(lines[n++], 48, "-0.5 Attack Damage");
	else if (fx == FX_STRENGTH) snprintf(lines[n++], 48, "+%d%% Attack Damage", 130 * (amp + 1));
	else snprintf(lines[n++], 48, "%c%d%% Speed", bad ? '-' : '+', (bad ? 15 : 20) * (amp + 1));
	return n;
}

/* The name of the item under the cursor and what there is to say of it, in vanilla's dark box. */
static const char *tooltip_tab; /* the search names the tab an item is from */
static void draw_item_tooltip(const ItemStack *stack, f32 x, f32 y, f32 gui_width)
{
	GXColor box = { 16, 0, 16, 230 }, edge = { 80, 0, 255, 140 }, ink[24];
	char lines[24][48];
	int count = 1, i;
	f32 w = 0.0f, h;
	for (i = 0; i < 24; ++i) {
		ink[i] = TIP_GREY;
		lines[i][0] = 0;
	}
	stack_display_name(stack, lines[0], sizeof lines[0]);
	ink[0] = rarity_colour(stack);
	if (tooltip_tab) {
		ink[count] = TIP_BLUE;
		snprintf(lines[count++], sizeof lines[0], "%s", tooltip_tab);
	}
	if (stack->item == ITEM_MAP && !stack->name) snprintf(lines[0], sizeof lines[0], "Map #%d", stack->wear & (MAP_MAX - 1));
	if (stack->item == ITEM_POTION || stack->item == ITEM_SPLASH_POTION) count += potion_lines(stack, lines + count, ink + count);
	if (stack->item >= ITEM_RECORD_11 && stack->item <= ITEM_RECORD_WARD) {
		static const char *const discs[] = { "11", "13", "blocks", "cat", "chirp", "far", "mall", "mellohi", "stal", "strad", "wait", "ward" };
		snprintf(lines[count++], sizeof lines[0], "C418 - %s", discs[stack->item - ITEM_RECORD_11]); /* item.record.*.desc */
	}
	count += firework_lines(stack, lines + count, 24 - 1 - count);
	if (stack->item == ITEM_WRITTEN_BOOK && stack->wear) snprintf(lines[count++], sizeof lines[0], "by Player"); /* book.byAuthor */
	for (i = 0; i < ENCH_SLOTS && stack->ench[i]; ++i) ench_name(stack, i, lines[count++], sizeof lines[0]);
	if (is_leather_armor(stack->item) && leather_dyed(stack->tag)) snprintf(lines[count++], sizeof lines[0], "Dyed");
	if (!is_block_item(stack->item) && item_def(stack->item)->attack && count < 22) {
		/* the attack attribute, with sharpness worked in: 1.25 for each level */
		int hundredths = item_def(stack->item)->attack * 100 + 125 * ench_level(stack, EN_SHARPNESS), part = hundredths % 100;
		++count;
		ink[count] = TIP_BLUE;
		if (!part) snprintf(lines[count++], sizeof lines[0], "+%d Attack Damage", hundredths / 100);
		else if (part % 10 == 0) snprintf(lines[count++], sizeof lines[0], "+%d.%d Attack Damage", hundredths / 100, part / 10);
		else snprintf(lines[count++], sizeof lines[0], "+%d.%02d Attack Damage", hundredths / 100, part);
	}
	for (i = 0; i < count; ++i)
		if ((f32)font_text_width(lines[i]) > w) w = (f32)font_text_width(lines[i]);
	h = (f32)(FONT_CELL + (count - 1) * 10 + (count > 1 ? 2 : 0)); /* the name stands two pixels off the rest */
	if (x + w + 6.0f > gui_width) x = gui_width - w - 6.0f;
	if (y < 4.0f) y = 4.0f;
	draw_gui_box(x - 3.0f, y - 3.0f, w + 6.0f, h + 6.0f, edge);
	draw_gui_box(x - 2.0f, y - 2.0f, w + 4.0f, h + 4.0f, box);
	for (i = 0; i < count; ++i)
		if (lines[i][0]) gui_text(lines[i], x, y + (f32)(i * 10 + (i ? 2 : 0)), ink[i]);
}

/* The runes on an offer, from the standard galactic alphabet at 768,256 on the sheet: a few of the words EnchantmentNameParts draws from. */
static void draw_runes(u32 seed, f32 x, f32 y, GXColor color)
{
	static const char *const words[] = { "the", "elder", "scrolls", "klaatu", "berata", "niktu", "xyzzy", "bless", "curse", "light", "darkness", "fire", "air", "earth", "water", "hot", "dry", "cold", "wet", "ignite", "snuff",
		"embiggen", "twist", "shorten", "stretch", "fiddle", "destroy", "imbue", "galvanize", "enchant", "free", "limited", "range", "of", "towards", "inside", "sphere", "cube", "self", "other", "ball", "mental", "physical", "grow",
		"shrink", "demon", "elemental", "spirit", "animal", "creature", "beast", "humanoid", "undead", "fresh", "stale" };
	int n, count, line = 0;
	f32 at = 0.0f;
	seed = seed * 2654435761u + 0x9E3779B9u;
	count = 3 + (int)((seed >> 28) % 2u);
	gui_bind(&container_texture);
	for (n = 0; n < count; ++n) {
		const char *p;
		seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
		p = words[seed % (sizeof words / sizeof words[0])];
		if (at > 0.0f && at + (f32)strlen(p) * 6.0f > 82.0f) { at = 0.0f; if (++line > 1) return; }
		for (; *p; ++p, at += 6.0f)
			gui_sprite(x + at, y + (f32)line * 8.0f, 8.0f, 8.0f, 768.0f + (f32)((*p & 15) * 8), 256.0f + (f32)((*p >> 4) * 8), 8.0f, 8.0f, 1024.0f, 512.0f, color);
		at += 4.0f;
	}
}

/* GuiEnchantment: three buttons, each with its runes and the level it costs. */
static void draw_enchant_offers(f32 px, f32 py, f32 ox, f32 oy)
{
	int i;
	for (i = 0; i < 3; ++i) {
		int cost = enchant_offer[i], can = cost && (!survival_active || player_level() >= cost);
		int hovered = ui_slots[ui_cursor].type == UT_OPTION && ui_slots[ui_cursor].arg == i;
		f32 x = px + 60.0f, y = py + 14.0f + (f32)(19 * i), v = !can ? 185.0f : hovered ? 204.0f : 166.0f;
		GXColor runes = !can ? (GXColor){ 52, 47, 37, 255 } : hovered ? (GXColor){ 255, 255, 128, 255 } : (GXColor){ 104, 94, 74, 255 };
		gui_bind(&container_texture);
		gui_sprite(x, y, 108.0f, 19.0f, ox, oy + v, 108.0f, 19.0f, 1024.0f, 512.0f, MENU_WHITE);
		if (hovered && !can) draw_gui_box(x, y, 108.0f, 19.0f, (GXColor){ 255, 255, 255, 40 });
		if (cost) {
			char number[4];
			draw_runes(enchant_words + (u32)i * 7919u, x + 2.0f, y + 2.0f, runes);
			snprintf(number, sizeof number, "%d", cost);
			gui_text(number, x + 106.0f - (f32)font_text_width(number), y + 9.0f, can ? (GXColor){ 128, 255, 32, 255 } : (GXColor){ 64, 127, 16, 255 });
		}
	}
}

/* GuiRepair: the cross over the arrow when nothing comes of it, and the price. */
static void draw_anvil_parts(f32 px, f32 py, f32 ox, f32 oy)
{
	char line[32];
	int can = !survival_active || player_level() >= anvil_cost;
	f32 x;
	gui_bind(&container_texture);
	/* the name field: enabled with an item in the first place, ringed while the cursor is on it */
	gui_sprite(px + 59.0f, py + 20.0f, 110.0f, 16.0f, ox, oy + (ui_slots[0].stack->count ? 166.0f : 182.0f), 110.0f, 16.0f, 1024.0f, 512.0f, MENU_WHITE);
	if (ui_slots[ui_cursor].type == UT_NAME) draw_gui_box(px + 59.0f, py + 20.0f, 110.0f, 16.0f, (GXColor){ 255, 255, 255, 70 });
	{
		/* a long name shows its end */
		const char *text = anvil_name_field();
		while (*text && font_text_width(text) > 103) ++text;
		gui_text_shadow(text, px + 62.0f, py + 24.0f, MENU_WHITE);
		gui_bind(&container_texture);
	}
	if ((ui_slots[0].stack->count || ui_slots[1].stack->count) && !ui_slots[2].stack->count)
		gui_sprite(px + 99.0f, py + 45.0f, 28.0f, 21.0f, ox + 176.0f, oy, 28.0f, 21.0f, 1024.0f, 512.0f, MENU_WHITE);
	if (!anvil_cost) return;
	if (anvil_cost >= 40 && survival_active) { snprintf(line, sizeof line, "Too Expensive!"); can = 0; }
	else if (ui_slots[2].stack->count) snprintf(line, sizeof line, "Enchantment Cost: %d", anvil_cost);
	else return;
	x = px + 168.0f - (f32)font_text_width(line);
	gui_text(line, x + 1.0f, py + 68.0f, (GXColor){ 30, 40, 20, 255 });
	gui_text(line, x, py + 67.0f, can ? (GXColor){ 128, 255, 32, 255 } : (GXColor){ 255, 96, 96, 255 });
}

/* Vanilla container screens from container_ui.tpl: the panel, the furnace flame and arrow, the labels, every slot and the held stack. */
static int effect_count(void)
{
	int id, count = 0;
	for (id = 1; id < FX_COUNT; ++id) if (effects[id].ticks > 0) ++count;
	return count;
}

/* InventoryEffectRenderer: a 140x32 panel for each active effect, left of the inventory, with icon, name, level and time left. */
static void draw_effect_panels(f32 x, f32 y)
{
	static const char *const levels[4] = { "", " II", " III", " IV" };
	GXColor grey = { 127, 127, 127, 255 };
	int count = effect_count(), step = count > 5 ? 132 / (count - 1) : 33, id;
	for (id = 1; id < FX_COUNT; ++id) {
		int col, line, seconds, amp = effects[id].amp;
		char text[40];
		if (effects[id].ticks <= 0) continue;
		effect_icon(id, &col, &line);
		gui_bind(&container_texture);
		gui_sprite(x, y, 140.0f, 32.0f, 0.0f, 166.0f, 140.0f, 32.0f, 1024.0f, 512.0f, MENU_WHITE);
		gui_sprite(x + 6.0f, y + 7.0f, 18.0f, 18.0f, (f32)(col * 18), (f32)(198 + line * 18), 18.0f, 18.0f, 1024.0f, 512.0f, MENU_WHITE);
		snprintf(text, sizeof text, "%s%s", effect_names[id], amp >= 1 && amp <= 3 ? levels[amp] : "");
		gui_text_shadow(text, x + 28.0f, y + 6.0f, MENU_WHITE);
		seconds = (int)(effects[id].ticks / 20);
		snprintf(text, sizeof text, "%d:%02d", seconds / 60, seconds % 60);
		gui_text_shadow(text, x + 28.0f, y + 16.0f, grey);
		y += (f32)step;
	}
}

/* A model in a screen's black window, whose corners are left, top, right and bottom. It is drawn between these two. */
static void portrait_begin(f32 left, f32 top, f32 right, f32 bottom)
{
	Mtx behind;
	/* the window painted again from a little further off, which gives the model a depth to be tested against */
	guMtxScale(behind, 1.05f, 1.05f, 1.05f);
	GX_LoadPosMtxImm(behind, GX_PNMTX0);
	setup_color_pipeline();
	GX_SetZMode(GX_TRUE, GX_ALWAYS, GX_TRUE);
	{
		GXColor black = { 0, 0, 0, 255 };
		GX_Begin(GX_QUADS, GX_VTXFMT2, 4);
		overlay_vertex(left * GUI_SCALE, top * GUI_SCALE, black);
		overlay_vertex(right * GUI_SCALE, top * GUI_SCALE, black);
		overlay_vertex(right * GUI_SCALE, bottom * GUI_SCALE, black);
		overlay_vertex(left * GUI_SCALE, bottom * GUI_SCALE, black);
		GX_End();
	}
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

static void portrait_end(void)
{
	Mtx identity;
	guMtxIdentity(identity);
	GX_LoadPosMtxImm(identity, GX_PNMTX0);
	GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
	GX_SetZCompLoc(GX_TRUE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
}

/* GuiScreenHorseInventory draws the animal in the black window, 17 units to a block with its feet at (51, 60). */
static void draw_horse_portrait(f32 x, f32 y)
{
	portrait_begin(x - 24.0f, y - 41.0f, x + 26.0f, y + 9.0f);
	mobs_draw_portrait(container_horse_index(), -overlay_half_width + x * GUI_SCALE * overlay_scale_x, overlay_half_height - y * GUI_SCALE * overlay_scale_y, -overlay_depth,
		17.0f * GUI_SCALE * overlay_scale_x, 17.0f * GUI_SCALE * overlay_scale_y);
	portrait_end();
}

/* GuiInventory.drawEntityOnScreen: the player with the feet at (x, y), size units to a block, looking at the cursor; eyes is how far over the feet the look is taken from. */
static void draw_player_portrait(f32 x, f32 y, f32 size, f32 eyes, f32 at_x, f32 at_y)
{
	player_view_portrait(-overlay_half_width + x * GUI_SCALE * overlay_scale_x, overlay_half_height - y * GUI_SCALE * overlay_scale_y, -overlay_depth,
		size * GUI_SCALE * overlay_scale_x, size * GUI_SCALE * overlay_scale_y, atanf((x - at_x) / 40.0f), atanf((y - eyes - at_y) / 40.0f));
}

/* RenderLivingBase.passSpecialRender: the name of a named mob hangs over it while it is pointed at. */
static void draw_name_tag(void)
{
	f32 at[3], eye[3], sx, sy, scale, width, gui_width = (f32)viewport_width / GUI_SCALE, gui_height = (f32)viewport_height / GUI_SCALE;
	const char *name = mobs_name_in_view(at);
	GXColor shade = { 0, 0, 0, 64 };
	int i;
	if (!name) return;
	for (i = 0; i < 3; ++i) eye[i] = view_matrix[i][0] * at[0] + view_matrix[i][1] * at[1] + view_matrix[i][2] * at[2] + view_matrix[i][3];
	if (eye[2] > -0.5f) return;
	sx = (projection_matrix[0][0] * eye[0] / -eye[2] + 1.0f) * 0.5f * gui_width;
	sy = (1.0f - projection_matrix[1][1] * eye[1] / -eye[2]) * 0.5f * gui_height;
	/* a font pixel is 0.02667 blocks, kept readable from close up to the edge of reach */
	scale = 0.02667f * projection_matrix[1][1] / -eye[2] * gui_height * 0.5f;
	if (scale < 0.6f) scale = 0.6f;
	if (scale > 1.5f) scale = 1.5f;
	width = (f32)font_text_width(name);
	draw_gui_box(sx - (width * 0.5f + 1.0f) * scale, sy - scale, (width + 2.0f) * scale, (FONT_CELL + 1.0f) * scale, shade);
	gui_set_transform(sx, sy, 0.0f, scale);
	gui_text(name, -width * 0.5f, 0.0f, MENU_WHITE);
	gui_set_transform(0.0f, 0.0f, 0.0f, 1.0f);
}

/* GuiBeacon, 230 by 219: the buttons of beacon.png's row at 219, the potion icons of the inventory sheet and the four things that pay */
static void draw_beacon_screen(f32 gui_width, f32 gui_height)
{
	static LateTexture late = { .name = "beacon_ui.tpl" };
	static const int pays[4] = { ITEM_EMERALD, ITEM_DIAMOND, ITEM_GOLD_INGOT, ITEM_IRON_INGOT };
	GXColor light = { 255, 255, 255, 110 }, label = { 224, 224, 224, 255 };
	f32 px = floorf((gui_width - 230.0f) * 0.5f), py = floorf((gui_height - 219.0f) * 0.5f);
	const UiSlot *at = &ui_slots[ui_cursor];
	int i, primary, secondary;
	GXTexObj *sheet = sd_late_texture(&late, GX_NEAR);
	if (!sheet) return;
	container_beacon_choice(&primary, &secondary);
	gui_bind(sheet);
	gui_sprite(px, py, 230.0f, 219.0f, 0.0f, 0.0f, 230.0f, 219.0f, 256.0f, 256.0f, MENU_WHITE);
	for (i = 0; i < ui_slot_count; ++i) {
		const UiSlot *s = &ui_slots[i];
		int button = s->arg, effect, chosen, col, row;
		f32 x = px + s->x - 3.0f, y = py + s->y - 3.0f, u;
		if (s->type != UT_OPTION || (button == BEACON_AGAIN && !primary)) continue;
		effect = button < BEACON_REGEN ? beacon_powers[button] : button == BEACON_REGEN ? FX_REGEN : button == BEACON_AGAIN ? primary : 0;
		chosen = button < BEACON_REGEN ? primary == effect : button <= BEACON_AGAIN && secondary == effect;
		u = !container_beacon_button(button) ? 44.0f : chosen ? 22.0f : i == ui_cursor ? 66.0f : 0.0f;
		gui_bind(sheet);
		gui_sprite(x, y, 22.0f, 22.0f, u, 219.0f, 22.0f, 22.0f, 256.0f, 256.0f, MENU_WHITE);
		if (!effect) {
			gui_sprite(x + 2.0f, y + 2.0f, 18.0f, 18.0f, button == BEACON_DONE ? 90.0f : 112.0f, 220.0f, 18.0f, 18.0f, 256.0f, 256.0f, MENU_WHITE);
		} else {
			effect_icon(effect, &col, &row);
			gui_bind(&container_texture);
			gui_sprite(x + 2.0f, y + 2.0f, 18.0f, 18.0f, (f32)(col * 18), (f32)(198 + row * 18), 18.0f, 18.0f, 1024.0f, 512.0f, MENU_WHITE);
		}
	}
	gui_text_shadow("Primary Power", px + 62.0f - (f32)font_text_width("Primary Power") * 0.5f, py + 10.0f, label);
	gui_text_shadow("Secondary Power", px + 169.0f - (f32)font_text_width("Secondary Power") * 0.5f, py + 10.0f, label);
	for (i = 0; i < 4; ++i) draw_item_icon(pays[i], 0, 0, px + 42.0f + (f32)(i * 22), py + 109.0f);
	for (i = 0; i < ui_slot_count; ++i) draw_slot_stack(ui_slots[i].stack, px + ui_slots[i].x, py + ui_slots[i].y, 1);
	draw_container_hints(gui_width, gui_height);
	if (at->type != UT_OPTION) draw_gui_box(px + at->x, py + at->y, 16.0f, 16.0f, light);
	if (held_stack.count) draw_slot_stack(&held_stack, px + at->x + 4.0f, py + at->y + 4.0f, 1);
	else if (at->stack->count) draw_item_tooltip(at->stack, px + at->x + 14.0f, py + at->y - 12.0f, gui_width);
}

static void creative_sprite(f32 x, f32 y, f32 w, f32 h, f32 tx, f32 ty)
{
	gui_sprite(x, y, w, h, tx, ty, w, h, 256.0f, 416.0f, MENU_WHITE);
}

static void draw_creative_tab(int tab, f32 px, f32 py)
{
	const int column = tab % 6, top = tab < 6;
	creative_sprite(px + (column == 5 ? 167.0f : (f32)(column * 29)), top ? py - 28.0f : py + 132.0f, 28.0f, 32.0f, (f32)(column * 28), (tab == creative_tab ? 32.0f : 0.0f) + (top ? 0.0f : 64.0f));
}

/* GuiContainerCreative, 195 by 136 with a row of tabs above and below. The sheet is built by tools/prepare_creative_ui.py. */
static void draw_creative_screen(f32 gui_width, f32 gui_height)
{
	static LateTexture late = { .name = "creative_ui.tpl" };
	GXColor light = { 255, 255, 255, 128 }, label = { 64, 64, 64, 255 };
	const UiSlot *at = &ui_slots[ui_cursor];
	const int effect_panels = effect_count(), inventory_tab = creative_tab == CT_INVENTORY;
	f32 px = floorf(effect_panels ? 160.0f + (gui_width - 395.0f) * 0.5f : (gui_width - 195.0f) * 0.5f), py = floorf((gui_height - 136.0f) * 0.5f);
	int i;
	GXTexObj *sheet = sd_late_texture(&late, GX_NEAR);
	if (sheet) {
		gui_bind(sheet);
		for (i = 0; i < CREATIVE_TAB_COUNT; ++i)
			if (i != creative_tab) draw_creative_tab(i, px, py);
		creative_sprite(px, py, 195.0f, 136.0f, 0.0f, inventory_tab ? 264.0f : 128.0f);
		if (creative_tab == CT_SEARCH) creative_sprite(px + 80.0f, py + 4.0f, 90.0f, 12.0f, 0.0f, 400.0f);
		draw_creative_tab(creative_tab, px, py);
	} else {
		/* a card with an older set of textures: plain boxes, so that everything can still be reached */
		const GXColor panel = { 198, 198, 198, 255 }, well = { 139, 139, 139, 255 }, chosen = { 230, 230, 230, 255 };
		draw_gui_box(px, py - 28.0f, 195.0f, 192.0f, panel);
		for (i = 0; i < ui_slot_count; ++i) {
			const UiSlot *s = &ui_slots[i];
			if (s->type != UT_SEARCH) draw_gui_box(px + s->x - 1.0f, py + s->y - 1.0f, 18.0f, 18.0f, s->type == UT_TAB && s->arg == creative_tab ? chosen : well);
		}
		if (creative_tab == CT_SEARCH) draw_gui_box(px + 80.0f, py + 4.0f, 90.0f, 12.0f, (GXColor){ 0, 0, 0, 255 });
		gui_text_shadow("creative_ui.tpl is missing on the card:", 8.0f, 4.0f, (GXColor){ 255, 85, 85, 255 });
		gui_text_shadow("copy the wii-blocks folder again", 8.0f, 14.0f, (GXColor){ 255, 85, 85, 255 });
	}
	if (!inventory_tab) {
		const int last = creative_scroll_max();
		if (sheet) creative_sprite(px + 175.0f, py + 18.0f + (last ? (f32)(95 * creative_scroll / last) : 0.0f), 12.0f, 15.0f, last ? 232.0f : 244.0f, 0.0f);
		gui_text(creative_tab_name(creative_tab), px + 8.0f, py + 6.0f, label);
	}
	if (creative_tab == CT_SEARCH) gui_text_shadow(creative_search, px + 82.0f, py + 6.0f, MENU_WHITE);
	if (inventory_tab) {
		portrait_begin(px + 28.0f, py + 6.0f, px + 60.0f, py + 49.0f);
		draw_player_portrait(px + 43.0f, py + 45.0f, 20.0f, 30.0f, px + at->x + 8.0f, py + at->y + 8.0f);
		portrait_end();
	}
	for (i = 0; i < ui_slot_count; ++i) {
		const UiSlot *s = &ui_slots[i];
		if (s->type == UT_TAB) draw_item_icon(creative_tab_icon(s->arg), 0, 0, px + s->x, py + s->y);
		else draw_slot_stack(s->stack, px + s->x, py + s->y, 1);
	}
	if (effect_panels) draw_effect_panels(px - 124.0f, py);
	draw_container_hints(gui_width, gui_height);
	if (at->type == UT_SEARCH) draw_gui_box(px + 80.0f, py + 4.0f, 90.0f, 12.0f, (GXColor){ 255, 255, 255, 70 });
	else draw_gui_box(px + at->x, py + at->y, 16.0f, 16.0f, light);
	if (held_stack.count) {
		draw_slot_stack(&held_stack, px + at->x + 4.0f, py + at->y + 4.0f, 1);
	} else if (at->type == UT_TAB || at->type == UT_DESTROY) {
		const char *text = at->type == UT_TAB ? creative_tab_name(at->arg) : "Destroy Item";
		GXColor box = { 16, 0, 16, 230 }, edge = { 80, 0, 255, 140 };
		f32 w = (f32)font_text_width(text), x = fminf(px + at->x + 14.0f, gui_width - w - 6.0f), y = fmaxf(py + at->y - 12.0f, 4.0f);
		draw_gui_box(x - 3.0f, y - 3.0f, w + 6.0f, FONT_CELL + 6.0f, edge);
		draw_gui_box(x - 2.0f, y - 2.0f, w + 4.0f, FONT_CELL + 4.0f, box);
		gui_text(text, x, y, MENU_WHITE);
	} else if (at->stack->count) {
		const int from = creative_tab == CT_SEARCH && at->type == UT_LIST ? creative_tab_of(at->stack) : -1;
		tooltip_tab = from >= 0 ? creative_tab_name(from) : NULL;
		draw_item_tooltip(at->stack, px + at->x + 14.0f, py + at->y - 12.0f, gui_width);
		tooltip_tab = NULL;
	}
}

static void draw_container_screen(void)
{
	static const u16 origin[15][2] = { {0, 0}, {0, 0}, {256, 0}, {0, 256}, {256, 256}, {0, 0}, {512, 0}, {768, 0}, {512, 256}, {256, 0}, {768, 384}, {768, 467}, {0, 424} };
	GXColor dim = { 16, 16, 16, 190 }, light = { 255, 255, 255, 110 }, label = { 64, 64, 64, 255 };
	f32 gui_width = (f32)viewport_width / GUI_SCALE, gui_height = (f32)viewport_height / GUI_SCALE;
	f32 panel_h = container_kind == UI_CHEST ? 168.0f : container_kind == UI_HOPPER ? 133.0f : 166.0f;
	f32 px = floorf((gui_width - 176.0f) * 0.5f), py = floorf((gui_height - panel_h) * 0.5f);
	f32 ox = (f32)origin[container_kind][0], oy = (f32)origin[container_kind][1];
	const TileEntity *te = container_tile();
	int i, effect_panels = container_kind == UI_INVENTORY && effect_count();
	if (effect_panels) px = floorf(160.0f + (gui_width - 176.0f - 200.0f) * 0.5f); /* the inventory moves right to make room */
	gui_set_transform(0.0f, 0.0f, 0.0f, 1.0f);
	draw_gui_box(0.0f, 0.0f, gui_width, gui_height, dim);
	if (container_kind == UI_BOOK) {
		draw_book(gui_width, gui_height);
		return;
	}
	if (container_kind == UI_SIGN) {
		draw_sign_editor(gui_width, gui_height);
		return;
	}
	if (container_typing()) { /* the anvil's name or the creative search */
		GXColor field = { 40, 40, 40, 255 };
		draw_keyboard(gui_width, gui_height, field, MENU_WHITE, "B Done");
		return;
	}
	if (container_kind == UI_BEACON) {
		draw_beacon_screen(gui_width, gui_height);
		return;
	}
	if (container_kind == UI_CREATIVE) {
		draw_creative_screen(gui_width, gui_height);
		return;
	}
	gui_bind(&container_texture);
	if (container_kind == UI_CHEST) {
		gui_sprite(px, py, 176.0f, 71.0f, ox, oy, 176.0f, 71.0f, 1024.0f, 512.0f, MENU_WHITE);
		gui_sprite(px, py + 71.0f, 176.0f, 97.0f, ox, oy + 126.0f, 176.0f, 97.0f, 1024.0f, 512.0f, MENU_WHITE);
	} else if (container_kind == UI_HORSE) {
		/* the horse's top half over the inventory half of the crafting table's panel, and the armour slot's mark */
		gui_sprite(px, py, 176.0f, 83.0f, 256.0f, 168.0f, 176.0f, 83.0f, 1024.0f, 512.0f, MENU_WHITE);
		gui_sprite(px, py + 83.0f, 176.0f, 83.0f, ox, oy + 83.0f, 176.0f, 83.0f, 1024.0f, 512.0f, MENU_WHITE);
		if (mobs_horse_type(container_horse_index()) == HORSE_HORSE) gui_sprite(px + 7.0f, py + 35.0f, 18.0f, 18.0f, 432.0f, 168.0f, 18.0f, 18.0f, 1024.0f, 512.0f, MENU_WHITE);
		if (mobs_pack_slots(container_horse_index())) gui_sprite(px + 79.0f, py + 17.0f, 90.0f, 54.0f, 144.0f, 168.0f, 90.0f, 54.0f, 1024.0f, 512.0f, MENU_WHITE);
		draw_horse_portrait(px + 51.0f, py + 60.0f);
		gui_bind(&container_texture);
	} else if (container_kind == UI_TRADE) {
		int index, count, spent;
		const Offer *offer = container_offer(&index, &count, &spent);
		gui_sprite(px, py, 176.0f, 84.0f, ox, oy, 176.0f, 84.0f, 1024.0f, 512.0f, MENU_WHITE);
		gui_sprite(px, py + 84.0f, 176.0f, 82.0f, 256.0f, 84.0f, 176.0f, 82.0f, 1024.0f, 512.0f, MENU_WHITE);
		if (offer) {
			/* GuiMerchant: the buttons grey out at either end, and a spent offer is crossed out */
			gui_sprite(px + 17.0f, py + 23.0f, 12.0f, 19.0f, index > 0 ? 176.0f : 200.0f, 443.0f, 12.0f, 19.0f, 1024.0f, 512.0f, MENU_WHITE);
			gui_sprite(px + 147.0f, py + 23.0f, 12.0f, 19.0f, index < count - 1 ? 176.0f : 200.0f, 424.0f, 12.0f, 19.0f, 1024.0f, 512.0f, MENU_WHITE);
			if (spent) {
				gui_sprite(px + 83.0f, py + 21.0f, 28.0f, 21.0f, 176.0f, 464.0f, 28.0f, 21.0f, 1024.0f, 512.0f, MENU_WHITE);
				gui_sprite(px + 83.0f, py + 49.0f, 28.0f, 21.0f, 176.0f, 464.0f, 28.0f, 21.0f, 1024.0f, 512.0f, MENU_WHITE);
			}
			draw_slot_stack(&offer->buy, px + 36.0f, py + 24.0f, 1);
			if (offer->extra.count) draw_slot_stack(&offer->extra, px + 62.0f, py + 24.0f, 1);
			draw_slot_stack(&offer->sell, px + 120.0f, py + 24.0f, 1);
		}
		gui_bind(&container_texture);
	} else if (container_kind == UI_DISPENSER || container_kind == UI_HOPPER) {
		/* their own top over the inventory half of the crafting table's panel */
		f32 top = container_kind == UI_HOPPER ? 44.0f : 83.0f, from = container_kind == UI_HOPPER ? 77.0f : 83.0f;
		gui_sprite(px, py, 176.0f, top, ox, oy, 176.0f, top, 1024.0f, 512.0f, MENU_WHITE);
		gui_sprite(px, py + top, 176.0f, 166.0f - from, 256.0f, from, 176.0f, 166.0f - from, 1024.0f, 512.0f, MENU_WHITE);
	} else {
		gui_sprite(px, py, 176.0f, 166.0f, ox, oy, 176.0f, 166.0f, 1024.0f, 512.0f, MENU_WHITE);
		if (container_kind == UI_INVENTORY) {
			portrait_begin(px + 26.0f, py + 8.0f, px + 78.0f, py + 78.0f);
			draw_player_portrait(px + 51.0f, py + 75.0f, 30.0f, 50.0f, px + ui_slots[ui_cursor].x + 8.0f, py + ui_slots[ui_cursor].y + 8.0f);
			portrait_end();
			gui_bind(&container_texture);
		}
	}
	if (container_kind == UI_FURNACE && te) {
		/* flame: burn left of its total, 13 rows rising from the bottom. arrow: cook progress of 24 columns */
		int flame = te->burn_max ? (int)((f32)te->burn * 13.0f / (f32)te->burn_max + 0.999f) : 0;
		int arrow = (int)((f32)te->cook * 24.0f / 200.0f);
		if (te->burn > 0) gui_sprite(px + 56.0f, py + 36.0f + 12.0f - (f32)flame + 1.0f, 14.0f, (f32)flame + 1.0f, ox + 176.0f, oy + 12.0f - (f32)flame + 1.0f, 14.0f, (f32)flame + 1.0f, 1024.0f, 512.0f, MENU_WHITE);
		if (arrow > 0) gui_sprite(px + 79.0f, py + 34.0f, (f32)arrow + 1.0f, 16.0f, ox + 176.0f, oy + 14.0f, (f32)arrow + 1.0f, 16.0f, 1024.0f, 512.0f, MENU_WHITE);
	}
	if (container_kind == UI_ENCHANT) draw_enchant_offers(px, py, ox, oy);
	else if (container_kind == UI_ANVIL) draw_anvil_parts(px, py, ox, oy);
	else if (container_kind == UI_BREWING && te && te->cook) {
		/* GuiBrewingStand: the arrow fills down as the brew runs, and the bubbles cycle */
		static const u8 rise[7] = { 29, 24, 20, 16, 11, 6, 0 };
		int arrow = (int)(28.0f * (1.0f - (f32)te->cook / (f32)BREW_TICKS)), bubble = rise[(te->cook / 2) % 7];
		if (arrow > 0) gui_sprite(px + 97.0f, py + 16.0f, 9.0f, (f32)arrow, ox + 176.0f, oy, 9.0f, (f32)arrow, 1024.0f, 512.0f, MENU_WHITE);
		if (bubble > 0) gui_sprite(px + 65.0f, py + 43.0f - (f32)bubble, 12.0f, (f32)bubble, ox + 185.0f, oy + 29.0f - (f32)bubble, 12.0f, (f32)bubble, 1024.0f, 512.0f, MENU_WHITE);
	}
	if (container_kind == UI_ENCHANT) gui_text("Enchant", px + 12.0f, py + 5.0f, label);
	else if (container_kind == UI_ANVIL) gui_text("Repair", px + 60.0f, py + 6.0f, label);
	else if (container_kind == UI_BREWING) gui_text("Brewing Stand", px + (176.0f - (f32)font_text_width("Brewing Stand")) * 0.5f, py + 6.0f, label);
	else if (container_kind == UI_INVENTORY) gui_text("Crafting", px + 86.0f, py + 16.0f, label);
	else if (container_kind == UI_TABLE) gui_text("Crafting", px + 28.0f, py + 6.0f, label);
	else if (container_kind == UI_FURNACE) gui_text("Furnace", px + (176.0f - (f32)font_text_width("Furnace")) * 0.5f, py + 6.0f, label);
	else if (container_kind == UI_CHEST) gui_text("Chest", px + 8.0f, py + 6.0f, label);
	else if (container_kind == UI_HORSE) gui_text(mobs_horse_title(container_horse_index()), px + 8.0f, py + 6.0f, label);
	else if (container_kind == UI_TRADE) gui_text(container_trade_title(), px + (176.0f - (f32)font_text_width(container_trade_title())) * 0.5f, py + 6.0f, label);
	else if (container_kind == UI_HOPPER) gui_text("Item Hopper", px + 8.0f, py + 6.0f, label);
	else if (container_kind == UI_DISPENSER && te) {
		const char *title = block_at(te->x, te->y, te->z) == BLOCK_DROPPER ? "Dropper" : "Dispenser";
		gui_text(title, px + (176.0f - (f32)font_text_width(title)) * 0.5f, py + 6.0f, label);
	}
	if (container_kind != UI_INVENTORY) gui_text("Inventory", px + 8.0f, py + panel_h - 94.0f, label);
	/* an empty armor slot shows the outline of what goes there, from the icons beside the inventory panel */
	gui_bind(&container_texture);
	for (i = 0; i < ui_slot_count; ++i)
		if (ui_slots[i].type == UT_ARMOR && !ui_slots[i].stack->count)
			gui_sprite(px + ui_slots[i].x, py + ui_slots[i].y, 16.0f, 16.0f, 232.0f, (f32)(ui_slots[i].arg - 1) * 16.0f, 16.0f, 16.0f, 1024.0f, 512.0f, MENU_WHITE);
	for (i = 0; i < ui_slot_count; ++i) draw_slot_stack(ui_slots[i].stack, px + ui_slots[i].x, py + ui_slots[i].y, 1);
	if (effect_panels) draw_effect_panels(px - 124.0f, py);
	draw_container_hints(gui_width, gui_height);
	if (ui_slots[ui_cursor].type != UT_OPTION && ui_slots[ui_cursor].type != UT_NAME) draw_gui_box(px + ui_slots[ui_cursor].x, py + ui_slots[ui_cursor].y, 16.0f, 16.0f, light);
	if (held_stack.count) {
		draw_slot_stack(&held_stack, px + ui_slots[ui_cursor].x + 4.0f, py + ui_slots[ui_cursor].y + 4.0f, 1);
	} else if (ui_slots[ui_cursor].stack->count) {
		draw_item_tooltip(ui_slots[ui_cursor].stack, px + ui_slots[ui_cursor].x + 14.0f, py + ui_slots[ui_cursor].y - 12.0f, gui_width);
	} else if (ui_slots[ui_cursor].type == UT_ARROW) {
		/* on an arrow, what the shown offer sells can be read before paying for it */
		int index, count, spent;
		const Offer *offer = container_offer(&index, &count, &spent);
		if (offer) draw_item_tooltip(&offer->sell, px + 134.0f, py + 12.0f, gui_width);
	}
}

/* Whatever screen is open over the game. */
void draw_inventory_screen(void)
{
	if (container_kind) draw_container_screen();
}

/* Status line at the bottom of the screen; must be called between begin_gui and end_gui. */
void draw_status_message(void)
{
	GXColor shade = { 0, 0, 0, 160 };
	f32 gui_width = (f32)viewport_width / GUI_SCALE;
	f32 gui_height = (f32)viewport_height / GUI_SCALE;
	f32 width, x;
	if (!status_message || ticks_to_millisecs(diff_ticks(status_time, gettime())) >= STATUS_MS) return;
	width = (f32)font_text_width(status_message);
	x = (gui_width - width) * 0.5f;
	draw_gui_box(x - 3.0f, gui_height - 22.0f, width + 6.0f, FONT_CELL + 4.0f, shade);
	gui_text(status_message, x, gui_height - 20.0f, MENU_WHITE);
}

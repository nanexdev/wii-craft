#include "state.h"

WorldChunk *chunk_slots[CHUNK_SLOT_COUNT];

int chunk_slot_count;

u8 chunk_order[CHUNK_SLOT_COUNT];

int chunk_order_count;

u8 chunk_far[CHUNK_SLOT_COUNT];

u8 view_radius = CHUNK_RADIUS;

const u8 far_view_choice[FAR_VIEW_CHOICES] = { 0, 8, 12, 16, FAR_VIEW_MAX };

u8 far_view = 16;

f32 view_fog_end = VIEW_CLEAR(CHUNK_RADIUS);

u32 view_load_us;

u32 world_far_budget_us = WORLD_JOB_BUDGET_US;

WorldChunk *chunk_grid[CHUNK_GRID_SIDE][CHUNK_GRID_SIDE];

u8 gx_fifo[GX_FIFO_SIZE] __attribute__((aligned(32)));

GXRModeObj *video_mode;

void *framebuffers[2];

u32 framebuffer_index;

TPLFile block_texture_tpl, tint_texture_tpl, water_texture_tpl, lava_texture_tpl, sky_texture_tpl, cloud_texture_tpl;

GXTexObj block_atlas_texture, tint_texture, water_texture, lava_texture, sky_texture, cloud_texture;

TPLFile font_texture_tpl;
TPLFile xp_orb_texture_tpl, particle_texture_tpl, fire_texture_tpl, portal_texture_tpl, explosion_texture_tpl, shadow_texture_tpl, underwater_texture_tpl, glint_texture_tpl;
GXTexObj xp_orb_texture, particle_texture, fire_texture, portal_texture, explosion_texture, shadow_texture, underwater_texture, glint_texture;
s32 fire_cells[FIRE_MAX][3];
int fire_cell_count;

GXTexObj font_texture;

TPLFile destroy_stages_texture_tpl;

TPLFile hud_icons_texture_tpl, hud_widgets_texture_tpl, item_texture_tpl;

TPLFile skin_texture_tpl, container_texture_tpl;

GXTexObj destroy_stages_texture;

GXTexObj hud_icons_texture, hud_widgets_texture, item_atlas_texture;

GXTexObj skin_texture, container_texture;

u32 video_frames;

Mtx view_matrix;
Mtx world_matrix;
f32 draw_origin[3];

Mtx44 projection_matrix;

f32 player_x = PLAYER_START_X, player_y = PLAYER_EYE_HEIGHT, player_z = PLAYER_START_Z;

f32 velocity_y, yaw, pitch = -0.32f;

f32 simulation_ticks_per_frame = 1.0f / 3.0f;

int on_ground = 1;

int player_flying;
int spectator_mode;

/* Defaults: the debug overlay starts hidden, everything else matches the game as it was before the options screen. */
u8 option_on[OPT_COUNT] = {
	[OPT_DEBUG_OVERLAY] = 0, [OPT_VIEW_BOBBING] = 1, [OPT_SPRINT_FOV] = 1, [OPT_CLOUDS] = 1,
	[OPT_TARGET_OUTLINE] = 1, [OPT_BREAK_OVERLAY] = 1, [OPT_ENTITY_BOB] = 1
};

f32 view_bob_side, view_bob_dip, view_bob_roll, view_bob_tilt;
f32 view_sneak_dip;

u8 brightness_level;
int fullbright;
u8 look_speed[2] = { 100, 100 };

int sneak_toggle = 1, sneak_latched;

u32 debug_fps;

u32 debug_chunk_updates, chunk_update_count;
u32 debug_chunks_done, chunk_done_count;
u64 world_job_ticks[JOB_MESH + 1];
u32 debug_job_ms_per_sec[JOB_MESH + 1];
u32 first_chunk_count, debug_first_chunks_tenths;
u64 remesh_ticks, throughput_window_start;
u32 debug_remesh_ms_per_sec;
u32 debug_step_peak_us;
const char *debug_step_peak_stage = "NONE";

u32 debug_cpu_busy;

u32 debug_spike_us;
const char *debug_spike_name = "NONE";
u32 debug_update_us, debug_world_us, debug_render_us, debug_gpu_wait_us;
u64 update_stage_ticks[UPD_COUNT];
u32 debug_update_stage_us[UPD_COUNT], debug_update_stage_peak_us[UPD_COUNT];
u32 debug_dl_calls, debug_dl_kb;
u32 debug_sheet_chunks, debug_bands_before, debug_bands_after;
u32 debug_layer_calls[LAYER_COUNT], debug_layer_kb[LAYER_COUNT];
u32 debug_mesh_fail, debug_mesh_null;
u32 debug_gpu_pass_us[GPU_PASS_COUNT];
u32 debug_gpu_us, debug_gpu_peak_us;
u32 debug_overlay_us;
u32 debug_spike_part_us;
const char *debug_world_call_peak_stage = "NONE";
u32 debug_world_budget_us = WORLD_JOB_BUDGET_US;
u32 debug_world_call_peak_us;
u32 debug_update_peak_us, debug_world_peak_us, debug_render_peak_us, debug_gpu_wait_peak_us;

u32 fps_window_frames;

u32 frame_budget_us = 16667;

u64 fps_window_start;

int selected_block = BLOCK_GRASS;

int target_valid;

int target_x, target_y, target_z;

int place_x, place_y, place_z;

f32 overlay_half_width, overlay_half_height, overlay_scale_x, overlay_scale_y, overlay_depth;

u16 viewport_x, viewport_y, viewport_width, viewport_height;

f32 display_aspect = ASPECT_4_3;
f32 view_fov = PROJECTION_FOV;

int loaded_center_x;

int loaded_center_z;

int world_chunks_initialized;

u32 chunk_stage_serial = 1;

BlockEdit *block_edits;

u32 block_edit_count;

u32 block_edit_capacity;

int world_edits_dirty;

FluidQueue fluid_queues[FLUID_COUNT];

u32 fluid_delay_ms[FLUID_COUNT] = { WATER_FLOW_MS, LAVA_FLOW_MS };

int fluid_drop[FLUID_COUNT] = { WATER_DROP, LAVA_DROP };

const int fluid_slope_search[FLUID_COUNT] = { 4, 4 }; /* BlockDynamicLiquid looks four steps ahead for lava as for water */

f32 spawn_x = PLAYER_START_X, spawn_z = PLAYER_START_Z;

u32 world_seed;
u8 world_dimension;
char world_name[WORLD_NAME_CHARS + 1];

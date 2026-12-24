#pragma once
#include "common.h"

extern WorldChunk *chunk_slots[CHUNK_SLOT_COUNT]; /* only the first chunk_slot_count are there */
extern int chunk_slot_count;
extern u8 chunk_order[CHUNK_SLOT_COUNT]; /* slots of the loaded window, nearest first */
extern int chunk_order_count;
extern u8 chunk_far[CHUNK_SLOT_COUNT]; /* by slot: past CHUNK_RADIUS, so drawn but not simulated */
extern u8 view_radius; /* the setting, CHUNK_RADIUS to VIEW_RADIUS_MAX */
extern const u8 far_view_choice[FAR_VIEW_CHOICES];
extern u8 far_view; /* the setting: how many chunks away distant land ends, one of far_view_choice, 0 for none. See farland.h */
extern f32 view_fog_end; /* how far the world is drawn now, blocks */
/* Where fog begins. EntityRenderer.setupFog has it at three quarters of the view; a short view keeps more of itself clear. */
static inline f32 fog_start(void) { return view_fog_end * (view_fog_end <= 96.0f ? 0.875f : view_fog_end >= 192.0f ? 0.75f : 0.875f - (view_fog_end - 96.0f) * (0.125f / 96.0f)); }
extern u32 view_load_us; /* what a frame takes besides the world jobs, smoothed */
extern u32 world_far_budget_us; /* time a frame has for chunks past CHUNK_RADIUS */
extern WorldChunk *chunk_grid[CHUNK_GRID_SIDE][CHUNK_GRID_SIDE];
extern u8 gx_fifo[GX_FIFO_SIZE] __attribute__((aligned(32)));
extern GXRModeObj *video_mode;
extern void *framebuffers[2];
extern u32 framebuffer_index;
extern TPLFile block_texture_tpl, tint_texture_tpl, water_texture_tpl, lava_texture_tpl, sky_texture_tpl, cloud_texture_tpl;
extern TPLFile xp_orb_texture_tpl, particle_texture_tpl, fire_texture_tpl, portal_texture_tpl, explosion_texture_tpl, shadow_texture_tpl, underwater_texture_tpl, glint_texture_tpl;
extern GXTexObj xp_orb_texture, particle_texture, fire_texture, portal_texture, explosion_texture, shadow_texture, underwater_texture, glint_texture;
/* Cells of fire blocks the mesher has seen, drawn each frame with the animated strip. */
extern s32 fire_cells[FIRE_MAX][3];
extern int fire_cell_count;
extern GXTexObj block_atlas_texture, tint_texture, water_texture, lava_texture, sky_texture, cloud_texture;
extern TPLFile font_texture_tpl;
extern GXTexObj font_texture;
extern TPLFile destroy_stages_texture_tpl;
extern TPLFile hud_icons_texture_tpl, hud_widgets_texture_tpl, item_texture_tpl;
extern TPLFile skin_texture_tpl, container_texture_tpl;
extern GXTexObj destroy_stages_texture;
extern GXTexObj hud_icons_texture, hud_widgets_texture, item_atlas_texture;
extern GXTexObj skin_texture, container_texture;
extern u32 video_frames;
extern Mtx view_matrix;
/*
 * What the GPU gets for the world. World coordinates run into the thousands, where a float is too coarse to keep faces a few thousandths of a
 * block apart from flickering through each other. So positions go out from draw_origin, whole blocks near the camera, and world_matrix takes them
 * from there. view_matrix is the same view for work on the CPU. draw_origin is zero outside draw_world_view, where matrices take plain positions.
 */
extern Mtx world_matrix;
extern f32 draw_origin[3];
static inline void world_vertex(f32 x, f32 y, f32 z) { GX_Position3f32(x - draw_origin[0], y - draw_origin[1], z - draw_origin[2]); }
extern Mtx44 projection_matrix;
extern f32 player_x , player_y , player_z ;
extern f32 velocity_y, yaw, pitch ;
extern f32 simulation_ticks_per_frame ;
extern int on_ground ;
extern int player_flying;
extern int spectator_mode;
extern u8 option_on[OPT_COUNT];
extern f32 view_bob_side, view_bob_dip, view_bob_roll, view_bob_tilt;
extern u8 brightness_level;
extern int fullbright; /* creative only, like spectator mode it lasts until the world is left */
extern u8 look_speed[2]; /* how fast the view turns sideways and up and down, percent */

extern int sneak_toggle; /* the sneak button switches sneaking on and off instead of being held */
extern int sneak_latched; /* sneaking is switched on, only with sneak_toggle */
extern u32 debug_fps;
extern u32 debug_chunk_updates, chunk_update_count;
extern u32 debug_chunks_done, chunk_done_count;
extern u64 world_job_ticks[JOB_MESH + 1];
extern u32 debug_job_ms_per_sec[JOB_MESH + 1];
extern u32 first_chunk_count, debug_first_chunks_tenths;
extern u64 remesh_ticks, throughput_window_start;
extern u32 debug_remesh_ms_per_sec;
extern u32 debug_step_peak_us;
extern const char *debug_step_peak_stage;
extern u32 debug_cpu_busy;
extern u32 debug_spike_us; /* CPU time of the worst recent frame over one and a half budgets */
extern const char *debug_spike_name; /* the part of that frame that took longest */
extern u32 debug_update_us, debug_world_us, debug_render_us, debug_gpu_wait_us;
/* Ticks spent in each part of the update this frame, and the microseconds and the peak over the last few seconds. */
extern u64 update_stage_ticks[UPD_COUNT];
extern u32 debug_update_stage_us[UPD_COUNT], debug_update_stage_peak_us[UPD_COUNT];
extern u32 debug_dl_calls, debug_dl_kb;
extern u32 debug_sheet_chunks, debug_bands_before, debug_bands_after;
extern u32 debug_layer_calls[LAYER_COUNT], debug_layer_kb[LAYER_COUNT];
extern u32 debug_mesh_fail, debug_mesh_null;
extern u32 debug_gpu_pass_us[GPU_PASS_COUNT];
extern u32 debug_gpu_us, debug_gpu_peak_us; /* start to end of a frame on the GPU, which works beside the CPU */
extern u32 debug_spike_part_us; /* time of the part named by debug_spike_name */
extern const char *debug_world_call_peak_stage; /* the step behind debug_world_call_peak_us */
extern u32 debug_overlay_us; /* CPU time of the overlay itself, not part of debug_render_us */
extern u32 debug_world_budget_us;
extern u32 debug_world_call_peak_us;
extern u32 debug_update_peak_us, debug_world_peak_us, debug_render_peak_us, debug_gpu_wait_peak_us;
extern u32 fps_window_frames;
extern u32 frame_budget_us ;
extern u64 fps_window_start;
extern int selected_block ;
extern int target_valid;
extern int target_x, target_y, target_z;
extern int place_x, place_y, place_z;
extern f32 overlay_half_width, overlay_half_height, overlay_scale_x, overlay_scale_y, overlay_depth;
extern u16 viewport_x, viewport_y, viewport_width, viewport_height;
extern f32 display_aspect ;
extern f32 view_fov;
extern int loaded_center_x;
extern int loaded_center_z;
extern int world_chunks_initialized;
extern u32 chunk_stage_serial;
extern BlockEdit *block_edits;
extern u32 block_edit_count;
extern u32 block_edit_capacity;
extern int world_edits_dirty;
extern FluidQueue fluid_queues[FLUID_COUNT];
extern u32 fluid_delay_ms[FLUID_COUNT] ;
extern int fluid_drop[FLUID_COUNT] ;
extern const int fluid_slope_search[FLUID_COUNT] ;
extern f32 spawn_x , spawn_z ;
extern u32 world_seed;
extern u8 world_dimension; /* DIM_*: the one in memory. Only dimension.c and save.c change it. */
static inline int in_nether(void) { return world_dimension == DIM_NETHER; }
static inline int in_end(void) { return world_dimension == DIM_END; }
static inline int has_sky(void) { return world_dimension == DIM_OVERWORLD; } /* sun, sky light, weather, herds and sleep */
extern char world_name[WORLD_NAME_CHARS + 1];
extern f32 view_sneak_dip;

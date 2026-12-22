#pragma once
#include "common.h"

extern WorldChunk world_chunks[CHUNK_SLOT_COUNT];
extern WorldChunk *chunk_grid[CHUNK_GRID_SIDE][CHUNK_GRID_SIDE];
extern u8 gx_fifo[GX_FIFO_SIZE] __attribute__((aligned(32)));
extern GXRModeObj *video_mode;
extern void *framebuffers[2];
extern u32 framebuffer_index;
extern TPLFile block_texture_tpl, tint_texture_tpl, water_texture_tpl, lava_texture_tpl, sky_texture_tpl, cloud_texture_tpl;
extern TPLFile xp_orb_texture_tpl, particle_texture_tpl, fire_texture_tpl, explosion_texture_tpl, shadow_texture_tpl, underwater_texture_tpl, glint_texture_tpl, book_texture_tpl;
extern GXTexObj xp_orb_texture, particle_texture, fire_texture, explosion_texture, shadow_texture, underwater_texture, glint_texture, book_texture;
/* Cells of fire blocks the mesher has seen, drawn each frame with the animated strip. */
extern s32 fire_cells[FIRE_MAX][3];
extern int fire_cell_count;
extern GXTexObj block_atlas_texture, tint_texture, water_texture, lava_texture, sky_texture, cloud_texture;
extern TPLFile font_texture_tpl;
extern GXTexObj font_texture;
extern TPLFile destroy_stages_texture_tpl;
extern TPLFile hud_icons_texture_tpl, hud_widgets_texture_tpl, item_texture_tpl;
extern TPLFile legacy_ui_texture_tpl, skin_texture_tpl, container_texture_tpl;
extern GXTexObj destroy_stages_texture;
extern GXTexObj hud_icons_texture, hud_widgets_texture, item_atlas_texture;
extern GXTexObj legacy_ui_texture, skin_texture, container_texture;
extern u32 video_frames;
extern Mtx view_matrix;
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
extern const u32 fluid_delay_ms[FLUID_COUNT] ;
extern const int fluid_drop[FLUID_COUNT] ;
extern const int fluid_slope_search[FLUID_COUNT] ;
extern f32 spawn_x , spawn_z ;
extern u32 world_seed;
extern char world_name[WORLD_NAME_CHARS + 1];
extern TPLFile achievement_texture_tpl;
extern GXTexObj achievement_texture;
extern f32 view_sneak_dip;

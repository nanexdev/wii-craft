#include "portal.h"
#include "beacon.h"
#include "enchant_table.h"
#include "structures.h"
#include "village.h"
#include "progress.h"
#include "player_view.h"
#include "trade.h"
#include "relics.h"
#include "carts.h"
#include "achievements.h"
#include "blockticks.h"
#include "weather.h"
#include "boats.h"
#include "signs.h"
#include "spawn.h"
#include "container.h"
#include "app.h"
#include "effects.h"
#include "chest.h"
#include "blockdata.h"
#include "farming.h"
#include "redstone.h"
#include "fishing.h"
#include "blast.h"
#include "arrows.h"
#include "projectiles.h"
#include "ambience.h"
#include "chunks.h"
#include "farland.h"
#include "gameplay.h"
#include "gui.h"
#include "hand.h"
#include "input.h"
#include "items.h"
#include "lighting.h"
#include "menu.h"
#include "mobs.h"
#include "mem2.h"
#include "mesh.h"
#include "particles.h"
#include "render.h"
#include "save.h"
#include "sound.h"
#include "state.h"
#include "survival.h"
#include "world.h"
#include "world_edit.h"

static void init_video(void)
{
	video_mode = VIDEO_GetPreferredMode(NULL);
	display_aspect = CONF_GetAspectRatio() == CONF_ASPECT_16_9 ? ASPECT_16_9 : ASPECT_4_3;
	if ((video_mode->viTVMode >> 2) == VI_PAL || (video_mode->viTVMode >> 2) == VI_DEBUG_PAL) {
		simulation_ticks_per_frame = 20.0f / 50.0f;
		frame_budget_us = 20000;
	} else {
		simulation_ticks_per_frame = 20.0f / 60.0f;
		frame_budget_us = 16667;
	}
	framebuffers[0] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(video_mode));
	framebuffers[1] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(video_mode));
	/* fresh memory is noise: black until the loading screen is copied into the other buffer and shown */
	VIDEO_ClearFrameBuffer(video_mode, framebuffers[0], COLOR_BLACK);
	VIDEO_ClearFrameBuffer(video_mode, framebuffers[1], COLOR_BLACK);
	framebuffer_index = 1;
	VIDEO_Configure(video_mode);
	VIDEO_SetNextFramebuffer(framebuffers[0]);
	VIDEO_SetBlack(FALSE);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	if (video_mode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
	memset(gx_fifo, 0, sizeof(gx_fifo));
	DCFlushRange(gx_fifo, sizeof(gx_fifo));
	DCInvalidateRange(gx_fifo, sizeof(gx_fifo));
	GX_Init(gx_fifo, sizeof(gx_fifo));
	present_init();
	init_texture_cache();
	configure_game_viewport();
	GX_SetDispCopyYScale(GX_GetYScaleFactor(video_mode->efbHeight, video_mode->xfbHeight));
	GX_SetDispCopyGamma(GX_GM_1_0);
	GX_SetDispCopySrc(0, 0, video_mode->fbWidth, video_mode->efbHeight);
	GX_SetDispCopyDst(video_mode->fbWidth, video_mode->xfbHeight);
	GX_SetFieldMode(video_mode->field_rendering, (video_mode->viHeight == 2 * video_mode->xfbHeight) ? GX_ENABLE : GX_DISABLE);
	GX_SetCopyFilter(video_mode->aa, video_mode->sample_pattern, GX_TRUE, video_mode->vfilter);
	GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
	GX_SetColorUpdate(GX_TRUE);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	GX_SetCullMode(GX_CULL_NONE);
	/* the GPU's own picture is noise too, and only a copy clears it: one into the buffer that is not on screen, which is then blackened again */
	GX_SetCopyClear((GXColor){ 0, 0, 0, 255 }, 0x00ffffff);
	GX_CopyDisp(framebuffers[1], GX_TRUE);
	GX_DrawDone();
	VIDEO_ClearFrameBuffer(video_mode, framebuffers[1], COLOR_BLACK);
	GX_SetCopyClear(SKY_COLOR, 0x00ffffff);
}

/* Eye-space walk bob from 1.7.10: sway and dip move the camera, tilt and roll turn it. */
static void update_view_matrix(void)
{
	f32 cp = cosf(pitch), sp = sinf(pitch), cy = cosf(yaw), sy = sinf(yaw);
	f32 roll = view_bob_roll + player_hurt_roll();
	f32 tilt = view_bob_tilt + player_hurt_tilt();
	f32 ct = cosf(tilt), st = sinf(tilt), cr = cosf(roll), sr = sinf(roll);
	f32 fx = sy * cp, fy = sp, fz = cy * cp;
	f32 rx = -fz, rz = fx, rlen = sqrtf(rx * rx + rz * rz);
	f32 ux, uy, uz;
	int i;
	guVector dir, cam_right, cam_up, camera, target;
	rx /= rlen;
	rz /= rlen;
	ux = -rz * fy;
	uy = rz * fx - rx * fz;
	uz = rx * fy;
	dir.x = fx * ct - ux * st;
	dir.y = fy * ct - uy * st;
	dir.z = fz * ct - uz * st;
	cam_right.x = rx * cr - ux * sr;
	cam_right.y = -uy * sr;
	cam_right.z = rz * cr - uz * sr;
	cam_up.x = ux * cr + rx * sr;
	cam_up.y = uy * cr;
	cam_up.z = uz * cr + rz * sr;
	camera.x = player_x - view_bob_side * cam_right.x - view_bob_dip * cam_up.x;
	camera.y = player_y - view_sneak_dip - view_bob_side * cam_right.y - view_bob_dip * cam_up.y;
	camera.z = player_z - view_bob_side * cam_right.z - view_bob_dip * cam_up.z;
	draw_origin[0] = floorf(camera.x);
	draw_origin[1] = floorf(camera.y);
	draw_origin[2] = floorf(camera.z);
	camera.x -= draw_origin[0];
	camera.y -= draw_origin[1];
	camera.z -= draw_origin[2];
	target.x = camera.x + dir.x;
	target.y = camera.y + dir.y;
	target.z = camera.z + dir.z;
	guLookAt(world_matrix, &camera, &cam_up, &target);
	{
		f32 axis[3], stretch;
		if (portal_warp(axis, &stretch)) {
			int j;
			for (i = 0; i < 4; ++i) {
				const f32 push = (stretch - 1.0f) * (axis[0] * world_matrix[0][i] + axis[1] * world_matrix[1][i] + axis[2] * world_matrix[2][i]);
				for (j = 0; j < 3; ++j) world_matrix[j][i] += push * axis[j];
			}
		}
	}
	for (i = 0; i < 3; ++i) {
		int j;
		for (j = 0; j < 4; ++j) view_matrix[i][j] = world_matrix[i][j];
		view_matrix[i][3] -= world_matrix[i][0] * draw_origin[0] + world_matrix[i][1] * draw_origin[1] + world_matrix[i][2] * draw_origin[2];
	}
}

/* GuiGameOver does not pause: the world runs on behind it, the player's body still falling, with no input. */
static void update_behind_death_screen(void)
{
	InputState none;
	memset(&none, 0, sizeof none);
	sneak_latched = 0; /* a switched-on sneak does not outlive the player */
	update_player(&none);
	spawn_settle();
	portal_update(simulation_ticks_per_frame);
	boats_update(0.0f, 0.0f, simulation_ticks_per_frame);
	carts_update(0.0f, simulation_ticks_per_frame);
	relics_update(simulation_ticks_per_frame);
	player_view_update(simulation_ticks_per_frame);
	progress_update(simulation_ticks_per_frame);
	spawner_update(simulation_ticks_per_frame);
	structures_update();
	villages_update(simulation_ticks_per_frame);
	effects_update(simulation_ticks_per_frame);
	chest_lid_update(simulation_ticks_per_frame / 20.0f);
	tile_update(simulation_ticks_per_frame);
	beacon_update(simulation_ticks_per_frame);
	farm_update(simulation_ticks_per_frame);
	blockticks_update(simulation_ticks_per_frame);
	achievements_update(simulation_ticks_per_frame);
	redstone_update(simulation_ticks_per_frame);
	weather_update(simulation_ticks_per_frame);
	player_hurt_tick(simulation_ticks_per_frame);
	hand_update(simulation_ticks_per_frame);
	load_chunk_window();
	update_entities(simulation_ticks_per_frame);
	mobs_update(simulation_ticks_per_frame);
	arrows_update(simulation_ticks_per_frame);
	projectiles_update(simulation_ticks_per_frame);
	blast_update(simulation_ticks_per_frame);
	update_particles(simulation_ticks_per_frame);
	update_ambience(simulation_ticks_per_frame);
	jukebox_update();
	enchant_tables_update(simulation_ticks_per_frame);
	process_fluid_queues(FLUID_JOB_BUDGET_US);
	update_daylight();
}

/* A held place button uses the item again and again, as Minecraft.rightClickDelayTimer does, every four ticks; the first wait is longer, so that a slow press is still one press. */
#define USE_FIRST_WAIT 8.0f
#define USE_NEXT_WAIT 4.0f

static int use_spent; /* this press went to a mob, a boat, a cart or a frame, so holding it on places nothing behind them */

static void repeat_use(InputState *input)
{
	static f32 wait;
	if ((input->pressed & IN_PLACE) || !(input->held & IN_PLACE)) {
		wait = USE_FIRST_WAIT;
		use_spent = 0;
	} else if ((wait -= simulation_ticks_per_frame) <= 0.0f) {
		wait = USE_NEXT_WAIT;
		input->pressed |= IN_USE_AGAIN;
	}
	if (use_spent) input->held &= ~IN_PLACE;
}

/* Nothing can be drawn without the SD textures, so the message goes straight to the framebuffer. */
static void report_missing_assets(void)
{
	console_init(framebuffers[0], 20, 20, video_mode->fbWidth, video_mode->xfbHeight, video_mode->fbWidth * VI_DISPLAY_PIX_SZ);
	printf("Wii Blocks needs its textures from the SD card.\n");
	printf("Copy build/sd/wii-blocks to the SD card root.\n");
	while (1) VIDEO_WaitVSync();
}

void draw_world_view(void)
{
	camera_begin();
	update_view_matrix();
	GX_LoadPosMtxImm(world_matrix, GX_PNMTX0);
	GX_SetCurrentMtx(GX_PNMTX0);
	update_eye_fluid();
	GX_SetCopyClear(frame_in_lava ? LAVA_FOG_COLOR : frame_underwater ? frame_water_fog_color : frame_sky_color, 0x00ffffff);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	configure_game_viewport();
	GX_LoadProjectionMtx(projection_matrix, GX_PERSPECTIVE);
	render_world();
	if (option_on[OPT_TARGET_OUTLINE] && !player_sleeping()) draw_target_outline();
	if (option_on[OPT_BREAK_OVERLAY]) draw_break_overlay();
	draw_entities();
	arrows_draw();
	boats_draw();
	carts_draw();
	relics_draw();
	beacon_draw();
	enchant_tables_draw();
	spawner_draw();
	player_view_draw();
	signs_draw();
	projectiles_draw();
	fishing_draw();
	draw_particles();
	weather_draw();
	draw_origin[0] = draw_origin[1] = draw_origin[2] = 0.0f;
	camera_end();
}

/*
 * MEM2 is shared by the pool and the C heap: when MEM1 is used up, sbrk goes on at the bottom of the MEM2 arena. The pool therefore takes
 * its part out of the arena. What stays is for the C heap, and for the libogc parts that take memory from the top of the arena.
 */
#define HEAP_MEM2_BYTES (12u * 1024u * 1024u)

static void init_mem2(void)
{
	u8 *low = SYS_GetArena2Lo(), *high = SYS_GetArena2Hi();
	size_t total = (size_t)(high - low), pool = total > 2 * HEAP_MEM2_BYTES ? total - HEAP_MEM2_BYTES : total / 2;
	pool &= ~(size_t)31;
	SYS_SetArena2Lo(low + pool);
	mem2_init(low, pool);
}

int main(void)
{
	VIDEO_Init();
	/* what the loader left on screen lies in memory this program is about to use */
	VIDEO_SetBlack(TRUE);
	VIDEO_Flush();
	WPAD_Init();
	PAD_Init();
	init_video();
	init_mem2();
	sd_ready = fatInitDefault();
	if (!sd_ready || !load_block_textures() || !mobs_load_textures()) report_missing_assets();
	guPerspective(projection_matrix, PROJECTION_FOV, display_aspect, PROJECTION_NEAR, PROJECTION_FAR);
	GX_LoadProjectionMtx(projection_matrix, GX_PERSPECTIVE);
	show_loading_screen("Loading...", 0);
	if (sd_ready) mkdir(WORLD_DIRECTORY, 0777);
	if (sd_ready) load_options();
	update_light_curve();
	sound_init();
	fps_window_start = gettime();
	day_epoch = gettime();
	set_screen(UI_TITLE);
	while (1) {
		u64 frame_start = gettime();
		u64 frame_end, update_start, world_start, render_start, wait_start, gpu_done, flip_done;
		InputState input;
		++video_frames;
		WPAD_ScanPads();
		PAD_ScanPads();
		read_input(&input);
		sound_update(ui_screen == UI_GAME && world_load_urgent());
		/* GuiSleepMP: in bed there is nothing to do but leave it */
		if (ui_screen == UI_GAME && player_sleeping()) {
			if (input.pressed & (IN_SELECT | IN_JUMP | IN_BACK | IN_INVENTORY | IN_PAUSE)) leave_bed();
			memset(&input, 0, sizeof input);
		}
		if (ui_screen == UI_GAME && (input.pressed & IN_PAUSE)) {
			open_pause_menu();
			input.pressed &= ~IN_PAUSE;
		}
		if (ui_screen != UI_GAME) {
			if (ui_screen == UI_DEATH || ui_screen == UI_DEATH_QUIT) update_behind_death_screen();
			run_menu_frame(&input);
			if (ui_screen != UI_GAME) present_frame();
			continue;
		}
		/* the inventory button also closes a screen, but not from under someone typing */
		if ((input.pressed & IN_INVENTORY) && !(inventory_open && container_typing())) {
			if (inventory_open) close_inventory();
			else {
				/* on a tamed horse the button opens the horse's screen, as E does */
				if (!mobs_open_mount()) open_inventory();
				input.pressed &= ~IN_QUICK; /* the press that opened the screen does nothing in it */
			}
		}
		if (inventory_open) {
			handle_inventory_input(&input);
			/* Movement, mining and placing pause while the inventory is open. */
			input.held = 0;
			input.pressed = 0;
			input.forward = 0.0f;
			input.strafe = 0.0f;
			input.yaw_rate = 0.0f;
			input.pitch_rate = 0.0f;
		}
		update_player(&input);
		spawn_settle();
		portal_update(simulation_ticks_per_frame);
		boats_update(input.forward, input.strafe, simulation_ticks_per_frame);
		if (input.pressed & IN_VIEW) view_cycle();
		carts_update(input.forward, simulation_ticks_per_frame);
		relics_update(simulation_ticks_per_frame);
		player_view_update(simulation_ticks_per_frame);
		progress_update(simulation_ticks_per_frame);
		spawner_update(simulation_ticks_per_frame);
		structures_update();
		villages_update(simulation_ticks_per_frame);
		update_view_fov();
		update_sleep(simulation_ticks_per_frame);
		update_survival(simulation_ticks_per_frame / 20.0f);
		effects_update(simulation_ticks_per_frame);
		chest_lid_update(simulation_ticks_per_frame / 20.0f);
		tile_update(simulation_ticks_per_frame);
		beacon_update(simulation_ticks_per_frame);
		farm_update(simulation_ticks_per_frame);
		blockticks_update(simulation_ticks_per_frame);
		achievements_update(simulation_ticks_per_frame);
		redstone_update(simulation_ticks_per_frame);
		weather_update(simulation_ticks_per_frame);
		player_hurt_tick(simulation_ticks_per_frame);
		load_chunk_window();
		update_target();
		update_blocking(input.held);
		/* while the sword is up, the attack button does nothing */
		if (player_blocking()) {
			input.pressed &= ~IN_DESTROY;
			input.held &= ~IN_DESTROY;
		}
		repeat_use(&input);
		if (!inventory_open && ((input.pressed | input.held) & IN_DESTROY) && mobs_in_view()) {
			/* A mob in front owns the dig button, so holding it never starts on the block behind. */
			if (input.pressed & IN_DESTROY) {
				mobs_attack_view();
				hand_swing();
			}
			interact_with_target(input.pressed & ~IN_DESTROY, input.held & ~IN_DESTROY, simulation_ticks_per_frame / 20.0f);
		} else if (!inventory_open && ((input.pressed | input.held) & IN_DESTROY) && boats_in_view()) {
			if (input.pressed & IN_DESTROY) {
				boats_attack_view();
				hand_swing();
			}
			interact_with_target(input.pressed & ~IN_DESTROY, input.held & ~IN_DESTROY, simulation_ticks_per_frame / 20.0f);
		} else if (!inventory_open && ((input.pressed | input.held) & IN_DESTROY) && carts_in_view()) {
			if (input.pressed & IN_DESTROY) {
				carts_attack_view();
				hand_swing();
			}
			interact_with_target(input.pressed & ~IN_DESTROY, input.held & ~IN_DESTROY, simulation_ticks_per_frame / 20.0f);
		} else if (!inventory_open && (input.pressed & IN_DESTROY) && relics_in_view()) {
			relics_attack_view();
			hand_swing();
			interact_with_target(input.pressed & ~IN_DESTROY, input.held & ~IN_DESTROY, simulation_ticks_per_frame / 20.0f);
		} else if (!inventory_open && (input.pressed & IN_PLACE) && relics_use_view()) {
			hand_swing();
			use_spent = 1;
			interact_with_target(input.pressed & ~IN_PLACE, input.held & ~IN_PLACE, simulation_ticks_per_frame / 20.0f);
		} else if (!inventory_open && ((input.pressed & IN_PLACE) || ((input.pressed & IN_USE_AGAIN) && mobs_use_repeats())) && mobs_use_view()) {
			hand_swing();
			use_spent = 1;
			interact_with_target(input.pressed & ~(IN_PLACE | IN_USE_AGAIN), input.held & ~IN_PLACE, simulation_ticks_per_frame / 20.0f);
		} else if (!inventory_open && (input.pressed & IN_PLACE) && boats_use_view()) {
			hand_swing();
			use_spent = 1;
			interact_with_target(input.pressed & ~(IN_PLACE | IN_USE_AGAIN), input.held & ~IN_PLACE, simulation_ticks_per_frame / 20.0f);
		} else if (!inventory_open && (input.pressed & IN_PLACE) && carts_use_view()) {
			hand_swing();
			use_spent = 1;
			interact_with_target(input.pressed & ~(IN_PLACE | IN_USE_AGAIN), input.held & ~IN_PLACE, simulation_ticks_per_frame / 20.0f);
		} else {
			interact_with_target(input.pressed, input.held, simulation_ticks_per_frame / 20.0f);
		}
		hand_update(simulation_ticks_per_frame);
		update_start = gettime();
		TIME_UPDATE(UPD_ENTITIES, update_entities(simulation_ticks_per_frame));
		TIME_UPDATE(UPD_MOBS, mobs_update(simulation_ticks_per_frame));
		TIME_UPDATE(UPD_SHOTS, bow_update(input.pressed, input.held, simulation_ticks_per_frame); arrows_update(simulation_ticks_per_frame); projectiles_update(simulation_ticks_per_frame); fishing_update(simulation_ticks_per_frame); blast_update(simulation_ticks_per_frame));
		TIME_UPDATE(UPD_PARTICLES, update_particles(simulation_ticks_per_frame));
		TIME_UPDATE(UPD_AMBIENCE, update_ambience(simulation_ticks_per_frame));
		TIME_UPDATE(UPD_FLUID, process_fluid_queues(debug_cpu_busy > 100 ? FLUID_JOB_BUDGET_US / 3 : debug_cpu_busy > 85 ? FLUID_JOB_BUDGET_US * 2 / 3 : FLUID_JOB_BUDGET_US));
		world_start = gettime();
		far_land_update();
		if (debug_world_budget_us) {
			/* distant land has a share of its own of what is kept for the chunks further out, so that neither waits for the other, and then what those leave */
			const u32 room = world_far_budget_us;
			u32 spent = room < WORLD_JOB_FAR_LEAST_US ? 0 : far_land_work(room / 4u > FAR_LAND_SHARE_US ? room / 4u : FAR_LAND_SHARE_US);
			world_far_budget_us = room > spent ? room - spent : 0;
			process_world_jobs(debug_world_budget_us > spent + WORLD_JOB_KEEPALIVE_US ? debug_world_budget_us - spent : WORLD_JOB_KEEPALIVE_US);
			spent = (u32)ticks_to_microsecs(diff_ticks(world_start, gettime()));
			if (room >= WORLD_JOB_FAR_LEAST_US && spent + FAR_LAND_SHARE_US < room) far_land_work(room - spent);
			world_far_budget_us = room;
		}
		/*
		 * Render is issued now, while the GPU may still be finishing the previous frame's copy. Only the display
		 * step below waits for that copy, so CPU and GPU work overlap.
		 */
		render_start = gettime();
		view_update(simulation_ticks_per_frame);
		update_daylight();
		draw_world_view();
		debug_overlay_us = 0;
		if (option_on[OPT_DEBUG_OVERLAY]) {
			u64 overlay_start = gettime();
			draw_debug_overlay();
			debug_overlay_us = (u32)ticks_to_microsecs(diff_ticks(overlay_start, gettime()));
		}
		draw_first_person_view(!inventory_open);
		mark_gpu_pass(GPU_PASS_POST);
		if (spectator_mode && inventory_open) close_inventory(); /* entering spectator mode closes an open menu */
		begin_gui();
		if (inventory_open) draw_inventory_screen();
		else draw_hud();
		if (!spectator_mode) draw_status_message();
		draw_achievement_toast();
		end_gui();
		mark_gpu_pass(GPU_PASS_GUI);
		wait_start = gettime();
		present_wait_frame();
		gpu_done = gettime();
		present_show();
		flip_done = gettime();
		present_submit();
		frame_end = gettime();
		update_debug_stats(frame_start, update_start, world_start, render_start, wait_start, gpu_done, flip_done, frame_end);
	}
	return 0;
}

/*
 * Drives the game's own code without its main loop. See README.md.
 *
 *   hash  SEED X Z   loads the world round X, Z, hashes blocks, light, caves and every display list, edits the world,
 *                    hashes again, then hashes what a set of views sends to the GPU. The clock is fixed, so two builds
 *                    must print the same lines.
 *   bench SEED X Z   plays frames on the modelled clock: standing, turning, flying, digging, water, mobs.
 */
#include "../../source/common.h"
#include "../../source/blast.h"
#include "../../source/blocks.h"
#include "../../source/ambience.h"
#include "../../source/arrows.h"
#include "../../source/boats.h"
#include "../../source/blockdata.h"
#include "../../source/chunks.h"
#include "../../source/app.h"
#include "../../source/caves.h"
#include "../../source/effects.h"
#include "../../source/farming.h"
#include "../../source/gameplay.h"
#include "../../source/gui.h"
#include "../../source/hand.h"
#include "../../source/items.h"
#include "../../source/lighting.h"
#include "../../source/mem2.h"
#include "../../source/menu.h"
#include "../../source/mesh.h"
#include "../../source/mobs.h"
#include "../../source/particles.h"
#include "../../source/projectiles.h"
#include "../../source/render.h"
#include "../../source/save.h"
#include "../../source/spawn.h"
#include "../../source/state.h"
#include "../../source/survival.h"
#include "../../source/weather.h"
#include "../../source/world.h"
#include "../../source/world_edit.h"
#include "stub.h"
extern void *sbrk(ptrdiff_t n);

void harness_sd_root(const char *path);
extern int harness_fixed_clock;
extern u64 harness_clock;
extern u32 harness_list_calls, harness_list_bytes;

enum { R_LOAD = 1, R_FRAME, R_UPDATE, R_WORLD, R_RENDER, R_ENTITIES, R_MOBS, R_SHOTS, R_PARTICLES, R_AMBIENCE, R_FLUID, R_MISC, R_PLAYER, R_HUD };
static const char *const region_name[] = { "", "load", "frame", "update", "WORLD", "RENDER", "entities", "mobs", "shots", "particles", "ambience", "fluid", "misc", "player", "hud" };

static u64 fnv(u64 h, const void *p, u32 n)
{
	const u8 *b = p;
	while (n--) h = (h ^ *b++) * 1099511628211ull;
	return h;
}
#define FNV0 1469598103934665603ull

static void show(const char *name, u64 h) { printf("%-28s %08x%08x\n", name, (unsigned)(h >> 32), (unsigned)h); fflush(stdout); }

static void stream_reset(void) { MAGIC_REG(0x28) = 1; }
static void stream_show(const char *name)
{
	volatile u32 out[3];
	MAGIC_REG(0x2C) = (u32)out;
	__asm__ volatile("" : : : "memory");
	printf("%-28s %08x%08x bytes %u\n", name, (unsigned)out[0], (unsigned)out[1], (unsigned)out[2]);
	fflush(stdout);
}

static void game_init(void)
{
	video_mode = VIDEO_GetPreferredMode(NULL);
	display_aspect = ASPECT_4_3;
	simulation_ticks_per_frame = 20.0f / 60.0f;
	frame_budget_us = 16667;
	present_init();
	mem2_init(SYS_GetArena2Lo(), (size_t)((char *)SYS_GetArena2Hi() - (char *)SYS_GetArena2Lo()));
	sd_ready = 1;
	if (!load_block_textures() || !mobs_load_textures()) { printf("textures missing: run make first\n"); exit(2); }
	guPerspective(projection_matrix, PROJECTION_FOV, display_aspect, PROJECTION_NEAR, PROJECTION_FAR);
	update_light_curve();
	fps_window_start = gettime();
	day_epoch = gettime();
}

static void enter_world(u32 seed, f32 x, f32 z, int mode)
{
	reset_world_state();
	world_seed = seed;
	world_settings.game_mode = (u8)mode;
	world_settings.difficulty = DIFFICULTY_NORMAL;
	reset_survival_state();
	strcpy(world_name, "Harness");
	yaw = 0.0f;
	pitch = -0.32f;
	selected_block = BLOCK_GRASS;
	spawn_x = x;
	spawn_z = z;
	world_active = 1;
	player_x = x;
	player_z = z;
	player_y = 80.0f;
	load_chunk_window();
}

static void world_hash(const char *tag)
{
	u64 blocks = FNV0, light = FNV0, caves = FNV0, bounds = FNV0, lists[LAYER_COUNT];
	char name[64];
	int cx, cz, layer, group, slice, band;
	for (layer = 0; layer < LAYER_COUNT; ++layer) lists[layer] = FNV0;
	for (cx = loaded_center_x - CHUNK_RADIUS; cx <= loaded_center_x + CHUNK_RADIUS; ++cx)
		for (cz = loaded_center_z - CHUNK_RADIUS; cz <= loaded_center_z + CHUNK_RADIUS; ++cz) {
			WorldChunk *chunk = find_slot(cx, cz);
			if (!chunk) continue;
			blocks = fnv(blocks, chunk->blocks, sizeof chunk->blocks);
			light = fnv(light, chunk->light, sizeof chunk->light);
			caves = fnv(caves, chunk->cave_conn, sizeof chunk->cave_conn);
			caves = fnv(caves, chunk->wall_top, sizeof chunk->wall_top);
			caves = fnv(caves, &chunk->sheet_top, 1);
			bounds = fnv(bounds, chunk->slice_y_lo, sizeof chunk->slice_y_lo);
			bounds = fnv(bounds, chunk->slice_y_hi, sizeof chunk->slice_y_hi);
			for (layer = 0; layer < LAYER_COUNT; ++layer)
				for (group = 0; group < (mesh_is_cube_layer(layer) ? MESH_GROUP_COUNT : 1); ++group)
					for (slice = 0; slice < CHUNK_SIZE; ++slice) {
						const SliceMesh *m = &chunk->slice_mesh[mesh_list(layer, group)][slice];
						for (band = 0; band < CAVE_BANDS; ++band) {
#ifdef SLICE_MESH_PACKED
							u32 start = m->band_at[band] * MESH_UNIT, size = m->list ? m->band_at[band + 1] * MESH_UNIT - start : 0;
#else
							u32 start = m->band_start[band], size = m->list ? m->band_size[band] : 0;
#endif
							lists[layer] = fnv(lists[layer], &size, 4);
#ifdef MESH_BAND_PIECES
							(void)start;
							if (size) lists[layer] = fnv(lists[layer], mesh_band_piece(chunk, mesh_list(layer, group), slice, band), size);
#else
							if (size) lists[layer] = fnv(lists[layer], (u8 *)m->list + start, size);
#endif
						}
					}
		}
	snprintf(name, sizeof name, "%s blocks", tag); show(name, blocks);
	snprintf(name, sizeof name, "%s light", tag); show(name, light);
	snprintf(name, sizeof name, "%s caves", tag); show(name, caves);
	snprintf(name, sizeof name, "%s bounds", tag); show(name, bounds);
	for (layer = 0; layer < LAYER_COUNT; ++layer) { snprintf(name, sizeof name, "%s lists %d", tag, layer); show(name, lists[layer]); }
}

static void advance(u32 ms) { harness_clock += millisecs_to_ticks((u64)ms); }

static void settle_fluid(int rounds)
{
	while (rounds--) {
		advance(300);
		process_fluid_queues(1000000);
	}
}

static int ground(int x, int z) { return (int)surface_height_at(x, z); }

static void hash_views(const char *tag)
{
	static const f32 views[][4] = { { 0, 2, 0.3f, -0.2f }, { 0, 2, 2.1f, 0.4f }, { 0, 25, 4.0f, -0.9f }, { 0, -30, 1.0f, 0.0f }, { 20, 8, 5.5f, -0.35f }, { -25, 40, 3.1f, -1.4f } };
	char name[64];
	u32 i;
	for (i = 0; i < sizeof views / sizeof views[0]; ++i) {
		f32 x = player_x, y = player_y, z = player_z;
		player_x += views[i][0];
		player_y = surface_height_at((int)floorf(player_x), (int)floorf(player_z)) + views[i][1];
		yaw = views[i][2];
		pitch = views[i][3];
		++video_frames;
		advance(1700);
		stream_reset();
		update_daylight();
		draw_world_view();
		snprintf(name, sizeof name, "%s view %u", tag, (unsigned)i);
		stream_show(name);
		player_x = x; player_y = y; player_z = z;
	}
	present_wait_gpu();
}

static u32 rng = 12345;
static int rnd(int n) { rng = rng * 1103515245u + 12345u; return (int)((rng >> 16) % (u32)n); }

static void run_hash(u32 seed, f32 x, f32 z)
{
	int i, px = (int)floorf(x), pz = (int)floorf(z);
	harness_fixed_clock = 1;
	harness_clock = 1ull << 32;
	day_epoch = harness_clock;
	enter_world(seed, x, z, GAME_MODE_CREATIVE);
	while (process_world_jobs(0)) {}
	settle_fluid(4);
	while (process_world_jobs(0)) {}
	world_hash("loaded");
	player_y = surface_height_at(px, pz) + 2.0f;
	for (i = 0; i < 6; ++i) mobs_spawn_egg((int[]){ MOB_PIG, MOB_ZOMBIE, MOB_CREEPER, MOB_SHEEP, MOB_SPIDER, MOB_CHICKEN }[i], x + 3 + i, (f32)ground(px + 3 + i, pz + 4), z + 4);
	hash_views("loaded");
	/* edits: every block id once, random digging, water, lava and light */
	for (i = 1; i < 236; ++i) {
		int bx = px - 24 + i % 48, bz = pz - 12 + (i / 48) * 5;
		set_block(bx, ground(bx, bz), bz, (u8)i);
	}
	for (i = 0; i < 400; ++i) {
		int bx = px - 30 + rnd(60), bz = pz - 30 + rnd(60), top = ground(bx, bz), by = top - rnd(12);
		if (by < 1) by = 1;
		set_block(bx, by, bz, i % 7 == 0 ? BLOCK_GLOWSTONE : i % 31 == 0 ? BLOCK_WATER_SOURCE : i % 53 == 0 ? BLOCK_LAVA_SOURCE : BLOCK_AIR);
	}
	settle_fluid(40);
	while (process_world_jobs(0)) {}
	world_hash("edited");
	hash_views("edited");
	/* cross chunk borders, so unloading, seams and arenas in the other order are covered */
	for (i = 0; i < 20; ++i) { player_x += 2.3f; player_z += 1.3f; load_chunk_window(); settle_fluid(1); while (process_world_jobs(0)) {} drain_retired_lists(); }
	world_hash("moved");
	hash_views("moved");
	{
		u64 hm = FNV0, he = FNV0, hp = FNV0, ht = FNV0;
		int k, tnt_y = 0, ox = (int)floorf(player_x), oz = (int)floorf(player_z);
		world_settings.game_mode = GAME_MODE_SURVIVAL;
		reset_survival_state();
		player_y = surface_height_at(ox, oz) + 1.62f;
		for (i = 0; i < 24; ++i) mobs_spawn_egg((int[]){ MOB_PIG, MOB_ZOMBIE, MOB_CREEPER, MOB_SHEEP, MOB_SPIDER, MOB_CHICKEN, MOB_SKELETON, MOB_COW }[i % 8], ox - 12.5f + rnd(25), (f32)ground(ox, oz) + 1.0f, oz - 12.5f + rnd(25));
		for (i = 0; i < 60; ++i) spawn_entity_item(ox - 6 + rnd(12) + 0.5f, player_y + 3, oz - 6 + rnd(12) + 0.5f, 1 + i % 8, 1);
		for (i = 0; i < 8; ++i) spawn_entity_xp(player_x + 5, player_y + 2, player_z + i, 3);
		{ int gy = ground(ox + 9, oz); for (i = 0; i < 15; ++i) set_block(ox + 9 + i % 5, gy + i / 5 % 3, oz + 2, BLOCK_TNT); tnt_y = gy; printf("tnt set %d at %d %d %d\n", block_at(ox + 9, gy, oz + 2) == BLOCK_TNT, ox + 9, gy, oz + 2); }
		for (i = 0; i < 420; ++i) {
			health = 20.0f;
			if (i == 200) explosion(ox + 9.5f, tnt_y + 0.5f, oz + 0.5f, 4.0f);
			advance(16);
			update_entities(1.0f / 3.0f); mobs_update(1.0f / 3.0f); update_particles(1.0f / 3.0f); arrows_update(1.0f / 3.0f); projectiles_update(1.0f / 3.0f); blast_update(1.0f / 3.0f); update_ambience(1.0f / 3.0f); farm_update(1.0f / 3.0f);
			process_fluid_queues(1000000);
			if (i % 5) continue;
			for (k = 0; k < MOB_MAX; ++k) if (mobs[k].active) { hm = fnv(hm, &mobs[k].x, 12); hm = fnv(hm, &mobs[k].yaw, 4); }
			for (k = 0; k < ENTITY_MAX; ++k) if (entities[k].active) he = fnv(he, &entities[k].x, 28);
			for (k = 0; k < PARTICLE_MAX; ++k) if (particles[k].active) hp = fnv(hp, &particles[k].x, 12);
			for (k = 0; k < TNT_MAX; ++k) if (primed_tnts[k].active) ht = fnv(ht, &primed_tnts[k].x, 12);
			if (i == 215 || i == 100) hash_views("action");
		}
		show("mobs", hm); show("entities", he); show("particles", hp); show("tnt", ht);
	}
	while (process_world_jobs(0)) {}
	world_hash("blast");
	hash_views("blast");
	printf("edits %u mesh_fail %u mesh_null %u pool %u\n", (unsigned)block_edit_count, (unsigned)debug_mesh_fail, (unsigned)debug_mesh_null, (unsigned)mem2_pool_used());
}

#define REGION(id, code) do { REGION_BEGIN(id); code; REGION_END(id); } while (0)

/* One frame as app.c runs it, without input handling. */
static void frame(void)
{
	u64 frame_start = gettime(), update_start, world_start, render_start, wait_start, end;
	InputState none;
	f32 t = simulation_ticks_per_frame;
	++video_frames;
	REGION_BEGIN(R_FRAME);
	REGION_BEGIN(R_UPDATE);
	memset(&none, 0, sizeof none);
	REGION(R_PLAYER, update_player(&none); update_view_fov());
	REGION(R_MISC, update_survival(t / 20.0f); effects_update(t); tile_update(t); farm_update(t); weather_update(t));
	load_chunk_window();
	update_target();
	hand_update(t);
	update_start = gettime();
	REGION(R_ENTITIES, update_entities(t));
	REGION(R_MOBS, mobs_update(t));
	REGION(R_SHOTS, arrows_update(t); projectiles_update(t); blast_update(t));
	REGION(R_PARTICLES, update_particles(t));
	REGION(R_AMBIENCE, update_ambience(t));
	REGION(R_FLUID, process_fluid_queues(FLUID_JOB_BUDGET_US));
	REGION_END(R_UPDATE);
	world_start = gettime();
	REGION(R_WORLD, if (debug_world_budget_us) process_world_jobs(debug_world_budget_us));
	render_start = gettime();
	REGION(R_RENDER, update_daylight(); draw_world_view());
	REGION(R_HUD, begin_gui(); draw_hud(); end_gui());
	wait_start = gettime();
	drain_retired_lists();
	end = gettime();
	REGION_END(R_FRAME);
	update_debug_stats(frame_start, update_start, world_start, render_start, wait_start, wait_start, wait_start, end);
	/* idle to the next vsync */
	{
		u32 used = (u32)ticks_to_microsecs(gettime() - frame_start);
		if (used < 16667) CHARGE((16667 - used) * 729);
	}
}

static void stats_reset(void) { harness_list_calls = harness_list_bytes = 0; MAGIC_REG(0x30) = 1; }
static void stats_show(const char *name)
{
	u32 i, frames = 1;
	printf("== %s\n", name);
	for (i = R_LOAD; i <= R_HUD; ++i) {
		volatile u32 q[4] = { i };
		MAGIC_REG(0x34) = (u32)q;
		__asm__ volatile("" : : : "memory");
		if (i == R_FRAME && q[3]) frames = q[3];
		if (q[3]) printf("  %-10s avg %6u us  peak %6u us  n %u\n", region_name[i], (unsigned)(q[1] / q[3]), (unsigned)q[2], (unsigned)q[3]);
	}
	printf("  lists/frame %u  KB/frame %u\n", (unsigned)(harness_list_calls / frames), (unsigned)(harness_list_bytes / frames / 1024));
	fflush(stdout);
}

static void run_bench(u32 seed, f32 x, f32 z, int only)
{
	int i, px = (int)floorf(x), pz = (int)floorf(z);
	spectator_mode = 0;
	enter_world(seed, x, z, GAME_MODE_CREATIVE);
	player_flying = 1;
	if (only == 8) {
		/* the 13 chunks nearest the player, all stages */
		MAGIC_REG(0x38) = 1;
		stats_reset();
		REGION(R_LOAD, load_world_near(4));
		stats_show("load near chunks");
		return;
	}
	while (process_world_jobs(0)) drain_retired_lists();
	MAGIC_REG(0x38) = 1;
	player_y = surface_height_at(px, pz) + 3.0f;
	debug_world_budget_us = 3000;
	for (i = 0; i < 30; ++i) frame();
	if (only < 0 || only == 0) { stats_reset(); for (i = 0; i < 60; ++i) frame(); stats_show("stand"); }
	if (only < 0 || only == 1) { stats_reset(); for (i = 0; i < 120; ++i) { yaw += 0.0523f; frame(); } stats_show("turn"); }
	if (only < 0 || only == 2) { stats_reset(); for (i = 0; i < 240; ++i) { yaw = 0.6f; player_x += 0.13f; player_z += 0.17f; player_y = surface_height_at((int)player_x, (int)player_z) + 6.0f; frame(); } stats_show("fly 50 blocks"); }
	if (only >= 0 && only <= 2) return;
	if (only == 10) {
		/* a well built world: 200,000 edits, almost all of them far from the chunks that load */
		MAGIC_REG(0x38) = 0;
		for (i = 0; i < 200000; ++i) record_block_edit(px + 400 + i % 500, 40 + i / 250000, pz + i / 500, BLOCK_STONE);
		MAGIC_REG(0x38) = 1;
		stats_reset(); for (i = 0; i < 240; ++i) { yaw = 0.6f; player_x += 0.13f; player_z += 0.17f; player_y = surface_height_at((int)player_x, (int)player_z) + 6.0f; frame(); } stats_show("fly 50 blocks, 200000 edits");
		return;
	}
	if (only < 0) for (i = 0; i < 300; ++i) frame();
	px = (int)floorf(player_x); pz = (int)floorf(player_z);
	if (only < 0 || only == 3) { stats_reset(); for (i = 0; i < 240; ++i) { if (i % 15 == 0) { int bx = px - 4 + rnd(9), bz = pz - 4 + rnd(9); set_block(bx, ground(bx, bz) - 1, bz, BLOCK_AIR); } frame(); } stats_show("dig 4 a second"); }
	if (only < 0 || only == 4) {
		for (i = 0; i < 6; ++i) set_block(px + 4 + i * 2, ground(px + 4 + i * 2, pz) + 3, pz + 5, BLOCK_WATER_SOURCE);
		stats_reset(); for (i = 0; i < 240; ++i) frame(); stats_show("water spreading");
	}
	if (only == 11) {
		/* water still spreading when the edit list fills up: the queue has to run dry, not repeat the same cells for ever */
		MAGIC_REG(0x38) = 0;
		for (i = 0; i < 6; ++i) set_block(px + 4 + i * 2, ground(px + 4 + i * 2, pz) + 3, pz + 5, BLOCK_WATER_SOURCE);
		for (i = 0; i < 60; ++i) frame();
		for (i = 0; record_block_edit(px + 400 + i % 500, 40, pz + i / 500, BLOCK_STONE); ++i) {} /* stops at the limit, or earlier without memory for a longer list */
		printf("list full at %u edits\n", (unsigned)block_edit_count);
		for (i = 0; i < 300; ++i) frame();
		MAGIC_REG(0x38) = 1;
		stats_reset(); for (i = 0; i < 120; ++i) frame(); stats_show("edit list full");
		printf("still queued: water %u lava %u\n", (unsigned)fluid_queues[FLUID_WATER].count, (unsigned)fluid_queues[FLUID_LAVA].count);
		return;
	}
	if (only < 0 || only == 5) {
		static const u8 kinds[] = { MOB_ZOMBIE, MOB_SKELETON, MOB_CREEPER, MOB_SPIDER, MOB_PIG, MOB_COW, MOB_SHEEP, MOB_CHICKEN };
		world_settings.game_mode = GAME_MODE_SURVIVAL;
		reset_survival_state();
		player_flying = 0;
		for (i = 0; i < 20; ++i) { int bx = px - 12 + rnd(25), bz = pz - 12 + rnd(25); mobs_spawn_egg(kinds[i % 8], bx + 0.5f, (f32)ground(bx, bz), bz + 0.5f); }
		stats_reset(); for (i = 0; i < 240; ++i) { health = 20.0f; frame(); } stats_show("20 mobs");
	}
	if (only == 9) {
		/* more TNT than there are slots for lit TNT: builds before the fix overran the stack here */
		int gy = ground(px + 9, pz), seen = 0;
		for (i = 0; i < 90; ++i) set_block(px + 9 + i % 6, gy + i / 6 % 5, pz - 1 + i / 30, BLOCK_TNT);
		stats_reset();
		explosion(px + 8.0f, gy + 1.5f, pz + 0.5f, 4.0f);
		for (i = 0; i < 400; ++i) { health = 20.0f; frame(); }
		stats_show("90 TNT");
		for (i = 0; i < 90; ++i) seen += block_at(px + 9 + i % 6, gy + i / 6 % 5, pz - 1 + i / 30) == BLOCK_TNT;
		printf("TNT left %d\n", seen);
	}
	if (only == 12) {
		/* every kind of mob, grown and young, alive, hurt and dying, seen from all sides */
		int k;
		world_settings.game_mode = GAME_MODE_SURVIVAL;
		reset_survival_state();
		for (k = 0; k < MOB_COUNT; ++k) {
			f32 mx = px + 0.5f + 9.0f * cosf(k * 0.7f), mz = pz + 0.5f + 9.0f * sinf(k * 0.7f);
			mobs_spawn_egg(k, mx, (f32)ground((int)floorf(mx), (int)floorf(mz)) + 1.0f, mz);
			if (k < MOB_CHICKEN + 1) mobs_spawn_baby(k, mx + 1.0f, (f32)ground((int)floorf(mx), (int)floorf(mz)) + 1.0f, mz);
		}
		stats_reset();
		for (i = 0; i < 240; ++i) {
			health = 20.0f;
			yaw += 0.1f;
			for (k = 0; k < MOB_MAX; ++k) if (mobs[k].active && i == 150) { mobs[k].dying = 1; mobs[k].hurt_time = 10.0f; mobs[k].burn = 40.0f; }
			frame();
		}
		stats_show("every kind of mob");
	}
	if (only < 0 || only == 6) {
		for (i = 0; i < 200; ++i) spawn_entity_item(player_x - 8 + rnd(16), player_y + 2, player_z - 8 + rnd(16), 1 + i % 60, 1);
		stats_reset(); for (i = 0; i < 180; ++i) { health = 20.0f; frame(); } stats_show("200 dropped items");
	}
	if (only < 0 || only == 7) {
		stats_reset();
		explosion(player_x + 7, (f32)ground((int)player_x + 7, (int)player_z) - 1, player_z, 4.0f);
		for (i = 0; i < 180; ++i) { health = 20.0f; frame(); }
		stats_show("explosion");
	}
	printf("pool %u KB  heap %u KB  mesh_fail %u mesh_null %u\n", (unsigned)(mem2_pool_used() / 1024), (unsigned)(((u32)sbrk(0) - 0x80004000u) / 1024), (unsigned)debug_mesh_fail, (unsigned)debug_mesh_null);
}

#define EXPECT(what, ok) do { int good = (ok); printf("%s %s\n", good ? "ok  " : "FAIL", what); failed += !good; } while (0)

static u64 save_state_hash(void)
{
	u64 h = FNV0;
	u32 i;
	for (i = 0; i < block_edit_count; ++i) { h = fnv(h, &block_edits[i].x, 8); h = fnv(h, &block_edits[i].y, 2); h = fnv(h, &(u8){ bdata_get(block_edits[i].x, block_edits[i].y, block_edits[i].z) }, 1); }
	h = fnv(h, inventory, sizeof(ItemStack) * INVENTORY_SLOTS);
	return fnv(h, &player_x, 4);
}

static int copy_file(const char *from, const char *to, long bytes)
{
	static u8 buffer[65536];
	FILE *in = fopen(from, "rb"), *out = fopen(to, "wb");
	size_t n;
	if (!in || !out) return 0;
	while (bytes && (n = fread(buffer, 1, bytes > 0 && bytes < (long)sizeof buffer ? (size_t)bytes : sizeof buffer, in)) > 0) { fwrite(buffer, 1, n, out); if (bytes > 0) bytes -= (long)n; }
	fclose(in);
	return fclose(out) == 0;
}

/* Save files: a round trip, saves cut off at each step, a damaged file. FULL = the file size limit is set, so the write itself fails. Writes worlds, so test_save.sh gives it its own SD folder. */
static int run_save(u32 seed, f32 x, f32 z, int full)
{
	char path[64], fresh[64], old[64], spare[64];
	int failed = 0, i;
	u64 want;
	sprintf(path, "sd:/wii-blocks/world_%08x.wbw", (unsigned)seed);
	sprintf(fresh, "sd:/wii-blocks/world_%08x.new", (unsigned)seed);
	sprintf(old, "sd:/wii-blocks/world_%08x.old", (unsigned)seed);
	sprintf(spare, "sd:/wii-blocks/spare");
	sd_ready = 1;
	harness_fixed_clock = 1;
	harness_clock = 1ull << 32;
	if (full) {
		EXPECT("load before the card is full", load_world(seed));
		want = save_state_hash();
		for (i = 0; i < 40000; ++i) record_block_edit(i % 200, 90, i / 200, BLOCK_STONE);
		EXPECT("a save that does not fit reports failure", !save_world());
		EXPECT("and leaves no partial file", fopen(fresh, "rb") == NULL);
		EXPECT("the previous save still loads", load_world(seed) && save_state_hash() == want);
		return failed;
	}
	enter_world(seed, x, z, GAME_MODE_CREATIVE);
	world_active = 1;
	for (i = 0; i < 3000; ++i) set_block((int)x - 20 + rnd(40), 50 + rnd(40), (int)z - 20 + rnd(40), (u8)(1 + rnd(200)));
	for (i = 0; i < 6000; ++i) bdata_set(i, 5, 7, 3);
	for (i = 0; i < 6000; ++i) bdata_set(i, 5, 7, 0);
	inventory[3].item = BLOCK_STONE; inventory[3].count = 17;
	want = save_state_hash();
	EXPECT("first save", save_world());
	EXPECT("round trip", load_world(seed) && save_state_hash() == want);
	EXPECT("save over an existing world", save_world());
	EXPECT("no leftovers", !fopen(fresh, "rb") && !fopen(old, "rb"));
	EXPECT("round trip again", load_world(seed) && save_state_hash() == want);
	copy_file(path, spare, -1);
	copy_file(spare, fresh, 1000);
	EXPECT("cut while writing", load_world(seed) && save_state_hash() == want);
	remove(fresh); rename(path, old); copy_file(spare, fresh, -1);
	EXPECT("cut between the renames", load_world(seed) && save_state_hash() == want && !fopen(old, "rb") && !fopen(fresh, "rb"));
	rename(path, old);
	EXPECT("only the old file left", load_world(seed) && save_state_hash() == want);
	copy_file(path, old, -1);
	EXPECT("cut before the old file was removed", load_world(seed) && save_world() && !fopen(old, "rb"));
	{
		static u8 raw[2 * 1024 * 1024];
		FILE *file = fopen(path, "rb");
		size_t n = fread(raw, 1, sizeof raw, file);
		const u32 nan = 0x7FC00000u;
		u32 count = block_edit_count;
		WorldFileHeader *header = (WorldFileHeader *)raw;
		BlockEdit *edits = (BlockEdit *)(raw + sizeof *header + sizeof(WorldSettings));
		fclose(file);
		memcpy(&header->player_x, &nan, 4);
		memcpy(&header->yaw, &nan, 4);
		edits[0].y = 200;
		edits[1].block = 255;
		file = fopen(path, "wb");
		fwrite(raw, 1, n, file);
		fclose(file);
		EXPECT("a damaged file loads without its bad edits", load_world(seed) && block_edit_count == count - 2);
		EXPECT("and the player stands somewhere", player_x == player_x && yaw == yaw && player_y > 0.0f);
	}
	copy_file(spare, path, -1);
	EXPECT("delete", (copy_file(spare, old, -1), delete_world(seed)) && !load_world(seed));
	copy_file(spare, path, -1);
	remove(spare);
	return failed;
}

/* Loads the saved world SEED and lists the mobs after 60 s of play on a fixed clock. LATE frames pass before any chunk is ready, which stands in for slower loading. */
static int run_mobs(u32 seed, int late)
{
	int i, k;
	sd_ready = 1;
	harness_fixed_clock = 1;
	harness_clock = 1ull << 32;
	if (!load_world(seed)) { printf("no such world\n"); return 1; }
	for (i = 0; i < 3600; ++i) {
		if (i >= late) while (process_world_jobs(0)) drain_retired_lists();
		advance(16);
		mobs_update(1.0f / 3.0f);
		if (i % 900 == 899) {
			int n = 0;
			u64 h = FNV0;
			for (k = 0; k < MOB_MAX; ++k) if (mobs[k].active) { ++n; h = fnv(h, &mobs[k].x, 12); h = fnv(h, &mobs[k].kind, sizeof mobs[k].kind); }
			printf("frame %d mobs %d %08x\n", i + 1, n, (unsigned)h);
		}
	}
	return 0;
}

int harness_main(int argc, char **argv)
{
	u32 seed;
	f32 x, z;
	setvbuf(stdout, NULL, _IOLBF, 1024);
	if (argc < 6) { printf("usage: harness SDROOT hash|bench SEED X Z [scenario]\n"); return 1; }
	harness_sd_root(argv[1]);
	seed = (u32)strtoul(argv[3], NULL, 0);
	x = (f32)atoi(argv[4]) + 0.5f;
	z = (f32)atoi(argv[5]) + 0.5f;
	game_init();
	if (!strcmp(argv[2], "hash")) run_hash(seed, x, z);
	else if (!strcmp(argv[2], "mobs")) return run_mobs(seed, argc > 6 ? atoi(argv[6]) : 0);
	else if (!strcmp(argv[2], "save")) return run_save(seed, x, z, argc > 6);
	else run_bench(seed, x, z, argc > 6 ? atoi(argv[6]) : -1);
	return 0;
}

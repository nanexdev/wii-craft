#include "structures.h"
#include "progress.h"
#include "player_view.h"
#include "spawn.h"
#include "menu.h"
#include "end_draw.h"
#include "mobs.h"
#include "keyboard.h"
#include "app.h"
#include "hand.h"
#include "container.h"
#include "gameplay.h"
#include "gui.h"
#include "items.h"
#include "creative.h"
#include "lighting.h"
#include "mesh.h"
#include "save.h"
#include "sound.h"
#include "state.h"
#include "survival.h"
#include "world.h"
#include "worldgen.h"
#include "mem2.h"
#include "sd_assets.h"

int ui_screen = UI_GAME;

MenuSlot menu_slots[MENU_MAX_SLOTS];

int menu_slot_count;

int menu_sel_row = -1;

int menu_sel_col;

f32 menu_width, menu_height;

int world_scroll;

int world_selection;

static u32 create_seed;
/* The create screen: what is typed, which page is up, and the field the keyboard is filling. */
static char create_name[WORLD_NAME_CHARS + 1], seed_text[WORLD_NAME_CHARS + 1];
static int create_more;
static char *typing;

/* Hidden on the create screen: the + button (Y on the GameCube pad) shows a biome preset row. Each seed was found by scanning
 * the generator for one biome over the area around the origin, where spawn is chosen. */
static const struct { u32 seed; Biome biome; } biome_presets[] = {
	{ 41u, BIOME_PLAINS }, { 70u, BIOME_SUNFLOWER_PLAINS }, { 280u, BIOME_DESERT }, { 2213u, BIOME_DESERT_HILLS },
	{ 112u, BIOME_FOREST }, { 768u, BIOME_FOREST_HILLS }, { 135u, BIOME_FLOWER_FOREST }, { 136u, BIOME_BIRCH_FOREST },
	{ 1454u, BIOME_BIRCH_FOREST_HILLS }, { 44u, BIOME_ROOFED_FOREST }, { 331u, BIOME_TAIGA }, { 1187u, BIOME_TAIGA_HILLS },
	{ 926u, BIOME_COLD_TAIGA }, { 20684u, BIOME_COLD_TAIGA_HILLS }, { 530u, BIOME_MEGA_TAIGA }, { 93u, BIOME_MEGA_TAIGA_HILLS },
	{ 9u, BIOME_SWAMPLAND }, { 71u, BIOME_JUNGLE }, { 1184u, BIOME_JUNGLE_HILLS }, { 5482u, BIOME_JUNGLE_EDGE },
	{ 313u, BIOME_SAVANNA }, { 1774u, BIOME_SAVANNA_PLATEAU }, { 1500u, BIOME_MESA }, { 616u, BIOME_MESA_PLATEAU_F },
	{ 732u, BIOME_MESA_PLATEAU }, { 241u, BIOME_EXTREME_HILLS }, { 541u, BIOME_EXTREME_HILLS_PLUS }, { 42u, BIOME_ICE_PLAINS },
	{ 1189u, BIOME_ICE_PLAINS_SPIKES }, { 3669u, BIOME_ICE_MOUNTAINS }, { 9260u, BIOME_MUSHROOM_ISLAND },
};

#define BIOME_PRESET_COUNT ((int)(sizeof(biome_presets) / sizeof(biome_presets[0])))

static int biome_presets_open;

static int biome_preset_index;

static u64 pause_started;

static int delete_armed;

static u32 delete_armed_seed;

SavedWorld saved_worlds[MAX_SAVED_WORLDS];

int saved_world_count;

WorldSettings world_settings;

int sd_ready;

int world_active;

const char *status_message;

u64 status_time;

static int menu_assets_loaded;

static void *menu_copies[MENU_ASSET_COUNT];

static TPLFile logo_tpl, widgets_tpl, panorama_tpl, options_tpl, controls_wii_tpl, controls_gc_tpl;

GXTexObj logo_texture, widgets_texture, panorama_texture, options_texture, controls_wii_texture, controls_gc_texture;

/* Controls tab: 0 for the Wii Remote, 1 for the GameCube pad. */
int controls_tab;

static int controls_return = UI_TITLE;
static int options_return = UI_TITLE;

static const char *const option_names[OPT_COUNT] = {
	"Debug Overlay", "View Bobbing", "Sprint FOV", "Clouds", "Target Outline", "Break Overlay", "Item Bobbing"
};

static const char *const sound_category_names[SOUND_CATEGORY_COUNT] = {
	"Master", "Music", "Records", "Weather", "Blocks", "Hostile Entities", "Neutral Entities", "Players", "Ambient"
};

/* Menu art is read from the SD card while a menu is open and freed once a world is running. */

static void menu_assets_release(void)
{
	int i;
	for (i = 0; i < MENU_ASSET_COUNT; ++i) {
		mem2_free(menu_copies[i]);
		menu_copies[i] = NULL;
	}
	menu_assets_loaded = 0;
}

static void menu_assets_acquire(void)
{
	if (menu_assets_loaded) return;
	if (!sd_asset_open_tpl(&logo_tpl, "menu_logo.tpl", &menu_copies[0]) ||
		!sd_asset_open_tpl(&widgets_tpl, "menu_widgets.tpl", &menu_copies[1]) ||
		!sd_asset_open_tpl(&panorama_tpl, "menu_panorama.tpl", &menu_copies[2]) ||
		!sd_asset_open_tpl(&options_tpl, "menu_options.tpl", &menu_copies[3]) ||
		!sd_asset_open_tpl(&controls_wii_tpl, "menu_controls_wii.tpl", &menu_copies[4]) ||
		!sd_asset_open_tpl(&controls_gc_tpl, "menu_controls_gc.tpl", &menu_copies[5]) ||
		TPL_GetTexture(&logo_tpl, 0, &logo_texture) < 0 ||
		TPL_GetTexture(&widgets_tpl, 0, &widgets_texture) < 0 ||
		TPL_GetTexture(&panorama_tpl, 0, &panorama_texture) < 0 ||
		TPL_GetTexture(&options_tpl, 0, &options_texture) < 0 ||
		TPL_GetTexture(&controls_wii_tpl, 0, &controls_wii_texture) < 0 ||
		TPL_GetTexture(&controls_gc_tpl, 0, &controls_gc_texture) < 0) {
		menu_assets_release();
		show_status("Menu art could not be loaded");
		return;
	}
	GX_InitTexObjFilterMode(&logo_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&logo_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&widgets_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&widgets_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&panorama_texture, GX_LINEAR, GX_LINEAR);
	GX_InitTexObjWrapMode(&panorama_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&options_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&options_texture, GX_REPEAT, GX_REPEAT);
	GX_InitTexObjFilterMode(&controls_wii_texture, GX_LINEAR, GX_LINEAR);
	GX_InitTexObjWrapMode(&controls_wii_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&controls_gc_texture, GX_LINEAR, GX_LINEAR);
	GX_InitTexObjWrapMode(&controls_gc_texture, GX_CLAMP, GX_CLAMP);
	menu_assets_loaded = 1;
}

/* Switches screen. Menu art is held only while a menu is showing. */
void set_screen(int screen)
{
	ui_screen = screen;
	menu_sel_row = -1;
	menu_sel_col = 0;
	/* Menu music plays while no world is loaded. In-game music plays while a world is loaded, including its pause menu. */
	if (world_active) music_play_game(survival_active);
	else music_play_menu();
	if (screen == UI_GAME) {
		throughput_window_start = gettime();
		first_chunk_count = 0;
		debug_first_chunks_tenths = 0;
		menu_assets_release();
	}
	else menu_assets_acquire();
}

#define WORLD_LOAD_TIMEOUT_MS 15000 /* longest the loading screen waits for the chunks near the player */

/* Loading screen over the dirt background. with_progress adds a bar for the meshed share of the loaded chunks. */
void show_loading_screen(const char *text, int with_progress)
{
	int slot, valid = 0, ready = 0;
	f32 cx, cy;
	configure_game_viewport();
	menu_width = (f32)viewport_width / GUI_SCALE;
	menu_height = (f32)viewport_height / GUI_SCALE;
	menu_assets_acquire();
	cx = menu_width * 0.5f;
	cy = menu_height * 0.5f;
	GX_SetCopyClear(SKY_COLOR, 0x00ffffff);
	begin_gui();
	if (menu_assets_loaded) draw_dirt_background();
	gui_text_centered(text, cx, cy - 16.0f, MENU_WHITE);
	if (with_progress) {
		for (slot = 0; slot < chunk_slot_count; ++slot) {
			if (!chunk_slots[slot]->valid) continue;
			++valid;
			ready += chunk_slots[slot]->mesh_ready;
		}
		draw_loading_bar(cx, cy, 120.0f, valid ? (f32)ready / (f32)valid : 0.0f);
	}
	end_gui();
	present_frame();
}

/* Keeps the loading screen up until the chunks near the player have meshes, or the time limit passes. */
void wait_for_world_chunks(const char *text)
{
	u64 started;
	structures_prepare();
	if (in_end()) {
		end_draw_load();
		mobs_dragon_load();
	}
	started = gettime();
	while (world_load_urgent() && ticks_to_millisecs(diff_ticks(started, gettime())) < WORLD_LOAD_TIMEOUT_MS) {
		process_world_jobs(WORLD_JOB_URGENT_MAX_US);
		sound_update(1);
		show_loading_screen(text, 1);
	}
}

/* Enters a world with the given seed and settings, then switches to the game screen. */
static void start_world(u32 seed, WorldSettings settings)
{
	show_loading_screen("Creating world...", 0);
	reset_world_state();
	world_seed = seed;
	world_settings = settings;
	reset_survival_state();
	structures_prepare();
	strcpy(world_name, create_name[0] ? create_name : "New World");
	yaw = 0.0f;
	pitch = -0.32f;
	selected_block = BLOCK_GRASS;
	choose_spawn();
	world_active = 1;
	spawn_at_world("Creating world...");
	wait_for_world_chunks("Creating world...");
	set_screen(UI_GAME);
}

static void play_saved_world(int index)
{
	if (index < 0 || index >= saved_world_count) {
		show_status("No world selected");
		return;
	}
	show_loading_screen("Loading world...", 0);
	if (!load_world(saved_worlds[index].seed)) show_status("Could not load world");
	else {
		wait_for_world_chunks("Loading world...");
		/* a world left from the death screen opens on it again */
		if (survival_active && health <= 0.0f) show_death_screen(0);
		else set_screen(UI_GAME);
	}
}

static void create_world_now(void)
{
	int i;
	for (i = 0; i < saved_world_count; ++i)
		if (saved_worlds[i].seed == create_seed) {
			show_status("A world with this seed already exists");
			return;
		}
	start_world(create_seed, world_settings);
}

/* GuiCreateWorld: a whole number is the seed itself, any other text is hashed as a Java string, and nothing or 0 rolls one. */
static u32 seed_from_text(const char *text)
{
	const char *c = text[0] == '-' ? text + 1 : text;
	u64 number = 0;
	u32 hash = 0;
	int digits = *c != 0;
	for (; *c; ++c) {
		if (*c < '0' || *c > '9') digits = 0;
		else number = number * 10u + (u64)(*c - '0');
	}
	if (digits) {
		if (text[0] == '-') number = 0u - number;
		return (u32)number ? (u32)number : make_world_seed();
	}
	if (!text[0]) return make_world_seed();
	for (c = text; *c; ++c) hash = hash * 31u + (u8)*c;
	return hash;
}

/* Steps the preset choice and puts its seed in the seed field. */
static void select_biome_preset(int step)
{
	biome_preset_index = (biome_preset_index + step + BIOME_PRESET_COUNT) % BIOME_PRESET_COUNT;
	snprintf(seed_text, sizeof seed_text, "%d", (int)biome_presets[biome_preset_index].seed);
}

/* Starts a world on the chosen preset seed. */
static void start_biome_preset(void)
{
	create_seed = biome_presets[biome_preset_index].seed;
	world_settings.reserved[0] = 1; /* start in the biome, not by the spawn rules */
	create_world_now();
}

/* Saves the current world, unloads it, and returns to the title menu. A save that fails keeps the world, so the player can free some space and try again. Choosing it a second time leaves without saving. */
static void leave_world(void)
{
	static u32 warned_seed;
	static int warned;
	stat_add(STAT_QUIT, 1);
	if (!sd_ready) show_status("No SD card: world not saved");
	else if (!save_world() && !(warned && warned_seed == world_seed)) {
		warned = 1;
		warned_seed = world_seed;
		show_status("Could not save! Quit again to lose changes");
		return;
	}
	warned = 0;
	reset_world_state();
	world_active = 0;
	set_screen(UI_TITLE);
}

void save_from_game(void)
{
	if (!sd_ready) show_status("No SD card");
	else if (save_world()) show_status("World saved");
	else show_status("Could not save world");
}

/* The world is kept in RAM while paused but not updated or drawn. */
void open_pause_menu(void)
{
	pause_started = gettime();
	set_screen(UI_PAUSE);
}

/* Adds the paused time to the day clock, so pausing does not skip ahead in the day cycle. */
static void resume_game(void)
{
	day_epoch += gettime() - pause_started;
	set_screen(UI_GAME);
}

/* First press arms the delete button for the highlighted world; a second press on the same world deletes it. */
static void delete_selected_world(void)
{
	SavedWorld *world;
	if (world_selection < 0 || world_selection >= saved_world_count) {
		show_status("No world selected");
		return;
	}
	world = &saved_worlds[world_selection];
	if (!delete_armed || delete_armed_seed != world->seed) {
		delete_armed = 1;
		delete_armed_seed = world->seed;
		show_status("Press Delete again to confirm");
		return;
	}
	delete_armed = 0;
	if (delete_world(world->seed)) show_status("World deleted");
	else show_status("Could not delete world");
	scan_saved_worlds();
	if (world_scroll > 0 && world_scroll + WORLD_VISIBLE_ROWS > saved_world_count)
		world_scroll = saved_world_count > WORLD_VISIBLE_ROWS ? saved_world_count - WORLD_VISIBLE_ROWS : 0;
}

static void open_select_world(void)
{
	scan_saved_worlds();
	delete_armed = 0;
	world_selection = 0;
	world_scroll = 0;
	set_screen(UI_SELECT_WORLD);
}

static void open_create_world(void)
{
	strcpy(create_name, "New World");
	seed_text[0] = 0;
	create_more = 0;
	typing = NULL;
	biome_presets_open = 0;
	world_settings.game_mode = GAME_MODE_SURVIVAL;
	world_settings.difficulty = DIFFICULTY_NORMAL;
	world_settings.reserved[0] = 0;
	world_settings.reserved[1] = 0;
	set_screen(UI_CREATE_WORLD);
}

#define DEATH_BUTTON_DELAY_MS 1000 /* GuiGameOver enables its buttons after 20 ticks */
static u64 death_since;
static u32 death_score;

/* The screen that holds the game after a death, until the player chooses to come back or to leave. */
void show_death_screen(u32 score)
{
	death_score = score;
	death_since = gettime();
	set_screen(UI_DEATH);
}

/* Index of the first slot in row order that is closest to from_x on the given row. */
static int menu_closest_on_row(int row, f32 from_x)
{
	int i, best = -1;
	f32 best_distance = 0.0f;
	for (i = 0; i < menu_slot_count; ++i) {
		f32 distance;
		if (menu_slots[i].row != row || menu_slots[i].kind == SLOT_DISABLED) continue;
		distance = fabsf(menu_slots[i].x + menu_slots[i].w * 0.5f - from_x);
		if (best < 0 || distance < best_distance) {
			best = i;
			best_distance = distance;
		}
	}
	return best;
}

/* Nearest row in direction dr. Wraps to the far end when no row is left that way. */
static int menu_find_row(int from_row, int dr)
{
	int i, pass, found = 0, target = 0;
	for (pass = 0; pass < 2 && !found; ++pass)
		for (i = 0; i < menu_slot_count; ++i) {
			int row = menu_slots[i].row;
			if (menu_slots[i].kind == SLOT_DISABLED) continue;
			if (pass == 0 && (dr > 0 ? row <= from_row : row >= from_row)) continue;
			if (!found || (dr > 0 ? row < target : row > target)) {
				target = row;
				found = 1;
			}
		}
	return target;
}

/* Next slot along the row in direction dc. Wraps at the ends. Returns -1 when the row has no other slot. */
static int menu_step_col(int cur, int dc)
{
	int i, best = -1, wrap = -1;
	const MenuSlot *from = &menu_slots[cur];
	for (i = 0; i < menu_slot_count; ++i) {
		int col;
		if (i == cur || menu_slots[i].row != from->row || menu_slots[i].kind == SLOT_DISABLED) continue;
		col = menu_slots[i].col;
		if (dc > 0) {
			if (col > from->col && (best < 0 || col < menu_slots[best].col)) best = i;
			if (wrap < 0 || col < menu_slots[wrap].col) wrap = i;
		} else {
			if (col < from->col && (best < 0 || col > menu_slots[best].col)) best = i;
			if (wrap < 0 || col > menu_slots[wrap].col) wrap = i;
		}
	}
	return best >= 0 ? best : wrap;
}

/* Moves the highlighted world inside a list. Returns 0 at either end so focus can leave the list. */
static int list_step(int dr)
{
	int next = world_selection + dr;
	if (next < 0 || next >= saved_world_count) return 0;
	world_selection = next;
	ensure_world_visible();
	return 1;
}

static void menu_move(int dr, int dc)
{
	int cur, target = -1;
	if (!menu_slot_count) return;
	cur = menu_current_index();
	if (dr) {
		if (menu_slots[cur].kind == SLOT_LIST && list_step(dr)) return;
		target = menu_closest_on_row(menu_find_row(menu_slots[cur].row, dr),
			menu_slots[cur].x + menu_slots[cur].w * 0.5f);
	} else if (dc) {
		target = menu_step_col(cur, dc);
	}
	if (target >= 0) {
		menu_sel_row = menu_slots[target].row;
		menu_sel_col = menu_slots[target].col;
	}
}

/* Leaves the options screen and writes the toggles to the SD card. */
static void close_options(void)
{
	set_screen(options_return);
	if (sd_ready && !save_options()) show_status("Could not save options");
}

static void close_sound_options(void)
{
	set_screen(UI_OPTIONS);
	if (sd_ready && !save_options()) show_status("Could not save options");
}

static void menu_back(void)
{
	switch (ui_screen) {
	case UI_SELECT_WORLD:
		set_screen(UI_TITLE);
		break;
	case UI_CREATE_WORLD:
		if (create_more) create_more = 0;
		else set_screen(UI_SELECT_WORLD);
		break;
	case UI_PAUSE:
		resume_game();
		break;
	case UI_CONTROLS:
		set_screen(controls_return);
		break;
	case UI_OPTIONS:
		close_options();
		break;
	case UI_SOUND_OPTIONS:
	case UI_CAMERA_OPTIONS:
		close_sound_options();
		break;
	case UI_DEATH_QUIT:
		set_screen(UI_DEATH);
		break;
	case UI_ACHIEVEMENTS:
	case UI_STATS:
		set_screen(UI_PAUSE);
		break;
	default:
		break;
	}
}

static void menu_activate(const MenuSlot *slot, int direction)
{
	sound_play_click();
	switch (slot->action) {
	case ACT_SINGLEPLAYER:
		open_select_world();
		break;
	case ACT_UNAVAILABLE:
		show_status("Not available yet");
		break;
	case ACT_QUIT:
		sound_shutdown();
		exit(0);
		break;
	case ACT_PLAY_WORLD:
		play_saved_world(slot->value);
		break;
	case ACT_OPEN_CREATE:
		open_create_world();
		break;
	case ACT_TO_TITLE:
		set_screen(UI_TITLE);
		break;
	case ACT_TO_SELECT:
		set_screen(UI_SELECT_WORLD);
		break;
	case ACT_OPEN_CONTROLS:
		controls_return = ui_screen;
		set_screen(UI_CONTROLS);
		break;
	case ACT_CONTROLS_TAB:
		controls_tab = slot->value;
		break;
	case ACT_CONTROLS_DONE:
		set_screen(controls_return);
		break;
	case ACT_OPEN_OPTIONS:
		options_return = ui_screen;
		set_screen(UI_OPTIONS);
		break;
	case ACT_OPEN_SOUND_OPTIONS:
		set_screen(UI_SOUND_OPTIONS);
		break;
	case ACT_OPTION_TOGGLE:
		option_on[slot->value] ^= 1;
		break;
	case ACT_OPEN_ACHIEVEMENTS:
		set_screen(UI_ACHIEVEMENTS);
		break;
	case ACT_OPEN_STATS:
		stats_scroll = 0;
		set_screen(UI_STATS);
		break;
	case ACT_VIEW_CYCLE:
		view_cycle();
		break;
	case ACT_SNEAK_TOGGLE:
		sneak_toggle = !sneak_toggle;
		sneak_latched = 0;
		break;
	case ACT_SPECTATOR_TOGGLE:
		set_spectator_mode(!spectator_mode);
		break;
	case ACT_FULLBRIGHT_TOGGLE:
		fullbright = !fullbright;
		update_light_curve();
		mark_all_loaded_dirty();
		break;
	case ACT_BRIGHTNESS:
		brightness_level = (brightness_level + 1) % BRIGHTNESS_LEVELS;
		update_light_curve();
		mark_all_loaded_dirty();
		break;
	case ACT_OPTIONS_DONE:
		close_options();
		break;
	case ACT_OPEN_CAMERA_OPTIONS:
		set_screen(UI_CAMERA_OPTIONS);
		break;
	case ACT_LOOK_SPEED: {
		int speed = look_speed[slot->value] + direction * LOOK_SPEED_STEP;
		look_speed[slot->value] = (u8)(speed < LOOK_SPEED_MIN ? LOOK_SPEED_MIN : speed > LOOK_SPEED_MAX ? LOOK_SPEED_MAX : speed);
		break;
	}
	case ACT_VIEW_DISTANCE:
		/* round and round; load_chunk_window sees the change when the game goes on */
		view_radius = (u8)(CHUNK_RADIUS + (view_radius - CHUNK_RADIUS + direction + VIEW_RADIUS_MAX - CHUNK_RADIUS + 1) % (VIEW_RADIUS_MAX - CHUNK_RADIUS + 1));
		break;
	case ACT_DISTANT_LAND: {
		int i = FAR_VIEW_CHOICES - 1;
		while (i > 0 && far_view_choice[i] != far_view) --i;
		far_view = far_view_choice[(i + direction + FAR_VIEW_CHOICES) % FAR_VIEW_CHOICES];
		break;
	}
	case ACT_SOUND_VOLUME: {
		int volume = sound_get_category_volume((SoundCategory)slot->value) + direction * 10;
		if (volume < 0) volume = 0;
		if (volume > 100) volume = 100;
		sound_set_category_volume((SoundCategory)slot->value, (u8)volume);
		break;
	}
	case ACT_SOUND_OPTIONS_DONE:
		close_sound_options();
		break;
	case ACT_DELETE_WORLD:
		delete_selected_world();
		break;
	case ACT_NAME_FIELD:
		typing = create_name;
		keyboard_open(create_name, 1, sizeof create_name, WORLD_NAME_CHARS, 190);
		break;
	case ACT_SEED_FIELD:
		typing = seed_text;
		keyboard_open(seed_text, 1, sizeof seed_text, 20, 190);
		break;
	case ACT_MORE_OPTIONS:
		create_more = !create_more;
		menu_sel_row = -1;
		menu_sel_col = 0;
		break;
	case ACT_BIOME_PRESET:
		select_biome_preset(direction);
		break;
	case ACT_GAME_MODE:
		world_settings.game_mode = world_settings.game_mode == GAME_MODE_SURVIVAL ? GAME_MODE_CREATIVE : GAME_MODE_SURVIVAL;
		break;
	case ACT_DIFFICULTY:
		world_settings.difficulty = (u8)((world_settings.difficulty + direction + DIFFICULTY_COUNT) % DIFFICULTY_COUNT);
		survival_peaceful = world_settings.difficulty == DIFFICULTY_PEACEFUL;
		break;
	case ACT_CREATE_NOW:
		world_settings.reserved[0] = 0;
		create_seed = seed_from_text(seed_text);
		create_world_now();
		break;
	case ACT_RESUME:
		resume_game();
		break;
	case ACT_SAVE_GAME:
		save_from_game();
		break;
	case ACT_SAVE_QUIT:
	case ACT_DEATH_QUIT:
		leave_world();
		break;
	case ACT_RESPAWN:
		player_revive();
		set_screen(UI_GAME);
		break;
	case ACT_DEATH_TITLE:
		death_since = gettime();
		set_screen(UI_DEATH_QUIT);
		break;
	default:
		break;
	}
}

static void menu_handle_input(const InputState *in)
{
	int index;
	u32 pressed = in->pressed;
	if (ui_screen == UI_PAUSE && (pressed & IN_PAUSE)) {
		resume_game();
		return;
	}
	if (pressed & IN_BACK) {
		menu_back();
		return;
	}
	if (ui_screen == UI_CREATE_WORLD && create_more && (pressed & IN_DEBUG)) {
		biome_presets_open = !biome_presets_open;
		menu_sel_row = -1;
		menu_sel_col = 0;
		return;
	}
	if (ui_screen == UI_ACHIEVEMENTS || ui_screen == UI_STATS) {
		progress_screen_input(pressed, ui_screen == UI_ACHIEVEMENTS);
		return;
	}
	if (!menu_slot_count) return;
	if (pressed & IN_UP) menu_move(-1, 0);
	if (pressed & IN_DOWN) menu_move(1, 0);
	if (pressed & (IN_LEFT | IN_RIGHT)) {
		int dc = (pressed & IN_RIGHT) ? 1 : -1;
		index = menu_current_index();
		if (menu_slots[index].action == ACT_GAME_MODE || menu_slots[index].action == ACT_DIFFICULTY || menu_slots[index].action == ACT_BIOME_PRESET || menu_slots[index].action == ACT_SOUND_VOLUME || menu_slots[index].action == ACT_LOOK_SPEED || menu_slots[index].action == ACT_VIEW_DISTANCE || menu_slots[index].action == ACT_DISTANT_LAND)
			menu_activate(&menu_slots[index], dc);
		else
			menu_move(0, dc);
	}
	index = menu_current_index();
	if ((pressed & IN_SELECT) && menu_slots[index].kind != SLOT_DISABLED) {
		if (menu_slots[index].action == ACT_BIOME_PRESET) {
			sound_play_click();
			start_biome_preset();
		} else {
			menu_activate(&menu_slots[index], 1);
		}
	}
}

static void build_title_slots(void)
{
	f32 cx = menu_width * 0.5f;
	add_slot(cx - 100.0f, 108.0f, 200.0f, 20.0f, 0, 0, SLOT_BUTTON, ACT_SINGLEPLAYER, 0, "Singleplayer");
	add_slot(cx - 100.0f, 132.0f, 200.0f, 20.0f, 1, 0, SLOT_BUTTON, ACT_UNAVAILABLE, 0, "Multiplayer");
	add_slot(cx - 100.0f, 156.0f, 200.0f, 20.0f, 2, 0, SLOT_BUTTON, ACT_OPEN_CONTROLS, 0, "Controls...");
	add_slot(cx - 124.0f, 180.0f, 20.0f, 20.0f, 3, 0, SLOT_GLOBE, ACT_UNAVAILABLE, 0, "");
	add_slot(cx - 100.0f, 180.0f, 98.0f, 20.0f, 3, 1, SLOT_BUTTON, ACT_OPEN_OPTIONS, 0, "Options...");
	add_slot(cx + 2.0f, 180.0f, 98.0f, 20.0f, 3, 2, SLOT_BUTTON, ACT_QUIT, 0, "Quit Game");
}

static void build_select_slots(void)
{
	f32 cx = menu_width * 0.5f;
	add_slot(cx - 100.0f, 30.0f, 200.0f, WORLD_VISIBLE_ROWS * 24.0f, 0, 0, SLOT_LIST, saved_world_count ? ACT_PLAY_WORLD : ACT_NONE, world_selection, ""); /* A on a world plays it, as a double click does */
	int armed = delete_armed && world_selection < saved_world_count && saved_worlds[world_selection].seed == delete_armed_seed;
	int world_button = saved_world_count ? SLOT_BUTTON : SLOT_DISABLED;
	/* an empty list has nothing to focus */
	if (!saved_world_count && menu_sel_row < 3) { menu_sel_row = 3; menu_sel_col = 0; }
	add_slot(cx - 100.0f, 156.0f, 200.0f, 20.0f, 1, 0, world_button, ACT_PLAY_WORLD, world_selection, "Play Selected World");
	add_slot(cx - 100.0f, 180.0f, 200.0f, 20.0f, 2, 0, world_button, ACT_DELETE_WORLD, 0, armed ? "Confirm Delete" : "Delete Selected World");
	add_slot(cx - 100.0f, 204.0f, 98.0f, 20.0f, 3, 0, SLOT_BUTTON, ACT_OPEN_CREATE, 0, "Create New World");
	add_slot(cx + 2.0f, 204.0f, 98.0f, 20.0f, 3, 1, SLOT_BUTTON, ACT_TO_TITLE, 0, "Cancel");
}

static void build_create_slots(void)
{
	f32 cx = menu_width * 0.5f, bottom = menu_height - 28.0f;
	char label[MENU_LABEL_LEN];
	int row = 0;
	if (!create_more) {
		add_slot(cx - 100.0f, 60.0f, 200.0f, 20.0f, row++, 0, SLOT_FIELD, ACT_NAME_FIELD, 0, create_name);
		snprintf(label, sizeof(label), "Game Mode: %s", game_mode_names[world_settings.game_mode]);
		add_slot(cx - 75.0f, 115.0f, 150.0f, 20.0f, row++, 0, SLOT_BUTTON, ACT_GAME_MODE, 0, label);
		add_slot(cx - 75.0f, 187.0f, 150.0f, 20.0f, row++, 0, SLOT_BUTTON, ACT_MORE_OPTIONS, 0, "More World Options...");
	} else {
		add_slot(cx - 100.0f, 60.0f, 200.0f, 20.0f, row++, 0, SLOT_FIELD, ACT_SEED_FIELD, 0, seed_text);
		/* what 1.7.10 offers here and this port does not choose */
		add_slot(cx - 155.0f, 100.0f, 150.0f, 20.0f, row, 0, SLOT_DISABLED, ACT_NONE, 0, "Generate Structures: ON");
		add_slot(cx + 5.0f, 100.0f, 150.0f, 20.0f, row++, 1, SLOT_DISABLED, ACT_NONE, 0, "World Type: Default");
		if (biome_presets_open) {
			snprintf(label, sizeof(label), "Biome: %s", biome_def(biome_presets[biome_preset_index].biome)->name);
			add_slot(cx - 100.0f, 125.0f, 200.0f, 20.0f, row++, 0, SLOT_BUTTON, ACT_BIOME_PRESET, biome_preset_index, label);
		}
		add_slot(cx - 155.0f, 151.0f, 150.0f, 20.0f, row, 0, SLOT_DISABLED, ACT_NONE, 0, "Allow Cheats: OFF");
		add_slot(cx + 5.0f, 151.0f, 150.0f, 20.0f, row++, 1, SLOT_DISABLED, ACT_NONE, 0, "Bonus Chest: OFF");
		add_slot(cx - 75.0f, 187.0f, 150.0f, 20.0f, row++, 0, SLOT_BUTTON, ACT_MORE_OPTIONS, 0, "Done");
	}
	add_slot(cx - 155.0f, bottom, 150.0f, 20.0f, row, 0, SLOT_BUTTON, ACT_CREATE_NOW, 0, "Create New World");
	add_slot(cx + 5.0f, bottom, 150.0f, 20.0f, row, 1, SLOT_BUTTON, ACT_TO_SELECT, 0, "Cancel");
}

/* The captions of the create screen, where GuiCreateWorld puts them. */
static void draw_create_captions(f32 cx)
{
	static const char *const about[2][2] = { { "Search for resources, crafting, gain", "levels, health and hunger" }, { "Unlimited resources, free flying and", "destroy blocks instantly" } };
	int creative = world_settings.game_mode == GAME_MODE_CREATIVE;
	char line[64];
	gui_text_centered("Create New World", cx, 20.0f, MENU_WHITE);
	if (create_more) {
		draw_menu_caption("Seed for the World Generator", cx - 100.0f, 47.0f);
		draw_menu_caption("Leave blank for a random seed", cx - 100.0f, 85.0f);
		return;
	}
	draw_menu_caption("World Name", cx - 100.0f, 47.0f);
	snprintf(line, sizeof line, "Will be saved in: %.20s", create_name[0] ? create_name : "New World");
	draw_menu_caption(line, cx - 100.0f, 85.0f);
	draw_menu_caption(about[creative][0], cx - 100.0f, 137.0f);
	draw_menu_caption(about[creative][1], cx - 100.0f, 149.0f);
}

static void build_pause_slots(void)
{
	f32 cx = menu_width * 0.5f;
	add_slot(cx - 100.0f, 64.0f, 200.0f, 20.0f, 0, 0, SLOT_BUTTON, ACT_RESUME, 0, "Back to Game");
	add_slot(cx - 100.0f, 88.0f, 98.0f, 20.0f, 1, 0, SLOT_BUTTON, ACT_OPEN_ACHIEVEMENTS, 0, "Achievements");
	add_slot(cx + 2.0f, 88.0f, 98.0f, 20.0f, 1, 1, SLOT_BUTTON, ACT_OPEN_STATS, 0, "Statistics");
	add_slot(cx - 100.0f, 112.0f, 98.0f, 20.0f, 2, 0, SLOT_BUTTON, ACT_OPEN_CONTROLS, 0, "Controls...");
	add_slot(cx + 2.0f, 112.0f, 98.0f, 20.0f, 2, 1, SLOT_BUTTON, ACT_OPEN_OPTIONS, 0, "Options...");
	add_slot(cx - 100.0f, 136.0f, 200.0f, 20.0f, 3, 0, SLOT_BUTTON, ACT_SAVE_GAME, 0, "Save World");
	add_slot(cx - 100.0f, 160.0f, 200.0f, 20.0f, 4, 0, SLOT_BUTTON, ACT_SAVE_QUIT, 0, "Save and Quit to Title");
}

/* GuiGameOver, and the question it asks before going to the title. */
static void build_death_slots(void)
{
	f32 cx = menu_width * 0.5f, y;
	int ready = ticks_to_millisecs(diff_ticks(death_since, gettime())) >= DEATH_BUTTON_DELAY_MS;
	int kind = ready ? SLOT_BUTTON : SLOT_DISABLED;
	if (ui_screen == UI_DEATH) {
		y = floorf(menu_height / 4.0f);
		add_slot(cx - 100.0f, y + 72.0f, 200.0f, 20.0f, 0, 0, kind, ACT_RESPAWN, 0, "Respawn");
		add_slot(cx - 100.0f, y + 96.0f, 200.0f, 20.0f, 1, 0, kind, ACT_DEATH_TITLE, 0, "Title screen");
	} else {
		y = floorf(menu_height / 6.0f) + 96.0f;
		add_slot(cx - 155.0f, y, 150.0f, 20.0f, 0, 0, kind, ACT_DEATH_QUIT, 0, "Title screen");
		add_slot(cx + 5.0f, y, 150.0f, 20.0f, 0, 1, kind, ACT_RESPAWN, 0, "Respawn");
	}
}

static void build_controls_slots(void)
{
	f32 cx = menu_width * 0.5f;
	add_slot(cx - 100.0f, 26.0f, 98.0f, 20.0f, 0, 0, SLOT_BUTTON, ACT_CONTROLS_TAB, 0, controls_tab == 0 ? "[Wii Remote]" : "Wii Remote");
	add_slot(cx + 2.0f, 26.0f, 98.0f, 20.0f, 0, 1, SLOT_BUTTON, ACT_CONTROLS_TAB, 1, controls_tab == 1 ? "[GameCube]" : "GameCube");
	add_slot(cx - 100.0f, 204.0f, 200.0f, 20.0f, 1, 0, SLOT_BUTTON, ACT_CONTROLS_DONE, 0, "Done");
}

/* Spectator mode is offered only for a loaded creative world. */
static int spectator_available(void)
{
	return world_active && world_settings.game_mode == GAME_MODE_CREATIVE;
}

/* Two-column toggles leave room for sound settings and brightness. */
static void build_options_slots(void)
{
	f32 cx = menu_width * 0.5f;
	char label[MENU_LABEL_LEN];
	int i;
	for (i = 0; i < OPT_COUNT; ++i) {
		int col = i / 4, row = i % 4;
		snprintf(label, sizeof(label), "%s: %s", option_names[i], option_on[i] ? "On" : "Off");
		add_slot(cx - 100.0f + col * 102.0f, 26.0f + 22.0f * row, 98.0f, 20.0f, row, col, SLOT_BUTTON, ACT_OPTION_TOGGLE, i, label);
	}
	/* the fourth place of the second column, after the seven on and off options */
	snprintf(label, sizeof(label), "Sneak: %s", sneak_toggle ? "Toggle" : "Hold");
	add_slot(cx + 2.0f, 92.0f, 98.0f, 20.0f, 3, 1, SLOT_BUTTON, ACT_SNEAK_TOGGLE, 0, label);
	snprintf(label, sizeof(label), "Brightness: %d%%", brightness_level * BRIGHTNESS_PERCENT_STEP);
	add_slot(cx - 100.0f, 120.0f, 98.0f, 20.0f, 4, 0, SLOT_BUTTON, ACT_BRIGHTNESS, 0, label);
	snprintf(label, sizeof(label), "View: %s", view_mode == VIEW_FIRST ? "First" : view_mode == VIEW_BACK ? "Behind" : "Front");
	add_slot(cx + 2.0f, 120.0f, 98.0f, 20.0f, 4, 1, SLOT_BUTTON, ACT_VIEW_CYCLE, 0, label);
	if (spectator_available()) {
		snprintf(label, sizeof(label), "Spectator: %s", spectator_mode ? "On" : "Off");
		add_slot(cx - 100.0f, 144.0f, 98.0f, 20.0f, 5, 0, SLOT_BUTTON, ACT_SPECTATOR_TOGGLE, 0, label);
		snprintf(label, sizeof(label), "Fullbright: %s", fullbright ? "On" : "Off");
		add_slot(cx + 2.0f, 144.0f, 98.0f, 20.0f, 5, 1, SLOT_BUTTON, ACT_FULLBRIGHT_TOGGLE, 0, label);
	}
	add_slot(cx - 100.0f, 168.0f, 98.0f, 20.0f, 6, 0, SLOT_BUTTON, ACT_OPEN_SOUND_OPTIONS, 0, "Sound...");
	add_slot(cx + 2.0f, 168.0f, 98.0f, 20.0f, 6, 1, SLOT_BUTTON, ACT_OPEN_CAMERA_OPTIONS, 0, "Camera...");
	if (world_active) {
		snprintf(label, sizeof(label), "Difficulty: %s", difficulty_names[world_settings.difficulty]);
		add_slot(cx - 100.0f, 189.0f, 200.0f, 20.0f, 7, 0, SLOT_BUTTON, ACT_DIFFICULTY, 0, label);
	}
	add_slot(cx - 100.0f, 210.0f, 200.0f, 20.0f, 8, 0, SLOT_BUTTON, ACT_OPTIONS_DONE, 0, "Done");
}

static void build_sound_options_slots(void)
{
	f32 cx = menu_width * 0.5f;
	char label[MENU_LABEL_LEN];
	int category;
	for (category = 0; category < SOUND_CATEGORY_COUNT; ++category) {
		snprintf(label, sizeof(label), "%s: %u%%", sound_category_names[category], (unsigned)sound_get_category_volume((SoundCategory)category));
		add_slot(cx - 100.0f, 22.0f + 20.0f * category, 200.0f, 20.0f, category, 0, SLOT_BUTTON, ACT_SOUND_VOLUME, category, label);
	}
	add_slot(cx - 100.0f, 210.0f, 200.0f, 20.0f, SOUND_CATEGORY_COUNT + 1, 0, SLOT_BUTTON, ACT_SOUND_OPTIONS_DONE, 0, "Done");
}

/* The turning speeds, stepped with left and right as the volumes are. */
static void build_camera_options_slots(void)
{
	f32 cx = menu_width * 0.5f;
	char label[MENU_LABEL_LEN];
	snprintf(label, sizeof(label), "Turn Speed: %u%%", (unsigned)look_speed[0]);
	add_slot(cx - 100.0f, 52.0f, 200.0f, 20.0f, 0, 0, SLOT_BUTTON, ACT_LOOK_SPEED, 0, label);
	snprintf(label, sizeof(label), "Up/Down Speed: %u%%", (unsigned)look_speed[1]);
	add_slot(cx - 100.0f, 76.0f, 200.0f, 20.0f, 1, 0, SLOT_BUTTON, ACT_LOOK_SPEED, 1, label);
	snprintf(label, sizeof(label), "View Distance: %u chunks", (unsigned)VIEW_CLEAR(view_radius) / CHUNK_SIZE);
	add_slot(cx - 100.0f, 100.0f, 200.0f, 20.0f, 2, 0, SLOT_BUTTON, ACT_VIEW_DISTANCE, 0, label);
	if (far_view) snprintf(label, sizeof(label), "Distant Land: %u chunks", (unsigned)far_view);
	else snprintf(label, sizeof(label), "Distant Land: Off");
	add_slot(cx - 100.0f, 124.0f, 200.0f, 20.0f, 3, 0, SLOT_BUTTON, ACT_DISTANT_LAND, 0, label);
	add_slot(cx - 100.0f, 210.0f, 200.0f, 20.0f, 4, 0, SLOT_BUTTON, ACT_SOUND_OPTIONS_DONE, 0, "Done");
}

static void build_menu_slots(void)
{
	menu_slot_count = 0;
	if (ui_screen == UI_TITLE) build_title_slots();
	else if (ui_screen == UI_SELECT_WORLD) build_select_slots();
	else if (ui_screen == UI_CREATE_WORLD) build_create_slots();
	else if (ui_screen == UI_PAUSE) build_pause_slots();
	else if (ui_screen == UI_CONTROLS) build_controls_slots();
	else if (ui_screen == UI_OPTIONS) build_options_slots();
	else if (ui_screen == UI_SOUND_OPTIONS) build_sound_options_slots();
	else if (ui_screen == UI_CAMERA_OPTIONS) build_camera_options_slots();
	else if (ui_screen == UI_DEATH || ui_screen == UI_DEATH_QUIT) build_death_slots();
}

/* Title timing readout, shown with the Debug Overlay option. Interval is wall time between menu frames. */
static u64 menu_timing_last;
static u64 menu_timing_window_start;
static u32 menu_timing_window_frames;
static u32 menu_timing_window_worst_ms;
static u32 menu_timing_interval_ms;
static u32 menu_timing_fps;
static u32 menu_timing_worst_ms;

static void update_menu_timing(void)
{
	u64 now = gettime();
	u32 window_ms;
	if (!menu_timing_window_start) menu_timing_window_start = now;
	menu_timing_interval_ms = menu_timing_last ? (u32)ticks_to_millisecs(diff_ticks(menu_timing_last, now)) : 0;
	menu_timing_last = now;
	if (menu_timing_interval_ms > menu_timing_window_worst_ms) menu_timing_window_worst_ms = menu_timing_interval_ms;
	++menu_timing_window_frames;
	window_ms = (u32)ticks_to_millisecs(diff_ticks(menu_timing_window_start, now));
	if (window_ms >= 1000u) {
		menu_timing_fps = menu_timing_window_frames * 1000u / window_ms;
		menu_timing_worst_ms = menu_timing_window_worst_ms;
		menu_timing_window_start = now;
		menu_timing_window_frames = 0;
		menu_timing_window_worst_ms = 0;
	}
}

static void draw_menu_timing(void)
{
	char line[64];
	u32 now_ms = ticks_to_millisecs(gettime());
	f32 yaw = fmodf(-panorama_ticks() * PANORAMA_YAW_DEG_PER_TICK, 360.0f);
	snprintf(line, sizeof(line), "FPS %u  frame %u ms  worst %u ms  audio %u us", menu_timing_fps, menu_timing_interval_ms, menu_timing_worst_ms, sound_last_work_us());
	draw_title_timing(line, 0);
	snprintf(line, sizeof(line), "clock %u s  yaw %d deg", now_ms / 1000u, (int)yaw);
	draw_title_timing(line, 1);
}

static void draw_menu_screen(void)
{
	int current = menu_current_index();
	int i;
	f32 cx = menu_width * 0.5f;
	if (!menu_assets_loaded) return;
	/* the pause menu and the screens opened from it sit over the world, the rest over the panorama or dirt */
	int over_world = world_active && (ui_screen == UI_PAUSE || ui_screen == UI_CONTROLS || ui_screen == UI_OPTIONS || ui_screen == UI_SOUND_OPTIONS || ui_screen == UI_CAMERA_OPTIONS || ui_screen == UI_ACHIEVEMENTS || ui_screen == UI_STATS);
	int dead = ui_screen == UI_DEATH || ui_screen == UI_DEATH_QUIT;
	if (over_world || dead) {
		draw_world_view();
		draw_first_person_view(1);
	}
	begin_gui();
	if (dead) draw_hud(); /* the empty hearts and hotbar stay behind the screen */
	if (ui_screen == UI_DEATH) {
		draw_death_screen_text(death_score);
	} else if (over_world || dead) {
		draw_world_dim();
	} else if (ui_screen == UI_TITLE) {
		draw_panorama();
		draw_logo();
	} else {
		draw_dirt_background();
	}
	if (typing) {
		draw_menu_keyboard(menu_width, menu_height);
		gui_text_centered(typing == seed_text ? "Seed for the World Generator" : "World Name", cx, 10.0f, MENU_WHITE);
		end_gui();
		return;
	}
	for (i = 0; i < menu_slot_count; ++i)
		if (menu_slots[i].kind == SLOT_LIST) draw_list_box(&menu_slots[i]);
	draw_slot_sprites(current);
	for (i = 0; i < menu_slot_count; ++i)
		if (menu_slots[i].kind == SLOT_LIST) draw_world_list(&menu_slots[i]);
	draw_slot_labels(current);
	switch (ui_screen) {
	case UI_TITLE:
		draw_splash();
		draw_title_footer();
		if (option_on[OPT_DEBUG_OVERLAY]) draw_menu_timing();
		break;
	case UI_SELECT_WORLD:
		gui_text_centered("Select World", cx, 10.0f, MENU_WHITE);
		if (!saved_world_count) gui_text_centered("No saved worlds yet", cx, 60.0f, MENU_TEXT);
		break;
	case UI_CREATE_WORLD:
		draw_create_captions(cx);
		break;
	case UI_PAUSE:
		gui_text_centered("Game Menu", cx, 36.0f, MENU_WHITE);
		break;
	case UI_CONTROLS:
		draw_controls_panel();
		break;
	case UI_OPTIONS:
		gui_text_centered("Options", cx, 10.0f, MENU_WHITE);
		break;
	case UI_CAMERA_OPTIONS:
		gui_text_centered("Camera Settings", cx, 10.0f, MENU_WHITE);
		/* under the last of the settings, see build_camera_options_slots */
		gui_text_centered("Left and right change a setting", cx, 156.0f, MENU_TEXT);
		gui_text_centered("Distant land is drawn simpler the further it is", cx, 168.0f, MENU_TEXT);
		break;
	case UI_SOUND_OPTIONS:
		gui_text_centered("Sound Settings", cx, 6.0f, MENU_WHITE);
		break;
	case UI_ACHIEVEMENTS:
		draw_achievements_screen();
		break;
	case UI_STATS:
		draw_stats_screen();
		break;
	case UI_DEATH_QUIT:
		gui_text_centered("Are you sure you want to quit?", cx, 70.0f, MENU_WHITE);
		break;
	default:
		break;
	}
	draw_status_message();
	end_gui();
}

/* One frame of the active menu: input first, then drawing. The world is not updated. */
void run_menu_frame(const InputState *in)
{
	update_menu_timing();
	configure_game_viewport();
	menu_width = (f32)viewport_width / GUI_SCALE;
	menu_height = (f32)viewport_height / GUI_SCALE;
	build_menu_slots();
	if (typing) {
		if (keyboard_input(in)) typing = NULL;
	} else menu_handle_input(in);
	if (ui_screen == UI_GAME) return;
	build_menu_slots();
	GX_SetCopyClear(SKY_COLOR, 0x00ffffff);
	draw_menu_screen();
}

static int copy_pending;
static int shown_index;
static u16 last_token;
static u16 token_serial;
static volatile u16 gpu_token_done;
static int fence_callbacks_ok = 1;
static volatile int fence_misses; /* waits in a row that ran out of time */

#define FENCE_TIMEOUT_US 100000
#define FENCE_MISS_LIMIT 3

/* What ends at each token in flight, and the ticks the GPU spent on each pass. The interrupt fills pass_ticks and hands a finished frame over in frame_pass_ticks. */
#define TOKEN_RING 64
static u8 token_pass[TOKEN_RING];
static u64 pass_mark;
static u32 pass_ticks[GPU_PASS_COUNT];
static u32 frame_pass_ticks[GPU_PASS_COUNT];
static volatile int frame_passes_ready;

/* Interrupt. Tokens that come close together may share one interrupt; the time then counts for the last of them. */
static void fence_reached(u16 token)
{
	const u64 now = gettime();
	const int pass = token_pass[token % TOKEN_RING];
	int i;
	gpu_token_done = token;
	fence_misses = 0;
	if (pass < GPU_PASS_COUNT) pass_ticks[pass] += (u32)(now - pass_mark);
	pass_mark = now;
	if (pass != GPU_PASS_COPY && pass != GPU_PASS_START) return;
	for (i = 0; i < GPU_PASS_COUNT; ++i) {
		if (pass == GPU_PASS_COPY && !frame_passes_ready) frame_pass_ticks[i] = pass_ticks[i];
		pass_ticks[i] = 0;
	}
	if (pass == GPU_PASS_COPY) frame_passes_ready = 1;
}

static u16 send_token(int pass)
{
	const u16 token = ++token_serial;
	token_pass[token % TOKEN_RING] = (u8)pass;
	GX_SetDrawSync(token);
	return token;
}

void present_mark_pass(int pass)
{
	send_token(pass);
}

/* GPU times of the last finished frame, for the overlay. */
static void read_gpu_times(void)
{
	int i;
	if (!frame_passes_ready) return;
	debug_gpu_us = 0;
	for (i = 0; i < GPU_PASS_COUNT; ++i) {
		debug_gpu_pass_us[i] = (u32)ticks_to_microsecs((u64)frame_pass_ticks[i]);
		debug_gpu_us += debug_gpu_pass_us[i];
	}
	frame_passes_ready = 0;
}

void present_init(void)
{
	GX_SetDrawSyncCallback(fence_reached);
}

/* Waits until the GP has passed the token. Falls back to GX_DrawDone if the callback never arrives. */
static void wait_token(u16 token)
{
	u64 start = gettime();
	if (!fence_callbacks_ok) {
		GX_DrawDone();
		gpu_token_done = token;
		return;
	}
	while ((s16)(gpu_token_done - token) < 0) {
		if (ticks_to_microsecs(diff_ticks(start, gettime())) > FENCE_TIMEOUT_US) {
			/* One slow frame is no proof that the callbacks are dead, and giving them up makes the CPU wait for the GPU in every frame after. */
			if (++fence_misses >= FENCE_MISS_LIMIT) fence_callbacks_ok = 0;
			GX_DrawDone();
			gpu_token_done = token;
		}
	}
}

/* Copies the EFB into the next XFB. The copy runs on the GPU; a draw-sync token marks when it has finished. */
void present_submit(void)
{
	if (option_on[OPT_DEBUG_OVERLAY]) send_token(GPU_PASS_IDLE); /* the GPU had nothing to do while the game waited for the picture */
	GX_CopyDisp(framebuffers[framebuffer_index], GX_TRUE);
	shown_index = framebuffer_index;
	framebuffer_index ^= 1;
	last_token = send_token(GPU_PASS_COPY);
	copy_pending = 1;
}

/* Waits for the last copy to finish, then frees lists retired before it. Call after this frame's render is issued. */
void present_wait_frame(void)
{
	wait_token(last_token);
	if (option_on[OPT_DEBUG_OVERLAY]) read_gpu_times();
	drain_retired_lists();
}

/* Blocks until the GPU has finished all submitted work, then frees display lists retired before that point. */
void present_wait_gpu(void)
{
	GX_DrawDone();
	drain_retired_lists();
}

/* Shows the XFB from the last present_submit at vsync. Call present_wait_frame first. */
void present_show(void)
{
	if (!copy_pending) return;
	VIDEO_SetNextFramebuffer(framebuffers[shown_index]);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	copy_pending = 0;
}

/* Synchronous present for menus: copy, wait for the GPU, show at vsync. */
void present_frame(void)
{
	present_submit();
	present_wait_gpu();
	present_show();
}

void handle_inventory_input(const InputState *in)
{
	if (container_kind) container_input(in);
	else inventory_open = 0;
}

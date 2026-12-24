#include <stddef.h>
#include "mesh.h"
#include "world_edit.h"
#include "portal.h"
#include "village.h"
#include "books.h"
#include "progress.h"
#include "trade.h"
#include "relics.h"
#include "carts.h"
#include "redstone.h"
#include "blockticks.h"
#include "achievements.h"
#include "weather.h"
#include "boats.h"
#include "signs.h"
#include "devices.h"
#include "mobs.h"
#include "save.h"
#include "names.h"
#include "effects.h"
#include "spawn.h"
#include "blockdata.h"
#include "chest.h"
#include "farming.h"
#include "items.h"
#include "sound.h"
#include "chunks.h"
#include "farland.h"
#include "gameplay.h"
#include "items.h"
#include "lighting.h"
#include "menu.h"
#include "state.h"
#include "survival.h"
#include "terrain.h"
#include "world.h"
#include "worldgen.h"
#include <strings.h>

/* The settings file: the toggles, the brightness, the volumes, the sneak mode, the two look speeds, the view distance and how far distant land goes. New ones go at the end. */
#define OPTIONS_SNEAK (OPT_COUNT + 1 + SOUND_CATEGORY_COUNT)
#define OPTIONS_LOOK (OPTIONS_SNEAK + 1)
#define OPTIONS_VIEW (OPTIONS_LOOK + 2)
#define OPTIONS_FAR (OPTIONS_VIEW + 1)
#define OPTIONS_BYTES (OPTIONS_FAR + 1)

/* Reads the settings file. A missing or short file keeps the defaults. The brightness byte follows the toggles. */
void load_options(void)
{
	u8 saved[OPTIONS_BYTES];
	FILE *file = fopen(OPTIONS_FILE, "rb");
	size_t got;
	int i;
	if (!file) return;
	got = fread(saved, 1, sizeof(saved), file);
	if (got >= OPT_COUNT)
		for (i = 0; i < OPT_COUNT; ++i) option_on[i] = saved[i] ? 1 : 0;
	if (got > OPT_COUNT) {
		u8 b = saved[OPT_COUNT];
		if (b >= BRIGHTNESS_SAVE_MARK && b < BRIGHTNESS_SAVE_MARK + BRIGHTNESS_LEVELS) brightness_level = b - BRIGHTNESS_SAVE_MARK;
		else if (b < BRIGHTNESS_SAVE_MARK) brightness_level = b ? BRIGHTNESS_LEVELS - 1 : 0; /* any old step above zero was at least today's top */
	}
	if (got >= OPT_COUNT + 1 + SOUND_CATEGORY_COUNT)
		for (i = 0; i < SOUND_CATEGORY_COUNT; ++i)
			sound_set_category_volume((SoundCategory)i, saved[OPT_COUNT + 1 + i]);
	/* 2 and 3 are a choice made since toggling became the default; 0 and 1 are older files, left at the default */
	if (got > OPTIONS_SNEAK && saved[OPTIONS_SNEAK] >= 2) sneak_toggle = saved[OPTIONS_SNEAK] == 3;
	for (i = 0; i < 2; ++i)
		if (got > (size_t)(OPTIONS_LOOK + i) && saved[OPTIONS_LOOK + i] >= LOOK_SPEED_MIN && saved[OPTIONS_LOOK + i] <= LOOK_SPEED_MAX) look_speed[i] = saved[OPTIONS_LOOK + i];
	if (got > OPTIONS_VIEW && saved[OPTIONS_VIEW] >= CHUNK_RADIUS && saved[OPTIONS_VIEW] <= VIEW_RADIUS_MAX) view_radius = saved[OPTIONS_VIEW];
	for (i = 0; i < FAR_VIEW_CHOICES; ++i)
		if (got > OPTIONS_FAR && saved[OPTIONS_FAR] == far_view_choice[i]) far_view = far_view_choice[i];
	fclose(file);
}

int save_options(void)
{
	u8 saved[OPTIONS_BYTES];
	FILE *file = fopen(OPTIONS_FILE, "wb");
	int i, ok;
	if (!file) return 0;
	for (i = 0; i < OPT_COUNT; ++i) saved[i] = option_on[i];
	saved[OPT_COUNT] = BRIGHTNESS_SAVE_MARK + brightness_level;
	for (i = 0; i < SOUND_CATEGORY_COUNT; ++i) saved[OPT_COUNT + 1 + i] = sound_get_category_volume((SoundCategory)i);
	saved[OPTIONS_SNEAK] = (u8)(2 + sneak_toggle);
	for (i = 0; i < 2; ++i) saved[OPTIONS_LOOK + i] = look_speed[i];
	saved[OPTIONS_VIEW] = view_radius;
	saved[OPTIONS_FAR] = far_view;
	ok = fwrite(saved, 1, sizeof(saved), file) == sizeof(saved);
	return fclose(file) == 0 && ok;
}

const char *const game_mode_names[GAME_MODE_COUNT] = { "Survival", "Creative", "Adventure" };

const char *const difficulty_names[DIFFICULTY_COUNT] = { "Peaceful", "Easy", "Normal", "Hard" };

/* New world seed from the boot clock; worldgen stays deterministic for a given seed. */
u32 make_world_seed(void)
{
	u64 ticks = gettime();
	u32 seed = (u32)ticks ^ (u32)(ticks >> 32);
	seed ^= seed >> 16;
	seed *= 0x7feb352du;
	seed ^= seed >> 15;
	return seed;
}

/*
 * A save goes to a .new file first, and the world file it replaces waits as .old until the new one has its name, so a full card or
 * a cut in power always leaves one whole file. FAT cannot rename onto a name that exists.
 */
enum { WORLD_FILE, WORLD_FILE_NEW, WORLD_FILE_OLD };

/* Each dimension has a file of its own, holding its blocks and what stands in it, and with them the player and everything else that goes
 * along through a portal. Only the dimension the player is in changes, so only its file is written, with a number one higher than any
 * before: the file with the highest number is where the player is, and its copy of the player is the true one. */
static const char *const world_extensions[DIM_COUNT][3] = { { "wbw", "new", "old" }, { "nbw", "nnw", "nod" }, { "ebw", "enw", "eod" } };
static u32 save_serial; /* of the last save of this world, 0 for files from before there were two */

static void world_file_path(char *path, size_t size, u32 seed, int dimension, int file)
{
	snprintf(path, size, WORLD_DIRECTORY "/world_%08x.%s", (unsigned)seed, world_extensions[dimension][file]);
}

/* Whether a file name is exactly the one a world has with this extension. Gives its seed. */
static int world_file_name(const char *name, int dimension, int file, unsigned int *seed)
{
	char wanted[32];
	if (sscanf(name, "world_%8x.", seed) != 1) return 0;
	snprintf(wanted, sizeof wanted, "world_%08x.%s", *seed, world_extensions[dimension][file]);
	return strcasecmp(name, wanted) == 0;
}

static int file_exists(const char *path)
{
	FILE *file = fopen(path, "rb");
	if (!file) return 0;
	fclose(file);
	return 1;
}

/* Finishes a save that was cut off between its two renames. The new file is only trusted next to an old one: the old one is moved once the new one is complete. */
static void recover_world_file(u32 seed, int dimension)
{
	char path[64], fresh[64], old[64];
	world_file_path(path, sizeof path, seed, dimension, WORLD_FILE);
	world_file_path(fresh, sizeof fresh, seed, dimension, WORLD_FILE_NEW);
	world_file_path(old, sizeof old, seed, dimension, WORLD_FILE_OLD);
	if (file_exists(path) || !file_exists(old)) return;
	if (file_exists(fresh) && rename(fresh, path) == 0) remove(old);
	else rename(old, path);
}

/* Gives a finished .new file the world's name. On failure the previous save is still in place. */
static int replace_world_file(u32 seed, int dimension)
{
	char path[64], fresh[64], old[64];
	int had;
	world_file_path(path, sizeof path, seed, dimension, WORLD_FILE);
	world_file_path(fresh, sizeof fresh, seed, dimension, WORLD_FILE_NEW);
	world_file_path(old, sizeof old, seed, dimension, WORLD_FILE_OLD);
	had = file_exists(path);
	if (had) {
		remove(old);
		if (rename(path, old) != 0) return 0;
	}
	if (rename(fresh, path) != 0) {
		if (had) rename(old, path);
		return 0;
	}
	if (had) remove(old);
	return 1;
}

/* Reads a world header. Version 1 files have no settings and load as survival on normal. */
static int read_world_header(FILE *file, WorldFileHeader *header, WorldSettings *settings)
{
	if (fread(header, sizeof(*header), 1, file) != 1 || header->magic != WORLD_MAGIC) return 0;
	if (header->version == 1u) {
		settings->game_mode = GAME_MODE_SURVIVAL;
		settings->difficulty = DIFFICULTY_NORMAL;
		settings->reserved[0] = 0;
		settings->reserved[1] = 0;
		return 1;
	}
	if (header->version < WORLD_VERSION_SETTINGS || header->version > WORLD_VERSION || fread(settings, sizeof(*settings), 1, file) != 1) return 0;
	if (settings->game_mode >= GAME_MODE_COUNT) settings->game_mode = GAME_MODE_SURVIVAL;
	if (settings->difficulty >= DIFFICULTY_COUNT) settings->difficulty = DIFFICULTY_NORMAL;
	return 1;
}

/* What SECTION_PLACE holds. */
typedef struct {
	u32 serial, dimension;
} PlaceRecord;

/* The name and the save number of an open world file, just past the header: after the edits, before everything else. */
static void read_world_name(FILE *file, const WorldFileHeader *header, char *name, u32 *serial)
{
	SectionHeader section;
	PlaceRecord place;
	strcpy(name, "New World");
	*serial = 0;
	if (header->edit_count > WORLD_MAX_EDITS || fseek(file, (long)(header->edit_count * sizeof(BlockEdit)), SEEK_CUR)) return;
	if (fread(&section, sizeof section, 1, file) != 1 || section.id != SECTION_WORLD_NAME || section.bytes != WORLD_NAME_CHARS + 1) return;
	if (fread(name, WORLD_NAME_CHARS + 1, 1, file) != 1) strcpy(name, "New World");
	name[WORLD_NAME_CHARS] = 0;
	if (fread(&section, sizeof section, 1, file) == 1 && section.id == SECTION_PLACE && section.bytes == sizeof place && fread(&place, sizeof place, 1, file) == 1) *serial = place.serial;
}

/* What the world list shows of one file. Returns 0 when there is no such file or it is not a world. */
static int read_world_summary(u32 seed, int dimension, SavedWorld *world, u32 *serial)
{
	char path[64];
	WorldFileHeader header;
	FILE *file;
	int ok;
	world_file_path(path, sizeof path, seed, dimension, WORLD_FILE);
	file = fopen(path, "rb");
	if (!file) return 0;
	ok = read_world_header(file, &header, &world->settings) && header.seed == seed;
	if (ok) {
		world->seed = seed;
		read_world_name(file, &header, world->name, serial);
	}
	fclose(file);
	return ok;
}

/* The dimension the player of a saved world is in. */
static int saved_dimension(u32 seed, u32 *serial)
{
	SavedWorld world;
	int d, last = DIM_OVERWORLD;
	*serial = 0;
	for (d = 0; d < DIM_COUNT; ++d) {
		u32 there = 0;
		read_world_summary(seed, d, &world, &there);
		if (there <= *serial) continue;
		*serial = there;
		last = d;
	}
	return last;
}

/* Lists saved worlds by file name, since each name holds its seed. Headers give the mode and difficulty. */
void scan_saved_worlds(void)
{
	DIR *dir;
	struct dirent *entry;
	saved_world_count = 0;
	if (sd_ready) {
		/* interrupted saves first. They are listed before any is renamed, since the directory must not change while it is read. */
		unsigned int cut[MAX_SAVED_WORLDS * DIM_COUNT];
		u8 cut_in[MAX_SAVED_WORLDS * DIM_COUNT];
		int cut_count = 0;
		dir = opendir(WORLD_DIRECTORY);
		if (dir) {
			while (cut_count < MAX_SAVED_WORLDS * DIM_COUNT && (entry = readdir(dir))) {
				int d;
				for (d = 0; d < DIM_COUNT; ++d)
					if (world_file_name(entry->d_name, d, WORLD_FILE_OLD, &cut[cut_count])) {
						cut_in[cut_count++] = (u8)d;
						break;
					}
			}
			closedir(dir);
			while (cut_count > 0) {
				--cut_count;
				recover_world_file(cut[cut_count], cut_in[cut_count]);
			}
		}
		dir = opendir(WORLD_DIRECTORY);
		if (dir) {
			while (saved_world_count < MAX_SAVED_WORLDS && (entry = readdir(dir))) {
				unsigned int seed;
				SavedWorld other;
				u32 serial, other_serial;
				int d;
				if (!world_file_name(entry->d_name, DIM_OVERWORLD, WORLD_FILE, &seed)) continue;
				if (!read_world_summary(seed, DIM_OVERWORLD, &saved_worlds[saved_world_count], &serial)) continue;
				for (d = DIM_OVERWORLD + 1; d < DIM_COUNT; ++d) {
					if (!read_world_summary(seed, d, &other, &other_serial) || other_serial <= serial) continue;
					saved_worlds[saved_world_count] = other;
					serial = other_serial;
				}
				++saved_world_count;
			}
			closedir(dir);
		}
	}
	if (world_selection >= saved_world_count) world_selection = 0;
}

/* Unloads all chunks and drops edits and queued fluid and light work, ready for another world or another dimension of this one. */
static void unload_world(void)
{
	int i;
	for (i = 0; i < chunk_slot_count; ++i)
		if (chunk_slots[i]->valid) unload_chunk(chunk_slots[i]);
	memset(chunk_grid, 0, sizeof(chunk_grid));
	far_land_forget();
	world_chunks_initialized = 0;
	for (i = 0; i < FLUID_COUNT; ++i) {
		fluid_queues[i].head = 0;
		fluid_queues[i].count = 0;
	}
	light_add_queue.head = 0;
	light_add_queue.count = 0;
	light_remove_queue.head = 0;
	light_remove_queue.count = 0;
	fire_cell_count = portal_cell_count = end_portal_cell_count = 0;
	fire_dropped();
	reset_block_edits();
	world_edits_dirty = 0;
	target_valid = 0;
}

/* Leaves the world altogether. The day clock restarts at dawn. */
void reset_world_state(void)
{
	day_epoch = gettime();
	unload_world();
	portal_forget();
	world_dimension = DIM_OVERWORLD;
	save_serial = 0;
}

/* Copies the player's inventory, held stack and vitals into a save record. */
static void capture_player(PlayerSave *save)
{
	int i;
	save->health = health;
	save->food = food;
	save->exhaustion = exhaustion;
	save->experience = experience;
	save->hotbar_selection = (u8)hotbar_selection;
	memset(save->reserved, 0, sizeof(save->reserved));
	for (i = 0; i < INVENTORY_SLOTS; ++i) save->items[i] = inventory[i];
	save->held_stack = held_stack;
}

/* Restores a player record over the defaults set by reset_survival_state. */
static u32 loaded_world_version = WORLD_VERSION;

/* Worlds older than version 8 count items from 237; the fire block moved them up. Block items keep their ids. */
static ItemStack migrate_stack(ItemStack stack)
{
	if (loaded_world_version < 8u && stack.item >= 237) stack.item = (u16)(stack.item + 1);
	if (loaded_world_version < 9u) stack.wear = 0; /* that byte was padding */
	if (loaded_world_version < 10u && stack.item >= 239) stack.item = (u16)(stack.item + 9); /* the table, furnaces, chest, farmland, crops and bed took ids */
	if (loaded_world_version < 11u && stack.item >= 248) stack.item = (u16)(stack.item + 2); /* the two stems */
	if (stack.item >= ITEM_COUNT && !is_block_id(stack.item)) memset(&stack, 0, sizeof stack); /* a damaged file */
	return stack;
}

static void restore_player(const PlayerSave *save)
{
	int i;
	/* a value that is not a number fails the test and leaves what a new world starts with */
	if (save->health <= 20.0f) health = save->health;
	if (save->food <= 20.0f) food = save->food;
	if (isfinite(save->exhaustion)) exhaustion = save->exhaustion;
	experience = save->experience;
	hotbar_selection = save->hotbar_selection < HOTBAR_SLOTS ? save->hotbar_selection : 0;
	for (i = 0; i < INVENTORY_SLOTS; ++i) inventory[i] = migrate_stack(save->items[i]);
	held_stack = migrate_stack(save->held_stack);
}

/* Appends one section: its header, then the payload. */
static int write_section(FILE *file, u32 id, const void *data, u32 bytes)
{
	SectionHeader header;
	header.id = id;
	header.bytes = bytes;
	return fwrite(&header, sizeof(header), 1, file) == 1 && fwrite(data, 1, bytes, file) == bytes;
}

/* Reads sections to the end of the file. Ids and sizes this build does not know are skipped. */
/* Sections that wait for the world state to be reset before they apply. */
static u8 *pending_bdata, *pending_tiles;
static u32 pending_bdata_bytes, pending_tiles_bytes;
static ItemStack pending_armor[4];
static int pending_has_armor;
static s32 pending_bed[4];
static int pending_has_bed;
static Effect pending_effects[FX_COUNT];
static DecayCell pending_leaves[DECAY_MAX];
static int pending_leaf_count;
static u32 pending_achievements;
static f32 pending_absorption;
static WeatherRecord pending_weather;
static int pending_has_weather;
static f32 pending_boats[BOAT_MAX][4];
static int pending_boat_count;
static f32 pending_pigs[MOB_MAX][5]; /* builds before the mob section saved only saddled pigs */
static int pending_pig_count;
static u8 *pending_mobs;
static u32 pending_mobs_bytes;
static int pending_mobs_stride;
static u8 *pending_packs;
static Progress *pending_progress;
static Trader *pending_traders;
static VillageRecord pending_villages[VILLAGE_MAX];
static int pending_village_count;
static int pending_trader_count;
static Hanging *pending_hangings;
static MapData *pending_maps;
static int pending_hanging_count, pending_map_count;
static CartRecord *pending_carts;
static int pending_cart_count;
static u32 pending_packs_bytes;
static u8 *pending_signs;
static u32 pending_signs_bytes;
static char pending_world_name[WORLD_NAME_CHARS + 1];
static u8 *pending_names;
static u8 *pending_books;
static u32 pending_books_bytes;
static u32 pending_names_bytes;

static u8 *read_blob(FILE *file, u32 bytes)
{
	u8 *data = malloc(bytes ? bytes : 1);
	if (data && fread(data, 1, bytes, file) != bytes) { free(data); return NULL; }
	return data;
}

/* The player record and armour as they were before stacks carried enchantments. */
typedef struct {
	f32 health, food, exhaustion;
	u32 experience;
	u8 hotbar_selection;
	u8 reserved[3];
	ItemStackV11 items[INVENTORY_SLOTS];
	ItemStackV11 held_stack;
} PlayerSaveV11;

/* Version 12 stacks had no name number. */
typedef struct {
	f32 health, food, exhaustion;
	u32 experience;
	u8 hotbar_selection;
	u8 reserved[3];
	ItemStackV12 items[INVENTORY_SLOTS];
	ItemStackV12 held_stack;
} PlayerSaveV12;

static ItemStack widen12(ItemStackV12 was)
{
	ItemStack s = { 0 };
	s.item = was.item;
	s.count = was.count;
	s.wear = was.wear;
	memcpy(s.ench, was.ench, sizeof s.ench);
	s.repair = was.repair;
	return s;
}

static ItemStack widen(ItemStackV11 was)
{
	ItemStack s = { 0 };
	s.item = was.item;
	s.count = was.count;
	s.wear = was.wear;
	return s;
}

/* Whether a section goes with the player from one dimension to the other. The rest belongs to the dimension its file is for. */
static int section_travels(u32 id)
{
	switch (id) {
	case SECTION_PLAYER: case SECTION_ARMOR: case SECTION_BED: case SECTION_WEATHER: case SECTION_NAMES: case SECTION_WORLD_NAME: case SECTION_EFFECTS:
	case SECTION_ACHIEVEMENTS: case SECTION_ABSORPTION: case SECTION_MAPS: case SECTION_STATS: case SECTION_BOOKS:
		return 1;
	default:
		return 0;
	}
}

/* place_only leaves out what goes with the player. */
static void read_sections(FILE *file, PlayerSave *player, int *has_player, int place_only)
{
	SectionHeader header;
	free(pending_bdata); free(pending_tiles); free(pending_signs); free(pending_mobs); free(pending_packs);
	pending_bdata = pending_tiles = pending_signs = pending_mobs = pending_packs = NULL;
	pending_has_armor = 0;
	free(pending_names);
	pending_names = NULL;
	free(pending_books);
	pending_books = NULL;
	memset(pending_world_name, 0, sizeof pending_world_name);
	pending_has_bed = 0;
	memset(pending_effects, 0, sizeof pending_effects);
	pending_leaf_count = 0;
	pending_achievements = 0;
	pending_absorption = 0.0f;
	pending_has_weather = 0;
	pending_boat_count = 0;
	free(pending_carts);
	pending_carts = NULL;
	pending_cart_count = 0;
	free(pending_hangings);
	free(pending_maps);
	free(pending_traders);
	free(pending_progress);
	pending_progress = NULL;
	pending_hangings = NULL;
	pending_maps = NULL;
	pending_traders = NULL;
	pending_hanging_count = pending_map_count = pending_trader_count = 0;
	pending_village_count = 0;
	pending_pig_count = 0;
	while (fread(&header, sizeof(header), 1, file) == 1) {
		if (place_only && section_travels(header.id)) {
			if (fseek(file, (long)header.bytes, SEEK_CUR) != 0) return;
		} else if (header.id == SECTION_PLAYER && header.bytes == sizeof(*player)) {
			if (fread(player, sizeof(*player), 1, file) != 1) return;
			*has_player = 1;
		} else if (header.id == SECTION_PLAYER && header.bytes == sizeof(PlayerSaveV11)) {
			PlayerSaveV11 was;
			int i;
			if (fread(&was, sizeof was, 1, file) != 1) return;
			memset(player, 0, sizeof *player);
			player->health = was.health; player->food = was.food; player->exhaustion = was.exhaustion;
			player->experience = was.experience; player->hotbar_selection = was.hotbar_selection;
			for (i = 0; i < INVENTORY_SLOTS; ++i) player->items[i] = widen(was.items[i]);
			player->held_stack = widen(was.held_stack);
			*has_player = 1;
		} else if (header.id == SECTION_PLAYER && header.bytes == sizeof(PlayerSaveV12)) {
			PlayerSaveV12 was;
			int i;
			if (fread(&was, sizeof was, 1, file) != 1) return;
			memset(player, 0, sizeof *player);
			player->health = was.health; player->food = was.food; player->exhaustion = was.exhaustion;
			player->experience = was.experience; player->hotbar_selection = was.hotbar_selection;
			for (i = 0; i < INVENTORY_SLOTS; ++i) player->items[i] = widen12(was.items[i]);
			player->held_stack = widen12(was.held_stack);
			*has_player = 1;
		} else if (header.id == SECTION_ARMOR && header.bytes == 4 * sizeof(ItemStackV12)) {
			ItemStackV12 was[4];
			int i;
			if (fread(was, sizeof was, 1, file) != 1) return;
			for (i = 0; i < 4; ++i) pending_armor[i] = widen12(was[i]);
			pending_has_armor = 1;
		} else if (header.id == SECTION_WORLD_NAME && header.bytes == sizeof pending_world_name) {
			if (fread(pending_world_name, sizeof pending_world_name, 1, file) != 1) return;
		} else if (header.id == SECTION_BOOKS && header.bytes <= BOOK_MAX * (2 + BOOK_PAGES * BOOK_LINES * (BOOK_LINE_CHARS + 1))) {
			pending_books = read_blob(file, header.bytes);
			pending_books_bytes = header.bytes;
			if (!pending_books) return;
		} else if (header.id == SECTION_NAMES && header.bytes <= ITEM_NAMES_MAX * (ITEM_NAME_CHARS + 1)) {
			pending_names = read_blob(file, header.bytes);
			pending_names_bytes = header.bytes;
			if (!pending_names) return;
		} else if (header.id == SECTION_ARMOR && header.bytes == 4 * sizeof(ItemStackV11)) {
			ItemStackV11 was[4];
			int i;
			if (fread(was, sizeof was, 1, file) != 1) return;
			for (i = 0; i < 4; ++i) pending_armor[i] = widen(was[i]);
			pending_has_armor = 1;
		} else if (header.id == SECTION_BDATA && header.bytes < (1u << 20)) {
			pending_bdata = read_blob(file, header.bytes);
			pending_bdata_bytes = header.bytes;
			if (!pending_bdata) return;
		} else if (header.id == SECTION_TILES && header.bytes < (1u << 20)) {
			pending_tiles = read_blob(file, header.bytes);
			pending_tiles_bytes = header.bytes;
			if (!pending_tiles) return;
		} else if (header.id == SECTION_SIGNS && header.bytes < (1u << 16)) {
			pending_signs = read_blob(file, header.bytes);
			pending_signs_bytes = header.bytes;
			if (!pending_signs) return;
		} else if ((header.id == SECTION_MOBS && header.bytes % MOB_RECORD_OLD_BYTES == 0 && header.bytes < (1u << 16)) ||
			(header.id == SECTION_PETS && header.bytes % MOB_RECORD_PET_BYTES == 0 && header.bytes < (1u << 16)) ||
			(header.id == SECTION_LEASHED_PETS && header.bytes % MOB_RECORD_LEASH_BYTES == 0 && header.bytes < (1u << 16)) ||
			(header.id == SECTION_GEARED_MOBS && header.bytes % sizeof(MobRecord) == 0 && header.bytes < (1u << 18))) {
			pending_mobs_stride = header.id == SECTION_GEARED_MOBS ? (int)sizeof(MobRecord) : header.id == SECTION_LEASHED_PETS ? MOB_RECORD_LEASH_BYTES : header.id == SECTION_PETS ? MOB_RECORD_PET_BYTES : MOB_RECORD_OLD_BYTES;
			free(pending_mobs);
			pending_mobs = read_blob(file, header.bytes);
			pending_mobs_bytes = header.bytes;
			if (!pending_mobs) return;
		} else if (header.id == SECTION_VILLAGES && header.bytes && header.bytes <= sizeof pending_villages && header.bytes % sizeof(VillageRecord) == 0) {
			if (fread(pending_villages, 1, header.bytes, file) != header.bytes) return;
			pending_village_count = (int)(header.bytes / sizeof(VillageRecord));
		} else if (header.id == SECTION_STATS && header.bytes == sizeof(Progress)) {
			free(pending_progress);
			pending_progress = (Progress *)read_blob(file, header.bytes);
			if (!pending_progress) return;
		} else if (header.id == SECTION_TRADERS && header.bytes <= TRADER_MAX * sizeof(Trader) && header.bytes % sizeof(Trader) == 0) {
			free(pending_traders);
			pending_traders = (Trader *)read_blob(file, header.bytes);
			pending_trader_count = (int)(header.bytes / sizeof(Trader));
			if (!pending_traders) return;
		} else if (header.id == SECTION_HANGINGS && header.bytes <= HANGING_MAX * sizeof(Hanging) && header.bytes % sizeof(Hanging) == 0) {
			free(pending_hangings);
			pending_hangings = (Hanging *)read_blob(file, header.bytes);
			pending_hanging_count = (int)(header.bytes / sizeof(Hanging));
			if (!pending_hangings) return;
		} else if (header.id == SECTION_MAPS && header.bytes <= MAP_MAX * sizeof(MapData) && header.bytes % sizeof(MapData) == 0) {
			free(pending_maps);
			pending_maps = (MapData *)read_blob(file, header.bytes);
			pending_map_count = (int)(header.bytes / sizeof(MapData));
			if (!pending_maps) return;
		} else if (header.id == SECTION_CARTS && header.bytes <= CART_MAX * sizeof(CartRecord) && header.bytes % sizeof(CartRecord) == 0) {
			free(pending_carts);
			pending_carts = (CartRecord *)read_blob(file, header.bytes);
			pending_cart_count = (int)(header.bytes / sizeof(CartRecord));
			if (!pending_carts) return;
		} else if (header.id == SECTION_PACKS && header.bytes == PACK_MAX * PACK_SLOTS * sizeof(ItemStack)) {
			free(pending_packs);
			pending_packs = read_blob(file, header.bytes);
			pending_packs_bytes = header.bytes;
			if (!pending_packs) return;
		} else if (header.id == SECTION_WEATHER && header.bytes == sizeof pending_weather) {
			if (fread(&pending_weather, sizeof pending_weather, 1, file) != 1) return;
			pending_has_weather = 1;
		} else if (header.id == SECTION_EFFECTS && header.bytes <= sizeof pending_effects) {
			/* shorter in saves from before absorption */
			if (fread(pending_effects, 1, header.bytes, file) != header.bytes) return;
		} else if (header.id == SECTION_LEAF_DECAY && header.bytes <= sizeof pending_leaves && header.bytes % sizeof pending_leaves[0] == 0) {
			if (fread(pending_leaves, 1, header.bytes, file) != header.bytes) return;
			pending_leaf_count = (int)(header.bytes / sizeof pending_leaves[0]);
		} else if (header.id == SECTION_ABSORPTION && header.bytes == sizeof pending_absorption) {
			if (fread(&pending_absorption, sizeof pending_absorption, 1, file) != 1) return;
		} else if (header.id == SECTION_ACHIEVEMENTS && header.bytes == sizeof pending_achievements) {
			if (fread(&pending_achievements, sizeof pending_achievements, 1, file) != 1) return;
		} else if (header.id == SECTION_BED && header.bytes == sizeof pending_bed) {
			if (fread(pending_bed, sizeof pending_bed, 1, file) != 1) return;
			pending_has_bed = 1;
		} else if (header.id == SECTION_BOATS && header.bytes <= sizeof pending_boats && header.bytes % sizeof pending_boats[0] == 0) {
			if (fread(pending_boats, 1, header.bytes, file) != header.bytes) return;
			pending_boat_count = (int)(header.bytes / sizeof pending_boats[0]);
		} else if (header.id == SECTION_PIGS && header.bytes <= sizeof pending_pigs && header.bytes % sizeof pending_pigs[0] == 0) {
			if (fread(pending_pigs, 1, header.bytes, file) != header.bytes) return;
			pending_pig_count = (int)(header.bytes / sizeof pending_pigs[0]);
		} else if (header.id == SECTION_ARMOR && header.bytes == sizeof pending_armor) {
			if (fread(pending_armor, sizeof pending_armor, 1, file) != 1) return;
			pending_has_armor = 1;
		} else if (fseek(file, (long)header.bytes, SEEK_CUR) != 0) {
			return;
		}
	}
}

/* Writes seed, player state and every block edit. Returns 0 if there is no SD card or the write fails, and the previous save is then untouched. */
int save_world(void)
{
	WorldFileHeader header;
	char path[64];
	FILE *file;
	int ok;
	if (!sd_ready || !world_active) return 0;
	blockticks_settle();
	recover_world_file(world_seed, world_dimension);
	world_file_path(path, sizeof(path), world_seed, world_dimension, WORLD_FILE_NEW);
	file = fopen(path, "wb");
	if (!file) return 0;
	header.magic = WORLD_MAGIC;
	header.version = WORLD_VERSION;
	header.seed = world_seed;
	header.edit_count = block_edit_count;
	header.player_x = player_x;
	header.player_y = player_y;
	header.player_z = player_z;
	header.yaw = yaw;
	header.pitch = pitch;
	header.selected_block = selected_block;
	ok = fwrite(&header, sizeof(header), 1, file) == 1 && fwrite(&world_settings, sizeof(world_settings), 1, file) == 1;
	if (ok && block_edit_count) ok = fwrite(block_edits, sizeof(BlockEdit), block_edit_count, file) == block_edit_count;
	/* the name comes first, so the world list finds it without reading the rest */
	if (ok) ok = write_section(file, SECTION_WORLD_NAME, world_name, sizeof world_name);
	if (ok) {
		PlaceRecord place = { save_serial + 1, world_dimension };
		ok = write_section(file, SECTION_PLACE, &place, sizeof place);
	}
	if (ok) {
		PlayerSave player;
		capture_player(&player);
		ok = write_section(file, SECTION_PLAYER, &player, sizeof(player));
	}
	if (ok) ok = write_section(file, SECTION_ARMOR, armor, sizeof(ItemStack) * 4);
	if (ok) {
		u32 bytes = 0;
		u8 *blob = names_pack(&bytes);
		if (blob) { if (bytes) ok = write_section(file, SECTION_NAMES, blob, bytes); free(blob); } else ok = 0; /* out of memory: a file without this section would lose it */
	}
	if (ok) {
		u32 bytes;
		u8 *blob = books_pack(&bytes);
		if (blob) { if (bytes) ok = write_section(file, SECTION_BOOKS, blob, bytes); free(blob); } else ok = 0;
	}
	if (ok) ok = write_section(file, SECTION_EFFECTS, effects, sizeof effects);
	if (ok) ok = write_section(file, SECTION_ABSORPTION, &absorption, sizeof absorption);
	if (ok) {
		static DecayCell cells[DECAY_MAX];
		int count = leaf_decay_pack(cells);
		if (count) ok = write_section(file, SECTION_LEAF_DECAY, cells, (u32)count * sizeof cells[0]);
	}
	if (ok) {
		u32 bits = achievements_save();
		ok = write_section(file, SECTION_ACHIEVEMENTS, &bits, sizeof bits);
	}
	if (ok) {
		s32 bed[4] = { bed_set, bed_x, bed_y, bed_z };
		ok = write_section(file, SECTION_BED, bed, sizeof bed);
	}
	if (ok) {
		f32 boats[BOAT_MAX][4];
		int count = boats_pack(boats);
		if (count) ok = write_section(file, SECTION_BOATS, boats, (u32)count * sizeof boats[0]);
	}
	if (ok) ok = write_section(file, SECTION_STATS, &progress, sizeof progress);
	if (ok) {
		VillageRecord records[VILLAGE_MAX];
		int count = villages_save(records, VILLAGE_MAX);
		if (count) ok = write_section(file, SECTION_VILLAGES, records, (u32)count * sizeof records[0]);
	}
	if (ok) {
		Trader *records = malloc(TRADER_MAX * sizeof *records);
		ok = records != NULL;
		if (ok) {
			int count = trade_pack(records);
			if (count) ok = write_section(file, SECTION_TRADERS, records, (u32)count * sizeof records[0]);
			free(records);
		}
	}
	if (ok) {
		static Hanging records[HANGING_MAX];
		int count = hangings_pack(records);
		if (count) ok = write_section(file, SECTION_HANGINGS, records, (u32)count * sizeof records[0]);
	}
	if (ok) {
		MapData *records = malloc(MAP_MAX * sizeof *records);
		ok = records != NULL;
		if (ok) {
			int count = maps_pack(records);
			if (count) ok = write_section(file, SECTION_MAPS, records, (u32)count * sizeof records[0]);
			free(records);
		}
	}
	if (ok) {
		CartRecord *records = malloc(CART_MAX * sizeof *records);
		ok = records != NULL;
		if (ok) {
			int count = carts_pack(records);
			if (count) ok = write_section(file, SECTION_CARTS, records, (u32)count * sizeof records[0]);
			free(records);
		}
	}
	if (ok) {
		MobRecord *records = malloc((MOB_STASH_MAX + MOB_MAX) * sizeof *records);
		ok = records != NULL;
		if (ok) {
			int count = mobs_pack(records);
			if (count) ok = write_section(file, SECTION_GEARED_MOBS, records, (u32)count * sizeof *records);
			free(records);
		}
	}
	if (ok) {
		u32 bytes;
		const void *chests = mobs_packs(&bytes);
		if (chests) ok = write_section(file, SECTION_PACKS, chests, bytes);
	}
	if (ok) {
		WeatherRecord weather;
		weather_save(&weather);
		ok = write_section(file, SECTION_WEATHER, &weather, sizeof weather);
	}
	if (ok) {
		u32 bytes = 0;
		u8 *blob = signs_pack(&bytes);
		if (blob) { if (bytes) ok = write_section(file, SECTION_SIGNS, blob, bytes); free(blob); } else ok = 0;
	}
	if (ok) {
		u32 bytes = 0;
		u8 *blob;
		chest_lids_reset();
		blob = bdata_pack(&bytes);
		if (blob) { ok = write_section(file, SECTION_BDATA, blob, bytes); free(blob); } else ok = 0;
	}
	if (ok) {
		u32 bytes = 0;
		u8 *blob = tile_pack(&bytes);
		if (blob) { ok = write_section(file, SECTION_TILES, blob, bytes); free(blob); } else ok = 0;
	}
	if (fclose(file) != 0) ok = 0;
	if (ok) ok = replace_world_file(world_seed, world_dimension);
	if (ok) {
		world_edits_dirty = 0;
		++save_serial;
	} else remove(path);
	return ok;
}

/* Removes a saved world's files. Returns 0 if there is no SD card or the file cannot be removed. */
int delete_world(u32 seed)
{
	char path[64];
	int d, ok = 0;
	if (!sd_ready) return 0;
	/* the Overworld's file last, since the list goes by it: a delete that is cut off can be done again */
	for (d = DIM_COUNT - 1; d >= 0; --d) {
		/* the leftovers of a cut save first, or they would bring the world back */
		world_file_path(path, sizeof(path), seed, d, WORLD_FILE_NEW);
		remove(path);
		world_file_path(path, sizeof(path), seed, d, WORLD_FILE_OLD);
		remove(path);
		world_file_path(path, sizeof(path), seed, d, WORLD_FILE);
		ok = remove(path) == 0;
	}
	return ok;
}

#define WORLD_LOAD_LIMIT 3.0e7f /* 1.7.10 ends the world here */

/* A world file in memory, not yet applied. The pending_ variables hold its sections. */
typedef struct {
	WorldFileHeader header;
	WorldSettings settings;
	BlockEdit *edits;
	u32 edit_capacity;
	PlayerSave player;
	int has_player;
} LoadedWorld;

/* Reads and checks one dimension's file. Returns 1 when it is all there, 0 when there is no such file and -1 when it cannot be read. */
static int read_world_file(u32 seed, int dimension, int place_only, LoadedWorld *in)
{
	char path[64];
	FILE *file;
	int ok = 0;
	in->edits = NULL;
	in->edit_capacity = 0;
	in->has_player = 0;
	recover_world_file(seed, dimension);
	world_file_path(path, sizeof(path), seed, dimension, WORLD_FILE);
	file = fopen(path, "rb");
	if (!file) return 0;
	if (read_world_header(file, &in->header, &in->settings) && in->header.seed == seed && in->header.edit_count <= WORLD_MAX_EDITS) {
		ok = 1;
		loaded_world_version = in->header.version;
		if (in->header.edit_count) {
			in->edits = malloc(in->header.edit_count * sizeof(BlockEdit));
			ok = in->edits && fread(in->edits, sizeof(BlockEdit), in->header.edit_count, file) == in->header.edit_count;
			if (ok && in->header.version < 14) {
				u32 n;
				for (n = 0; n < in->header.edit_count; ++n) in->edits[n].block = ((const u8 *)&in->edits[n])[offsetof(BlockEdit, y) + 1];
			}
		}
		if (ok) {
			/* a damaged edit would be written outside its chunk or name a block that does not exist */
			u32 i, kept = 0;
			for (i = 0; i < in->header.edit_count; ++i)
				if (in->edits[i].y < CHUNK_HEIGHT && is_block_id(in->edits[i].block)) in->edits[kept++] = in->edits[i];
			in->edit_capacity = in->header.edit_count;
			in->header.edit_count = kept;
			read_sections(file, &in->player, &in->has_player, place_only);
		}
	}
	fclose(file);
	if (ok) return 1;
	free(in->edits);
	in->edits = NULL;
	return -1;
}

/* What the file says of the dimension it is for. The state before it has been reset. */
static void apply_place(LoadedWorld *in)
{
	int i;
	leaf_decay_load(pending_leaves, pending_leaf_count);
	boats_unpack((const f32 (*)[4])pending_boats, pending_boat_count);
	carts_unpack(pending_carts, pending_cart_count);
	hangings_unpack(pending_hangings, pending_hanging_count);
	trade_unpack(pending_traders, pending_trader_count);
	villages_load(pending_villages, pending_village_count);
	free(pending_hangings);
	free(pending_traders);
	free(pending_carts);
	pending_hangings = NULL;
	pending_traders = NULL;
	pending_carts = NULL;
	pending_hanging_count = pending_trader_count = pending_cart_count = 0;
	for (i = 0; i < pending_pig_count; ++i) {
		MobRecord pig = { pending_pigs[i][0], pending_pigs[i][1], pending_pigs[i][2], pending_pigs[i][3], pending_pigs[i][4], 0.0f, MOB_PIG, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, { 0 } };
		mobs_unpack((const u8 *)&pig, 1, (int)sizeof pig);
	}
	if (pending_packs) mobs_packs_restore(pending_packs, pending_packs_bytes);
	if (pending_mobs) mobs_unpack(pending_mobs, (int)(pending_mobs_bytes / (u32)pending_mobs_stride), pending_mobs_stride);
	if (pending_bdata) bdata_unpack(pending_bdata, pending_bdata_bytes);
	if (pending_tiles) {
		tile_unpack(pending_tiles, pending_tiles_bytes, loaded_world_version);
		if (loaded_world_version < 10u) tile_reset();
		else {
			int t, k;
			for (t = 0; t < TILE_MAX; ++t)
				for (k = 0; k < TILE_SLOTS; ++k) tiles[t].slots[k] = migrate_stack(tiles[t].slots[k]);
		}
	}
	if (pending_signs) signs_unpack(pending_signs, pending_signs_bytes);
	free(pending_bdata); free(pending_tiles); free(pending_signs); free(pending_mobs); free(pending_packs);
	pending_bdata = pending_tiles = pending_signs = pending_mobs = pending_packs = NULL;
	block_edits = in->edits;
	block_edit_count = in->header.edit_count;
	block_edit_capacity = in->edit_capacity;
	rebuild_block_edit_index();
	if (in->header.version < 12u) {
		/* the oak door's sixteen variants were sixteen ids: now one id, the variant in the data byte */
		u32 n;
		for (n = 0; n < block_edit_count; ++n) {
			int variant = (int)block_edits[n].block - BLOCK_OAK_DOOR;
			if (variant <= 0 || variant > 15) continue;
			block_edits[n].block = BLOCK_OAK_DOOR;
			bdata_set(block_edits[n].x, block_edits[n].y, block_edits[n].z, (u8)variant);
		}
	}
	spawner_rescan();
	farm_rescan();
	redstone_rescan();
}

/* And of the player, with everything the player takes along. */
static void apply_player(const LoadedWorld *in)
{
	pending_world_name[WORLD_NAME_CHARS] = 0;
	strcpy(world_name, pending_world_name[0] ? pending_world_name : "New World");
	if (in->has_player) restore_player(&in->player);
	if (pending_has_armor) {
		int i;
		for (i = 0; i < 4; ++i) armor[i] = migrate_stack(pending_armor[i]);
	}
	if (pending_has_weather) weather_load(&pending_weather);
	bed_set = pending_has_bed ? pending_bed[0] : 0;
	bed_x = pending_bed[1]; bed_y = pending_bed[2]; bed_z = pending_bed[3];
	memcpy(effects, pending_effects, sizeof effects);
	achievements_load(pending_achievements);
	absorption = pending_absorption >= 0.0f && pending_absorption <= 20.0f ? pending_absorption : 0.0f;
	maps_unpack(pending_maps, pending_map_count);
	if (pending_progress) progress = *pending_progress;
	if (pending_names) names_unpack(pending_names, pending_names_bytes);
	if (pending_books) books_unpack(pending_books, pending_books_bytes);
	free(pending_maps);
	free(pending_progress);
	free(pending_books);
	free(pending_names);
	pending_maps = NULL;
	pending_progress = NULL;
	pending_books = NULL;
	pending_names = NULL;
	pending_map_count = 0;
}

/* Reads a saved world, in the dimension it was left in. The current state is only replaced once the whole file has been read and checked. */
int load_world(u32 seed)
{
	LoadedWorld in;
	int dimension, d;
	u32 serial;
	/* a save cut off between its renames is one of the two */
	for (d = 0; d < DIM_COUNT; ++d) recover_world_file(seed, d);
	dimension = saved_dimension(seed, &serial);
	if (read_world_file(seed, dimension, 0, &in) != 1) {
		/* a damaged Nether still leaves the Overworld as it was on the way in */
		if (dimension == DIM_OVERWORLD || read_world_file(seed, dimension = DIM_OVERWORLD, 0, &in) != 1) return 0;
	}
	reset_world_state();
	world_seed = in.header.seed;
	world_dimension = (u8)dimension;
	world_settings = in.settings;
	save_serial = serial;
	reset_survival_state();
	update_light_curve();
	set_fluid_rules();
	apply_player(&in);
	apply_place(&in);
	yaw = isfinite(in.header.yaw) ? in.header.yaw : 0.0f;
	pitch = isfinite(in.header.pitch) ? in.header.pitch : 0.0f;
	selected_block = in.header.selected_block;
	choose_spawn();
	if (fabsf(in.header.player_x) < WORLD_LOAD_LIMIT && fabsf(in.header.player_z) < WORLD_LOAD_LIMIT && isfinite(in.header.player_y)) {
		place_player(in.header.player_x, in.header.player_z);
		player_y = in.header.player_y;
	} else {
		place_player(spawn_x, spawn_z); /* a damaged position, or not a number */
	}
	world_active = 1;
	unstick_player();
	return 1;
}

/* Puts the current dimension away in its file and brings the other one into memory, new if the player has never been there. The player and
 * all they carry stay as they are; where they arrive is for the caller to say. When either file fails nothing happens and 0 comes back.
 * Forced, it goes on without a save: a player who died has to get out. */
int switch_dimension(int dimension, int forced)
{
	LoadedWorld in;
	TileEntity ender, *tile;
	int found;
	if (!save_world() && !forced) return 0;
	found = read_world_file(world_seed, dimension, 1, &in);
	/* whoever is in another dimension came from the Overworld, so its file is there: going on without it would write an empty world over it */
	if (found < 0 || (!found && dimension == DIM_OVERWORLD)) return 0;
	tile = tile_find(ENDER_TILE_X, 0, ENDER_TILE_X);
	if (tile) ender = *tile;
	portal_put_away(world_dimension);
	unload_world();
	reset_place_state();
	world_dimension = (u8)dimension;
	update_light_curve();
	set_fluid_rules();
	if (found == 1) apply_place(&in);
	if (tile && (tile = tile_open(ENDER_TILE_X, 0, ENDER_TILE_X, TILE_CHEST))) *tile = ender;
	portal_bring_back(world_dimension);
	return 1;
}

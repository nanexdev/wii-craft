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
#include "gameplay.h"
#include "items.h"
#include "lighting.h"
#include "menu.h"
#include "state.h"
#include "survival.h"
#include "terrain.h"
#include "world.h"
#include "worldgen.h"

/* Reads the settings file. A missing or short file keeps the defaults. The brightness byte follows the toggles. */
void load_options(void)
{
	u8 saved[OPT_COUNT + 1 + SOUND_CATEGORY_COUNT];
	FILE *file = fopen(OPTIONS_FILE, "rb");
	size_t got;
	int i;
	if (!file) return;
	got = fread(saved, 1, sizeof(saved), file);
	if (got >= OPT_COUNT)
		for (i = 0; i < OPT_COUNT; ++i) option_on[i] = saved[i] ? 1 : 0;
	if (got > OPT_COUNT && saved[OPT_COUNT] < BRIGHTNESS_LEVELS) brightness_level = saved[OPT_COUNT];
	if (got >= sizeof(saved))
		for (i = 0; i < SOUND_CATEGORY_COUNT; ++i)
			sound_set_category_volume((SoundCategory)i, saved[OPT_COUNT + 1 + i]);
	fclose(file);
}

int save_options(void)
{
	u8 saved[OPT_COUNT + 1 + SOUND_CATEGORY_COUNT];
	FILE *file = fopen(OPTIONS_FILE, "wb");
	int i, ok;
	if (!file) return 0;
	for (i = 0; i < OPT_COUNT; ++i) saved[i] = option_on[i];
	saved[OPT_COUNT] = brightness_level;
	for (i = 0; i < SOUND_CATEGORY_COUNT; ++i) saved[OPT_COUNT + 1 + i] = sound_get_category_volume((SoundCategory)i);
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

static void world_file_path(char *path, size_t size, u32 seed)
{
	snprintf(path, size, WORLD_DIRECTORY "/world_%08x.wbw", (unsigned)seed);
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

/* Lists saved worlds by file name, since each name holds its seed. Headers give the mode and difficulty. */
/* The name section of an open world file, just past the header: after the edits, before everything else. */
static void read_world_name(FILE *file, const WorldFileHeader *header, char *name)
{
	SectionHeader section;
	strcpy(name, "New World");
	if (header->edit_count > WORLD_MAX_EDITS || fseek(file, (long)(header->edit_count * sizeof(BlockEdit)), SEEK_CUR)) return;
	if (fread(&section, sizeof section, 1, file) != 1 || section.id != SECTION_WORLD_NAME || section.bytes != WORLD_NAME_CHARS + 1) return;
	if (fread(name, WORLD_NAME_CHARS + 1, 1, file) != 1) strcpy(name, "New World");
	name[WORLD_NAME_CHARS] = 0;
}

void scan_saved_worlds(void)
{
	DIR *dir;
	struct dirent *entry;
	saved_world_count = 0;
	if (sd_ready) {
		dir = opendir(WORLD_DIRECTORY);
		if (dir) {
			while (saved_world_count < MAX_SAVED_WORLDS && (entry = readdir(dir))) {
				unsigned int seed;
				char path[300];
				WorldFileHeader header;
				WorldSettings settings;
				FILE *file;
				if (sscanf(entry->d_name, "world_%8x.wbw", &seed) != 1) continue;
				snprintf(path, sizeof(path), WORLD_DIRECTORY "/%s", entry->d_name);
				file = fopen(path, "rb");
				if (!file) continue;
				if (read_world_header(file, &header, &settings) && header.seed == seed) {
					saved_worlds[saved_world_count].seed = seed;
					saved_worlds[saved_world_count].settings = settings;
					read_world_name(file, &header, saved_worlds[saved_world_count].name);
					++saved_world_count;
				}
				fclose(file);
			}
			closedir(dir);
		}
	}
	if (world_selection >= saved_world_count) world_selection = 0;
}

/* Unloads all chunks and drops edits and queued fluid and light work, ready for another world. The day clock restarts at dawn. */
void reset_world_state(void)
{
	int i;
	day_epoch = gettime();
	for (i = 0; i < CHUNK_SLOT_COUNT; ++i)
		if (world_chunks[i].valid) unload_chunk(&world_chunks[i]);
	memset(chunk_grid, 0, sizeof(chunk_grid));
	world_chunks_initialized = 0;
	for (i = 0; i < FLUID_COUNT; ++i) {
		fluid_queues[i].head = 0;
		fluid_queues[i].count = 0;
	}
	light_add_queue.head = 0;
	light_add_queue.count = 0;
	light_remove_queue.head = 0;
	light_remove_queue.count = 0;
	reset_block_edits();
	world_edits_dirty = 0;
	target_valid = 0;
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
	return stack;
}

static void restore_player(const PlayerSave *save)
{
	int i;
	health = save->health;
	food = save->food;
	exhaustion = save->exhaustion;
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
static WeatherRecord pending_weather;
static int pending_has_weather;
static f32 pending_boats[BOAT_MAX][4];
static int pending_boat_count;
static f32 pending_pigs[MOB_MAX][5]; /* builds before the mob section saved only saddled pigs */
static int pending_pig_count;
static u8 *pending_mobs;
static u32 pending_mobs_bytes;
static u8 *pending_signs;
static u32 pending_signs_bytes;
static char pending_world_name[WORLD_NAME_CHARS + 1];
static u8 *pending_names;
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

static void read_sections(FILE *file, PlayerSave *player, int *has_player)
{
	SectionHeader header;
	free(pending_bdata); free(pending_tiles); free(pending_signs); free(pending_mobs);
	pending_bdata = pending_tiles = pending_signs = pending_mobs = NULL;
	pending_has_armor = 0;
	free(pending_names);
	pending_names = NULL;
	memset(pending_world_name, 0, sizeof pending_world_name);
	pending_has_bed = 0;
	memset(pending_effects, 0, sizeof pending_effects);
	pending_has_weather = 0;
	pending_boat_count = 0;
	pending_pig_count = 0;
	while (fread(&header, sizeof(header), 1, file) == 1) {
		if (header.id == SECTION_PLAYER && header.bytes == sizeof(*player)) {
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
		} else if (header.id == SECTION_MOBS && header.bytes < (1u << 16) && header.bytes % sizeof(MobRecord) == 0) {
			pending_mobs = read_blob(file, header.bytes);
			pending_mobs_bytes = header.bytes;
			if (!pending_mobs) return;
		} else if (header.id == SECTION_WEATHER && header.bytes == sizeof pending_weather) {
			if (fread(&pending_weather, sizeof pending_weather, 1, file) != 1) return;
			pending_has_weather = 1;
		} else if (header.id == SECTION_EFFECTS && header.bytes == sizeof pending_effects) {
			if (fread(pending_effects, sizeof pending_effects, 1, file) != 1) return;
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

/* Writes seed, player state and every block edit. Returns 0 if there is no SD card or the write fails. */
int save_world(void)
{
	WorldFileHeader header;
	char path[64];
	FILE *file;
	int ok;
	if (!sd_ready || !world_active) return 0;
	world_file_path(path, sizeof(path), world_seed);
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
		PlayerSave player;
		capture_player(&player);
		ok = write_section(file, SECTION_PLAYER, &player, sizeof(player));
	}
	if (ok) ok = write_section(file, SECTION_ARMOR, armor, sizeof(ItemStack) * 4);
	if (ok) {
		u32 bytes = 0;
		u8 *blob = names_pack(&bytes);
		if (blob) { if (bytes) ok = write_section(file, SECTION_NAMES, blob, bytes); free(blob); }
	}
	if (ok) ok = write_section(file, SECTION_EFFECTS, effects, sizeof effects);
	if (ok) {
		s32 bed[4] = { bed_set, bed_x, bed_y, bed_z };
		ok = write_section(file, SECTION_BED, bed, sizeof bed);
	}
	if (ok) {
		f32 boats[BOAT_MAX][4];
		int count = boats_pack(boats);
		if (count) ok = write_section(file, SECTION_BOATS, boats, (u32)count * sizeof boats[0]);
	}
	if (ok) {
		MobRecord *records = malloc((MOB_STASH_MAX + MOB_MAX) * sizeof *records);
		ok = records != NULL;
		if (ok) {
			int count = mobs_pack(records);
			if (count) ok = write_section(file, SECTION_MOBS, records, (u32)count * sizeof *records);
			free(records);
		}
	}
	if (ok) {
		WeatherRecord weather;
		weather_save(&weather);
		ok = write_section(file, SECTION_WEATHER, &weather, sizeof weather);
	}
	if (ok) {
		u32 bytes = 0;
		u8 *blob = signs_pack(&bytes);
		if (blob) { if (bytes) ok = write_section(file, SECTION_SIGNS, blob, bytes); free(blob); }
	}
	if (ok) {
		u32 bytes = 0;
		u8 *blob;
		chest_lids_reset();
		blob = bdata_pack(&bytes);
		if (blob) { ok = write_section(file, SECTION_BDATA, blob, bytes); free(blob); }
	}
	if (ok) {
		u32 bytes = 0;
		u8 *blob = tile_pack(&bytes);
		if (blob) { ok = write_section(file, SECTION_TILES, blob, bytes); free(blob); }
	}
	if (fclose(file) != 0) ok = 0;
	if (ok) world_edits_dirty = 0;
	return ok;
}

/* Removes a saved world file. Returns 0 if there is no SD card or the file cannot be removed. */
int delete_world(u32 seed)
{
	char path[64];
	if (!sd_ready) return 0;
	world_file_path(path, sizeof(path), seed);
	return remove(path) == 0;
}

/* Reads a saved world. The current state is only replaced once the whole file has been read and checked. */
int load_world(u32 seed)
{
	WorldFileHeader header;
	WorldSettings settings;
	BlockEdit *edits = NULL;
	PlayerSave player;
	int has_player = 0;
	char path[64];
	FILE *file;
	int ok = 0;
	world_file_path(path, sizeof(path), seed);
	file = fopen(path, "rb");
	if (!file) return 0;
	if (read_world_header(file, &header, &settings) && header.seed == seed && header.edit_count <= WORLD_MAX_EDITS) {
		ok = 1;
		loaded_world_version = header.version;
		if (header.edit_count) {
			edits = malloc(header.edit_count * sizeof(BlockEdit));
			ok = edits && fread(edits, sizeof(BlockEdit), header.edit_count, file) == header.edit_count;
		}
		if (ok) read_sections(file, &player, &has_player);
	}
	fclose(file);
	if (!ok) {
		free(edits);
		return 0;
	}
	reset_world_state();
	world_seed = header.seed;
	world_settings = settings;
	reset_survival_state();
	pending_world_name[WORLD_NAME_CHARS] = 0;
	strcpy(world_name, pending_world_name[0] ? pending_world_name : "New World");
	if (has_player) restore_player(&player);
	if (pending_has_armor) {
		int i;
		for (i = 0; i < 4; ++i) armor[i] = migrate_stack(pending_armor[i]);
	}
	if (pending_has_weather) weather_load(&pending_weather);
	bed_set = pending_has_bed ? pending_bed[0] : 0;
	memcpy(effects, pending_effects, sizeof effects);
	bed_x = pending_bed[1]; bed_y = pending_bed[2]; bed_z = pending_bed[3];
	boats_unpack((const f32 (*)[4])pending_boats, pending_boat_count);
	{
		int i;
		for (i = 0; i < pending_pig_count; ++i) {
			MobRecord pig = { pending_pigs[i][0], pending_pigs[i][1], pending_pigs[i][2], pending_pigs[i][3], pending_pigs[i][4], 0.0f, MOB_PIG, 0, 0, 0, 0, 1, 1, 0 };
			mobs_unpack(&pig, 1);
		}
		if (pending_mobs) mobs_unpack((const MobRecord *)pending_mobs, (int)(pending_mobs_bytes / sizeof(MobRecord)));
	}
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
	if (pending_names) names_unpack(pending_names, pending_names_bytes);
	free(pending_names);
	pending_names = NULL;
	free(pending_bdata); free(pending_tiles); free(pending_signs); free(pending_mobs);
	pending_bdata = pending_tiles = pending_signs = pending_mobs = NULL;
	block_edits = edits;
	block_edit_count = header.edit_count;
	block_edit_capacity = header.edit_count;
	rebuild_block_edit_index();
	if (header.version < 12u) {
		/* the oak door's sixteen variants were sixteen ids: now one id, the variant in the data byte */
		u32 i;
		for (i = 0; i < block_edit_count; ++i) {
			int variant = (int)block_edits[i].block - BLOCK_OAK_DOOR;
			if (variant <= 0 || variant > 15) continue;
			block_edits[i].block = BLOCK_OAK_DOOR;
			bdata_set(block_edits[i].x, block_edits[i].y, block_edits[i].z, (u8)variant);
		}
	}
	farm_rescan();
	yaw = header.yaw;
	pitch = header.pitch;
	selected_block = header.selected_block;
	choose_spawn();
	place_player(header.player_x, header.player_z);
	player_y = header.player_y;
	world_active = 1;
	unstick_player();
	return 1;
}

#pragma once
#include "common.h"

/* Per cell data byte for blocks with BF_DATA: facing of furnaces and chests (a face number from 2 to 5), moisture of farmland, age of crops. Zero is the default and is not stored. */
u8 bdata_get(int x, int y, int z);
void bdata_set(int x, int y, int z, u8 value);
int bdata_room(void); /* no once the table is three quarters full: what is only for looks then goes without */
void bdata_reset(void);
/* Table contents for the world file. bdata_pack returns a malloc'd buffer the caller frees. */
u8 *bdata_pack(u32 *bytes);
void bdata_unpack(const u8 *data, u32 bytes);

/* Block entities: chest and furnace contents, with the furnace fire and cook clocks. */
enum { TILE_CHEST = 1, TILE_FURNACE = 2, TILE_BREWING = 3, TILE_DISPENSER = 4, TILE_HOPPER = 5, TILE_BEACON = 6 };
int tile_slot_count(int type);
#define TILE_SLOTS 27
#define TILE_MAX 256
typedef struct {
	s32 x, z;
	u8 y, type, used, spare;
	u16 burn, burn_max, cook, xp; /* furnace: ticks of fuel left, the fuel's total, cook ticks of 200, experience in hundredths */
	ItemStack slots[TILE_SLOTS]; /* chest: 27. furnace: 0 input, 1 fuel, 2 output */
} TileEntity;

/* A block entity as worlds before version 12 saved it. */
typedef struct {
	s32 x, z;
	u8 y, type, used, spare;
	u16 burn, burn_max, cook, xp;
	ItemStackV11 slots[TILE_SLOTS];
} TileEntityV11;
/* And as version 12 did, before stacks could be named. */
typedef struct {
	s32 x, z;
	u8 y, type, used, spare;
	u16 burn, burn_max, cook, xp;
	ItemStackV12 slots[TILE_SLOTS];
} TileEntityV12;
extern TileEntity tiles[TILE_MAX];
/* Every ender chest opens this one, kept as a chest at a place no block can be. It goes with the player from one dimension to the other. */
#define ENDER_TILE_X (-2000000000)
TileEntity *tile_find(int x, int y, int z);
TileEntity *tile_open(int x, int y, int z, int type); /* finds it or makes an empty one */
void tile_reset(void);
void tile_update(f32 ticks);
/* Called when a chest or furnace cell stops being one: its contents drop as items. */
void tile_block_removed(int x, int y, int z);
u8 *tile_pack(u32 *bytes);
void tile_unpack(const u8 *data, u32 bytes, u32 version); /* the layout that world version wrote */

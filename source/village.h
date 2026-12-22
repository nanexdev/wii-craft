#pragma once
#include "common.h"

/* Village, VillageCollection and VillageSiege of 1.7.10: what the wooden doors round the villagers make. */
#define VILLAGE_MAX 8
#define VILLAGE_DOORS 128

typedef struct {
	s32 x, y, z;
	s8 ix, iz; /* the step from the door to its inner side */
	u8 crowd; /* villagers sent to it lately */
	u32 seen; /* tick a villager was last near */
} VillageDoor;

typedef struct {
	u8 used;
	s8 reputation; /* the player's, -30 to 10 */
	u16 door_count, villagers, golems;
	int x, y, z, radius;
	u32 door_added, no_mating; /* ticks */
	VillageDoor doors[VILLAGE_DOORS];
} Village;

typedef struct { s32 x, y, z, reputation; } VillageRecord;

void villages_reset(void);
void villages_update(f32 ticks);
/* A villager stands here: the doors about are looked over in their turn. */
void village_villager_at(int x, int y, int z);
/* The nearest village whose edge is within reach of the point, or NULL. */
Village *village_near(f32 x, f32 y, f32 z, int reach);
int village_mating_allowed(const Village *v);
void village_stop_mating(Village *v);
void village_reputation(Village *v, int change);
VillageDoor *village_door_for(Village *v, int x, int y, int z);
int villages_save(VillageRecord *out, int max);
void villages_load(const VillageRecord *in, int count);

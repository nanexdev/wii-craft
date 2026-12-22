#include "chest.h"
#include "blockdata.h"
#include "blocks.h"
#include "lighting.h"
#include "world.h"

ChestLid chest_lids[CHEST_LID_MAX];
int chest_lid_count;

#define CHEST_OPEN_BIT 8u

static void set_open_bit(int x, int y, int z, int open)
{
	u8 data = bdata_get(x, y, z);
	u8 now = (u8)(open ? (data | CHEST_OPEN_BIT) : (data & ~CHEST_OPEN_BIT));
	if (now == data) return;
	bdata_set(x, y, z, now);
	mark_neighbourhood_dirty(x, z);
}

void chest_lid_set(int x, int y, int z, int open)
{
	int i;
	for (i = 0; i < chest_lid_count; ++i)
		if (chest_lids[i].x == x && chest_lids[i].y == y && chest_lids[i].z == z) {
			chest_lids[i].target = open;
			if (open) set_open_bit(x, y, z, 1);
			return;
		}
	if (!open || chest_lid_count >= CHEST_LID_MAX) return;
	chest_lids[chest_lid_count].x = x;
	chest_lids[chest_lid_count].y = y;
	chest_lids[chest_lid_count].z = z;
	chest_lids[chest_lid_count].progress = 0.0f;
	chest_lids[chest_lid_count].target = 1;
	++chest_lid_count;
	set_open_bit(x, y, z, 1);
}

void chest_lid_update(f32 dt)
{
	int i;
	for (i = 0; i < chest_lid_count; ++i) {
		ChestLid *lid = &chest_lids[i];
		int here = block_at(lid->x, lid->y, lid->z), gone = here != BLOCK_CHEST && here != BLOCK_TRAPPED_CHEST;
		lid->progress += (lid->target ? 2.0f : -2.0f) * dt;
		if (lid->progress > 1.0f) lid->progress = 1.0f;
		if (gone || (lid->progress <= 0.0f && !lid->target)) {
			if (!gone) set_open_bit(lid->x, lid->y, lid->z, 0);
			chest_lids[i] = chest_lids[--chest_lid_count];
			--i;
		}
	}
}

void chest_lids_reset(void)
{
	/* leave no open bits behind: a world loaded or left with a chest open shows it shut */
	int i;
	for (i = 0; i < chest_lid_count; ++i)
		{ int here = block_at(chest_lids[i].x, chest_lids[i].y, chest_lids[i].z); if (here == BLOCK_CHEST || here == BLOCK_TRAPPED_CHEST) set_open_bit(chest_lids[i].x, chest_lids[i].y, chest_lids[i].z, 0); }
	chest_lid_count = 0;
}

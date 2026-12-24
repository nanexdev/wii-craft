/* The End: its dragon and its crystals. Included by mobs.c.
 *
 * Both come once for a world, like the herds of the Overworld: an edit at the foot of the world, where there is nothing, notes that they have. From
 * then on they are mobs that stay, kept in the End's own file, so one that is dead or blown up does not come back. */

static int end_handed_out(int x, int z) { return block_edited(x, 0, z); }

/* EntityEnderCrystal.onUpdate */
static void crystal_tick(Mob *m, f32 ticks)
{
	const int x = floor_to_int(m->x), y = floor_to_int(m->y + 1.0f), z = floor_to_int(m->z);
	m->age += ticks;
	if (in_end() && find_chunk(chunk_coordinate(x), chunk_coordinate(z)) && block_at(x, y, z) != BLOCK_FIRE) set_block(x, y, z, BLOCK_FIRE);
}

/* BiomeEndDecorator: the dragon over the middle of the island, and a crystal on each pillar as its chunk comes in. */
static void end_populate(void)
{
	int slot, k, i;
	if (!end_handed_out(0, 0) && mob_room()) {
		Mob *m;
		if (!record_block_edit(0, 0, 0, BLOCK_AIR)) return;
		m = mob_spawn(MOB_ENDER_DRAGON, 0.0f, 128.0f, 0.0f);
		if (m) m->yaw = m->body_yaw = mob_rand() * MOB_TWO_PI;
	}
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		WorldChunk *chunk = chunk_slots[slot];
		int spare = 0, done = 1;
		if (!chunk->valid || chunk->herd_checked || !chunk->light_ready || find_chunk(chunk->chunk_x, chunk->chunk_z) != chunk) continue;
		for (i = 0; i < MOB_MAX; ++i) spare += !mobs[i].active;
		for (k = 0; k < END_SOURCES; ++k) {
			EndPillar p;
			Mob *m;
			if (!end_pillar(chunk->chunk_x - (k & 1), chunk->chunk_z - (k >> 1), &p) || chunk_coordinate(p.x) != chunk->chunk_x || chunk_coordinate(p.z) != chunk->chunk_z || end_handed_out(p.x, p.z)) continue;
			if (spare <= MOB_SPAWN_SPARE) { done = 0; break; }
			if (!record_block_edit(p.x, 0, p.z, BLOCK_AIR)) break;
			m = mob_spawn(MOB_ENDER_CRYSTAL, p.x + 0.5f, (f32)(p.y + p.height), p.z + 0.5f);
			if (m) m->age = mob_rand() * 1000.0f;
			--spare;
		}
		chunk->herd_checked = (u8)done;
		return; /* one chunk at a time */
	}
}

int mobs_dragon_lives(void)
{
	int i;
	if (!in_end()) return 0;
	for (i = 0; i < MOB_MAX; ++i)
		if (mobs[i].active && mobs[i].kind == MOB_ENDER_DRAGON) return 1;
	for (i = 0; i < stash_count; ++i)
		if (stash[i].kind == MOB_ENDER_DRAGON) return 1;
	return !end_handed_out(0, 0);
}


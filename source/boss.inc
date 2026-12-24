/* The wither, the ender dragon and the end crystal after EntityWither, EntityDragon and EntityEnderCrystal of 1.7.10. Included by mobs.c.
 * Decisions run once a tick as in the game; positions move with the frame time so flight stays smooth.
 * Vanilla yaw looks along (-sin, cos); the port's along (sin, cos), so one is the other negated (and the dragon flies backwards along its own). */

#define WITHER_BORN_TICKS 220.0f
#define BOSS_DEG (180.0f / MOB_PI)
/* heights the game fixes, moved with the lower sea of this Overworld; the other dimensions have the game's own */
#define BOSS_Y_SHIFT (world_dimension == DIM_OVERWORLD ? SEA_LEVEL - 63 : 0)

static MobBoss bosses[MOB_MAX];
/* boss_blasting, declared above in mobs.c: the damage being dealt comes from an explosion */
static struct { f32 time, share; const char *name; } boss_bar;

static f32 boss_wrap(f32 deg)
{
	while (deg >= 180.0f) deg -= 360.0f;
	while (deg < -180.0f) deg += 360.0f;
	return deg;
}

static f32 boss_turn(f32 from, f32 to, f32 most)
{
	f32 d = boss_wrap(to - from);
	return from + (d > most ? most : d < -most ? -most : d);
}

static MobBoss *boss_of(Mob *m)
{
	MobBoss *b = &bosses[m - mobs];
	if (!m->boss_init) {
		int i;
		memset(b, 0, sizeof *b);
		b->crystal = -1;
		for (i = 0; i < 3; ++i) b->head_target[i] = -1;
		b->shoot_wait = 40.0f;
		b->yaw = 180.0f - m->yaw * BOSS_DEG;
		b->target[0] = m->x;
		b->target[1] = m->y;
		b->target[2] = m->z;
		b->force = 1;
		for (i = 0; i < BOSS_TRAIL; ++i) { b->trail[i][0] = b->yaw; b->trail[i][1] = m->y; }
		m->boss_init = 1;
	}
	return b;
}

const MobBoss *mobs_boss_state(const Mob *m)
{
	return boss_of(&mobs[m - mobs]);
}

/* EntityDragon.getMovementOffsets: the yaw and height the dragon had `back` ticks ago. */
void mobs_dragon_trail(const Mob *m, int back, f32 out[2])
{
	const MobBoss *b = mobs_boss_state(m);
	f32 part = m->dying ? 0.0f : 1.0f - fminf(b->clock, 1.0f);
	int i = (b->at - back) & (BOSS_TRAIL - 1), j = (b->at - back - 1) & (BOSS_TRAIL - 1);
	out[0] = b->trail[i][0] + boss_wrap(b->trail[j][0] - b->trail[i][0]) * part;
	out[1] = b->trail[i][1] + (b->trail[j][1] - b->trail[i][1]) * part;
}

/* The seven boxes of EntityDragonPart: head, body, three of the tail and the two wings; centre x, foot y, centre z, width, height. */
static void boss_parts(const Mob *m, f32 part[7][5])
{
	const MobBoss *b = mobs_boss_state(m);
	f32 a[2], c[2], d[2], pitch, cp, sp, rad, s, co, lean;
	int j;
	mobs_dragon_trail(m, 5, a);
	mobs_dragon_trail(m, 10, c);
	pitch = (a[1] - c[1]) * 10.0f / BOSS_DEG;
	cp = cosf(pitch);
	sp = -sinf(pitch);
	rad = b->yaw / BOSS_DEG;
	s = sinf(rad);
	co = cosf(rad);
#define PART(i, px, py, pz, w, h) do { part[i][0] = (px); part[i][1] = (py); part[i][2] = (pz); part[i][3] = (w); part[i][4] = (h); } while (0)
	PART(1, m->x + s * 0.5f, m->y, m->z - co * 0.5f, 5.0f, 3.0f);
	PART(5, m->x + co * 4.5f, m->y + 2.0f, m->z + s * 4.5f, 4.0f, 2.0f);
	PART(6, m->x - co * 4.5f, m->y + 2.0f, m->z - s * 4.5f, 4.0f, 3.0f);
	mobs_dragon_trail(m, 0, d);
	lean = rad - b->yaw_speed * 0.01f;
	PART(0, m->x + sinf(lean) * 5.5f * cp, m->y + (d[1] - a[1]) + sp * 5.5f, m->z - cosf(lean) * 5.5f * cp, 3.0f, 3.0f);
	for (j = 0; j < 3; ++j) {
		f32 e[2], turn, out = (f32)(j + 1) * 2.0f;
		mobs_dragon_trail(m, 12 + j * 2, e);
		turn = rad + boss_wrap(e[0] - a[0]) / BOSS_DEG;
		PART(2 + j, m->x - (s * 1.5f + sinf(turn) * out) * cp, m->y + (e[1] - a[1]) - (out + 1.5f) * sp + 1.5f, m->z + (co * 1.5f + cosf(turn) * out) * cp, 2.0f, 2.0f);
	}
#undef PART
}

/* Where a ray from o along dir first meets one of the dragon's parts, within limit. Remembers whether that was the head. */
static int boss_ray_hit(const Mob *m, const f32 o[3], const f32 dir[3], f32 margin, f32 limit, f32 *t_out)
{
	f32 part[7][5], best = limit;
	int i, k, found = -1;
	boss_parts(m, part);
	for (i = 0; i < 7; ++i) {
		f32 lo[3], hi[3], t0 = 0.0f, t1 = best;
		lo[0] = part[i][0] - part[i][3] * 0.5f - margin; hi[0] = part[i][0] + part[i][3] * 0.5f + margin;
		lo[1] = part[i][1] - margin; hi[1] = part[i][1] + part[i][4] + margin;
		lo[2] = part[i][2] - part[i][3] * 0.5f - margin; hi[2] = part[i][2] + part[i][3] * 0.5f + margin;
		for (k = 0; k < 3 && t0 <= t1; ++k) {
			f32 ta, tb;
			if (fabsf(dir[k]) < 1.0e-6f) {
				if (o[k] < lo[k] || o[k] > hi[k]) t0 = t1 + 1.0f;
				continue;
			}
			ta = (lo[k] - o[k]) / dir[k];
			tb = (hi[k] - o[k]) / dir[k];
			t0 = fmaxf(t0, fminf(ta, tb));
			t1 = fminf(t1, fmaxf(ta, tb));
		}
		if (t0 <= t1) { best = t0; found = i; }
	}
	if (found < 0) return 0;
	bosses[m - mobs].head_hit = found == 0;
	*t_out = best;
	return 1;
}

/* EnumCreatureAttribute.UNDEAD: the wither leaves its own kind alone. */
static int boss_undead(const Mob *o)
{
	return o->kind == MOB_ZOMBIE || o->kind == MOB_SKELETON || o->kind == MOB_PIGZOMBIE || o->kind == MOB_WITHER
		|| (o->kind == MOB_HORSE && (o->horse_type == HORSE_ZOMBIE || o->horse_type == HORSE_SKELETON));
}

/* A head's target: -2 the player, else a mob. Fills its feet and eye height, 0 when it is gone. */
static int wither_target(int id, f32 at[3], f32 *eye)
{
	if (id == -2) {
		if (!survival_active || spectator_mode || health <= 0.0f) return 0;
		at[0] = player_x; at[1] = player_y - PLAYER_EYE_HEIGHT; at[2] = player_z;
		*eye = PLAYER_EYE_HEIGHT;
		return 1;
	}
	if (id < 0 || id >= MOB_MAX || !mobs[id].active || mobs[id].dying) return 0;
	at[0] = mobs[id].x; at[1] = mobs[id].y; at[2] = mobs[id].z;
	*eye = mob_box_height(&mobs[id]) * 0.85f;
	return 1;
}

/* Where head 0 (the middle one), 1 or 2 is. */
static void wither_head_at(const Mob *m, int head, f32 out[3])
{
	f32 rad = -m->body_yaw + MOB_PI * (f32)(head - 1);
	out[0] = m->x + (head ? cosf(rad) * 1.3f : 0.0f);
	out[1] = m->y + (head ? 2.2f : 3.0f);
	out[2] = m->z + (head ? sinf(rad) * 1.3f : 0.0f);
}

static void wither_shoot(Mob *m, int head, f32 x, f32 y, f32 z, int blue)
{
	f32 h[3];
	Projectile *p;
	wither_head_at(m, head, h);
	p = projectile_fireball(PROJ_WITHER_SKULL, (int)(m - mobs), h[0], h[1], h[2], x - h[0], y - h[1], z - h[2]);
	if (p) p->potion = (u8)blue;
	mob_say(m, SOUND_MOB_ATTACK);
}

static void wither_shoot_at(Mob *m, int head, int id)
{
	f32 at[3], eye;
	if (wither_target(id, at, &eye)) wither_shoot(m, head, at[0], at[1] + eye * 0.5f, at[2], head == 0 && mob_rand() < 0.001f);
}

/* EntitySenses: whether the wither can see the target from its own eyes. */
static int wither_sees(const Mob *m, int id)
{
	f32 at[3], eye;
	return wither_target(id, at, &eye) && mob_line_clear(m->x, m->y + 3.0f, m->z, at[0], at[1] + eye, at[2]);
}

static f32 wither_dist_sq(const Mob *m, const f32 at[3])
{
	f32 dx = at[0] - m->x, dy = at[1] - m->y, dz = at[2] - m->z;
	return dx * dx + dy * dy + dz * dz;
}

/* The nearest living thing that is not undead within the follow range of 40, the main head's prey. */
static int wither_nearest(const Mob *m, int hostile_on)
{
	f32 best = 40.0f * 40.0f, at[3], eye;
	int i, found = -1;
	if (hostile_on && wither_target(-2, at, &eye) && wither_dist_sq(m, at) < best) { best = wither_dist_sq(m, at); found = -2; }
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *o = &mobs[i];
		if (!o->active || o->dying || o == m || boss_undead(o) || o->kind == MOB_ENDER_CRYSTAL || !wither_target(i, at, &eye) || wither_dist_sq(m, at) >= best) continue;
		best = wither_dist_sq(m, at);
		found = i;
	}
	return found;
}

/* EntityWither.updateAITasks and onLivingUpdate, one tick. */
static void wither_step(Mob *m, MobBoss *b, int hostile_on)
{
	f32 most = mob_defs[MOB_WITHER].health, at[3], eye;
	int i, armoured, tick = ++b->tick;
	/* the drift of the tick before: air drag and gravity, then the wither's own damping of its fall */
	m->vx *= 0.91f;
	m->vz *= 0.91f;
	m->vy = (m->vy - 0.08f) * 0.98f * 0.6f;
	if (m->born_time > 0.0f) {
		m->born_time -= 1.0f;
		if (m->born_time <= 0.0f) {
			m->born_time = 1.0f; /* its own blast leaves it whole */
			explosion(m->x, m->y + 3.4f, m->z, 7.0f);
			m->born_time = 0.0f;
			mob_say(m, SOUND_MOB_SPECIAL);
		} else if ((int)m->born_time % 10 == 0) m->health = fminf(most, m->health + 10.0f);
		return;
	}
	armoured = m->health <= most * 0.5f;
	if (wither_target(b->head_target[0], at, &eye)) {
		f32 dx = at[0] - m->x, dz = at[2] - m->z, flat = sqrtf(dx * dx + dz * dz);
		if (m->y < at[1] || (!armoured && m->y < at[1] + 5.0f)) {
			if (m->vy < 0.0f) m->vy = 0.0f;
			m->vy += (0.5f - m->vy) * 0.6f;
		}
		if (flat > 3.0f) {
			m->vx += (dx / flat * 0.5f - m->vx) * 0.6f;
			m->vz += (dz / flat * 0.5f - m->vz) * 0.6f;
		}
	}
	if (m->vx * m->vx + m->vz * m->vz > 0.05f) m->yaw = m->body_yaw = atan2f(m->vx, m->vz);
	/* the side heads turn to what they are after */
	for (i = 0; i < 2; ++i) {
		f32 h[3], body = -m->body_yaw * BOSS_DEG;
		if (wither_target(b->head_target[i + 1], at, &eye)) {
			f32 dx, dy, dz;
			wither_head_at(m, i + 1, h);
			dx = at[0] - h[0]; dy = at[1] + eye - h[1]; dz = at[2] - h[2];
			b->heads[i][1] = boss_turn(b->heads[i][1], -atan2f(dy, sqrtf(dx * dx + dz * dz)) * BOSS_DEG, 40.0f);
			b->heads[i][0] = boss_turn(b->heads[i][0], atan2f(dz, dx) * BOSS_DEG - 90.0f, 10.0f);
		} else {
			b->heads[i][0] = boss_turn(b->heads[i][0], body, 10.0f);
		}
	}
	for (i = 1; i < 3; ++i) {
		int id = b->head_target[i];
		if (tick < (int)b->head_next[i - 1]) continue;
		b->head_next[i - 1] = (f32)(tick + 10 + mob_rand_int(10));
		if (world_settings.difficulty >= DIFFICULTY_NORMAL && b->head_idle[i - 1]++ > 15) {
			/* idle for long, it lets a blue skull fly anywhere close */
			wither_shoot(m, i, m->x - 10.0f + mob_rand() * 20.0f, m->y - 5.0f + mob_rand() * 10.0f, m->z - 10.0f + mob_rand() * 20.0f, 1);
			b->head_idle[i - 1] = 0;
		}
		if (id != -1) {
			if (wither_target(id, at, &eye) && wither_dist_sq(m, at) <= 900.0f && wither_sees(m, id)) {
				wither_shoot_at(m, i, id);
				b->head_next[i - 1] = (f32)(tick + 40 + mob_rand_int(20));
				b->head_idle[i - 1] = 0;
			} else b->head_target[i] = -1;
		} else {
			/* up to ten random picks among the living within 20 by 8 by 20 */
			int list[MOB_MAX + 1], count = 0, k, tries;
			for (k = -2; k < MOB_MAX; ++k) {
				if (k == -1 || (k == -2 && !hostile_on) || !wither_target(k, at, &eye)) continue;
				if (k >= 0 && (boss_undead(&mobs[k]) || mobs[k].kind == MOB_ENDER_CRYSTAL)) continue;
				if (fabsf(at[0] - m->x) < 20.0f && fabsf(at[1] - m->y) < 8.0f && fabsf(at[2] - m->z) < 20.0f) list[count++] = k;
			}
			for (tries = 0; tries < 10 && count; ++tries) {
				int pick = mob_rand_int(count);
				if (wither_sees(m, list[pick])) { b->head_target[i] = (s16)list[pick]; break; }
				list[pick] = list[--count];
			}
		}
	}
	if (!wither_target(b->head_target[0], at, &eye) || wither_dist_sq(m, at) > 40.0f * 40.0f || tick % 20 == 0) b->head_target[0] = (s16)(m->alert_until > m->age && wither_target(-2, at, &eye) ? -2 : wither_nearest(m, hostile_on));
	/* the middle head follows its prey */
	m->head_yaw = m->head_pitch = 0.0f;
	if (wither_target(b->head_target[0], at, &eye)) {
		f32 dx = at[0] - m->x, dy = at[1] + eye - (m->y + 3.0f), dz = at[2] - m->z;
		m->head_yaw = wrap_angle(m->body_yaw - atan2f(dx, dz));
		m->head_pitch = -atan2f(dy, sqrtf(dx * dx + dz * dz));
	}
	/* EntityAIArrowAttack: the middle head, every forty ticks, within twenty blocks */
	if (--b->shoot_wait <= 0.0f) {
		if (wither_target(b->head_target[0], at, &eye) && wither_dist_sq(m, at) <= 400.0f && wither_sees(m, b->head_target[0])) wither_shoot_at(m, 0, b->head_target[0]);
		b->shoot_wait = 40.0f;
	}
	if (m->break_time > 0.0f && (m->break_time -= 1.0f) <= 0.0f) {
		/* a while after a blow it bursts out of what is round it, with drops */
		int x = floor_to_int(m->x), y = floor_to_int(m->y), z = floor_to_int(m->z), dx, dy, dz, broke = 0;
		for (dx = -1; dx <= 1; ++dx)
			for (dy = 0; dy <= 3; ++dy)
				for (dz = -1; dz <= 1; ++dz) {
					int block = block_at(x + dx, y + dy, z + dz), count = 1, drop;
					if (block == BLOCK_AIR || block == BLOCK_BEDROCK || is_fluid(block)) continue;
					drop = block_natural_drop(block, &count);
					set_block(x + dx, y + dy, z + dz, BLOCK_AIR);
					if (survival_active && drop != BLOCK_AIR && count > 0) spawn_entity_item(x + dx + 0.5f, y + dy + 0.3f, z + dz + 0.5f, drop, count);
					if (is_monster_egg(block)) mobs_hatch_egg(x + dx, y + dy, z + dz);
					broke = 1;
				}
		if (broke) sound_play_break(BLOCK_STONE);
	}
	if (tick % 20 == 0) m->health = fminf(most, m->health + 1.0f);
	/* smoke from the three heads, and a purple haze while it is being born or armoured */
	for (i = 0; i < 3; ++i) {
		f32 h[3];
		wither_head_at(m, i, h);
		spawn_smoke(h[0] + mob_gauss() * 0.3f, h[1] + mob_gauss() * 0.3f, h[2] + mob_gauss() * 0.3f, 0.0f, 0.0f, 0.0f, 1.0f);
		if (armoured && mob_rand_int(4) == 0) spawn_spell(h[0] + mob_gauss() * 0.3f, h[1] + mob_gauss() * 0.3f, h[2] + mob_gauss() * 0.3f, 0.0f, 0.0f, 0.0f, 0xb2b27fu, 0);
	}
}

static void boss_move(Mob *m, f32 ticks)
{
	if (mob_box_solid(m->x + m->vx * ticks, m->y, m->z, 0.45f, 3.9f)) m->vx = 0.0f;
	else m->x += m->vx * ticks;
	if (mob_box_solid(m->x, m->y + m->vy * ticks, m->z, 0.45f, 3.9f)) m->vy = 0.0f;
	else m->y += m->vy * ticks;
	if (mob_box_solid(m->x, m->y, m->z + m->vz * ticks, 0.45f, 3.9f)) m->vz = 0.0f;
	else m->z += m->vz * ticks;
}

static void mob_wither_tick(Mob *m, f32 ticks, int hostile_on)
{
	MobBoss *b = boss_of(m);
	f32 left = fminf(ticks, 4.0f);
	while (left > 0.0f) {
		f32 s;
		if (b->clock <= 0.0f) {
			wither_step(m, b, hostile_on);
			b->clock = 1.0f;
		}
		s = fminf(left, b->clock);
		boss_move(m, s);
		b->clock -= s;
		left -= s;
	}
}

/* EntityDragon.setNewTarget: the player, or a point high about the middle of the world. */
static void dragon_new_target(Mob *m, MobBoss *b)
{
	f32 dx, dy, dz;
	b->force = 0;
	b->chase_player = 0;
	if (mob_rand_int(2) == 0 && !spectator_mode) {
		b->chase_player = 1;
		return;
	}
	do {
		b->target[0] = mob_rand() * 120.0f - 60.0f;
		b->target[1] = 70.0f + mob_rand() * 50.0f + (f32)BOSS_Y_SHIFT;
		b->target[2] = mob_rand() * 120.0f - 60.0f;
		dx = m->x - b->target[0]; dy = m->y - b->target[1]; dz = m->z - b->target[2];
	} while (dx * dx + dy * dy + dz * dz <= 100.0f);
}

static f32 boss_gauss(void)
{
	return sqrtf(-2.0f * logf(mob_rand() + 1.0e-6f)) * cosf(mob_rand() * MOB_TWO_PI);
}

/* EntityDragon.destroyBlocksInAABB: clears the box of all but obsidian, end stone and bedrock, with nothing dropped. Returns 1 when something withstood it. */
static int dragon_destroy(const f32 part[5])
{
	int x, y, z, held = 0, broke = 0;
	int x0 = floor_to_int(part[0] - part[3] * 0.5f), x1 = floor_to_int(part[0] + part[3] * 0.5f);
	int y0 = floor_to_int(part[1]), y1 = floor_to_int(part[1] + part[4]);
	int z0 = floor_to_int(part[2] - part[3] * 0.5f), z1 = floor_to_int(part[2] + part[3] * 0.5f);
	for (x = x0; x <= x1; ++x)
		for (y = y0; y <= y1; ++y)
			for (z = z0; z <= z1; ++z) {
				int block = block_at(x, y, z);
				if (block == BLOCK_AIR || (block == BLOCK_FIRE && in_end())) continue; /* the crystals light theirs again at once */
				if (block == BLOCK_OBSIDIAN || block == BLOCK_END_STONE || block == BLOCK_BEDROCK) { held = 1; continue; }
				set_block(x, y, z, BLOCK_AIR);
				broke = 1;
			}
	if (broke) blast_effect(part[0] - part[3] * 0.5f + mob_rand() * part[3], part[1] + mob_rand() * part[4], part[2] - part[3] * 0.5f + mob_rand() * part[3], 1.0f); /* largeexplode */
	return held;
}

/* The wing's beat throws back whoever stands under it, away from the body. */
static void dragon_wing_push(const f32 wing[5], const f32 body[5])
{
	f32 feet = player_y - PLAYER_EYE_HEIGHT, dx, dz, d2;
	if (spectator_mode || fabsf(player_x - wing[0]) > wing[3] * 0.5f + 4.3f || fabsf(player_z - wing[2]) > wing[3] * 0.5f + 4.3f
		|| feet > wing[1] + wing[4] + 2.0f - 2.0f || feet + PLAYER_HEIGHT < wing[1] - 4.0f) return;
	dx = player_x - body[0];
	dz = player_z - body[2];
	d2 = fmaxf(dx * dx + dz * dz, 0.01f);
	player_knockback(player_x - dx / d2, player_z - dz / d2);
}

/* The crystal goes out of the world with its chunk. */
static void dragons_let_go(const Mob *crystal)
{
	int i;
	for (i = 0; i < MOB_MAX; ++i)
		if (mobs[i].active && mobs[i].kind == MOB_ENDER_DRAGON && mobs[i].boss_init && bosses[i].crystal == (s16)(crystal - mobs)) bosses[i].crystal = -1;
}

/* EntityDragon.onLivingUpdate, one tick. */
static void dragon_step(Mob *m, MobBoss *b, int hostile_on)
{
	f32 d0, d1, d2, d3, hs, turn, len, tx, ty, tz, rad, along, f5, f6, f7, fast, accel, dot, keep, part[7][5], prev;
	int i, tick = ++b->tick;
	if (b->crystal >= 0) {
		Mob *c = &mobs[b->crystal];
		if (!c->active || c->kind != MOB_ENDER_CRYSTAL) {
			b->crystal = -1;
			b->head_hit = 1;
			boss_blasting = 1;
			mob_hurt_from(m, 10.0f, m->x, m->z, 0, 0);
			boss_blasting = 0;
		} else if (tick % 10 == 0 && m->health < mob_defs[MOB_ENDER_DRAGON].health) m->health += 1.0f;
	}
	if (mob_rand_int(10) == 0) {
		f32 best = 1.0e9f;
		b->crystal = -1;
		for (i = 0; i < MOB_MAX; ++i) {
			const Mob *o = &mobs[i];
			f32 dx = o->x - m->x, dy = o->y - m->y, dz = o->z - m->z;
			if (!o->active || o->kind != MOB_ENDER_CRYSTAL || fabsf(dx) > 40.0f || fabsf(dy) > 36.0f || fabsf(dz) > 40.0f || dx * dx + dy * dy + dz * dz >= best) continue;
			best = dx * dx + dy * dy + dz * dz;
			b->crystal = (s16)i;
		}
	}
	/* the wings beat slower the faster it goes, and quicker climbing */
	hs = sqrtf(m->vx * m->vx + m->vz * m->vz);
	prev = b->anim_prev = b->anim;
	b->anim += 0.2f / (hs * 10.0f + 1.0f) * powf(2.0f, m->vy) * (b->slowed ? 0.5f : 1.0f);
	if (cosf(prev * MOB_TWO_PI) <= -0.3f && cosf(b->anim * MOB_TWO_PI) >= -0.3f) mob_say(m, SOUND_MOB_SPECIAL);
	b->yaw = boss_wrap(b->yaw);
	b->at = (b->at + 1) & (BOSS_TRAIL - 1);
	b->trail[b->at][0] = b->yaw;
	b->trail[b->at][1] = m->y;
	if (b->hurt_time > 0.0f) b->hurt_time -= 1.0f;
	/* where it is heading */
	d0 = b->target[0] - m->x; d1 = b->target[1] - m->y; d2 = b->target[2] - m->z;
	d3 = d0 * d0 + d1 * d1 + d2 * d2;
	if (b->chase_player) {
		f32 dx = player_x - m->x, dz = player_z - m->z, up = 0.4f + sqrtf(dx * dx + dz * dz) / 80.0f - 1.0f;
		b->target[0] = player_x;
		b->target[2] = player_z;
		b->target[1] = player_y - PLAYER_EYE_HEIGHT + fminf(up, 10.0f);
	} else {
		b->target[0] += boss_gauss() * 2.0f;
		b->target[2] += boss_gauss() * 2.0f;
	}
	if (b->force || d3 < 100.0f || d3 > 22500.0f) dragon_new_target(m, b);
	d1 /= fmaxf(sqrtf(d0 * d0 + d2 * d2), 0.001f);
	d1 = d1 > 0.6f ? 0.6f : d1 < -0.6f ? -0.6f : d1;
	m->vy += d1 * 0.1f;
	turn = boss_wrap(180.0f - atan2f(d0, d2) * BOSS_DEG - b->yaw);
	turn = turn > 50.0f ? 50.0f : turn < -50.0f ? -50.0f : turn;
	/* it pushes harder the better it already faces where it wants to go */
	rad = b->yaw / BOSS_DEG;
	tx = b->target[0] - m->x; ty = b->target[1] - m->y; tz = b->target[2] - m->z;
	len = fmaxf(sqrtf(tx * tx + ty * ty + tz * tz), 0.001f);
	tx /= len; ty /= len; tz /= len;
	d0 = sinf(rad); d2 = -cosf(rad);
	along = fmaxf(sqrtf(d0 * d0 + m->vy * m->vy + d2 * d2), 0.001f);
	dot = (d0 * tx + m->vy * ty + d2 * tz) / along;
	f5 = fmaxf((dot + 0.5f) / 1.5f, 0.0f);
	b->yaw_speed *= 0.8f;
	hs = sqrtf(m->vx * m->vx + m->vz * m->vz);
	f6 = hs + 1.0f;
	fast = fminf(hs + 1.0f, 40.0f);
	b->yaw_speed += turn * (0.7f / fast / f6);
	b->yaw += b->yaw_speed * 0.1f;
	f7 = 2.0f / (fast + 1.0f);
	accel = 0.06f * (f5 * f7 + (1.0f - f7));
	rad = b->yaw / BOSS_DEG;
	m->vx += accel * sinf(rad);
	m->vz -= accel * cosf(rad);
	/* this tick's travel, then the drag for the next */
	b->move[0] = m->vx * (b->slowed ? 0.8f : 1.0f);
	b->move[1] = m->vy * (b->slowed ? 0.8f : 1.0f);
	b->move[2] = m->vz * (b->slowed ? 0.8f : 1.0f);
	len = fmaxf(sqrtf(m->vx * m->vx + m->vy * m->vy + m->vz * m->vz), 0.001f);
	dot = (m->vx * d0 + m->vy * m->vy + m->vz * d2) / len / along;
	keep = 0.8f + 0.15f * (dot + 1.0f) * 0.5f;
	m->vx *= keep;
	m->vz *= keep;
	m->vy *= 0.91f;
	m->body_yaw = m->yaw = MOB_PI - rad;
	boss_parts(m, part);
	if (b->hurt_time <= 0.0f) {
		dragon_wing_push(part[5], part[1]);
		dragon_wing_push(part[6], part[1]);
		if (hostile_on && fabsf(player_x - part[0][0]) < 2.8f && fabsf(player_z - part[0][2]) < 2.8f
			&& player_y - PLAYER_EYE_HEIGHT < part[0][1] + 4.0f && player_y - PLAYER_EYE_HEIGHT + PLAYER_HEIGHT > part[0][1] - 1.0f) mob_hit_player(m, 10.0f);
	}
	b->slowed = (u8)(dragon_destroy(part[0]) | dragon_destroy(part[1]));
}

/* EntityDragon.createEnderPortal: the bedrock basin with the way home in it, the pillar, its torches and the egg. */
static void dragon_podium(int x, int z)
{
	const int base = 64 + BOSS_Y_SHIFT;
	int dx, dy, dz;
	for (dy = -1; dy <= 32; ++dy)
		for (dx = -4; dx <= 4; ++dx)
			for (dz = -4; dz <= 4; ++dz) {
				f32 d = (f32)(dx * dx + dz * dz);
				if (d > 12.25f) continue;
				if (dy < 0) { if (d <= 6.25f) set_block(x + dx, base + dy, z + dz, BLOCK_BEDROCK); }
				else if (dy == 0 && d > 6.25f) set_block(x + dx, base, z + dz, BLOCK_BEDROCK);
				else if (dy == 0) set_block(x + dx, base, z + dz, BLOCK_END_PORTAL);
				else if (block_at(x + dx, base + dy, z + dz) != BLOCK_AIR) set_block(x + dx, base + dy, z + dz, BLOCK_AIR);
			}
	for (dy = 0; dy < 4; ++dy) set_block(x, base + dy, z, BLOCK_BEDROCK);
	set_block(x - 1, base + 2, z, BLOCK_TORCH_EAST);
	set_block(x + 1, base + 2, z, BLOCK_TORCH_WEST);
	set_block(x, base + 2, z - 1, BLOCK_TORCH_SOUTH);
	set_block(x, base + 2, z + 1, BLOCK_TORCH_NORTH);
	set_block(x, base + 4, z, BLOCK_DRAGON_EGG);
}

/* EntityDragon.onDeathUpdate: two hundred ticks of rising and bursting, experience pouring out, then the fountain and the egg. */
static void dragon_death(Mob *m, f32 ticks)
{
	MobBoss *b = boss_of(m);
	int was = (int)b->death, now, t;
	b->death += ticks;
	now = (int)b->death;
	m->y += 0.1f * ticks;
	m->body_yaw -= 20.0f / BOSS_DEG * ticks;
	m->yaw = m->body_yaw;
	b->yaw = 180.0f - m->body_yaw * BOSS_DEG;
	for (t = was + 1; t <= now && t <= 200; ++t) {
		if (t == 1) mob_say(m, SOUND_MOB_DEATH_BIG);
		if (t >= 180) blast_effect(m->x + (mob_rand() - 0.5f) * 8.0f, m->y + 2.0f + (mob_rand() - 0.5f) * 4.0f, m->z + (mob_rand() - 0.5f) * 8.0f, 6.0f); /* hugeexplosion */
		if (t > 150 && t % 5 == 0 && survival_active) spawn_entity_xp(m->x, m->y, m->z, 1000);
		if (t == 200) {
			if (survival_active) spawn_entity_xp(m->x, m->y, m->z, 2000);
			dragon_podium(floor_to_int(m->x), floor_to_int(m->z));
			m->active = 0;
			if (in_end()) music_play_game(survival_active); /* the quiet after it */
			return;
		}
	}
}

static void mob_dragon_tick(Mob *m, f32 ticks, int hostile_on)
{
	MobBoss *b = boss_of(m);
	f32 left = fminf(ticks, 4.0f);
	while (left > 0.0f) {
		f32 s;
		if (b->clock <= 0.0f) {
			dragon_step(m, b, hostile_on);
			if (m->dying) return;
			b->clock = 1.0f;
		}
		s = fminf(left, b->clock);
		m->x += b->move[0] * s;
		m->y = fmaxf(4.0f, m->y + b->move[1] * s);
		m->z += b->move[2] * s;
		b->clock -= s;
		left -= s;
	}
}

/* attackEntityFrom of the three: returns the damage that gets through, 0 when it does not count. by_player and boss_blasting say where it came from. */
static f32 boss_damage(Mob *m, f32 amount, int by_player, int knock)
{
	if (m->kind == MOB_WITHER) {
		MobBoss *b = boss_of(m);
		if (m->born_time > 0.0f) return 0.0f;
		if (m->break_time <= 0.0f) m->break_time = 20.0f;
		b->head_idle[0] = (u8)(b->head_idle[0] + 3);
		b->head_idle[1] = (u8)(b->head_idle[1] + 3);
		return knock ? amount * 21.0f / 25.0f : amount; /* its own armour of 4 */
	}
	if (m->kind == MOB_ENDER_DRAGON) {
		MobBoss *b = boss_of(m);
		f32 rad = b->yaw / BOSS_DEG;
		if (!by_player && !boss_blasting) return 0.0f;
		if (!b->head_hit) amount = amount / 4.0f + 1.0f;
		/* struck, it makes off ahead */
		b->target[0] = m->x + sinf(rad) * 5.0f + (mob_rand() - 0.5f) * 2.0f;
		b->target[1] = m->y + mob_rand() * 3.0f + 1.0f;
		b->target[2] = m->z - cosf(rad) * 5.0f + (mob_rand() - 0.5f) * 2.0f;
		b->chase_player = 0;
		b->hurt_time = 10.0f;
		return amount;
	}
	return amount;
}

void mobs_summon_wither(f32 x, f32 y, f32 z)
{
	Mob *m = mob_spawn(MOB_WITHER, x, y, z);
	if (!m) return;
	m->born_time = WITHER_BORN_TICKS;
	m->health = mob_defs[MOB_WITHER].health / 3.0f;
}

void mobs_heal(int index, f32 amount)
{
	if (index >= 0 && index < MOB_MAX && mobs[index].active && !mobs[index].dying) mobs[index].health = fminf(mobs[index].max_health > 0.0f ? mobs[index].max_health : mob_defs[mobs[index].kind].health, mobs[index].health + amount);
}

/* BossStatus: the boss last drawn has its bar shown for a hundred ticks. */
void mobs_boss_seen(const Mob *m)
{
	boss_bar.time = 100.0f;
	boss_bar.share = clamp_f(m->health / mob_defs[m->kind].health, 0.0f, 1.0f);
	boss_bar.name = m->name ? name_get(m->name) : m->kind == MOB_WITHER ? "Wither" : "Ender Dragon";
}

int mobs_boss(f32 *share, const char **name)
{
	if (boss_bar.time <= 0.0f) return 0;
	*share = boss_bar.share;
	*name = boss_bar.name;
	return 1;
}


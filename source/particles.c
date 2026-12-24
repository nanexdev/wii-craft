#include "particles.h"
#include "items.h"
#include "blocks.h"
#include "gameplay.h"
#include "lighting.h"
#include "mesh.h"
#include "state.h"
#include "world.h"
#include "worldgen.h"

Particle particles[PARTICLE_MAX];

int particle_end;
int particle_live;
/* Every slot below this one is taken. */
static int particle_first_free;

/* Small xorshift generator, so no rand() is needed. Returns values in [0, 1). */
static u32 particle_seed = 0x2545F491u;

static f32 particle_random(void)
{
	particle_seed ^= particle_seed << 13;
	particle_seed ^= particle_seed >> 17;
	particle_seed ^= particle_seed << 5;
	return (f32)(particle_seed & 0xffffffu) / 16777216.0f;
}

/* A free slot, cleared and marked active, or 0 when the pool is full. */
static Particle *alloc_particle(void)
{
	int i;
	for (i = particle_first_free; i < PARTICLE_MAX; ++i) {
		Particle *p = &particles[i];
		if (p->active) continue;
		memset(p, 0, sizeof(*p));
		p->active = 1;
		particle_first_free = i + 1;
		if (particle_end < i + 1) particle_end = i + 1;
		return p;
	}
	particle_first_free = PARTICLE_MAX;
	return 0;
}

/* RenderGlobal.doSpawnParticle: nothing is thrown more than sixteen blocks from the eye, fireworks and blasts apart. */
static int too_far(f32 x, f32 y, f32 z)
{
	const f32 dx = x - player_x, dy = y - player_y, dz = z - player_z;
	return dx * dx + dy * dy + dz * dz > 256.0f;
}

static void free_particle(Particle *p)
{
	const int slot = (int)(p - particles);
	p->active = 0;
	if (slot < particle_first_free) particle_first_free = slot;
}

/* Biome colour of the cell's tint kind, white when the chunk is not loaded. */
static u32 chip_tint(int block, int x, int z)
{
	const WorldChunk *chunk = find_ready_chunk(chunk_coordinate(x), chunk_coordinate(z));
	if (!chunk) return 0xFFFFFF;
	return biome_tint(column_biome(chunk, x, z), tint_kind(block));
}

static GXColor tint_light(GXColor light, u32 colour)
{
	GXColor out = light;
	out.r = (u8)(light.r * ((colour >> 16) & 0xFF) / 255);
	out.g = (u8)(light.g * ((colour >> 8) & 0xFF) / 255);
	out.b = (u8)(light.b * (colour & 0xFF) / 255);
	return out;
}

/* Blocks whose colour comes from the biome (grass, leaves, tall grass). Vanilla tints their chips on every face. */
static int block_is_tinted(int block)
{
	const BlockDef *def = block_def(block);
	return def->tint_faces != 0 || is_tinted_layer(def->layer);
}

/* The light of a chip, multiplied by the biome colour of a tinted block. */
static GXColor chip_colour(GXColor light, int block, int x, int z)
{
	if (block == BLOCK_GRASS || !block_is_tinted(block)) return light; /* EntityDiggingFX leaves grass alone: its chips are dirt */
	return tint_light(light, chip_tint(block, x, z));
}

/* Vanilla digging chips draw at 0.6 of the light. */
static GXColor chip_dim(GXColor light)
{
	light.r = (u8)(light.r * 0.6f);
	light.g = (u8)(light.g * 0.6f);
	light.b = (u8)(light.b * 0.6f);
	return light;
}

/* Picks the layer that draws the face. The sub-square offset is continuous in [0, 3) quarter tiles, as vanilla. */
static void pick_chip_texture(Particle *p, int block, int face)
{
	int layer = LAYER_OPAQUE;
	if (!face_in_layer(block, face, LAYER_OPAQUE)) {
		if (face_in_layer(block, face, LAYER_TINT_OPAQUE)) layer = LAYER_TINT_OPAQUE;
		else if (face_in_layer(block, face, LAYER_TINT)) layer = LAYER_TINT;
	}
	p->tile = layer_tile(block, face, layer);
	p->tinted = (u8)is_tinted_layer(layer);
	p->cell_u = particle_random() * 3.0f;
	p->cell_v = particle_random() * 3.0f;
}

/* Vanilla lifetime in whole ticks: (int)(4 / (r * 0.9 + 0.1)), from 4 to 40. */
static f32 chip_life(void)
{
	return (f32)(int)(4.0f / (particle_random() * 0.9f + 0.1f));
}

/* One chip per point of a 4x4x4 grid inside the broken cell, flying away from the centre as vanilla EffectRenderer does. Non-full blocks (sprites, models, partials) use the face that holds their texture. Air and fluids spawn nothing. Call after the block is cleared. */
void spawn_break_particles(int block, int x, int y, int z)
{
	int i, j, k, face;
	GXColor light;
	if (block == BLOCK_AIR || is_fluid(block)) return;
	/* Cubes use their bottom face, models their side, and sprites their only tile (stored in tile[0]). */
	face = is_solid(block) ? 1 : (is_model(block) ? 2 : 0);
	light = chip_dim(chip_colour(light_color_at(x, y, z), block, x, z));
	for (i = 0; i < 4; ++i) {
		for (j = 0; j < 4; ++j) {
			for (k = 0; k < 4; ++k) {
				f32 ox, oy, oz, dx, dy, dz, len, speed;
				Particle *p = alloc_particle();
				if (!p) return;
				ox = (i + 0.5f) * 0.25f;
				oy = (j + 0.5f) * 0.25f;
				oz = (k + 0.5f) * 0.25f;
				p->x = x + ox;
				p->y = y + oy;
				p->z = z + oz;
				dx = ox - 0.5f + (particle_random() * 2.0f - 1.0f) * 0.4f;
				dy = oy - 0.5f + (particle_random() * 2.0f - 1.0f) * 0.4f;
				dz = oz - 0.5f + (particle_random() * 2.0f - 1.0f) * 0.4f;
				len = sqrtf(dx * dx + dy * dy + dz * dz);
				if (len < 0.0001f) len = 1.0f;
				speed = (particle_random() + particle_random() + 1.0f) * 0.15f * 0.4f;
				p->vx = dx / len * speed;
				p->vy = dy / len * speed + 0.1f;
				p->vz = dz / len * speed;
				p->life = chip_life();
				p->half = PARTICLE_HALF_SIZE * (0.5f + particle_random() * 0.5f);
				p->light = light;
				pick_chip_texture(p, block, face);
			}
		}
	}
}

void spawn_item_crack(int item, f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz)
{
	Particle *p;
	if (is_block_item(item) || too_far(x, y, z) || !(p = alloc_particle())) return;
	p->type = PT_ITEM;
	p->x = x; p->y = y; p->z = z;
	/* the base motion of every EntityFX, a tenth of a random heading, plus the push given */
	p->vx = vx + (particle_random() * 2.0f - 1.0f) * 0.024f;
	p->vy = vy + (particle_random() * 2.0f - 1.0f) * 0.024f;
	p->vz = vz + (particle_random() * 2.0f - 1.0f) * 0.024f;
	p->life = chip_life();
	p->half = PARTICLE_HALF_SIZE * (0.5f + particle_random() * 0.5f);
	p->light = chip_dim(light_color_at(floor_to_int(x), floor_to_int(y), floor_to_int(z)));
	p->tile = item - ITEM_FIRST;
	p->cell_u = particle_random() * 3.0f;
	p->cell_v = particle_random() * 3.0f;
}

/* Sprite particle in the sheet, lit like the world unless it glows. Returns NULL when the pool is full. EntityFX sets its scale to (r * 0.5 + 0.5) * 2, and each type goes on from there. */
static Particle *alloc_sprite(int type, int sprite, f32 x, f32 y, f32 z, int glow)
{
	Particle *p;
	if (type != PT_FIREWORK && type != PT_FLASH && too_far(x, y, z)) return 0;
	p = alloc_particle();
	if (!p) return 0;
	p->type = (u8)type;
	p->sprite = (u8)sprite;
	p->x = x;
	p->y = y;
	p->z = z;
	p->tint[0] = p->tint[1] = p->tint[2] = p->alpha = 255;
	p->glow = (u8)glow;
	if (!glow) p->light = light_color_at(floor_to_int(x), floor_to_int(y), floor_to_int(z));
	p->base = (particle_random() * 0.5f + 0.5f) * 2.0f;
	p->half = PARTICLE_HALF_SIZE;
	return p;
}

static void sprite_shade(Particle *p, f32 r, f32 g, f32 b)
{
	p->tint[0] = (u8)(r * 255.0f);
	p->tint[1] = (u8)(g * 255.0f);
	p->tint[2] = (u8)(b * 255.0f);
}

static void sprite_rgb(Particle *p, u32 rgb)
{
	p->tint[0] = (u8)(rgb >> 16);
	p->tint[1] = (u8)(rgb >> 8);
	p->tint[2] = (u8)rgb;
}

/* The motion EntityFX gives itself: the motion asked for plus a random push of 0.4 either way, then a direction only, of length (r + r + 1) * 0.06, and 0.1 up. Subclasses scale it down and add the asked motion back. */
static void particle_burst(f32 ax, f32 ay, f32 az, f32 *vx, f32 *vy, f32 *vz)
{
	f32 x = ax + (particle_random() * 2.0f - 1.0f) * 0.4f, y = ay + (particle_random() * 2.0f - 1.0f) * 0.4f, z = az + (particle_random() * 2.0f - 1.0f) * 0.4f;
	f32 len = sqrtf(x * x + y * y + z * z), k;
	if (len < 0.0001f) len = 1.0f;
	k = (particle_random() + particle_random() + 1.0f) * 0.15f * 0.4f / len;
	*vx = x * k;
	*vy = y * k + 0.1f;
	*vz = z * k;
}

/* A chip of a block's bottom texture, as EntityDiggingFX cuts it, at rest. */
static Particle *chip(int block, int x, int y, int z, f32 px, f32 py, f32 pz)
{
	Particle *p;
	if (block == BLOCK_AIR || is_fluid(block) || too_far(px, py, pz)) return 0;
	p = alloc_particle();
	if (!p) return 0;
	p->x = px;
	p->y = py;
	p->z = pz;
	p->life = chip_life();
	p->half = PARTICLE_HALF_SIZE * (0.5f + particle_random() * 0.5f);
	p->light = chip_dim(chip_colour(light_color_at(floor_to_int(px), floor_to_int(py), floor_to_int(pz)), block, x, z));
	pick_chip_texture(p, block, is_solid(block) ? 1 : is_model(block) ? 2 : 0);
	return p;
}

void spawn_hit_particle(int block, int x, int y, int z, int face, const f32 *box)
{
	f32 at[3], bx, by, bz;
	Particle *p;
	int k;
	for (k = 0; k < 3; ++k) at[k] = box[2 * k] + 0.1f + particle_random() * (box[2 * k + 1] - box[2 * k] - 0.2f);
	switch (face) {
	case 0: at[1] = box[3] + 0.1f; break;
	case 1: at[1] = box[2] - 0.1f; break;
	case 2: at[2] = box[5] + 0.1f; break;
	case 3: at[2] = box[4] - 0.1f; break;
	case 4: at[0] = box[0] - 0.1f; break;
	default: at[0] = box[1] + 0.1f; break;
	}
	p = chip(block, x, y, z, (f32)x + at[0], (f32)y + at[1], (f32)z + at[2]);
	if (!p) return;
	particle_burst(0.0f, 0.0f, 0.0f, &bx, &by, &bz);
	p->vx = bx * 0.2f;
	p->vy = (by - 0.1f) * 0.2f + 0.1f;
	p->vz = bz * 0.2f;
	p->half *= 0.6f;
}

void spawn_foot_particle(f32 x, f32 feet, f32 z, f32 width, f32 vx, f32 vy, f32 vz)
{
	const int bx = floor_to_int(x), by = floor_to_int(feet - 0.2f), bz = floor_to_int(z);
	Particle *p = chip(block_at(bx, by, bz), bx, by, bz, x + (particle_random() - 0.5f) * width, feet + 0.1f, z + (particle_random() - 0.5f) * width);
	if (p) particle_burst(vx, vy, vz, &p->vx, &p->vy, &p->vz);
}

void spawn_landing_particles(int x, int y, int z, f32 fall)
{
	const int block = block_at(x, y, z), past = (int)ceilf(fall - 3.0f);
	f32 size = 0.2f + (f32)past / 15.0f;
	int i, count;
	if (past <= 0 || block == BLOCK_AIR) return;
	if (size > 2.5f) size = 2.5f;
	count = (int)(150.0f * size);
	if (count > PARTICLE_LAND_MAX) count = PARTICLE_LAND_MAX;
	for (i = 0; i < count; ++i) {
		const f32 angle = particle_random() * 2.0f * PI, reach = 0.75f + particle_random() * 0.25f, speed = 0.2f * reach * reach * (size + 0.2f);
		Particle *p = chip(block, x, y, z, (f32)x + 0.5f, (f32)y + 1.0f, (f32)z + 0.5f);
		if (!p) return;
		p->vx = cosf(angle) * speed;
		p->vy = 0.2f + size * 0.01f;
		p->vz = sinf(angle) * speed;
	}
}

/* EntityFireworkOverlayFX: four ticks of a glare seven blocks wide either way, a patch of the sheet four sprites across */
void spawn_firework_flash(f32 x, f32 y, f32 z, u32 rgb)
{
	Particle *p = alloc_sprite(PT_FLASH, 36, x, y, z, 1);
	if (!p) return;
	p->vx = p->vy = p->vz = 0.0f;
	p->half = 0.0f;
	p->life = 4.0f;
	sprite_rgb(p, rgb);
}

/* EntityFireworkSparkFX: three quarters of a size, 48 to 59 ticks, full bright */
void spawn_firework_spark(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz, u32 rgb, u32 fade, int flags)
{
	Particle *p = alloc_sprite(PT_FIREWORK, 167, x, y, z, 1);
	if (!p) return;
	p->vx = vx;
	p->vy = vy;
	p->vz = vz;
	p->base *= 0.75f;
	p->life = 48.0f + (f32)(int)(particle_random() * 12.0f);
	sprite_rgb(p, rgb);
	p->fade = fade;
	p->sparks = (u8)flags;
}

/* Past half its life a spark fades, and turns by a fifth a tick to its second colour; a trail leaves a still spark every other tick before that; a twinkle hides it for stretches of the last two thirds */
static void firework_age(Particle *p, f32 ticks)
{
	f32 half = p->life * 0.5f;
	if (p->age > half) {
		p->alpha = (u8)(255.0f * (1.0f - (p->age - half) / p->life));
		if (p->sparks & SPARK_FADE) {
			f32 k = 0.2f * ticks > 1.0f ? 1.0f : 0.2f * ticks;
			int c;
			for (c = 0; c < 3; ++c) p->tint[c] = (u8)(p->tint[c] + (f32)((int)(p->fade >> (16 - 8 * c) & 255u) - p->tint[c]) * k);
		}
	} else if ((p->sparks & SPARK_TRAIL) && (int)((p->age + p->life) * 0.5f) != (int)((p->age - ticks + p->life) * 0.5f)) {
		Particle *left = alloc_particle();
		if (left) {
			*left = *p;
			left->vx = left->vy = left->vz = 0.0f;
			left->age = half;
			left->sparks &= (u8)~SPARK_TRAIL;
		}
	}
	if ((p->sparks & SPARK_FLICKER) && p->age >= p->life / 3.0f && ((int)((p->age + p->life) / 3.0f) & 1)) p->half = 0.0f;
}

/* EntitySmokeFX: a tenth of the burst plus the motion given, a dark grey from black to 0.3, and a puff that grows over its first thirty-second of life. */
void spawn_smoke(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz, f32 scale)
{
	Particle *p = alloc_sprite(PT_SMOKE, 7, x, y, z, 0);
	f32 shade, bx, by, bz;
	if (!p) return;
	particle_burst(vx, vy, vz, &bx, &by, &bz);
	p->vx = bx * 0.1f + vx;
	p->vy = by * 0.1f + vy;
	p->vz = bz * 0.1f + vz;
	shade = particle_random() * 0.3f;
	sprite_shade(p, shade, shade, shade);
	p->base *= 0.75f * scale;
	p->life = (f32)(int)(8.0f / (particle_random() * 0.8f + 0.2f)) * scale;
}

/* EntityFlameFX: full brightness, passes through blocks, lives 4 to 44 ticks and shrinks as it burns. */
void spawn_flame(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz)
{
	Particle *p = alloc_sprite(PT_FLAME, 48, x + (particle_random() - particle_random()) * 0.05f, y + (particle_random() - particle_random()) * 0.05f, z + (particle_random() - particle_random()) * 0.05f, 1);
	f32 bx, by, bz;
	if (!p) return;
	particle_burst(vx, vy, vz, &bx, &by, &bz);
	p->vx = bx * 0.01f + vx;
	p->vy = by * 0.01f + vy;
	p->vz = bz * 0.01f + vz;
	p->life = (f32)((int)(8.0f / (particle_random() * 0.8f + 0.2f)) + 4);
}

/* EntityLavaFX: a spark thrown up out of lava that trails smoke and burns down to nothing. */
void spawn_lava_pop(f32 x, f32 y, f32 z)
{
	Particle *p = alloc_sprite(PT_LAVA, 49, x, y, z, 1);
	f32 bx, by, bz;
	if (!p) return;
	particle_burst(0.0f, 0.0f, 0.0f, &bx, &by, &bz);
	p->vx = bx * 0.8f;
	p->vy = particle_random() * 0.4f + 0.05f;
	p->vz = bz * 0.8f;
	p->base *= particle_random() * 2.0f + 0.2f;
	p->life = (f32)(int)(16.0f / (particle_random() * 0.8f + 0.2f));
}

/* EntitySplashFX over EntityRainFX: one of four blue drops, thrown 0.3 of the burst sideways and 0.1 to 0.3 up, or along the motion given when that is sideways only. */
void spawn_splash(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz)
{
	Particle *p = alloc_sprite(PT_SPLASH, 19 + (int)(particle_random() * 4.0f) + 1, x, y, z, 0);
	f32 bx, by, bz;
	if (!p) return;
	particle_burst(0.0f, 0.0f, 0.0f, &bx, &by, &bz);
	p->vx = bx * 0.3f;
	p->vy = (f32)particle_random() * 0.2f + 0.1f;
	p->vz = bz * 0.3f;
	if (vy == 0.0f && (vx != 0.0f || vz != 0.0f)) {
		p->vx = vx;
		p->vy = vy + 0.1f;
		p->vz = vz;
	}
	p->life = (f32)(int)(8.0f / (particle_random() * 0.8f + 0.2f));
}

void spawn_rain_drop(f32 x, f32 y, f32 z)
{
	Particle *p = alloc_sprite(PT_RAIN, 19 + (int)(particle_random() * 4.0f), x, y, z, 0);
	f32 bx, by, bz;
	if (!p) return;
	particle_burst(0.0f, 0.0f, 0.0f, &bx, &by, &bz);
	p->vx = bx * 0.3f;
	p->vy = particle_random() * 0.2f + 0.1f;
	p->vz = bz * 0.3f;
	p->life = (f32)(int)(8.0f / (particle_random() * 0.8f + 0.2f));
}

/* EntityBubbleFX: a small bubble rising through water. */
void spawn_bubble(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz)
{
	Particle *p = alloc_sprite(PT_BUBBLE, 32, x, y, z, 0);
	if (!p) return;
	p->vx = vx * 0.2f + (particle_random() * 2.0f - 1.0f) * 0.02f;
	p->vy = vy * 0.2f + (particle_random() * 2.0f - 1.0f) * 0.02f;
	p->vz = vz * 0.2f + (particle_random() * 2.0f - 1.0f) * 0.02f;
	p->base *= particle_random() * 0.6f + 0.2f;
	p->life = (f32)(int)(8.0f / (particle_random() * 0.8f + 0.2f));
}

/* EntityDropParticleFX: a drop that hangs forty ticks under a ceiling, then falls. Water is blue-grey, lava goes from yellow to red. */
void spawn_drip(f32 x, f32 y, f32 z, int lava)
{
	Particle *p = alloc_sprite(lava ? PT_DRIP_LAVA : PT_DRIP_WATER, 113, x, y, z, lava);
	if (!p) return;
	p->vx = p->vy = p->vz = 0.0f;
	if (!lava) sprite_shade(p, 0.2f, 0.3f, 1.0f);
	p->life = (f32)(int)(64.0f / (particle_random() * 0.8f + 0.2f));
}

/* EntityHeartFX: a red heart drifting up, for animals in love. It grows over its first thirty-second of life. */
void spawn_explode_puff(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz)
{
	Particle *p = alloc_sprite(PT_EXPLODE, 7, x, y, z, 0);
	f32 shade;
	if (!p) return;
	p->vx = vx + (particle_random() * 2.0f - 1.0f) * 0.05f;
	p->vy = vy + (particle_random() * 2.0f - 1.0f) * 0.05f;
	p->vz = vz + (particle_random() * 2.0f - 1.0f) * 0.05f;
	shade = particle_random() * 0.3f + 0.7f;
	sprite_shade(p, shade, shade, shade);
	p->base = particle_random() * particle_random() * 6.0f + 1.0f;
	p->life = (f32)(int)(16.0f / (particle_random() * 0.8f + 0.2f)) + 2.0f;
}

static void heart(int sprite, f32 x, f32 y, f32 z)
{
	Particle *p = alloc_sprite(PT_HEART, sprite, x, y, z, 0);
	f32 bx, by, bz;
	if (!p) return;
	particle_burst(0.0f, 0.0f, 0.0f, &bx, &by, &bz);
	p->vx = bx * 0.01f;
	p->vy = by * 0.01f + 0.1f;
	p->vz = bz * 0.01f;
	p->base *= 0.75f * 2.0f;
	p->life = 16.0f;
}

void spawn_heart(f32 x, f32 y, f32 z) { heart(80, x, y, z); }
void spawn_angry(f32 x, f32 y, f32 z) { heart(81, x, y + 0.5f, z); }

void spawn_note(f32 x, f32 y, f32 z, f32 pitch)
{
	Particle *p = alloc_sprite(PT_NOTE, 64, x, y, z, 0);
	f32 bx, by, bz;
	if (!p) return;
	particle_burst(0.0f, 0.0f, 0.0f, &bx, &by, &bz);
	p->vx = bx * 0.01f;
	p->vy = by * 0.01f + 0.2f;
	p->vz = bz * 0.01f;
	{
		/* a turn of the colour wheel over the two octaves; past zero a colour wraps round, as a byte does */
		f32 r = sinf(pitch * 2.0f * PI) * 0.65f + 0.35f, g = sinf((pitch + 1.0f / 3.0f) * 2.0f * PI) * 0.65f + 0.35f, b = sinf((pitch + 2.0f / 3.0f) * 2.0f * PI) * 0.65f + 0.35f;
		sprite_shade(p, r < 0.0f ? 0.0f : r, g < 0.0f ? 0.0f : g, b < 0.0f ? 0.0f : b);
	}
	p->base *= 0.75f * 2.0f;
	p->life = 6.0f;
}

void spawn_glyph(f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz)
{
	Particle *p = alloc_sprite(PT_GLYPH, 225 + (int)(particle_random() * 26.0f), x + dx, y + dy, z + dz, 0);
	f32 shade;
	if (!p) return;
	p->vx = dx;
	p->vy = dy;
	p->vz = dz;
	shade = particle_random() * 0.6f + 0.4f;
	sprite_shade(p, shade * 0.9f, shade * 0.9f, shade);
	p->base = particle_random() * 0.5f + 0.2f;
	p->life = (f32)((int)(particle_random() * 10.0f) + 30);
}

void spawn_spell(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz, u32 rgb, int instant)
{
	Particle *p = alloc_sprite(PT_SPELL, (instant ? 144 : 128) + 7, x, y, z, 0);
	f32 bx, by, bz;
	if (!p) return;
	particle_burst(vx, vy, vz, &bx, &by, &bz);
	p->vx = bx;
	p->vy = by * 0.2f;
	p->vz = bz;
	if (vx == 0.0f && vz == 0.0f) {
		p->vx *= 0.1f;
		p->vz *= 0.1f;
	}
	sprite_rgb(p, rgb);
	p->base *= 0.75f;
	p->life = (f32)(int)(8.0f / (particle_random() * 0.8f + 0.2f));
}

void spawn_portal(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz)
{
	Particle *p = alloc_sprite(PT_PORTAL, (int)(particle_random() * 8.0f), x + vx, y + vy + 1.0f, z + vz, 0);
	f32 shade;
	if (!p) return;
	p->vx = vx;
	p->vy = vy;
	p->vz = vz;
	shade = particle_random() * 0.6f + 0.4f;
	sprite_shade(p, shade * 0.9f, shade * 0.3f, shade);
	p->base = particle_random() * 0.2f + 0.5f;
	p->life = (f32)((int)(particle_random() * 10.0f) + 40);
}

void spawn_crit(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz, int magic)
{
	Particle *p = alloc_sprite(PT_CRIT, magic ? 66 : 65, x, y, z, 0);
	f32 bx, by, bz, shade;
	if (!p) return;
	particle_burst(0.0f, 0.0f, 0.0f, &bx, &by, &bz);
	p->vx = bx * 0.1f + vx * 0.4f;
	p->vy = by * 0.1f + vy * 0.4f;
	p->vz = bz * 0.1f + vz * 0.4f;
	shade = particle_random() * 0.3f + 0.6f;
	sprite_shade(p, magic ? shade * 0.3f : shade, magic ? shade * 0.8f : shade, shade);
	p->fade = (u32)p->tint[1] << 8 | p->tint[2]; /* what it yellows from */
	p->base *= 0.75f;
	p->life = (f32)(int)(6.0f / (particle_random() * 0.8f + 0.6f));
}

void spawn_bonemeal(int x, int y, int z)
{
	const int block = block_at(x, y, z);
	f32 tall = is_solid(block) || is_model(block) ? 1.0f : 0.8f;
	int i;
	if (block == BLOCK_AIR) return;
	for (i = 0; i < 15; ++i) {
		spawn_happy((f32)x + particle_random(), (f32)y + particle_random() * tall, (f32)z + particle_random(), 0.0f, 0.0f, 0.0f);
	}
}

void spawn_dust(f32 x, f32 y, f32 z, f32 r, f32 g, f32 b)
{
	Particle *p = alloc_sprite(PT_DUST, 7, x, y, z, 0);
	f32 bx, by, bz, shade;
	if (!p) return;
	particle_burst(0.0f, 0.0f, 0.0f, &bx, &by, &bz);
	p->vx = bx * 0.1f;
	p->vy = by * 0.1f;
	p->vz = bz * 0.1f;
	if (r == 0.0f) r = 1.0f;
	shade = particle_random() * 0.4f + 0.6f;
	sprite_shade(p, (particle_random() * 0.2f + 0.8f) * r * shade, (particle_random() * 0.2f + 0.8f) * g * shade, (particle_random() * 0.2f + 0.8f) * b * shade);
	p->base *= 0.75f;
	p->life = (f32)(int)(8.0f / (particle_random() * 0.8f + 0.2f));
}

static Particle *aura(int sprite, f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz)
{
	Particle *p = alloc_sprite(PT_VILLAGER, sprite, x, y, z, 0);
	f32 bx, by, bz;
	if (!p) return 0;
	particle_burst(vx, vy, vz, &bx, &by, &bz);
	p->vx = bx * 0.02f;
	p->vy = by * 0.02f;
	p->vz = bz * 0.02f;
	p->base *= particle_random() * 0.6f + 0.5f;
	p->life = (f32)(int)(20.0f / (particle_random() * 0.8f + 0.2f));
	return p;
}

void spawn_happy(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz)
{
	aura(82, x, y, z, vx, vy, vz);
}

/* Specks come by the hundred in the dark and under water, so they get no more than their share of the pool. */
static int mote_count;
#define MOTE_MAX 128

void spawn_aura(f32 x, f32 y, f32 z)
{
	Particle *p = mote_count < MOTE_MAX ? aura(0, x, y, z, 0.0f, 0.0f, 0.0f) : 0;
	f32 shade = particle_random() * 0.1f + 0.2f;
	if (!p) return;
	++mote_count;
	sprite_shade(p, shade, shade, shade);
}

void spawn_suspended(f32 x, f32 y, f32 z)
{
	Particle *p = mote_count < MOTE_MAX ? alloc_sprite(PT_MOTE, 0, x, y - 0.125f, z, 0) : 0;
	if (!p) return;
	++mote_count;
	sprite_shade(p, 0.4f, 0.4f, 0.7f);
	p->base *= particle_random() * 0.6f + 0.2f;
	p->life = (f32)(int)(16.0f / (particle_random() * 0.8f + 0.2f));
}

void spawn_snow_puff(f32 x, f32 y, f32 z)
{
	Particle *p = alloc_sprite(PT_SNOW, 7, x, y, z, 0);
	f32 bx, by, bz, shade = 1.0f - particle_random() * 0.3f;
	if (!p) return;
	particle_burst(0.0f, 0.0f, 0.0f, &bx, &by, &bz);
	p->vx = bx * 0.1f;
	p->vy = by * 0.1f;
	p->vz = bz * 0.1f;
	sprite_shade(p, shade, shade, shade);
	p->base *= 0.75f;
	p->life = (f32)(int)(8.0f / (particle_random() * 0.8f + 0.2f));
}

void spawn_wake(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz)
{
	Particle *p = alloc_sprite(PT_WAKE, 19, x, y, z, 0);
	if (!p) return;
	p->vx = vx;
	p->vy = vy;
	p->vz = vz;
	p->life = (f32)(int)(8.0f / (particle_random() * 0.8f + 0.2f));
}

static f32 particle_gauss(void)
{
	/* six draws have half the spread of a unit, which is a normal deviate for the eye */
	return (particle_random() + particle_random() + particle_random() + particle_random() + particle_random() + particle_random() - 3.0f) * 1.41f;
}

void spawn_dispenser_smoke(int x, int y, int z, int dx, int dz)
{
	int i;
	for (i = 0; i < 10; ++i) {
		const f32 speed = particle_random() * 0.2f + 0.01f;
		spawn_smoke((f32)x + 0.5f + (f32)dx * 0.61f + (particle_random() - 0.5f) * (f32)dz * 0.5f, (f32)y + 0.5f + (particle_random() - 0.5f) * 0.5f, (f32)z + 0.5f + (f32)dz * 0.61f + (particle_random() - 0.5f) * (f32)dx * 0.5f,
			(f32)dx * speed + particle_gauss() * 0.01f, -0.03f + particle_gauss() * 0.01f, (f32)dz * speed + particle_gauss() * 0.01f, 1.0f);
	}
}

void spawn_mob_puffs(f32 x, f32 y, f32 z, f32 half_width, f32 height)
{
	int i;
	for (i = 0; i < 20; ++i) {
		const f32 vx = particle_gauss() * 0.02f, vy = particle_gauss() * 0.02f, vz = particle_gauss() * 0.02f;
		spawn_explode_puff(x + (particle_random() * 2.0f - 1.0f) * half_width - vx * 10.0f, y + particle_random() * height - vy * 10.0f, z + (particle_random() * 2.0f - 1.0f) * half_width - vz * 10.0f, vx, vy, vz);
	}
}

void spawn_tool_crumbs(int item, f32 x, f32 y, f32 z, f32 yaw, f32 pitch)
{
	const f32 sy = sinf(yaw), cy = cosf(yaw), sp = sinf(pitch), cp = cosf(pitch);
	int i;
	for (i = 0; i < 5; ++i) {
		/* across, up and ahead of the face, then turned with it */
		const f32 side = (particle_random() - 0.5f) * 0.3f, up = -particle_random() * 0.6f - 0.3f, push = (particle_random() - 0.5f) * 0.1f, lift = particle_random() * 0.1f + 0.1f;
		const f32 ahead = 0.6f * cp - up * sp, high = up * cp + 0.6f * sp;
		spawn_item_crack(item, x + sy * ahead + cy * side, y + high, z + cy * ahead - sy * side, -sy * lift * sp + cy * push, lift * cp + 0.05f, -cy * lift * sp - sy * push);
	}
}

void spawn_potion_splash(f32 x, f32 y, f32 z, u32 rgb, int instant)
{
	int i, bx = floor_to_int(x + 0.5f), by = floor_to_int(y + 0.5f), bz = floor_to_int(z + 0.5f);
	for (i = 0; i < 8; ++i)
		spawn_item_crack(ITEM_SPLASH_POTION, (f32)bx, (f32)by, (f32)bz, (particle_random() + particle_random() - 1.0f) * 0.3f, particle_random() * 0.2f, (particle_random() + particle_random() - 1.0f) * 0.3f);
	for (i = 0; i < 100; ++i) {
		f32 reach = particle_random() * 4.0f, angle = particle_random() * 2.0f * PI, ox = cosf(angle) * reach, oz = sinf(angle) * reach, shade = 0.75f + particle_random() * 0.25f;
		const int before = particle_first_free;
		u32 tone = (u32)((f32)(rgb >> 16 & 255u) * shade) << 16 | (u32)((f32)(rgb >> 8 & 255u) * shade) << 8 | (u32)((f32)(rgb & 255u) * shade);
		spawn_spell((f32)bx + ox * 0.1f, (f32)by + 0.3f, (f32)bz + oz * 0.1f, ox, 0.01f + particle_random() * 0.5f, oz, tone, instant);
		if (particle_first_free == before) return; /* no room left */
		{
			/* EntityFX.multiplyVelocity by the reach: the swirls thrown far fly fast */
			Particle *p = &particles[particle_first_free - 1];
			p->vx *= reach;
			p->vy = (p->vy - 0.1f) * reach + 0.1f;
			p->vz *= reach;
		}
	}
}

/* A portal mote's way in, as a share of the motion given: out a little, then to the middle. */
static void portal_step(Particle *p, f32 from)
{
	f32 a = from / p->life, b = p->age / p->life, share = (b - 2.0f * b * b) - (a - 2.0f * a * a);
	p->x += p->vx * share;
	p->y += p->vy * share - (b - a);
	p->z += p->vz * share;
	p->half = PARTICLE_HALF_SIZE * p->base * (1.0f - (1.0f - b) * (1.0f - b));
}

/* How far along its way, and how far fallen, a letter is at an age: it slows into place and drops at the end. */
static void glyph_step(Particle *p, f32 from)
{
	f32 a = from / p->life, b = p->age / p->life, share = a - b;
	p->x += p->vx * share;
	p->y += p->vy * share - (b * b * b * b - a * a * a * a) * 1.2f;
	p->z += p->vz * share;
}

/* Entity.handleWaterMovement: 1 + 20 * width bubbles and as many splashes at the surface. */
void spawn_water_entry(f32 x, f32 y, f32 z, f32 width, f32 vx, f32 vy, f32 vz)
{
	int k, n = (int)(1.0f + width * 20.0f);
	if (n > 16) n = 16;
	for (k = 0; k < n; ++k) {
		f32 ox = (particle_random() * 2.0f - 1.0f) * width, oz = (particle_random() * 2.0f - 1.0f) * width;
		spawn_bubble(x + ox, y + 1.0f, z + oz, vx, vy - particle_random() * 0.2f, vz);
	}
	for (k = 0; k < n; ++k) {
		f32 ox = (particle_random() * 2.0f - 1.0f) * width, oz = (particle_random() * 2.0f - 1.0f) * width;
		spawn_splash(x + ox, y + 1.0f, z + oz, vx, vy, vz);
	}
}

/* True when a chip centred at the point overlaps a solid block. The chip's box is PARTICLE_BOX_HALF on each side. */
static int chip_blocked(f32 x, f32 y, f32 z)
{
	const f32 h = PARTICLE_BOX_HALF;
	const f32 eps = 0.0001f; /* a face touching a cell edge does not count as overlap */
	int bx, by, bz;
	int x0 = floor_to_int(x - h), x1 = floor_to_int(x + h - eps);
	int y0 = floor_to_int(y - h), y1 = floor_to_int(y + h - eps);
	int z0 = floor_to_int(z - h), z1 = floor_to_int(z + h - eps);
	for (bx = x0; bx <= x1; ++bx) {
		for (by = y0; by <= y1; ++by) {
			for (bz = z0; bz <= z1; ++bz) {
				if (solid_at(bx, by, bz)) return 1;
			}
		}
	}
	return 0;
}

/* Motion constants per type: gravity in blocks per tick (negative rises), the velocity kept per tick, and whether blocks stop it. */
typedef struct { f32 gravity, drag; u8 collide, spread; /* a puff held under a ceiling spreads out */ } ParticlePhysics;
static const ParticlePhysics particle_physics[] = {
	[PT_CHIP] = { PARTICLE_GRAVITY, PARTICLE_DRAG, 1 },
	[PT_ITEM] = { PARTICLE_GRAVITY, PARTICLE_DRAG, 1 },
	[PT_SMOKE] = { -0.004f, 0.96f, 1, 1 },
	[PT_FLAME] = { 0.0f, 0.96f, 0 },
	[PT_LAVA] = { 0.03f, 0.999f, 1 },
	[PT_SPLASH] = { 0.04f, 0.98f, 1 },
	[PT_BUBBLE] = { -0.002f, 0.85f, 1 },
	[PT_DRIP_WATER] = { 0.06f, 0.98f, 1 },
	[PT_DRIP_LAVA] = { 0.06f, 0.98f, 1 },
	[PT_HEART] = { 0.0f, 0.86f, 1, 1 },
	[PT_EXPLODE] = { -0.004f, 0.9f, 1 },
	[PT_FIREWORK] = { 0.004f, 0.91f, 1 },
	[PT_NOTE] = { 0.0f, 0.66f, 1, 1 },
	[PT_GLYPH] = { 0.0f, 1.0f, 0 },
	[PT_SPELL] = { -0.004f, 0.96f, 1, 1 },
	[PT_PORTAL] = { 0.0f, 1.0f, 0 },
	[PT_CRIT] = { 0.02f, 0.7f, 1 },
	[PT_VILLAGER] = { 0.0f, 0.99f, 0 },
	[PT_FLASH] = { 0.0f, 1.0f, 0 },
	[PT_DUST] = { 0.0f, 0.96f, 1, 1 },
	[PT_SNOW] = { 0.03f, 0.99f, 1 },
	[PT_WAKE] = { 0.0f, 0.98f, 0 },
	[PT_RAIN] = { 0.06f, 0.98f, 1 },
	[PT_MOTE] = { 0.0f, 1.0f, 0 },
};

static int particle_in_water(const Particle *p)
{
	int b = block_at(floor_to_int(p->x), floor_to_int(p->y), floor_to_int(p->z));
	return is_fluid(b) && fluid_kind(b) == FLUID_WATER;
}

/* Sprite, size and colour that change as a particle ages. */
static void particle_animate(Particle *p)
{
	f32 f = p->age / p->life;
	f32 grow = f * 32.0f;
	if (grow > 1.0f) grow = 1.0f;
	switch (p->type) {
	case PT_SMOKE: case PT_DUST: case PT_SNOW:
		p->sprite = (u8)(7 - (int)(f * 8.0f));
		p->half = PARTICLE_HALF_SIZE * p->base * grow;
		break;
	case PT_SPELL:
		p->sprite = (u8)((p->sprite & 0xF0) + 7 - (int)(f * 8.0f));
		p->half = PARTICLE_HALF_SIZE * p->base;
		break;
	case PT_HEART: case PT_NOTE: p->half = PARTICLE_HALF_SIZE * p->base * grow; break;
	case PT_CRIT:
		/* green keeps 0.96 of itself a tick and blue 0.9, so a star yellows: the series of the two powers, without powf */
		p->half = PARTICLE_HALF_SIZE * p->base * grow;
		p->tint[1] = (u8)((f32)(p->fade >> 8 & 255u) / (1.0f + p->age * (0.0408f + p->age * 0.00083f)));
		p->tint[2] = (u8)((f32)(p->fade & 255u) / (1.0f + p->age * (0.1054f + p->age * 0.0055f)));
		break;
	case PT_WAKE:
		p->sprite = (u8)(19 + (60 - (int)(p->life - p->age)) % 4);
		p->half = PARTICLE_HALF_SIZE * p->base;
		break;
	case PT_FIREWORK:
		p->sprite = (u8)(160 + 7 - (int)(f * 8.0f));
		p->half = PARTICLE_HALF_SIZE * p->base;
		break;
	case PT_EXPLODE:
		p->sprite = (u8)(7 - (int)(f * 8.0f));
		p->half = PARTICLE_HALF_SIZE * p->base;
		break;
	case PT_FLASH:
		p->half = 7.1f * sinf(p->age * 0.25f * (f32)M_PI);
		p->alpha = (u8)(255.0f * (0.6f - p->age * 0.125f));
		break;
	case PT_FLAME: p->half = PARTICLE_HALF_SIZE * p->base * (1.0f - f * f * 0.5f); break;
	case PT_LAVA: p->half = PARTICLE_HALF_SIZE * p->base * (1.0f - f * f); break;
	case PT_DRIP_LAVA: {
		/* yellow turning red as it ages: green 16 / (age + 16), blue 4 / (age + 8) */
		p->tint[1] = (u8)(255.0f * 16.0f / (p->age + 16.0f));
		p->tint[2] = (u8)(255.0f * 4.0f / (p->age + 8.0f));
		p->sprite = p->on_ground ? 114 : (p->age < 40.0f ? 113 : 112);
		p->half = PARTICLE_HALF_SIZE * p->base;
		break;
	}
	case PT_DRIP_WATER: p->sprite = p->age < 40.0f ? 113 : 112; p->half = PARTICLE_HALF_SIZE * p->base; break;
	default: p->half = PARTICLE_HALF_SIZE * p->base; break;
	}
}

/* Gravity, drag, and collision with solid blocks, one axis at a time. A blocked axis stops. Chips slide on the ground with friction and expire after their lifetime. ticks is the simulation ticks this frame. */
void particles_reset(void)
{
	int i;
	for (i = 0; i < particle_end; ++i)
		if (particles[i].active) free_particle(&particles[i]);
	particle_end = particle_live = 0;
}

void update_particles(f32 ticks)
{
	f32 friction = powf(PARTICLE_GROUND_FRICTION, ticks);
	f32 drag_of[PT_ITEM + 1];
	int i, motes = 0, live = 0;
	/* powf is slow on this CPU, so each type's drag over this frame is worked out once, not for every particle */
	for (i = 0; i <= PT_ITEM; ++i) drag_of[i] = powf(particle_physics[i].drag, ticks);
	for (i = 0; i < particle_end; ++i) {
		Particle *p = &particles[i];
		const ParticlePhysics *phys;
		f32 nx, ny, nz, drag;
		if (!p->active) continue;
		p->age += ticks;
		if (p->age >= p->life) {
			free_particle(p);
			continue;
		}
		++live;
		phys = &particle_physics[p->type];
		drag = drag_of[p->type];
		if (p->type == PT_LAVA && particle_random() < (1.0f - p->age / p->life) * ticks) spawn_smoke(p->x, p->y, p->z, p->vx, p->vy, p->vz, 1.0f);
		if (p->type == PT_BUBBLE && !particle_in_water(p)) {
			free_particle(p);
			continue;
		}
		if (p->type != PT_CHIP && p->type != PT_ITEM) particle_animate(p);
		if (p->type == PT_MOTE || (p->type == PT_VILLAGER && !p->sprite)) {
			++motes;
			if (p->type == PT_MOTE) continue; /* it hangs where it is */
		}
		if (p->type == PT_GLYPH) {
			glyph_step(p, p->age - ticks);
			continue;
		}
		if (p->type == PT_PORTAL) {
			portal_step(p, p->age - ticks);
			continue;
		}
		if (p->type == PT_FIREWORK) firework_age(p, ticks);
		if ((p->type == PT_DRIP_WATER || p->type == PT_DRIP_LAVA) && p->age < 40.0f) {
			p->y -= 0.0012f * ticks;
			continue; /* still hanging */
		}
		p->vy -= phys->gravity * ticks;
		p->on_ground = 0;
		nx = p->x + p->vx * ticks;
		nz = p->z + p->vz * ticks;
		ny = p->y + p->vy * ticks;
		if (phys->collide) {
			if (chip_blocked(nx, p->y, p->z)) {
				nx = p->x;
				p->vx = 0.0f;
			}
			if (chip_blocked(nx, p->y, nz)) {
				nz = p->z;
				p->vz = 0.0f;
			}
			if (chip_blocked(nx, ny, nz)) {
				if (p->vy < 0.0f) {
					/* Land on top of the block under the chip. */
					ny = floorf(ny - PARTICLE_BOX_HALF) + 1.0f + PARTICLE_BOX_HALF;
					p->on_ground = 1;
				} else {
					ny = p->y;
					if (phys->spread) {
						p->vx *= 1.0f + 0.1f * ticks;
						p->vz *= 1.0f + 0.1f * ticks;
					}
				}
				p->vy = 0.0f;
			}
		}
		p->vx *= drag;
		p->vy *= drag;
		p->vz *= drag;
		if (p->on_ground) {
			p->vx *= friction;
			p->vz *= friction;
			if ((p->type == PT_SPLASH || p->type == PT_RAIN) && particle_random() < 0.5f * ticks) free_particle(p);
			if (p->type == PT_DRIP_WATER) {
				spawn_splash(nx, ny, nz, 0.0f, 0.0f, 0.0f);
				free_particle(p);
			}
		}
		if ((p->type == PT_SPLASH || p->type == PT_RAIN || p->type == PT_DRIP_WATER || p->type == PT_DRIP_LAVA) && is_fluid(block_at(floor_to_int(nx), floor_to_int(ny), floor_to_int(nz)))) free_particle(p); /* a drop that sinks into the water is gone */
		p->x = nx;
		p->y = ny;
		p->z = nz;
	}
	mote_count = motes;
	particle_live = live;
	while (particle_end > 0 && !particles[particle_end - 1].active) --particle_end;
}

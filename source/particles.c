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

static void free_particle(Particle *p)
{
	const int slot = (int)(p - particles);
	p->active = 0;
	if (slot < particle_first_free) particle_first_free = slot;
}

/* Biome colour of the cell's tint kind, white when the chunk is not loaded. */
static u32 chip_tint(int block, int x, int z)
{
	const WorldChunk *chunk = find_chunk(chunk_coordinate(x), chunk_coordinate(z));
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
	if (!block_is_tinted(block)) return light;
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
	Particle *p = alloc_particle();
	if (!p || is_block_item(item)) return;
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

/* Dust kicked up under the player's feet. The count grows with the fall. Called on the frame the player lands. */
void spawn_landing_particles(f32 fall)
{
	int i, count, bx, by, bz, block;
	GXColor light;
	if (fall < PARTICLE_LAND_MIN_FALL) return;
	bx = floor_to_int(player_x);
	by = floor_to_int(player_y - PLAYER_EYE_HEIGHT - 0.05f);
	bz = floor_to_int(player_z);
	block = block_at(bx, by, bz);
	if (!is_solid(block)) return;
	light = chip_colour(light_color_at(bx, by + 1, bz), block, bx, bz);
	count = (int)(fall * 4.0f);
	if (count > PARTICLE_LAND_MAX) count = PARTICLE_LAND_MAX;
	for (i = 0; i < count; ++i) {
		Particle *p = alloc_particle();
		if (!p) return;
		p->x = player_x + (particle_random() - 0.5f) * 0.6f;
		p->y = (f32)(by + 1) + PARTICLE_BOX_HALF + 0.02f;
		p->z = player_z + (particle_random() - 0.5f) * 0.6f;
		p->vx = (particle_random() - 0.5f) * 0.15f;
		p->vy = 0.03f + particle_random() * 0.1f;
		p->vz = (particle_random() - 0.5f) * 0.15f;
		p->life = chip_life();
		p->half = PARTICLE_HALF_SIZE * (0.5f + particle_random() * 0.5f);
		p->light = light;
		pick_chip_texture(p, block, 0);
	}
}

/* Sprite particle in the sheet, lit like the world unless it glows. Returns NULL when the pool is full. EntityFX sets its scale to (r * 0.5 + 0.5) * 2, and each type goes on from there. */
static Particle *alloc_sprite(int type, int sprite, f32 x, f32 y, f32 z, int glow)
{
	Particle *p = alloc_particle();
	if (!p) return 0;
	p->type = (u8)type;
	p->sprite = (u8)sprite;
	p->x = x;
	p->y = y;
	p->z = z;
	p->light.r = p->light.g = p->light.b = 255;
	p->light.a = 255;
	if (!glow) p->light = light_color_at(floor_to_int(x), floor_to_int(y), floor_to_int(z));
	p->base = (particle_random() * 0.5f + 0.5f) * 2.0f;
	p->half = PARTICLE_HALF_SIZE;
	return p;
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

/* EntitySmokeFX: a tenth of the burst plus the motion given, a dark grey from black to 0.3, and a puff that grows over its first thirty-second of life. */
void spawn_spark(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz, u32 rgb)
{
	Particle *p = alloc_sprite(PT_SMOKE, 7, x, y, z, 1);
	if (!p) return;
	p->vx = vx;
	p->vy = vy;
	p->vz = vz;
	p->life = 14.0f + particle_random() * 10.0f;
	p->light.r = (u8)(rgb >> 16);
	p->light.g = (u8)(rgb >> 8);
	p->light.b = (u8)rgb;
	p->light.a = 255;
}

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
	p->light.r = (u8)(p->light.r * shade);
	p->light.g = (u8)(p->light.g * shade);
	p->light.b = (u8)(p->light.b * shade);
	p->light.a = (u8)(p->light.a * shade); /* the block light channel adds to every colour, so it is dimmed too */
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
	particle_burst(vx, vy, vz, &bx, &by, &bz);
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

/* EntityBubbleFX: a small bubble rising through water. */
void spawn_bubble(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz)
{
	Particle *p = alloc_sprite(PT_BUBBLE, 32, x, y, z, 0);
	f32 bx, by, bz;
	if (!p) return;
	particle_burst(vx, vy, vz, &bx, &by, &bz);
	p->vx = bx * 0.2f + (particle_random() * 2.0f - 1.0f) * 0.02f;
	p->vy = by * 0.2f + (particle_random() * 2.0f - 1.0f) * 0.02f;
	p->vz = bz * 0.2f + (particle_random() * 2.0f - 1.0f) * 0.02f;
	p->base *= particle_random() * 0.6f + 0.2f;
	p->life = (f32)(int)(8.0f / (particle_random() * 0.8f + 0.2f));
}

/* EntityDropParticleFX: a drop that hangs forty ticks under a ceiling, then falls. Water is blue-grey, lava goes from yellow to red. */
void spawn_drip(f32 x, f32 y, f32 z, int lava)
{
	Particle *p = alloc_sprite(lava ? PT_DRIP_LAVA : PT_DRIP_WATER, 113, x, y, z, lava);
	if (!p) return;
	p->vx = p->vy = p->vz = 0.0f;
	if (!lava) {
		p->light.r = (u8)(p->light.r * 0.2f);
		p->light.g = (u8)(p->light.g * 0.3f);
	}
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
	p->light.r = (u8)(p->light.r * shade);
	p->light.g = (u8)(p->light.g * shade);
	p->light.b = (u8)(p->light.b * shade);
	p->base = particle_random() * particle_random() * 6.0f + 1.0f;
	p->life = (f32)(int)(16.0f / (particle_random() * 0.8f + 0.2f)) + 2.0f;
}

void spawn_heart(f32 x, f32 y, f32 z)
{
	Particle *p = alloc_sprite(PT_HEART, 80, x, y, z, 1);
	f32 bx, by, bz;
	if (!p) return;
	particle_burst(0.0f, 0.0f, 0.0f, &bx, &by, &bz);
	p->vx = bx * 0.01f;
	p->vy = by * 0.01f + 0.1f;
	p->vz = bz * 0.01f;
	p->base *= 0.75f * 2.0f;
	p->life = 16.0f;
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
typedef struct { f32 gravity, drag; u8 collide; } ParticlePhysics;
static const ParticlePhysics particle_physics[] = {
	[PT_CHIP] = { PARTICLE_GRAVITY, PARTICLE_DRAG, 1 },
	[PT_ITEM] = { PARTICLE_GRAVITY, PARTICLE_DRAG, 1 },
	[PT_SMOKE] = { -0.004f, 0.96f, 1 },
	[PT_FLAME] = { 0.0f, 0.96f, 0 },
	[PT_LAVA] = { 0.03f, 0.999f, 1 },
	[PT_SPLASH] = { 0.04f, 0.98f, 1 },
	[PT_BUBBLE] = { -0.002f, 0.85f, 1 },
	[PT_DRIP_WATER] = { 0.06f, 0.98f, 1 },
	[PT_DRIP_LAVA] = { 0.06f, 0.98f, 1 },
	[PT_HEART] = { 0.0f, 0.86f, 1 },
	[PT_EXPLODE] = { -0.004f, 0.9f, 1 },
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
	case PT_SMOKE:
		p->sprite = (u8)(7 - (int)(f * 8.0f));
		p->half = PARTICLE_HALF_SIZE * p->base * grow;
		break;
	case PT_HEART: p->half = PARTICLE_HALF_SIZE * p->base * grow; break;
	case PT_EXPLODE:
		p->sprite = (u8)(7 - (int)(f * 8.0f));
		p->half = PARTICLE_HALF_SIZE * p->base;
		break;
	case PT_FLAME: p->half = PARTICLE_HALF_SIZE * p->base * (1.0f - f * f * 0.5f); break;
	case PT_LAVA: p->half = PARTICLE_HALF_SIZE * p->base * (1.0f - f * f); break;
	case PT_DRIP_LAVA: {
		/* yellow turning red as it ages: green 16 / (age + 16), blue 4 / (age + 8) */
		p->light.g = (u8)(255.0f * 16.0f / (p->age + 16.0f));
		p->light.b = (u8)(255.0f * 4.0f / (p->age + 8.0f));
		p->sprite = p->on_ground ? 114 : (p->age < 40.0f ? 113 : 112);
		p->half = PARTICLE_HALF_SIZE * p->base;
		break;
	}
	case PT_DRIP_WATER: p->sprite = p->age < 40.0f ? 113 : 112; p->half = PARTICLE_HALF_SIZE * p->base; break;
	default: p->half = PARTICLE_HALF_SIZE * p->base; break;
	}
}

/* Gravity, drag, and collision with solid blocks, one axis at a time. A blocked axis stops. Chips slide on the ground with friction and expire after their lifetime. ticks is the simulation ticks this frame. */
void update_particles(f32 ticks)
{
	f32 friction = powf(PARTICLE_GROUND_FRICTION, ticks);
	f32 drag_of[PT_ITEM + 1];
	int i;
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
		phys = &particle_physics[p->type];
		drag = drag_of[p->type];
		if (p->type == PT_LAVA && particle_random() > p->age / p->life) spawn_smoke(p->x, p->y, p->z, p->vx, p->vy, p->vz, 1.0f);
		if (p->type == PT_BUBBLE && !particle_in_water(p)) {
			free_particle(p);
			continue;
		}
		if (p->type != PT_CHIP && p->type != PT_ITEM) particle_animate(p);
		if ((p->type == PT_DRIP_WATER || p->type == PT_DRIP_LAVA) && p->age < 40.0f) {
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
			if (p->type == PT_SPLASH && particle_random() < 0.5f) free_particle(p);
			if (p->type == PT_DRIP_WATER) {
				spawn_splash(nx, ny, nz, 0.0f, 0.0f, 0.0f);
				free_particle(p);
			}
		}
		if (p->type == PT_SPLASH && is_fluid(block_at(floor_to_int(nx), floor_to_int(ny), floor_to_int(nz)))) free_particle(p); /* a drop that sinks into the water is gone */
		p->x = nx;
		p->y = ny;
		p->z = nz;
	}
	while (particle_end > 0 && !particles[particle_end - 1].active) --particle_end;
}

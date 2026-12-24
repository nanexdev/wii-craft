#include "ambience.h"
#include "menu.h"
#include "weather.h"
#include "blocks.h"
#include "enchant.h"
#include "gameplay.h"
#include "lighting.h"
#include "mesh.h"
#include "mob_models.h"
#include "mobs.h"
#include "particles.h"
#include "sd_assets.h"
#include "sound.h"
#include "state.h"
#include "world.h"
#include "world_edit.h"
#include "worldgen.h"
#include <math.h>
#include <string.h>

#define RAIN_RADIUS 5
#define HEIGHT_CACHE 16

static WeatherRecord now;
static f32 rain, thunder, carry, clock_ticks, sound_wait;
/* EntityLightningBolt: whether one is in the sky, its life left, the relights to come and the ticks the sky stays lit */
static int bolt_alive, bolt_state, bolt_relights, bolt_flash;
static f32 bolt_x, bolt_y, bolt_z;
static u32 seed = 0x2545F491u, bolt_seed;

static TPLFile rain_tpl, snow_tpl;
static GXTexObj rain_tex, snow_tex;

/* The height rain stops at in the columns around the player, scanned again now and then. */
typedef struct {
	s32 x, z;
	s16 height;
	u8 age, used;
} Column;
static Column columns[HEIGHT_CACHE][HEIGHT_CACHE];

static int rnd(int n)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return (int)(seed % (u32)n);
}

static f32 rndf(void)
{
	return (f32)rnd(65536) / 65536.0f;
}

static int load_one(TPLFile *tpl, GXTexObj *tex, const char *name)
{
	if (!sd_asset_open_tpl(tpl, name, NULL) || TPL_GetTexture(tpl, 0, tex) < 0) return 0;
	GX_InitTexObjFilterMode(tex, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(tex, GX_REPEAT, GX_REPEAT);
	return 1;
}

int weather_load_textures(void)
{
	return load_one(&rain_tpl, &rain_tex, "rain.tpl") && load_one(&snow_tpl, &snow_tex, "snow.tpl");
}

void weather_reset(void)
{
	memset(&now, 0, sizeof now);
	memset(columns, 0, sizeof columns);
	rain = thunder = carry = 0.0f;
	bolt_alive = bolt_flash = 0;
}

void weather_clear(void)
{
	memset(&now, 0, sizeof now);
	rain = thunder = 0.0f;
}

void weather_save(WeatherRecord *out)
{
	*out = now;
}

void weather_load(const WeatherRecord *in)
{
	now = *in;
	rain = now.raining ? 1.0f : 0.0f;
	thunder = now.thundering ? 1.0f : 0.0f;
}

/* The weather goes on in the Overworld while the player is in the Nether or the End, but nothing of it is seen there. */
f32 weather_rain(void)
{
	return has_sky() ? rain : 0.0f;
}

f32 weather_thunder(void)
{
	return has_sky() ? thunder * rain : 0.0f;
}

f32 weather_flash(void)
{
	return bolt_flash > 0 && has_sky() ? 1.0f : 0.0f;
}

int weather_precip(int x, int y, int z)
{
	WorldChunk *chunk = find_chunk(chunk_coordinate(x), chunk_coordinate(z));
	const BiomeDef *def;
	int id, biome;
	if (!chunk) return 0;
	biome = chunk->biome[x - chunk->chunk_x * CHUNK_SIZE][z - chunk->chunk_z * CHUNK_SIZE];
	def = biome_def(biome);
	id = def->legacy_id;
	/* deserts, savannas and mesas have no rain at all */
	if (id == 2 || id == 17 || id == 130 || (id >= 35 && id <= 39) || (id >= 163 && id <= 167)) return 0;
	return biome_freezes(biome, x, y, z) ? 2 : 1;
}

/* World.getPrecipitationHeight: the cell above the highest block that stops movement or is liquid. */
static int column_height(int x, int z)
{
	Column *c = &columns[x & (HEIGHT_CACHE - 1)][z & (HEIGHT_CACHE - 1)];
	int y;
	if (c->used && c->x == x && c->z == z && c->age) return c->height;
	for (y = CHUNK_HEIGHT - 1; y > 0; --y) {
		int block = block_at(x, y, z);
		if (block != BLOCK_AIR && (is_collidable(block) || is_fluid(block))) break;
	}
	c->x = x;
	c->z = z;
	c->height = (s16)(y + 1);
	c->used = 1;
	c->age = (u8)(10 + rnd(20));
	return y + 1;
}

int weather_rains_on(int x, int y, int z)
{
	return rain > 0.2f && has_sky() && weather_precip(x, y, z) == 1 && y >= column_height(x, z);
}

/* WorldInfo.updateWeather, one of the two timers. */
static void run_timer(s32 *ticks, u8 *on, int lasts, int least)
{
	if (*ticks <= 0) *ticks = *on ? rnd(lasts) + least : rnd(168000) + 12000;
	else if (--*ticks <= 0) *on = !*on;
}

static void strike(void)
{
	int x = floor_to_int(player_x) + rnd(97) - 48, z = floor_to_int(player_z) + rnd(97) - 48;
	int y;
	if (!find_chunk(chunk_coordinate(x), chunk_coordinate(z))) return;
	y = column_height(x, z);
	if (weather_precip(x, y, z) != 1 || y >= CHUNK_HEIGHT - 1) return;
	bolt_x = (f32)x + 0.5f;
	bolt_y = (f32)y;
	bolt_z = (f32)z + 0.5f;
	bolt_alive = 1;
	bolt_state = 2;
	bolt_relights = rnd(3) + 1;
	bolt_flash = 2;
	bolt_seed = seed;
	sound_play_thunder();
	sound_play_explosion_at(bolt_x, bolt_y, bolt_z);
	/* EntityLightningBolt: fire where it lands and four tries beside it, on normal and hard, and five points to whatever stands within three blocks */
	if (world_settings.difficulty >= DIFFICULTY_NORMAL) {
		int i, fx = x, fy = y, fz = z;
		for (i = 0; i < 5; ++i) {
			if (block_at(fx, fy, fz) == BLOCK_AIR && is_opaque(block_at(fx, fy - 1, fz))) fire_light(fx, fy, fz);
			fx = x + rnd(3) - 1; fy = y + rnd(3) - 1; fz = z + rnd(3) - 1;
		}
	}
	mobs_lightning(bolt_x, bolt_y, bolt_z);
	if (fabsf(player_x - bolt_x) < 3.0f && fabsf(player_z - bolt_z) < 3.0f && fabsf(player_y - PLAYER_EYE_HEIGHT - bolt_y) < 6.0f) player_struck();
}

/* Snow settles and still water freezes in the cold, a column at a time: a chunk gets one try in sixteen ticks. */
static void settle(void)
{
	int x = floor_to_int(player_x) + rnd(64) - 32, z = floor_to_int(player_z) + rnd(64) - 32, y, below, i;
	if (!find_chunk(chunk_coordinate(x), chunk_coordinate(z))) return;
	y = column_height(x, z);
	if (y < 2 || y >= CHUNK_HEIGHT || weather_precip(x, y, z) != 2 || light_level_at(LIGHT_BLOCK, x, y, z) >= 10) return;
	below = block_at(x, y - 1, z);
	if (below == BLOCK_WATER_SOURCE) {
		/* only at an edge: open water closes in from its shores */
		static const s8 side[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
		for (i = 0; i < 4; ++i)
			if (!is_fluid(block_at(x + side[i][0], y - 1, z + side[i][1]))) {
				set_block(x, y - 1, z, BLOCK_ICE);
				return;
			}
	}
	if (rain > 0.2f && block_at(x, y, z) == BLOCK_AIR && is_solid(below) && below != BLOCK_ICE && below != BLOCK_PACKED_ICE) set_block(x, y, z, BLOCK_SNOW_LAYER);
}

/* The bolt goes dark, then lights again with a new shape up to three times over. */
static void bolt_tick(void)
{
	if (bolt_flash > 0) --bolt_flash;
	if (!bolt_alive) return;
	if (--bolt_state < 0) {
		if (!bolt_relights) bolt_alive = 0;
		else if (bolt_state < -rnd(10)) {
			--bolt_relights;
			bolt_state = 1;
			rnd(2);
			bolt_seed = seed;
		}
	}
	if (bolt_alive && bolt_state >= 0) bolt_flash = 2;
}

static void rain_sounds(void)
{
	int x, z, y, i;
	/* EntityRenderer.addRainParticles: drops bouncing off whatever is open around the player, and lava smoking under them. The game throws a hundred a tick, too many for the frame here. */
	for (i = 0; i < (int)(rain * rain * 20.0f); ++i) {
		x = floor_to_int(player_x) + rnd(21) - 10;
		z = floor_to_int(player_z) + rnd(21) - 10;
		y = column_height(x, z);
		if (y > (int)player_y + 8 || y < (int)player_y - 10 || weather_precip(x, y, z) != 1) continue;
		if (is_fluid(block_at(x, y - 1, z)) && fluid_kind(block_at(x, y - 1, z)) == FLUID_LAVA) spawn_smoke((f32)x + rndf(), (f32)y + 0.1f, (f32)z + rndf(), 0.0f, 0.0f, 0.0f, 1.0f);
		else spawn_rain_drop((f32)x + rndf(), (f32)y + 0.1f, (f32)z + rndf());
	}
	if (sound_wait > 0.0f) return;
	sound_wait = 8.0f + (f32)rnd(8);
	x = floor_to_int(player_x);
	z = floor_to_int(player_z);
	if (weather_precip(x, (int)player_y, z) != 1) return;
	/* quieter and lower under a roof */
	if (column_height(x, z) > (int)player_y + 1) sound_play_rain((int)(rain * 35.0f), 60);
	else sound_play_rain((int)(rain * 70.0f), 100);
}

static void weather_tick(void)
{
	int x, z;
	run_timer(&now.thunder_ticks, &now.thundering, now.thundering ? 12000 : 168000, now.thundering ? 3600 : 12000);
	run_timer(&now.rain_ticks, &now.raining, now.raining ? 12000 : 168000, 12000);
	rain += now.raining ? 0.01f : -0.01f;
	thunder += now.thundering ? 0.01f : -0.01f;
	rain = rain < 0.0f ? 0.0f : rain > 1.0f ? 1.0f : rain;
	thunder = thunder < 0.0f ? 0.0f : thunder > 1.0f ? 1.0f : thunder;
	clock_ticks += 1.0f;
	if (clock_ticks >= 4096.0f) clock_ticks = 0.0f;
	if (!has_sky()) {
		bolt_alive = bolt_flash = 0;
		return;
	}
	bolt_tick();
	if (sound_wait > 0.0f) sound_wait -= 1.0f;
	for (x = 0; x < HEIGHT_CACHE; ++x)
		for (z = 0; z < HEIGHT_CACHE; ++z)
			if (columns[x][z].age) --columns[x][z].age;
	settle();
	if (rain > 0.0f) rain_sounds();
	/* one chunk in 100000 a tick in a storm, over the few hundred chunks around the player */
	if (rain * thunder > 0.9f && rnd(100000) < 300) strike();
}

void weather_update(f32 ticks)
{
	int steps;
	carry += ticks;
	steps = (int)carry;
	carry -= (f32)steps;
	if (steps > 4) steps = 4;
	while (steps-- > 0) weather_tick();
}

static void weather_vertex(f32 x, f32 y, f32 z, u8 shade, u8 alpha, f32 u, f32 v)
{
	world_vertex(x, y, z);
	GX_Color4u8(shade, shade, shade, alpha);
	GX_TexCoord2f32(u, v);
}

static int bolt_step(u32 *s, int span)
{
	*s ^= *s << 13;
	*s ^= *s >> 17;
	*s ^= *s << 5;
	return (int)(*s % (u32)(span * 2 + 1)) - span;
}

/*
 * RenderLightningBolt: a trunk of eight sixteen-block lengths with two short forks, drawn as four
 * nested square tubes of faint light added over each other, the trunk thicker the higher it goes.
 */
static void draw_bolt(void)
{
	f32 trunk_x[8], trunk_z[8], x = 0.0f, z = 0.0f;
	u32 s = bolt_seed;
	int i, layer, branch, part, k;
	for (i = 7; i >= 0; --i) {
		trunk_x[i] = x;
		trunk_z[i] = z;
		x += (f32)bolt_step(&s, 5);
		z += (f32)bolt_step(&s, 5);
	}
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
	GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);
	for (layer = 0; layer < 4; ++layer) {
		s = bolt_seed;
		for (branch = 0; branch < 3; ++branch) {
			int top = 7 - branch, bottom = branch ? top - 2 : 0;
			f32 cx = trunk_x[top] - x, cz = trunk_z[top] - z;
			for (part = top; part >= bottom; --part) {
				f32 px = cx, pz = cz, y = bolt_y + (f32)part * 16.0f;
				f32 above = 0.1f + (f32)layer * 0.2f, below = above;
				cx += (f32)bolt_step(&s, branch ? 15 : 5);
				cz += (f32)bolt_step(&s, branch ? 15 : 5);
				if (!branch) {
					above *= (f32)part * 0.1f + 1.0f;
					below *= (f32)(part - 1) * 0.1f + 1.0f;
				}
				GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT6, 10);
				for (k = 0; k < 5; ++k) {
					f32 ax = k == 1 || k == 2 ? 1.0f : -1.0f, az = k == 2 || k == 3 ? 1.0f : -1.0f;
					world_vertex(bolt_x + cx + ax * below, y, bolt_z + cz + az * below);
					GX_Color4u8(115, 115, 128, 76);
					GX_TexCoord2f32(0.0f, 0.0f);
					world_vertex(bolt_x + px + ax * above, y + 16.0f, bolt_z + pz + az * above);
					GX_Color4u8(115, 115, 128, 76);
					GX_TexCoord2f32(0.0f, 0.0f);
				}
				GX_End();
			}
		}
	}
}

/* EntityRenderer.renderRainSnow: around the player a sheet in every column, turned to face them, from where the rain stops to a little above the eye. */
void weather_draw(void)
{
	int px = floor_to_int(player_x), py = floor_to_int(player_y), pz = floor_to_int(player_z), dx, dz, pass;
	u8 shade;
	if ((rain <= 0.0f && !bolt_alive) || !has_sky() || frame_underwater || frame_in_lava) return;
	setup_mob_pipeline();
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
	GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
	GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
	/* depth writes are off, so the depth test can go ahead of the texture: sheets behind terrain cost no texel reads */
	GX_SetZCompLoc(GX_TRUE);
	shade = (u8)(80 + (int)frame_daylight_color.r * 175 / 255);
	/* rain first, then snow, one texture each */
	for (pass = 1; pass <= 2 && rain > 0.0f; ++pass) {
		GX_LoadTexObj(pass == 1 ? &rain_tex : &snow_tex, GX_TEXMAP0);
		if (pass == 2) shade = (u8)((shade * 3 + 255) / 4);
		for (dx = -RAIN_RADIUS; dx <= RAIN_RADIUS; ++dx)
			for (dz = -RAIN_RADIUS; dz <= RAIN_RADIUS; ++dz) {
				int x = px + dx, z = pz + dz, height, lo, hi;
				u32 h = (u32)x * 3121u * (u32)x + (u32)x * 45238971u + (u32)z * (u32)z * 418711u + (u32)z * 13761u;
				f32 ox, oz, length, far, v, u = 0.0f, scroll;
				u8 alpha;
				if (dx * dx + dz * dz > RAIN_RADIUS * RAIN_RADIUS + 1) continue;
				height = column_height(x, z);
				lo = py - RAIN_RADIUS; hi = py + RAIN_RADIUS;
				if (lo < height) lo = height;
				if (hi < height) hi = height;
				if (hi <= lo || weather_precip(x, lo, z) != pass) continue;
				ox = -((f32)z + 0.5f - player_z); oz = (f32)x + 0.5f - player_x;
				length = sqrtf(ox * ox + oz * oz);
				if (length < 0.01f) { ox = 0.5f; oz = 0.0f; }
				else { ox *= 0.5f / length; oz *= 0.5f / length; }
				far = length / (f32)(RAIN_RADIUS + 1);
				if (far > 1.0f) far = 1.0f;
				alpha = (u8)(((1.0f - far * far) * (pass == 1 ? 0.5f : 0.3f) + 0.5f) * rain * 255.0f);
				if (pass == 1) {
					/* each column falls at its own pace, three to four textures in 32 ticks */
					scroll = (clock_ticks + (f32)(h & 31u)) / 32.0f * (3.0f + (f32)((h >> 5) & 15u) / 16.0f);
				} else {
					scroll = (clock_ticks + (f32)(h & 511u)) / 512.0f * 4.0f;
					u = (f32)((h >> 9) & 63u) / 64.0f + sinf((clock_ticks + (f32)(h & 63u)) * 0.02f) * 0.1f;
				}
				scroll -= floorf(scroll);
				v = -scroll - (f32)(hi - py) * 0.25f;
				GX_Begin(GX_QUADS, GX_VTXFMT6, 4);
				weather_vertex(x + 0.5f - ox, (f32)hi, z + 0.5f - oz, shade, alpha, u, v);
				weather_vertex(x + 0.5f + ox, (f32)hi, z + 0.5f + oz, shade, alpha, u + 1.0f, v);
				weather_vertex(x + 0.5f + ox, (f32)lo, z + 0.5f + oz, shade, alpha, u + 1.0f, v + (f32)(hi - lo) * 0.25f);
				weather_vertex(x + 0.5f - ox, (f32)lo, z + 0.5f - oz, shade, alpha, u, v + (f32)(hi - lo) * 0.25f);
				GX_End();
			}
	}
	if (bolt_alive) draw_bolt();
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

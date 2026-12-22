#include "weather.h"
#include "sky.h"
#include "lighting.h"
#include "mesh.h"
#include "state.h"
#include "world.h"

static GXColor mix_color(GXColor a, GXColor b, f32 t)
{
	GXColor out = a;
	out.r = (u8)((f32)a.r + ((f32)b.r - (f32)a.r) * t + 0.5f);
	out.g = (u8)((f32)a.g + ((f32)b.g - (f32)a.g) * t + 0.5f);
	out.b = (u8)((f32)a.b + ((f32)b.b - (f32)a.b) * t + 0.5f);
	return out;
}

static void setup_sky_dome_pipeline(void)
{
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT3, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT3, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetNumChans(1);
	GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, 0, GX_DF_NONE, GX_AF_NONE);
	GX_SetNumTexGens(0);
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
	GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
	GX_SetZCompLoc(GX_TRUE);
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetFog(GX_FOG_NONE, 0.0f, 0.0f, PROJECTION_NEAR, PROJECTION_FAR, frame_sky_color);
	GX_LoadPosMtxImm(view_matrix, GX_PNMTX0);
}

static void sky_dome_vertex(const f32 *p, GXColor c)
{
	GX_Position3f32(p[0], p[1], p[2]);
	GX_Color4u8(c.r, c.g, c.b, 255);
}

/* Gradient dome around the eye: zenith colour at the top, fog colour at the horizon and below. */
static void draw_sky_dome(void)
{
	static const f32 elevation[SKY_DOME_RINGS] = { 90.0f, 45.0f, 15.0f, 0.0f, -20.0f, -90.0f };
	static const f32 zenith_mix[SKY_DOME_RINGS] = { 1.0f, 0.55f, 0.2f, 0.0f, 0.0f, 0.0f };
	/* Angles never change, so their sines and cosines are computed once. */
	static f32 cos_az[SKY_DOME_SEGMENTS], sin_az[SKY_DOME_SEGMENTS];
	static f32 cos_el[SKY_DOME_RINGS], sin_el[SKY_DOME_RINGS];
	static int trig_ready;
	f32 eye[3] = { player_x, player_y, player_z };
	f32 points[SKY_DOME_RINGS][SKY_DOME_SEGMENTS][3];
	GXColor ring_color[SKY_DOME_RINGS];
	GXColor zenith = scale_color(SKY_ZENITH_COLOR, (f32)frame_daylight_color.r / 255.0f);
	int ring, seg;
	if (!trig_ready) {
		for (seg = 0; seg < SKY_DOME_SEGMENTS; ++seg) {
			f32 angle = 2.0f * PI * (f32)seg / (f32)SKY_DOME_SEGMENTS;
			cos_az[seg] = cosf(angle);
			sin_az[seg] = sinf(angle);
		}
		for (ring = 0; ring < SKY_DOME_RINGS; ++ring) {
			f32 angle = elevation[ring] * PI / 180.0f;
			cos_el[ring] = cosf(angle);
			sin_el[ring] = sinf(angle);
		}
		trig_ready = 1;
	}
	for (ring = 0; ring < SKY_DOME_RINGS; ++ring) {
		ring_color[ring] = mix_color(frame_sky_color, zenith, zenith_mix[ring]);
		for (seg = 0; seg < SKY_DOME_SEGMENTS; ++seg) {
			points[ring][seg][0] = eye[0] + SKY_DOME_RADIUS * cos_el[ring] * sin_az[seg];
			points[ring][seg][1] = eye[1] + SKY_DOME_RADIUS * sin_el[ring];
			points[ring][seg][2] = eye[2] + SKY_DOME_RADIUS * cos_el[ring] * cos_az[seg];
		}
	}
	setup_sky_dome_pipeline();
	GX_Begin(GX_QUADS, GX_VTXFMT3, (u16)(4 * (SKY_DOME_RINGS - 1) * SKY_DOME_SEGMENTS));
	for (ring = 0; ring < SKY_DOME_RINGS - 1; ++ring)
		for (seg = 0; seg < SKY_DOME_SEGMENTS; ++seg) {
			int next = (seg + 1) % SKY_DOME_SEGMENTS;
			sky_dome_vertex(points[ring][seg], ring_color[ring]);
			sky_dome_vertex(points[ring][next], ring_color[ring]);
			sky_dome_vertex(points[ring + 1][next], ring_color[ring + 1]);
			sky_dome_vertex(points[ring + 1][seg], ring_color[ring + 1]);
		}
	GX_End();
}

/* Sun and moon are upright squares far out in the sky. Drawn after the solid world, so terrain hides them. */
static void setup_sky_pipeline(void)
{
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT3, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT3, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
	GX_SetNumChans(0);
	GX_SetNumTexGens(1);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);
	GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
	GX_SetZCompLoc(GX_TRUE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetFog(GX_FOG_NONE, 0.0f, 0.0f, PROJECTION_NEAR, PROJECTION_FAR, frame_sky_color);
	GX_LoadTexObj(&sky_texture, GX_TEXMAP0);
	GX_LoadPosMtxImm(view_matrix, GX_PNMTX0);
}

/* One square facing outwards along dir. u0 to u1 picks the sun or moon half of the sprite sheet. */
static void draw_sky_sprite(const f32 *dir, f32 u0, f32 u1)
{
	static const f32 corners[4][2] = { {-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f} };
	const f32 distance = 70.0f, half_size = 14.0f;
	f32 eye[3] = { player_x, player_y, player_z };
	f32 right[3], up[3], reference[3] = { 0.0f, 1.0f, 0.0f };
	f32 length;
	int i, corner;
	if (fabsf(dir[1]) > 0.95f) { reference[0] = 1.0f; reference[1] = 0.0f; }
	right[0] = reference[1] * dir[2] - reference[2] * dir[1];
	right[1] = reference[2] * dir[0] - reference[0] * dir[2];
	right[2] = reference[0] * dir[1] - reference[1] * dir[0];
	length = sqrtf(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
	for (i = 0; i < 3; ++i) right[i] /= length;
	up[0] = dir[1] * right[2] - dir[2] * right[1];
	up[1] = dir[2] * right[0] - dir[0] * right[2];
	up[2] = dir[0] * right[1] - dir[1] * right[0];
	GX_Begin(GX_QUADS, GX_VTXFMT3, 4);
	for (corner = 0; corner < 4; ++corner) {
		f32 sx = corners[corner][0] * half_size, sy = corners[corner][1] * half_size;
		f32 p[3];
		for (i = 0; i < 3; ++i) p[i] = eye[i] + dir[i] * distance + right[i] * sx + up[i] * sy;
		GX_Position3f32(p[0], p[1], p[2]);
		GX_TexCoord2f32(corners[corner][0] < 0.0f ? u0 : u1, corners[corner][1] < 0.0f ? 1.0f : 0.0f);
	}
	GX_End();
}

void draw_sky(void)
{
	f32 moon_dir[3] = { -frame_sun_dir[0], -frame_sun_dir[1], -frame_sun_dir[2] };
	if (frame_underwater || frame_in_lava) return;
	draw_sky_dome();
	/* cloud cover hides the sun and the moon */
	if (weather_rain() > 0.5f || (frame_sun_dir[1] <= -0.12f && moon_dir[1] <= -0.12f)) return;
	setup_sky_pipeline();
	if (frame_sun_dir[1] > -0.12f) draw_sky_sprite(frame_sun_dir, 0.0f, 0.5f);
	if (moon_dir[1] > -0.12f) draw_sky_sprite(moon_dir, 0.5f, 1.0f);
}

static void setup_cloud_pipeline(void)
{
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT3, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT3, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT3, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
	GX_SetNumChans(1);
	GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, 0, GX_DF_NONE, GX_AF_NONE);
	GX_SetNumTexGens(1);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
	GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
	GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_RASA, GX_CA_TEXA, GX_CA_ZERO);
	GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
	GX_SetZCompLoc(GX_TRUE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetFog(GX_FOG_NONE, 0.0f, 0.0f, PROJECTION_NEAR, PROJECTION_FAR, frame_sky_color);
	GX_LoadTexObj(&cloud_texture, GX_TEXMAP0);
	GX_LoadPosMtxImm(view_matrix, GX_PNMTX0);
}

/* Grid of cloud cells and corners for one frame. CLOUD_GRID_MAX must exceed the cell count plus one. */
#define CLOUD_GRID_MAX 24
static u8 cloud_corner_alpha[CLOUD_GRID_MAX][CLOUD_GRID_MAX];
static u8 cloud_cell_on[CLOUD_GRID_MAX][CLOUD_GRID_MAX];

/* Alpha of a cloud vertex at (x, z), fading out toward CLOUD_REACH. */
static u8 cloud_alpha_at(f32 x, f32 z)
{
	f32 dx = x - player_x, dz = z - player_z;
	f32 fade = (CLOUD_REACH - sqrtf(dx * dx + dz * dz)) / (CLOUD_REACH - CLOUD_FADE_START);
	if (fade < 0.0f) fade = 0.0f;
	if (fade > 1.0f) fade = 1.0f;
	return (u8)(fade * 255.0f + 0.5f);
}

static void cloud_vertex(f32 x, f32 z, u8 alpha, f32 drift)
{
	GX_Position3f32(x, CLOUD_HEIGHT, z);
	GX_Color4u8(frame_daylight_color.r, frame_daylight_color.g, frame_daylight_color.b, alpha);
	GX_TexCoord2f32((x - drift) / CLOUD_TILE, z / CLOUD_TILE);
}

/* A cell with every corner at or beyond CLOUD_REACH has zero alpha everywhere, so it is not drawn. */
static int cloud_cell_visible(f32 x, f32 z)
{
	const f32 reach_sq = CLOUD_REACH * CLOUD_REACH;
	int corner;
	for (corner = 0; corner < 4; ++corner) {
		f32 dx = x + ((corner & 1) ? CLOUD_CELL : 0.0f) - player_x;
		f32 dz = z + ((corner & 2) ? CLOUD_CELL : 0.0f) - player_z;
		if (dx * dx + dz * dz < reach_sq) return 1;
	}
	return 0;
}

/* Drawn after the solid world, depth-tested so terrain hides it. Requires the eye below CLOUD_HEIGHT. */
void draw_clouds(void)
{
	const int cells = (int)(2.0f * CLOUD_REACH / CLOUD_CELL) + 1;
	f32 x0, z0, drift;
	int i, j, count = 0;
	if (frame_underwater || frame_in_lava) return;
	if (cells > CLOUD_GRID_MAX - 1) return;
	x0 = floorf((player_x - CLOUD_REACH) / CLOUD_CELL) * CLOUD_CELL;
	z0 = floorf((player_z - CLOUD_REACH) / CLOUD_CELL) * CLOUD_CELL;
	drift = (f32)video_frames * CLOUD_DRIFT;
	/* Corner alpha is shared by the four cells that meet there, so it is computed once per corner. */
	for (i = 0; i <= cells; ++i)
		for (j = 0; j <= cells; ++j)
			cloud_corner_alpha[i][j] = cloud_alpha_at(x0 + (f32)i * CLOUD_CELL, z0 + (f32)j * CLOUD_CELL);
	for (i = 0; i < cells; ++i)
		for (j = 0; j < cells; ++j) {
			cloud_cell_on[i][j] = (u8)cloud_cell_visible(x0 + (f32)i * CLOUD_CELL, z0 + (f32)j * CLOUD_CELL);
			count += cloud_cell_on[i][j];
		}
	if (!count) return;
	setup_cloud_pipeline();
	GX_Begin(GX_QUADS, GX_VTXFMT3, (u16)(count * 4));
	for (i = 0; i < cells; ++i)
		for (j = 0; j < cells; ++j) {
			f32 x, z;
			if (!cloud_cell_on[i][j]) continue;
			x = x0 + (f32)i * CLOUD_CELL;
			z = z0 + (f32)j * CLOUD_CELL;
			cloud_vertex(x, z, cloud_corner_alpha[i][j], drift);
			cloud_vertex(x + CLOUD_CELL, z, cloud_corner_alpha[i + 1][j], drift);
			cloud_vertex(x + CLOUD_CELL, z + CLOUD_CELL, cloud_corner_alpha[i + 1][j + 1], drift);
			cloud_vertex(x, z + CLOUD_CELL, cloud_corner_alpha[i][j + 1], drift);
		}
	GX_End();
}

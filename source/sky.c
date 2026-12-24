#include "weather.h"
#include "sky.h"
#include "lighting.h"
#include "mesh.h"
#include "state.h"
#include "world.h"
#include "end_draw.h"
#include "portal.h"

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
	GX_LoadPosMtxImm(world_matrix, GX_PNMTX0);
}

static void sky_dome_vertex(const f32 *p, GXColor c)
{
	world_vertex(p[0], p[1], p[2]);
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
	GX_LoadPosMtxImm(world_matrix, GX_PNMTX0);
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
		world_vertex(p[0], p[1], p[2]);
		GX_TexCoord2f32(corners[corner][0] < 0.0f ? u0 : u1, corners[corner][1] < 0.0f ? 1.0f : 0.0f);
	}
	GX_End();
}

void draw_sky(void)
{
	f32 moon_dir[3] = { -frame_sun_dir[0], -frame_sun_dir[1], -frame_sun_dir[2] };
	if (frame_underwater || frame_in_lava || in_nether()) return;
	if (in_end()) {
		draw_end_sky();
		return;
	}
	/* given the depth of the furthest thing there is: land can lie further off than the dome */
	GX_SetViewport(viewport_x, viewport_y, viewport_width, viewport_height, 1, 1);
	draw_sky_dome();
	/* cloud cover hides the sun and the moon */
	if (weather_rain() <= 0.5f && (frame_sun_dir[1] > -0.12f || moon_dir[1] > -0.12f)) {
		setup_sky_pipeline();
		if (frame_sun_dir[1] > -0.12f) draw_sky_sprite(frame_sun_dir, 0.0f, 0.5f);
		if (moon_dir[1] > -0.12f) draw_sky_sprite(moon_dir, 0.5f, 1.0f);
	}
	GX_SetViewport(viewport_x, viewport_y, viewport_width, viewport_height, 0, 1);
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
	GX_LoadPosMtxImm(world_matrix, GX_PNMTX0);
}

/* Corners of the cloud cells of one frame. CLOUD_GRID_MAX must exceed the cell count plus one. */
#define CLOUD_GRID_MAX 24
#define CLOUD_VIEW_PAD 1.0f /* blocks a cell has to lie outside the view to be left out */

/*
 * Drawn after the solid world, depth-tested so terrain hides it. Requires the eye below CLOUD_HEIGHT.
 * The clouds go as far as the view does. The cells grow with it, so there are never more of them: the picture on them stays as it is.
 */
void draw_clouds(const ViewFrustum *frustum)
{
	const f32 stretch = fminf(fmaxf(view_fog_end / CLOUD_REACH, 1.0f), CLOUD_STRETCH_MAX);
	const f32 reach = CLOUD_REACH * stretch, cell = CLOUD_CELL * stretch, fade_start = CLOUD_FADE_START * stretch;
	const f32 whole_sq = fade_start * fade_start * 0.9999f, none_sq = reach * reach * 1.0001f; /* alpha is all or nothing for certain */
	const int cells = (int)(2.0f * CLOUD_REACH / CLOUD_CELL) + 1;
	const u32 color = (u32)frame_daylight_color.r << 24 | (u32)frame_daylight_color.g << 16 | (u32)frame_daylight_color.b << 8;
	const f32 height = CLOUD_HEIGHT - draw_origin[1];
	f32 along[2][CLOUD_GRID_MAX], away_sq[2][CLOUD_GRID_MAX], texel[2][CLOUD_GRID_MAX]; /* by the corner's place along x and along z */
	f32 side[4][2][CLOUD_GRID_MAX]; /* how far inside each side of the view a corner is: the sum of its two parts */
	u8 alpha[CLOUD_GRID_MAX][CLOUD_GRID_MAX], outside[CLOUD_GRID_MAX][CLOUD_GRID_MAX], on[CLOUD_GRID_MAX][CLOUD_GRID_MAX];
	f32 drift;
	int i, j, k, count = 0;
	if (frame_underwater || frame_in_lava || !has_sky()) return;
	if (cells > CLOUD_GRID_MAX - 1) return;
	drift = (f32)video_frames * CLOUD_DRIFT;
	for (k = 0; k < 2; ++k) {
		const f32 eye = k ? player_z : player_x, first = floorf((eye - reach) / cell) * cell, origin = draw_origin[k * 2];
		for (i = 0; i <= cells; ++i) {
			const f32 at = first + (f32)i * cell;
			along[k][i] = at - origin;
			away_sq[k][i] = (at - eye) * (at - eye);
			texel[k][i] = (k ? at : at - drift) / CLOUD_TILE;
		}
	}
	/* the sides of the view as the camera has them, bobbing and all. A portal bends what is seen, so there nothing is left out */
	for (k = 0; k < 4; ++k) {
		const f32 *row = world_matrix[k >> 1], *depth = world_matrix[2], wide = k < 2 ? frustum->tan_h : frustum->tan_v, sign = k & 1 ? 1.0f : -1.0f;
		const f32 nx = sign * row[0] - wide * depth[0], ny = sign * row[1] - wide * depth[1], nz = sign * row[2] - wide * depth[2];
		const f32 d = sign * row[3] - wide * depth[3] + ny * height + CLOUD_VIEW_PAD * (1.0f + wide) + (portal_view() > 0.0f ? 1e6f : 0.0f);
		for (i = 0; i <= cells; ++i) {
			side[k][0][i] = nx * along[0][i] + d;
			side[k][1][i] = nz * along[1][i];
		}
	}
	/* What the four cells that meet at a corner share is worked out once. */
	for (i = 0; i <= cells; ++i)
		for (j = 0; j <= cells; ++j) {
			const f32 sq = away_sq[0][i] + away_sq[1][j];
			outside[i][j] = (u8)((side[0][0][i] + side[0][1][j] < 0.0f) | (side[1][0][i] + side[1][1][j] < 0.0f) << 1 | (side[2][0][i] + side[2][1][j] < 0.0f) << 2 | (side[3][0][i] + side[3][1][j] < 0.0f) << 3);
			if (sq <= whole_sq) alpha[i][j] = 255;
			else if (sq >= none_sq) alpha[i][j] = 0;
			else {
				f32 fade = (reach - sqrtf(sq)) / (reach - fade_start);
				if (fade < 0.0f) fade = 0.0f;
				if (fade > 1.0f) fade = 1.0f;
				alpha[i][j] = (u8)(fade * 255.0f + 0.5f);
			}
		}
	for (i = 0; i < cells; ++i)
		for (j = 0; j < cells; ++j) {
			on[i][j] = (alpha[i][j] | alpha[i + 1][j] | alpha[i][j + 1] | alpha[i + 1][j + 1]) && !(outside[i][j] & outside[i + 1][j] & outside[i][j + 1] & outside[i + 1][j + 1]);
			count += on[i][j];
		}
	if (!count) return;
	setup_cloud_pipeline();
	GX_Begin(GX_QUADS, GX_VTXFMT3, (u16)(count * 4));
#define CORNER(a, b) GX_Position3f32(along[0][a], height, along[1][b]); GX_Color1u32(color | alpha[a][b]); GX_TexCoord2f32(texel[0][a], texel[1][b])
	for (i = 0; i < cells; ++i)
		for (j = 0; j < cells; ++j) {
			if (!on[i][j]) continue;
			CORNER(i, j);
			CORNER(i + 1, j);
			CORNER(i + 1, j + 1);
			CORNER(i, j + 1);
		}
#undef CORNER
	GX_End();
}

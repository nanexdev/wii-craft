#include "end_draw.h"
#include "blocks.h"
#include "javarand.h"
#include "mesh.h"
#include "portal.h"
#include "sd_assets.h"
#include "state.h"
#include "world.h"

static LateTexture sky_sheet = { .name = "end_sky.tpl" }, portal_sheet = { .name = "end_portal.tpl" };

static GXTexObj *repeating(LateTexture *late)
{
	const int first = !late->state;
	GXTexObj *tex = sd_late_texture(late, GX_NEAR);
	if (tex && first) GX_InitTexObjWrapMode(tex, GX_REPEAT, GX_REPEAT);
	return tex;
}

int end_draw_load(void)
{
	return repeating(&sky_sheet) != NULL && repeating(&portal_sheet) != NULL;
}

static void setup(GXTexObj *tex)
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
	GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
	GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_ZERO);
	GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
	GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZCompLoc(GX_TRUE);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_SetCullMode(GX_CULL_NONE);
	GX_LoadTexObj(tex, GX_TEXMAP0);
	GX_LoadPosMtxImm(world_matrix, GX_PNMTX0);
}

/*
 * RenderGlobal.renderSky in the End: a cube about the eye with the sheet sixteen times across each side, at 0x28 of its brightness. The game's is two
 * hundred blocks wide; from its middle any size looks the same, so this one keeps inside the far plane, and it is given the depth of the
 * furthest thing there is, so that only what was left empty takes it.
 */
void draw_end_sky(void)
{
	static const s8 corner[4][2] = { { -1, -1 }, { -1, 1 }, { 1, 1 }, { 1, -1 } };
	const f32 half = 50.0f;
	GXTexObj *tex = repeating(&sky_sheet);
	int side, k;
	if (!tex) return;
	setup(tex);
	GX_SetFog(GX_FOG_NONE, 0.0f, 0.0f, PROJECTION_NEAR, PROJECTION_FAR, frame_sky_color);
	GX_SetTevKColor(GX_KCOLOR0, (GXColor){ 40, 40, 40, 255 });
	GX_SetViewport(viewport_x, viewport_y, viewport_width, viewport_height, 1, 1);
	GX_Begin(GX_QUADS, GX_VTXFMT3, 24);
	for (side = 0; side < 6; ++side)
		for (k = 0; k < 4; ++k) {
			const int axis = side >> 1;
			f32 at[3];
			at[axis] = side & 1 ? half : -half;
			at[(axis + 1) % 3] = (f32)corner[k][0] * half;
			at[(axis + 2) % 3] = (f32)corner[k][1] * half;
			world_vertex(player_x + at[0], player_y + at[1], player_z + at[2]);
			GX_TexCoord2f32(corner[k][0] < 0 ? 0.0f : 16.0f, corner[k][1] < 0 ? 0.0f : 16.0f);
		}
	GX_End();
	GX_SetViewport(viewport_x, viewport_y, viewport_width, viewport_height, 0, 1);
}

/*
 * RenderEndPortal: sixteen sheets one below another, each seen through the surface as if it lay that many blocks under it, turned its own way and all
 * drifting on. Those from the surface down count for a half, a third, a quarter and so on; here the first five of them, over the furthest one,
 * a little brighter to make up for the ones left out. What a sheet shows at a point of the surface is where the look through it meets the sheet,
 * and that changes evenly over the surface, so the corners are enough.
 */
#define SHEETS 6
#define SURFACE 0.75f

void draw_end_portals(void)
{
	static const u8 which[SHEETS] = { 0, 15, 14, 13, 12, 11 };
	static u8 hue[16][3];
	static int ready;
	u8 shown[END_PORTAL_MAX];
	const f32 drift = (f32)(ticks_to_millisecs(gettime()) % 700000ull) / 700000.0f;
	int i, k, n, count = 0;
	if (!ready) {
		JavaRandom rand;
		jrand_set_seed(&rand, 31100);
		for (i = 0; i < 16; ++i) {
			static const f32 least[3] = { 0.1f, 0.4f, 0.5f };
			const f32 share = 1.4f / (17.0f - (f32)i);
			for (k = 0; k < 3; ++k) {
				f32 v = ((f32)jrand_next(&rand, 24) / 16777216.0f * 0.5f + least[k]) * share;
				hue[i][k] = i ? (u8)(v > 1.0f ? 255.0f : v * 255.0f) : 25;
			}
		}
		ready = 1;
	}
	for (i = 0; i < end_portal_cell_count;) {
		const s32 *c = end_portal_cells[i];
		const f32 dx = (f32)c[0] + 0.5f - player_x, dz = (f32)c[2] + 0.5f - player_z;
		if (block_at(c[0], c[1], c[2]) != BLOCK_END_PORTAL) {
			--end_portal_cell_count;
			memcpy(end_portal_cells[i], end_portal_cells[end_portal_cell_count], sizeof end_portal_cells[i]);
			continue;
		}
		/* it is only there from above */
		if (player_y > (f32)c[1] + SURFACE + 0.02f && dx * dx + dz * dz < 64.0f * 64.0f) shown[count++] = (u8)i;
		++i;
	}
	if (!count || !end_draw_load()) return;
	for (n = 0; n < SHEETS; ++n) {
		const int sheet = which[n];
		const f32 deep = sheet ? 16.0f - (f32)sheet : 65.0f, scale = sheet ? 0.0625f : 0.125f;
		const f32 turn = (f32)((sheet * sheet * 4321 + sheet * 9) * 2 % 360) * PI / 180.0f, s = sinf(turn), c = cosf(turn);
		if (n < 2) {
			setup(repeating(n ? &portal_sheet : &sky_sheet));
			if (n) {
				/* light added to light: in the distance it goes to nothing, not to the colour of the fog a second time */
				GX_SetBlendMode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
				GX_SetFog(GX_FOG_LIN, has_sky() ? FOG_START : in_end() ? END_FOG_START : NETHER_FOG_START, FOG_END, PROJECTION_NEAR, PROJECTION_FAR, (GXColor){ 0, 0, 0, 255 });
			} else {
				GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
				set_world_fog(0);
			}
		}
		GX_SetTevKColor(GX_KCOLOR0, (GXColor){ hue[sheet][0], hue[sheet][1], hue[sheet][2], 255 });
		GX_Begin(GX_QUADS, GX_VTXFMT3, (u16)(count * 4));
		for (i = 0; i < count; ++i) {
			const s32 *cell = end_portal_cells[shown[i]];
			const f32 y = (f32)cell[1] + SURFACE, reach = 1.0f + deep / (player_y - y);
			f32 base_u = 0.0f, base_v = 0.0f;
			for (k = 0; k < 4; ++k) {
				const f32 x = (f32)(cell[0] + (k == 1 || k == 2)), z = (f32)(cell[2] + (k >= 2));
				const f32 a = -(player_x + (x - player_x) * reach) - 0.5f, b = -(player_z + (z - player_z) * reach) - 0.5f;
				f32 u = (a * c - b * s + 0.5f) * scale, v = (a * s + b * c + 0.5f) * scale + drift;
				if (!k) {
					base_u = floorf(u);
					base_v = floorf(v);
				}
				world_vertex(x, y, z);
				GX_TexCoord2f32(u - base_u, v - base_v);
			}
		}
		GX_End();
	}
}

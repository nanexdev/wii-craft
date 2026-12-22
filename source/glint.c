#include "glint.h"
#include "brewing.h"
#include "enchant.h"
#include "state.h"
#include <math.h>
#include <string.h>
#include <ogc/lwp_watchdog.h>

int item_glints(int item, int wear, const u8 *ench)
{
	int fx, ticks, amp;
	ItemStack stack = { 0 };
	if (item == ITEM_ENCHANTED_BOOK || item == ITEM_ENCHANTED_GOLDEN_APPLE || item == ITEM_WRITTEN_BOOK) return 1;
	if (item == ITEM_POTION || item == ITEM_SPLASH_POTION) return potion_effect(wear, &fx, &ticks, &amp);
	memcpy(stack.ench, ench, sizeof stack.ench);
	return ench_count(&stack) > 0;
}

/* How far pass 0 or 1 has scrolled, in texture widths: one every 3 and 4.873 seconds. */
static f32 scroll(int pass)
{
	u32 period = pass ? 4873u : 3000u;
	return (f32)(ticks_to_millisecs(gettime()) % period) / (f32)period;
}

/* Loads the matrix that turns atlas coordinates into glint coordinates: a * u + b * v + c, with u and v running 0 to 1 over the tile. */
static void load_matrix(int tile, const AtlasGrid *grid, f32 a, f32 b, f32 c)
{
	f32 u0 = atlas_u(tile, 0.0f, grid), v0 = atlas_v(tile, 0.0f, grid);
	f32 du = atlas_u(tile, 1.0f, grid) - u0, dv = atlas_v(tile, 1.0f, grid) - v0;
	Mtx m;
	guMtxIdentity(m);
	m[0][0] = a / du;
	m[0][1] = b / dv;
	m[0][3] = c - a * u0 / du - b * v0 / dv;
	m[1][0] = 0.0f;
	m[1][1] = 1.0f / dv;
	m[1][3] = -v0 / dv;
	GX_LoadTexMtxImm(m, GX_TEXMTX1, GX_MTX2x4);
}

void glint_bind(int first_stage, int squared)
{
	u8 stage = (u8)(GX_TEVSTAGE0 + first_stage);
	GX_LoadTexObj(&glint_texture, GX_TEXMAP1);
	GX_SetNumTexGens(2);
	GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX1);
	GX_SetTevKColorSel(stage, GX_TEV_KCSEL_K1);
	GX_SetTevOrder(stage, GX_TEXCOORD1, GX_TEXMAP1, GX_COLORNULL);
	GX_SetTevColorIn(stage, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_ZERO);
	GX_SetTevColorOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetTevAlphaIn(stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
	GX_SetTevAlphaOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	if (squared) {
		++stage;
		GX_SetTevOrder(stage, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
		GX_SetTevColorIn(stage, GX_CC_ZERO, GX_CC_CPREV, GX_CC_CPREV, GX_CC_ZERO);
		GX_SetTevColorOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
		GX_SetTevAlphaIn(stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
		GX_SetTevAlphaOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	}
	GX_SetNumTevStages((u8)(first_stage + (squared ? 2 : 1)));
}

/* RenderItem.renderGlint: a 20 pixel quad over the 16 pixel icon, 256 texture pixels to a width, sheared by 4 and by -1. */
void glint_slot_pass(int pass, int tile, const AtlasGrid *grid)
{
	f32 shear = pass ? -1.0f : 4.0f;
	GX_SetTevKColor(GX_KCOLOR1, (GXColor){ 128, 64, 204, 255 });
	load_matrix(tile, grid, 16.0f / 256.0f, 16.0f * shear / 256.0f, scroll(pass) + (2.0f + 2.0f * shear) / 256.0f);
}

/* ItemRenderer: the texture at an eighth of its size, turned -50 and 10 degrees, sliding opposite ways. */
void glint_world_pass(int pass, int tile, const AtlasGrid *grid)
{
	f32 angle = (pass ? 10.0f : -50.0f) * PI / 180.0f;
	GX_SetTevKColor(GX_KCOLOR1, (GXColor){ 97, 48, 155, 255 });
	load_matrix(tile, grid, 0.125f * cosf(angle), -0.125f * sinf(angle), pass ? -scroll(1) : scroll(0));
}

void glint_unbind(int stages)
{
	GX_SetNumTevStages((u8)stages);
	GX_SetNumTexGens(1);
}

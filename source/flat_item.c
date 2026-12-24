#include "flat_item.h"
#include "blocks.h"
#include "brewing.h"
#include "glint.h"
#include "items.h"
#include "stack_data.h"
#include "lighting.h"
#include "state.h"
#include "worldgen.h"

/* Where the quads go: the point map, its context and the vertex format of the bound pipeline. */
typedef struct {
	FlatPointFn map;
	const void *ctx;
	u8 fmt;
} FlatEmit;

/* Emits a quad from four flat item corners, each with its own texture coordinate. */
static void emit_quad(const FlatEmit *em, const f32 p[4][3], const f32 uv[4][2], GXColor colour)
{
	int i;
	GX_Begin(GX_QUADS, em->fmt, 4);
	for (i = 0; i < 4; ++i) {
		f32 q[3];
		em->map(em->ctx, p[i], q);
		world_vertex(q[0], q[1], q[2]);
		GX_Color4u8(colour.r, colour.g, colour.b, colour.a);
		GX_TexCoord2f32(uv[i][0], uv[i][1]);
	}
	GX_End();
}

/* Front face (z = 0, facing +z) over the whole tile, full bright. */
static void emit_front(const FlatEmit *em, const FlatItem *src)
{
	f32 u0 = atlas_u(src->tile, 0.0f, src->grid);
	f32 u1 = atlas_u(src->tile, 1.0f, src->grid);
	f32 v0 = atlas_v(src->tile, 0.0f, src->grid);
	f32 v1 = atlas_v(src->tile, 1.0f, src->grid);
	const f32 front[4][3] = { { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } };
	const f32 front_uv[4][2] = { { u1, v1 }, { u0, v1 }, { u0, v0 }, { u1, v0 } };
	emit_quad(em, front, front_uv, shade_colour(src->light, 1.0f, src->rgb));
}

/* Back face (z = -thickness) over the whole tile, full bright. */
static void emit_back(const FlatEmit *em, const FlatItem *src)
{
	f32 t = -FLAT_ITEM_THICKNESS;
	f32 u0 = atlas_u(src->tile, 0.0f, src->grid);
	f32 u1 = atlas_u(src->tile, 1.0f, src->grid);
	f32 v0 = atlas_v(src->tile, 0.0f, src->grid);
	f32 v1 = atlas_v(src->tile, 1.0f, src->grid);
	const f32 back[4][3] = { { 0.0f, 1.0f, t }, { 1.0f, 1.0f, t }, { 1.0f, 0.0f, t }, { 0.0f, 0.0f, t } };
	const f32 back_uv[4][2] = { { u1, v0 }, { u0, v0 }, { u0, v1 }, { u1, v1 } };
	emit_quad(em, back, back_uv, shade_colour(src->light, 1.0f, src->rgb));
}

/* Left (face 4) or right (face 5) edge at x, sampling only texel column col. */
static void emit_column(const FlatEmit *em, const FlatItem *src, f32 x, int col, int face)
{
	f32 t = -FLAT_ITEM_THICKNESS;
	f32 u = atlas_u(src->tile, (col + 0.5f) / 16.0f, src->grid);
	f32 v0 = atlas_v(src->tile, 0.0f, src->grid);
	f32 v1 = atlas_v(src->tile, 1.0f, src->grid);
	const f32 p[4][3] = { { x, 0.0f, 0.0f }, { x, 0.0f, t }, { x, 1.0f, t }, { x, 1.0f, 0.0f } };
	const f32 uv[4][2] = { { u, v1 }, { u, v1 }, { u, v0 }, { u, v0 } };
	emit_quad(em, p, uv, shade_colour(src->light, face_shades[face], src->rgb));
}

/* Top (face 0) or bottom (face 1) edge at y, sampling only texel row row. */
static void emit_row(const FlatEmit *em, const FlatItem *src, f32 y, int row, int face)
{
	f32 t = -FLAT_ITEM_THICKNESS;
	f32 u0 = atlas_u(src->tile, 0.0f, src->grid);
	f32 u1 = atlas_u(src->tile, 1.0f, src->grid);
	f32 v = atlas_v(src->tile, (row + 0.5f) / 16.0f, src->grid);
	const f32 p[4][3] = { { 0.0f, y, 0.0f }, { 1.0f, y, 0.0f }, { 1.0f, y, t }, { 0.0f, y, t } };
	const f32 uv[4][2] = { { u1, v }, { u0, v }, { u0, v }, { u1, v } };
	emit_quad(em, p, uv, shade_colour(src->light, face_shades[face], src->rgb));
}

void flat_item_source(FlatItem *src, int item, GXColor light)
{
	src->light = light;
	if (is_block_item(item)) {
		int art = block_item_art(item, &src->tile), tinted = art == ITEM_ART_TINT;
		src->tex = art == ITEM_ART_ITEM ? &item_atlas_texture : tinted ? &tint_texture : &block_atlas_texture;
		src->grid = art == ITEM_ART_ITEM ? &item_grid : tinted ? &tint_grid : &block_grid;
		src->rgb = tinted ? biome_tint(BIOME_PLAINS, tint_kind(item)) : 0xFFFFFF;
	} else {
		src->tex = &item_atlas_texture;
		src->grid = &item_grid;
		src->tile = item_icon(item) - ITEM_FIRST;
		src->rgb = 0xFFFFFF;
	}
}

static void emit_item(const FlatEmit *em, const FlatItem *src)
{
	int k;
	emit_front(em, src);
	for (k = 0; k <= 16; ++k) {
		f32 s = k / 16.0f;
		if (k < 16) emit_column(em, src, s, 15 - k, 4);
		if (k > 0) emit_column(em, src, s, 16 - k, 5);
		if (k > 0) emit_row(em, src, s, 16 - k, 0);
		if (k < 16) emit_row(em, src, s, 15 - k, 1);
	}
	emit_back(em, src);
}

void flat_item_draw(const FlatItem *src, u8 vtx_fmt, FlatPointFn map, const void *ctx)
{
	FlatEmit em;
	em.map = map;
	em.ctx = ctx;
	em.fmt = vtx_fmt;
	GX_SetCullMode(GX_CULL_NONE);
	GX_LoadTexObj(src->tex, GX_TEXMAP0);
	/* Transparent texels are cut before the depth write, so they do not hide what is behind. */
	GX_SetAlphaCompare(GX_GREATER, 127, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZCompLoc(GX_FALSE);
	emit_item(&em, src);
	GX_SetZCompLoc(GX_TRUE);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
}

void flat_item_glint(const FlatItem *src, u8 vtx_fmt, FlatPointFn map, const void *ctx, int blending)
{
	FlatEmit em;
	int pass;
	em.map = map;
	em.ctx = ctx;
	em.fmt = vtx_fmt;
	GX_LoadTexObj(src->tex, GX_TEXMAP0);
	glint_bind(2, 1); /* after the two lit stages */
	GX_SetAlphaCompare(GX_GREATER, 127, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);
	for (pass = 0; pass < 2; ++pass) {
		glint_world_pass(pass, src->tile, src->grid);
		emit_item(&em, src);
	}
	glint_unbind(2);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	if (blending) GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	else GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
}

/* A potion is its liquid, tinted, with the bottle over it; leather and firework stars have a second tile over them. The shimmer goes on a potion's both. */
void flat_item_stack(FlatItem *src, int item, int wear, u8 tag, const u8 *ench, u8 vtx_fmt, FlatPointFn map, const void *ctx, int blending)
{
	int shine = ench && item_glints(item, wear, ench);
	IconLayers l;
	icon_layers(item, wear, tag, &l);
	if (l.under >= 0) {
		FlatItem liquid = *src;
		liquid.tile = l.under;
		liquid.rgb = l.under_rgb;
		flat_item_draw(&liquid, vtx_fmt, map, ctx);
		if (shine) flat_item_glint(&liquid, vtx_fmt, map, ctx, blending);
	}
	if (!is_block_item(item)) src->rgb = l.rgb;
	flat_item_draw(src, vtx_fmt, map, ctx);
	if (shine) flat_item_glint(src, vtx_fmt, map, ctx, blending);
	if (l.over >= 0) {
		FlatItem cover = *src;
		cover.tile = l.over;
		cover.rgb = l.over_rgb;
		flat_item_draw(&cover, vtx_fmt, map, ctx);
	}
}

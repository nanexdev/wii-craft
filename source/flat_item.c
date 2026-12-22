#include "flat_item.h"
#include "blocks.h"
#include "items.h"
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
		GX_Position3f32(q[0], q[1], q[2]);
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
		int tinted = is_tinted_layer(sprite_layer(item));
		src->tex = tinted ? &tint_texture : &block_atlas_texture;
		src->grid = tinted ? &tint_grid : &block_grid;
		src->tile = sprite_tile(item);
		src->rgb = tinted ? biome_def(BIOME_PLAINS)->tint[tint_kind(item)] : 0xFFFFFF;
	} else {
		src->tex = &item_atlas_texture;
		src->grid = &item_grid;
		src->tile = item_icon(item) - ITEM_FIRST;
		src->rgb = 0xFFFFFF;
	}
}

void flat_item_draw(const FlatItem *src, u8 vtx_fmt, FlatPointFn map, const void *ctx)
{
	FlatEmit em;
	int k;
	em.map = map;
	em.ctx = ctx;
	em.fmt = vtx_fmt;
	GX_SetCullMode(GX_CULL_NONE);
	GX_LoadTexObj(src->tex, GX_TEXMAP0);
	/* Transparent texels are cut before the depth write, so they do not hide what is behind. */
	GX_SetAlphaCompare(GX_GREATER, 127, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZCompLoc(GX_FALSE);
	emit_front(&em, src);
	for (k = 0; k <= 16; ++k) {
		f32 s = k / 16.0f;
		if (k < 16) emit_column(&em, src, s, 15 - k, 4);
		if (k > 0) emit_column(&em, src, s, 16 - k, 5);
		if (k > 0) emit_row(&em, src, s, 16 - k, 0);
		if (k < 16) emit_row(&em, src, s, 15 - k, 1);
	}
	emit_back(&em, src);
	GX_SetZCompLoc(GX_TRUE);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
}

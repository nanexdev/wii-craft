#pragma once

#include "common.h"
#include "mesh.h"

/* Thickness of a flat item, as vanilla renderItemIn2D. */
#define FLAT_ITEM_THICKNESS 0.0625f

/* Texture source of a flat item or sprite: texture, atlas grid, tile, light and biome tint. */
typedef struct {
	GXTexObj *tex;
	const AtlasGrid *grid;
	int tile;
	GXColor light;
	u32 rgb;
} FlatItem;

/* Maps a flat item point, x and y in 0..1 and z in -FLAT_ITEM_THICKNESS..0, to the caller's space. */
typedef void (*FlatPointFn)(const void *ctx, const f32 in[3], f32 out[3]);

/* Fills the texture source of a block sprite or a non-block item. */
void flat_item_source(FlatItem *src, int item, GXColor light);
/* Draws a flat item extruded to FLAT_ITEM_THICKNESS, as vanilla renderItemIn2D, mapping each point through map. */
void flat_item_draw(const FlatItem *src, u8 vtx_fmt, FlatPointFn map, const void *ctx);
/* The shimmer over an item just drawn. blending says which blend mode to leave behind. */
void flat_item_glint(const FlatItem *src, u8 vtx_fmt, FlatPointFn map, const void *ctx, int blending);
/* Draws a stack as it is held or lies on the ground: a potion's liquid, and the shimmer. ench is NULL for a bare item. */
void flat_item_stack(FlatItem *src, int item, int wear, u8 tag, const u8 *ench, u8 vtx_fmt, FlatPointFn map, const void *ctx, int blending);

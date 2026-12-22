#pragma once
#include "common.h"

/* Block table, defined in blocks.c. */
extern const BlockDef block_defs[BLOCK_COUNT];

/* Unknown ids return the air entry. Inline because the per-voxel predicates below run in the mesh and light loops. */
static inline const BlockDef *block_def(int block)
{
	if (block < 0 || block >= BLOCK_COUNT) return &block_defs[BLOCK_AIR];
	return &block_defs[block];
}

/* Fluids */
static inline int is_fluid(int block) { return (block_def(block)->flags & BF_FLUID) != 0; }
static inline int fluid_kind(int block) { return block_def(block)->fluid; }
int fluid_source(int kind);
static inline int fluid_amount(int block) { return block_def(block)->level; }
u8 fluid_for_amount(int kind, int amount);

/* Sprites: plants are cross-shaped, wall sprites are flat plates on one wall. Torches and other non-cube shapes are models. */
int is_plant(int block);
int block_flammable(int block);
/* Flammability (0 for none) and, through the pointer, how much the block encourages neighbouring fire. */
int block_fire_info(int block, int *encouragement);
int plant_ground_ok(int block, int ground);
static inline int is_cross(int block) { return (block_def(block)->flags & BF_CROSS) != 0; }
int is_sprite(int block);
static inline int is_model(int block) { return block_def(block)->model_count != 0; }
/* Most boxes a model cell can have: a fence post and two rails for each side. */
#define FENCE_MAX_BOXES 9
static inline int is_fence(int block) { return (block_def(block)->flags & BF_FENCE) != 0; }
static inline int is_shape_item(int block) { return (block_def(block)->flags & (BF_SLAB | BF_STAIRS)) != 0; }
static inline int is_door(int block) { return (block_def(block)->flags & BF_DOOR) != 0; }
/* Item id of a door cell's kind (the lower closed west cell), or -1 for other blocks. */
static inline int door_base(int block)
{
	const BlockDef *def = block_def(block);
	if (!(def->flags & BF_DOOR)) return -1;
	return def->drop ? def->drop : block;
}
/* Boxes of a model cell into out. links holds the stairs corner or the fence sides from model_links. Returns the count. */
int model_boxes(int block, unsigned links, ModelBox *out);
/* Links of a model cell at x, y, z: stairs corner shape, or fence sides (0 west, 1 east, 2 north, 3 south). Zero for other blocks. */
unsigned model_links(int block, int x, int y, int z);
void model_bounds(int block, const ModelBox *box, f32 lo[3], f32 hi[3]);
/* Texel range of a box face on its tile, in 0..16 units: st = {s0, s1, t0, t1}. */
void model_face_texels(const f32 lo[3], const f32 hi[3], int face, int mirror, f32 st[4]);
/* Corners and texcoords of each box face (top, bottom, +z, -z, -x, +x). */
extern const u8 box_face_corners[6][4][3];
extern const u8 box_face_tc[6][4][2];
/* The atlas tile of a face of a south facing chest part, and the texel (0 to 1) of point p of the block on world face face of a turned chest, which also returns the tile. */
int chest_face_tile(int part, int face);
int chest_texel(const ModelBox *box, int face, const f32 p[3], f32 *s, f32 *t);
/* The boxes a block collides and outlines with: the model boxes, but a chest keeps vanilla's fixed 14 x 14 x 14. */
int model_bound_boxes(int block, unsigned links, ModelBox *out);
/* Atlas tile of a box face: top, bottom, or the side. */
static inline int model_face_tile(const ModelBox *box, int face) { if (box->chest) return chest_face_tile(box->chest, face); return (box->front_mask >> face) & 1 ? box->front_tile : box->tile[face == 0 ? 0 : (face == 1 ? 2 : 1)]; }
static inline int is_torch(int block) { return (block_def(block)->flags & BF_TORCH) != 0; }
static inline int is_wall_sprite(int block) { return (block_def(block)->flags & BF_WALL) != 0; }
static inline int is_flat(int block) { return (block_def(block)->flags & BF_FLAT) != 0; }
static inline int is_partial(int block) { return (block_def(block)->flags & BF_PARTIAL) != 0; }
int is_wall_item(int block);
int is_climbable(int block);
int is_vine(int block);
int wall_side(int block);
int wall_variant(int item, int side);
static inline int sprite_layer(int block) { return block_def(block)->layer; }
static inline int sprite_tile(int block) { return block_def(block)->tile[0]; }
extern const int wall_dx[4] ;
extern const int wall_dz[4] ;

/* Solidity and placement */
static inline int is_solid(int block) { return (block_def(block)->flags & BF_SOLID) != 0; }
/* Blocks the player cannot walk into: solid cubes and model boxes with BF_COLLIDE. */
static inline int is_collidable(int block) { return is_solid(block) || (block_def(block)->flags & BF_COLLIDE) != 0; }
static inline int is_opaque(int block) { return is_solid(block); }
static inline int blocks_light(int block) { return is_solid(block); }
/* Height of the top surface in block units: 1 for solids, the partial height for snow layers and lily pads, 0 for blocks with no surface. */
static inline f32 block_height(int block) { return is_solid(block) ? 1.0f : block_def(block)->height; }
int replaceable_block(int block);

/* Tints and render layers */
static inline int tint_kind(int block) { return block_def(block)->tint; }
int is_fluid_layer(int layer);
int is_wide_layer(int layer);
int is_tinted_layer(int layer);
int face_in_layer(int block, int face, int layer);
int layer_tile(int block, int face, int layer);

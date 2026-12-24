#pragma once
#include "common.h"

void vertex(f32 x, f32 y, f32 z, GXColor color);
void setup_color_pipeline(void);
int load_block_textures(void);
void init_texture_cache(void); /* once, after GX_Init */
/* Camera axes and tangents for one frame. */
typedef struct {
	f32 fwd[3];
	f32 right[3];
	f32 up[3];
	f32 tan_v;
	f32 tan_h;
	f32 far; /* depth past which fog hides everything */
	f32 plane[4][3]; /* inward normals of the right, left, top and bottom planes through the eye */
	f32 plane_abs[4][3];
	/* The same four planes, then the eye plane and the far limit, as half spaces: a point p from the eye is inside when half_n . p + half_d >= 0. half_inv is 1 / half_n[1], or 0 for a plane too upright to divide by. */
	f32 half_n[6][3], half_d[6], half_inv[6];
} ViewFrustum;

_Static_assert(LAYER_OPAQUE == 0 && LAYER_TINT == 1 && LAYER_TINT_OPAQUE == 2 && MESH_CUBE_LAYERS == 3, "cube layers come first");

static inline int mesh_is_cube_layer(int layer) { return layer < MESH_CUBE_LAYERS; }

/*
 * Index into the build passes of a cube layer, group and band. Cube layers come first. Other layers have one pass each
 * and ignore group and band. Build passes write into the lists given by pass_list in mesh.c.
 */
static inline int mesh_pass(int layer, int group, int band)
{
	if (!mesh_is_cube_layer(layer)) return MESH_CUBE_PASS_COUNT + layer - MESH_CUBE_LAYERS;
	return (layer * MESH_GROUP_COUNT + group) * CAVE_BANDS + band;
}

/* Index into WorldChunk.slice_mesh. A cube layer and group share one list holding all its bands in order. */
static inline int mesh_list(int layer, int group)
{
	if (!mesh_is_cube_layer(layer)) return MESH_CUBE_LIST_COUNT + layer - MESH_CUBE_LAYERS;
	return layer * MESH_GROUP_COUNT + group;
}

/* Bit per slice whose list holds anything, by slot and mesh_list. Kept apart from the chunks so that the renderer can skip empty lists without touching them. */
extern u16 mesh_list_slices[CHUNK_SLOT_COUNT][MESH_LIST_COUNT];

/*
 * Table behind the display lists of an arena. The arena holds the highest band first and, within a band, the slices in drawing order,
 * so a band drawn whole is one run and neighbouring bands join into one. Offsets count MESH_UNITs. The first two rows share a cache
 * line and answer for a whole band.
 */
typedef struct {
	u16 start[CAVE_BANDS]; /* where each band begins */
	u16 have[CAVE_BANDS]; /* bit per slice that holds anything in the band */
	u16 at[CAVE_BANDS * CHUNK_SIZE + 1]; /* where each piece begins, by place in the arena */
	u8 descends; /* 1: slice 15 comes first within a band */
} ArenaTable;

/* Bit per slice whose geometry is the one in the arena, by slot and mesh_list. A rebuilt slice has its own memory until the arena is joined again. */
extern u16 mesh_arena_slices[CHUNK_SLOT_COUNT][MESH_LIST_COUNT];

static inline const ArenaTable *mesh_arena_table(const WorldChunk *chunk, int list)
{
	return (const ArenaTable *)((const u8 *)chunk->cube_arena[list] + chunk->cube_arena_size[list]);
}

/* Display list of one band of a slice, wherever it lies. Its size is band_at[band + 1] - band_at[band] units, which must not be 0. */
#define MESH_BAND_PIECES 1
const u8 *mesh_band_piece(const WorldChunk *chunk, int list, int slice, int band);

void build_view_frustum(ViewFrustum *frustum);
/* Bit per cave band of a column of space that may lie in view. World coordinates; pad widens the column on every side. */
u32 column_bands_in_view(const ViewFrustum *frustum, f32 x0, f32 x1, f32 z0, f32 z1, f32 pad);
/* Whole-column test. Returns 0 for a chunk out of view, else VIEW_SEEN and a bit for each plane its slices still have to be tested against. */
#define VIEW_SIDES 0x0Fu
#define VIEW_DEPTH 0x10u
#define VIEW_SEEN 0x20u
#define VIEW_OUTSIDE 0x80u /* from a box test */
/* Whether any of a box may lie in view. World coordinates. Tests the four sides only, not the fog distance. */
u32 box_planes(const ViewFrustum *frustum, u32 view, f32 x0, f32 x1, f32 y0, f32 y1, f32 z0, f32 z1); /* of the planes in view, those a box in this one may still be outside of, or VIEW_OUTSIDE */
int box_in_view(const ViewFrustum *frustum, f32 x0, f32 x1, f32 y0, f32 y1, f32 z0, f32 z1);
u8 chunk_in_frustum(const ViewFrustum *frustum, const WorldChunk *chunk);
/* Slices in view, one bit each, and the bands of each that are in view, out of the bands asked for. view is what chunk_in_frustum gave. */
u32 chunk_slices_in_frustum(const ViewFrustum *frustum, const WorldChunk *chunk, u8 view, u8 wanted, u8 bands[CHUNK_SIZE]);
void cancel_slice_mesh(const WorldChunk *chunk);
void retire_chunk_lists(WorldChunk *chunk);
void retire_mesh_list(void *list);
void drain_retired_lists(void);
int world_load_urgent(void);
/* Atlas layout in tiles. Tile n sits at column n % columns, row n / columns. Each cell repeats its tile copies by copies times. */
typedef struct {
	u8 columns;
	u8 rows;
	u8 copies;
} AtlasGrid;

extern const AtlasGrid block_grid;
extern const AtlasGrid tint_grid;
extern const AtlasGrid item_grid;

f32 atlas_u(int tile, f32 s, const AtlasGrid *grid);
f32 atlas_v(int tile, f32 t, const AtlasGrid *grid);
u32 texture_tone(int tile, const AtlasGrid *grid); /* the mean colour of a tile as 0xRRGGBB, without its see-through texels */
/* A cut-out picture of a plant, as far up as there is anything in it: the mean colours of its lower and its upper half, and how much of each is covered. */
typedef struct {
	u32 rgb[2];
	u8 cover[2]; /* of 256 */
	u8 high; /* in 16ths of the tile */
} TileShape;
void texture_shape(int tile, const AtlasGrid *grid, TileShape *shape);
int column_biome(const WorldChunk *chunk, int world_x, int world_z);
void set_world_fog(int water_surface);
void setup_textured_pipeline(void);
void setup_lit_stages(int tinted);
void setup_tint_opaque_pipeline(void);
void setup_tint_pipeline(void);
void setup_cutout_pipeline(void);
void setup_fluid_pipeline(GXTexObj *texture, int tinted);
int chunk_slices_descend(const WorldChunk *chunk);
int process_world_jobs(u32 budget_us);
void load_world_near(int distance_sq);
void fire_register(int x, int y, int z);
int fire_find(int x, int y, int z); /* the cell's place in fire_cells, -1 when it is not there */
void fire_drop(int i); /* the last one takes its place. Call fire_dropped when done */
void fire_dropped(void);

int mesh_slice_current(int x, int z); /* the mesh over this column shows the world as it is */
/* The boxes a model block at a cell is drawn with, and which way a rail climbs: see render_boxes. */
int mesh_cell_boxes(int block, int x, int y, int z, ModelBox *out, u8 *faces_of, int *rise);

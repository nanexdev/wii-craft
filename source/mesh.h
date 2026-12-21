#pragma once
#include "common.h"

void vertex(f32 x, f32 y, f32 z, GXColor color);
void setup_color_pipeline(void);
int load_block_textures(void);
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

void build_view_frustum(ViewFrustum *frustum);
int chunk_in_frustum(const ViewFrustum *frustum, const WorldChunk *chunk);
int slice_in_frustum(const ViewFrustum *frustum, const WorldChunk *chunk, int slice);
int slice_band_in_frustum(const ViewFrustum *frustum, const WorldChunk *chunk, int slice, int band);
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

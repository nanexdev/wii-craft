#include <malloc.h>
#include <stdint.h>
#include "portal.h"
#include "mesh.h"
#include "enchant_table.h"
#include "effects.h"
#include "blockdata.h"
#include "farming.h"
#include "caves.h"
#include "mem2.h"
#include "blockticks.h"
#include "blocks.h"
#include "chunks.h"
#include "farland.h"
#include "lighting.h"
#include "state.h"
#include "terrain.h"
#include "nether.h"
#include "end.h"
#include "world.h"
#include "world_edit.h"
#include "worldgen.h"
#include "sd_assets.h"
#include "rails.h"
#include "redstone.h"

void vertex(f32 x, f32 y, f32 z, GXColor color)
{
	world_vertex(x, y, z);
	GX_Color4u8(color.r, color.g, color.b, color.a);
}

#define CROP_QUADS 8u /* four planes, each in both windings */
#define LEVER_STICK_QUADS 12u /* the six faces of the stick, each in both windings */
#define STAND_ARM_QUADS 6u /* the three arms of a brewing stand, each in both windings */
#define TORCH_QUADS 12u /* a torch: four planes, cap and foot, each in both windings */

static u16 tex_coord_fixed(f32 value)
{
	return (u16)(value * 32768.0f + 0.5f);
}

/*
 * The list being built. Its bytes are written through the cache instead of through GX_BeginDispList, which saves and
 * restores the whole GX state around every list. A primitive is the opcode, a 16-bit vertex count, then the vertices.
 */
static u8 *list_at, *list_end;
static u8 *list_count_at; /* count of the open primitive, filled in when it closes */
static u32 list_primitive_vertices; /* vertices of the open primitive */
static u8 list_opcode;
static u32 emitted_vertices; /* over the whole list; a mismatch with the count of the masks drops the list */
#define PRIMITIVE_MAX_VERTICES 65532u /* the count is 16 bits, and a primitive holds whole quads */
#define PRIMITIVE_HEADER_BYTES 3u
#define VERTEX_MAX_BYTES 20 /* more than any vertex */

static inline void put16(u8 *at, u16 value) { __builtin_memcpy(at, &value, 2); }
static inline void put32(u8 *at, u32 value) { __builtin_memcpy(at, &value, 4); }

static void list_open_primitive(void)
{
	list_at[0] = list_opcode;
	list_count_at = list_at + 1;
	list_at += PRIMITIVE_HEADER_BYTES;
	list_primitive_vertices = 0;
}

static void list_close_primitive(void)
{
	put16(list_count_at, (u16)list_primitive_vertices);
}

/* Counts a vertex. Returns 0 when the list has no room for it, which only happens if blocks changed under the build. */
static inline int list_vertex(void)
{
	++emitted_vertices;
	if (list_primitive_vertices == PRIMITIVE_MAX_VERTICES && list_end - list_at >= VERTEX_MAX_BYTES) {
		list_close_primitive();
		list_open_primitive();
	}
	if (list_end - list_at < VERTEX_MAX_BYTES) return 0;
	++list_primitive_vertices;
	return 1;
}

/* Tinted layers also write the tint in CLR1. vertex_tint points at the tint of the cell being emitted. */
static int emit_tint_vertices;

static const u8 *vertex_tint;

static inline u8 *put_attributes(u8 *at, GXColor light, f32 u, f32 v)
{
	at[0] = light.r;
	at[1] = light.g;
	at[2] = light.b;
	at[3] = light.a;
	at += 4;
	if (emit_tint_vertices) {
		at[0] = vertex_tint[0];
		at[1] = vertex_tint[1];
		at[2] = vertex_tint[2];
		at += 3;
	}
	put16(at, tex_coord_fixed(u));
	put16(at + 2, tex_coord_fixed(v));
	return at + 4;
}

/* Attribute order is position, colour, tint, texcoord. Water, plants and models use 16-bit positions in 1/16 block units so surface heights can be fractional. */
static void water_vertex(f32 x, f32 y, f32 z, GXColor light, f32 u, f32 v)
{
	u8 *at;
	if (!list_vertex()) return;
	at = list_at;
	put16(at, (u16)(x * 16.0f + 0.5f));
	put16(at + 2, (u16)(y * 16.0f + 0.5f));
	put16(at + 4, (u16)(z * 16.0f + 0.5f));
	list_at = put_attributes(at + 6, light, u, v);
}

/* VTXFMT2, so the terrain display lists keep the VTXFMT0 they were built with. */
void setup_color_pipeline(void)
{
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT2, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT2, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetNumChans(1);
	GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, 0, GX_DF_NONE, GX_AF_NONE);
	GX_SetNumTexGens(0);
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
	GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
}

/*
 * Texture memory. libogc gives every texture unit a 32 KB cache out of the 1 MB there is, and the block atlas alone is 2 MB: its tiles
 * lie so far apart that tiles of one column fall on the same lines and keep evicting each other. The atlas gets the whole lower half,
 * and keeps it from frame to frame. The other textures share the upper half. None of them is mipmapped, RGBA8 or paletted, so the
 * second cache of a region is never read; it is only given a place of its own.
 */
static GXTexRegion atlas_region, common_region, side_regions[7];

static GXTexRegion *pick_texture_region(GXTexObj *object, u8 unit)
{
	if (unit != GX_TEXMAP0) return &side_regions[(unit - 1) % 7];
	return object == &block_atlas_texture ? &atlas_region : &common_region;
}

void init_texture_cache(void)
{
	int i;
	GX_InitTexCacheRegion(&atlas_region, GX_FALSE, 0x00000, GX_TEXCACHE_512K, 0xF8000, GX_TEXCACHE_32K);
	GX_InitTexCacheRegion(&common_region, GX_FALSE, 0x80000, GX_TEXCACHE_128K, 0xF8000, GX_TEXCACHE_32K);
	for (i = 0; i < 7; ++i) GX_InitTexCacheRegion(&side_regions[i], GX_FALSE, 0xA0000 + (u32)i * 0x8000, GX_TEXCACHE_32K, 0xF8000, GX_TEXCACHE_32K);
	GX_SetTexRegionCallback(pick_texture_region);
	GX_InvalidateTexAll();
}

int load_block_textures(void)
{
	if (!sd_asset_open_tpl(&block_texture_tpl, "block_tiles.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&tint_texture_tpl, "tint_tiles.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&water_texture_tpl, "water_strip.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&lava_texture_tpl, "lava_strip.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&sky_texture_tpl, "sky_sprites.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&cloud_texture_tpl, "cloud_tile.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&font_texture_tpl, "font.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&destroy_stages_texture_tpl, "destroy_stages.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&hud_icons_texture_tpl, "hud_icons.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&hud_widgets_texture_tpl, "hud_widgets.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&item_texture_tpl, "items.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&container_texture_tpl, "container_ui.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&skin_texture_tpl, "skin.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&xp_orb_texture_tpl, "xp_orb.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&particle_texture_tpl, "particles.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&fire_texture_tpl, "fire_strip.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&portal_texture_tpl, "portal_strip.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&explosion_texture_tpl, "explosion.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&shadow_texture_tpl, "shadow.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&underwater_texture_tpl, "underwater.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&glint_texture_tpl, "glint.tpl", NULL)) return 0;
	if (TPL_GetTexture(&block_texture_tpl, 0, &block_atlas_texture) < 0) return 0;
	if (TPL_GetTexture(&tint_texture_tpl, 0, &tint_texture) < 0) return 0;
	if (TPL_GetTexture(&water_texture_tpl, 0, &water_texture) < 0) return 0;
	if (TPL_GetTexture(&lava_texture_tpl, 0, &lava_texture) < 0) return 0;
	if (TPL_GetTexture(&sky_texture_tpl, 0, &sky_texture) < 0) return 0;
	if (TPL_GetTexture(&cloud_texture_tpl, 0, &cloud_texture) < 0) return 0;
	if (TPL_GetTexture(&font_texture_tpl, 0, &font_texture) < 0) return 0;
	if (TPL_GetTexture(&destroy_stages_texture_tpl, 0, &destroy_stages_texture) < 0) return 0;
	if (TPL_GetTexture(&hud_icons_texture_tpl, 0, &hud_icons_texture) < 0) return 0;
	if (TPL_GetTexture(&hud_widgets_texture_tpl, 0, &hud_widgets_texture) < 0) return 0;
	if (TPL_GetTexture(&item_texture_tpl, 0, &item_atlas_texture) < 0) return 0;
	if (TPL_GetTexture(&container_texture_tpl, 0, &container_texture) < 0) return 0;
	if (TPL_GetTexture(&skin_texture_tpl, 0, &skin_texture) < 0) return 0;
	if (TPL_GetTexture(&xp_orb_texture_tpl, 0, &xp_orb_texture) < 0) return 0;
	if (TPL_GetTexture(&particle_texture_tpl, 0, &particle_texture) < 0) return 0;
	if (TPL_GetTexture(&fire_texture_tpl, 0, &fire_texture) < 0) return 0;
	if (TPL_GetTexture(&portal_texture_tpl, 0, &portal_texture) < 0) return 0;
	if (TPL_GetTexture(&explosion_texture_tpl, 0, &explosion_texture) < 0) return 0;
	if (TPL_GetTexture(&shadow_texture_tpl, 0, &shadow_texture) < 0) return 0;
	if (TPL_GetTexture(&underwater_texture_tpl, 0, &underwater_texture) < 0) return 0;
	if (TPL_GetTexture(&glint_texture_tpl, 0, &glint_texture) < 0) return 0;
	GX_InitTexObjFilterMode(&glint_texture, GX_LINEAR, GX_LINEAR);
	GX_InitTexObjWrapMode(&glint_texture, GX_REPEAT, GX_REPEAT);
	GX_InitTexObjFilterMode(&xp_orb_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&xp_orb_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&underwater_texture, GX_LINEAR, GX_LINEAR);
	GX_InitTexObjWrapMode(&underwater_texture, GX_REPEAT, GX_REPEAT);
	GX_InitTexObjFilterMode(&shadow_texture, GX_LINEAR, GX_LINEAR);
	GX_InitTexObjWrapMode(&shadow_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&explosion_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&explosion_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&fire_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&fire_texture, GX_CLAMP, GX_REPEAT); /* draw_fires slides it through its frames */
	GX_InitTexObjFilterMode(&portal_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&portal_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&particle_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&particle_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&destroy_stages_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&destroy_stages_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&hud_icons_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&hud_icons_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&hud_widgets_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&hud_widgets_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&item_atlas_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&item_atlas_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&container_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&container_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&skin_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&skin_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&block_atlas_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&block_atlas_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&tint_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&tint_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&water_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&water_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&lava_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&lava_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&sky_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&sky_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&cloud_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&cloud_texture, GX_REPEAT, GX_REPEAT);
	GX_InitTexObjFilterMode(&font_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&font_texture, GX_CLAMP, GX_CLAMP);
	return 1;
}

/* Surface height at a grid corner, shared by the four cells around it so neighbouring fluid joins without walls. */
static f32 fluid_corner_height(int kind, int corner_x, int y, int corner_z)
{
	BlockId above[4], here[4];
	f32 sum = 0.0f;
	int count = 0, sources = 0, i = 0, dx, dz;
	/* Each of the four cells around the corner is read once, above and at y. */
	for (dx = -1; dx <= 0; ++dx)
		for (dz = -1; dz <= 0; ++dz) {
			above[i] = block_at(corner_x + dx, y + 1, corner_z + dz);
			here[i] = block_at(corner_x + dx, y, corner_z + dz);
			++i;
		}
	for (i = 0; i < 4; ++i)
		if (kind_amount(kind, above[i])) return 1.0f;
	for (i = 0; i < 4; ++i)
		if (here[i] == fluid_source(kind)) ++sources;
	/* A source anywhere around the corner keeps its surface flat. */
	if (sources) return fluid_amount(fluid_source(kind)) / WATER_LEVELS;
	for (i = 0; i < 4; ++i) {
		int block = here[i];
		if (is_solid(block) || is_partial(block)) continue;
		/* Open air counts as zero height, so flowing surfaces slope down at open edges. */
		sum += (f32)kind_amount(kind, block);
		++count;
	}
	return count ? sum / (count * WATER_LEVELS) : 0.0f;
}

/* Opaque flag per block id as a flat table, so the face loops read one byte instead of a block definition. */
static u8 mesh_opaque[256];

/*
 * What the masks of a slice need to know of a cell byte, so that cubes and fluids need no look at their block.
 * mesh_plain: a cube or a fluid, whose faces show wherever nothing opaque, a layer of snow or its own like covers them. cube_layer_faces:
 * the faces it has in each cube layer; those of a fluid are all in fluid_layer, which is 0 for a cube. mesh_like: what is hidden between
 * two of the same, the fluids by kind and the clear blocks each for itself, or 0. mesh_covers_top: a layer of snow or the like, which
 * hides all of what it lies on.
 */
static u8 cube_layer_faces[256][MESH_CUBE_LAYERS], mesh_plain[256], fluid_layer[256], mesh_like[256], mesh_covers_top[256];
/* Bit 0: opaque, bit 16: anything but air. Shifted together, a row of cells gives both of its masks at once. */
static u32 mesh_row_bits[256];
/* Sky light, block light << 6 and 1 << 12 of a light byte: see slice_light. */
static u16 light_word[256];

/* Rounded mean of count light levels from their sum, so smooth lighting divides with a lookup. */
static u8 mesh_average[5][61];
static int mesh_tables_ready;
static void fill_shade_light(void);

#define ATLAS_SLOTS (TILE_COLUMNS * TILE_ROWS)

/* atlas_u and atlas_v at 0 and 1 for every tile of the block grid [0] and the tint grid [1], so a face corner needs no division. */
static f32 atlas_edge_u[2][ATLAS_SLOTS][2], atlas_edge_v[2][ATLAS_SLOTS][2];
/* The same as vertex texcoords, u in the high half and v in the low half. Indexed [grid][tile][u edge * 2 + v edge]. */
static u32 atlas_edge_uv[2][ATLAS_SLOTS][4];

static void init_light_offsets(void);
static inline u32 mesh_face_layers(const BlockDef *def, int face);

static void init_mesh_tables(void)
{
	int block, count, sum, tile, edge;
	u8 clear = 16; /* past the kinds of fluid */
	for (block = 0; block < 256; ++block) mesh_opaque[block] = (u8)is_opaque(cell_block(block));
	for (block = 0; block < 256; ++block) {
		const int id = block < CELL_FIXED ? block : cell_block(block);
		const BlockDef *def = block_def(id);
		int face, layer;
		mesh_row_bits[block] = mesh_opaque[block] | (u32)(block != BLOCK_AIR) << 16;
		light_word[block] = (u16)((block >> 4) + ((block & 15) << 6) + (1u << 12));
		if (block == CELL_EXT) continue;
		mesh_covers_top[block] = (u8)(is_partial(id) != 0);
		if (def->flags & BF_FLUID) mesh_like[block] = (u8)(1 + def->fluid);
		else if (def->flags & BF_CLEAR) mesh_like[block] = clear++;
		if (block == BLOCK_AIR || def->model_count || (def->flags & (BF_CROSS | BF_WALL | BF_PARTIAL | BF_FLAT))) continue;
		if (id == BLOCK_FIRE || id == BLOCK_NETHER_PORTAL || id == BLOCK_END_PORTAL || id == BLOCK_SIGN_STANDING || id == BLOCK_SIGN_WALL) continue;
		if ((def->flags & BF_FLUID) && (def->layer < MESH_CUBE_LAYERS || def->layer >= LAYER_COUNT)) continue;
		mesh_plain[block] = 1;
		if (def->flags & BF_FLUID) {
			fluid_layer[block] = def->layer;
			continue;
		}
		for (face = 0; face < 6; ++face)
			for (layer = 0; layer < MESH_CUBE_LAYERS; ++layer)
				if (mesh_face_layers(def, face) >> layer & 1u) cube_layer_faces[block][layer] |= (u8)(1u << face);
	}
	for (count = 1; count <= 4; ++count)
		for (sum = 0; sum <= 15 * count; ++sum) mesh_average[count][sum] = (u8)((sum + count / 2) / count);
	for (tile = 0; tile < ATLAS_SLOTS; ++tile)
		for (edge = 0; edge < 2; ++edge) {
			atlas_edge_u[0][tile][edge] = atlas_u(tile, (f32)edge, &block_grid);
			atlas_edge_v[0][tile][edge] = atlas_v(tile, (f32)edge, &block_grid);
			atlas_edge_u[1][tile][edge] = atlas_u(tile, (f32)edge, &tint_grid);
			atlas_edge_v[1][tile][edge] = atlas_v(tile, (f32)edge, &tint_grid);
		}
	for (tile = 0; tile < ATLAS_SLOTS; ++tile)
		for (edge = 0; edge < 4; ++edge)
			for (count = 0; count < 2; ++count)
				atlas_edge_uv[count][tile][edge] = ((u32)tex_coord_fixed(atlas_edge_u[count][tile][edge >> 1]) << 16) | tex_coord_fixed(atlas_edge_v[count][tile][edge & 1]);
	init_light_offsets();
	mesh_tables_ready = 1;
}

/* Chunks west, east, north and south of the slice being masked, NULL while not loaded. Set by build_slice_masks. */
static const WorldChunk *slice_edge[4];

static int face_visible_in_chunk(const WorldChunk *chunk, int local_x, int y, int local_z, int face, int own)
{
	static const int offsets[6][3] = { {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}, {-1,0,0}, {1,0,0} };
	int nx = local_x + offsets[face][0];
	int ny = y + offsets[face][1];
	int nz = local_z + offsets[face][2];
	int neighbor;
	if (ny < 0 || ny >= CHUNK_HEIGHT) return 1;
	if (nx >= 0 && nx < CHUNK_SIZE && nz >= 0 && nz < CHUNK_SIZE) {
		neighbor = chunk_block(chunk, nx, ny, nz);
	} else {
		const WorldChunk *edge = slice_edge[nx < 0 ? 0 : nx >= CHUNK_SIZE ? 1 : nz < 0 ? 2 : 3];
		if (!edge) return !is_fluid(own); /* fluid waits for the neighbour chunk to load */
		neighbor = chunk_block(edge, nx & (CHUNK_SIZE - 1), ny, nz & (CHUNK_SIZE - 1));
	}
	if (neighbor < CELL_FIXED ? mesh_opaque[neighbor] : is_opaque(neighbor)) return 0;
	if (neighbor == own && (block_def(own)->flags & BF_CLEAR)) return 0; /* no faces between two panes of glass */
	if (face == 0 && is_partial(neighbor)) return 0; /* snow covers the whole top of the block below */
	return !(is_fluid(own) && is_fluid(neighbor) && fluid_kind(own) == fluid_kind(neighbor));
}

#define UPRIGHT_PLANE 0.01f /* a plane whose normal rises less than this limits no height worth dividing for */
#define HEIGHT_NONE 1000.0f /* past any height of the world */

/* Whole numbers at or past a height limit: y >= v is y >= height_ceil(v), and y <= v is y <= height_floor(v). The limits stay above -HEIGHT_NONE or below HEIGHT_NONE as noted at the callers. */
static inline int height_ceil(f32 v) { return 1024 - (int)(1024.0f - v); }
static inline int height_floor(f32 v) { return (int)(v + 1024.0f) - 1024; }

/* Camera axes and tangents, built once per frame and shared by every chunk test. */
void build_view_frustum(ViewFrustum *frustum)
{
	f32 cos_pitch = cosf(pitch), sin_pitch = sinf(pitch), cos_yaw = cosf(yaw), sin_yaw = sinf(yaw);
	f32 *fwd = frustum->fwd, *right = frustum->right, *up = frustum->up;
	int i, j;
	fwd[0] = sin_yaw * cos_pitch;
	fwd[1] = sin_pitch;
	fwd[2] = cos_yaw * cos_pitch;
	right[0] = -cos_yaw;
	right[1] = 0.0f;
	right[2] = sin_yaw;
	up[0] = -right[2] * fwd[1];
	up[1] = right[2] * fwd[0] - right[0] * fwd[2];
	up[2] = right[0] * fwd[1];
	frustum->tan_v = tanf(view_fov * PI / 360.0f) * (1.0f + portal_view()); /* a portal's swirl bends more of the world into view */
	frustum->tan_h = frustum->tan_v * display_aspect;
	frustum->far = (frame_in_lava ? LAVA_FOG_END : frame_underwater ? UNDERWATER_FOG_END : FOG_END) + 2.0f;
	for (i = 0; i < 3; ++i) {
		frustum->plane[0][i] = frustum->tan_h * fwd[i] - right[i];
		frustum->plane[1][i] = frustum->tan_h * fwd[i] + right[i];
		frustum->plane[2][i] = frustum->tan_v * fwd[i] - up[i];
		frustum->plane[3][i] = frustum->tan_v * fwd[i] + up[i];
	}
	for (i = 0; i < 4; ++i)
		for (j = 0; j < 3; ++j) frustum->plane_abs[i][j] = fabsf(frustum->plane[i][j]);
	for (i = 0; i < 6; ++i) {
		for (j = 0; j < 3; ++j) frustum->half_n[i][j] = i < 4 ? frustum->plane[i][j] : i == 4 ? fwd[j] : -fwd[j];
		frustum->half_d[i] = i == 5 ? frustum->far : 0.0f;
		frustum->half_inv[i] = fabsf(frustum->half_n[i][1]) > UPRIGHT_PLANE ? 1.0f / frustum->half_n[i][1] : 0.0f;
	}
}

#define SLICE_CULL_PAD 1.0f

/* A box this far inside a plane keeps every box within it inside too, whatever the rounding, so their tests skip the plane. */
#define VIEW_INSIDE_MARGIN 0.05f

/* Box-vs-frustum test against the four side planes, the far limit and the eye plane; the bounds are world coordinates. Tests the planes in view and returns those the box is not well inside of, or VIEW_OUTSIDE. */
static u32 box_in_frustum(const ViewFrustum *frustum, u32 view, f32 x0, f32 x1, f32 y0, f32 y1, f32 z0, f32 z1)
{
	const f32 center_x = (x0 + x1) * 0.5f - player_x;
	const f32 center_y = (y0 + y1) * 0.5f - player_y;
	const f32 center_z = (z0 + z1) * 0.5f - player_z;
	const f32 half_x = (x1 - x0) * 0.5f, half_y = (y1 - y0) * 0.5f, half_z = (z1 - z0) * 0.5f;
	u32 left = view;
	if (view & VIEW_DEPTH) {
		const f32 *fwd = frustum->fwd;
		f32 depth = center_x * fwd[0] + center_y * fwd[1] + center_z * fwd[2];
		f32 extent = half_x * fabsf(fwd[0]) + half_y * fabsf(fwd[1]) + half_z * fabsf(fwd[2]);
		if (depth + extent < 0.0f || depth - extent > frustum->far) return VIEW_OUTSIDE;
		if (depth - extent > VIEW_INSIDE_MARGIN && depth + extent < frustum->far - VIEW_INSIDE_MARGIN) view &= ~VIEW_DEPTH;
	}
	for (left &= VIEW_SIDES; left; left &= left - 1) {
		const int i = __builtin_ctz(left);
		const f32 *n = frustum->plane[i], *a = frustum->plane_abs[i];
		const f32 center = center_x * n[0] + center_y * n[1] + center_z * n[2], ex = half_x * a[0], ey = half_y * a[1], ez = half_z * a[2];
		if (center + ex + ey + ez < 0.0f) return VIEW_OUTSIDE;
		if (center - ex - ey - ez > VIEW_INSIDE_MARGIN) view &= ~(1u << i);
	}
	return view;
}

u32 box_planes(const ViewFrustum *frustum, u32 view, f32 x0, f32 x1, f32 y0, f32 y1, f32 z0, f32 z1)
{
	return box_in_frustum(frustum, view, x0, x1, y0, y1, z0, z1);
}

int box_in_view(const ViewFrustum *frustum, f32 x0, f32 x1, f32 y0, f32 y1, f32 z0, f32 z1)
{
	return box_in_frustum(frustum, VIEW_SIDES, x0, x1, y0, y1, z0, z1) != VIEW_OUTSIDE;
}

/* A cheap first reject before the slice tests. */
u8 chunk_in_frustum(const ViewFrustum *frustum, const WorldChunk *chunk)
{
	f32 x0 = (f32)(chunk->chunk_x * CHUNK_SIZE), z0 = (f32)(chunk->chunk_z * CHUNK_SIZE);
	u32 view = box_in_frustum(frustum, VIEW_DEPTH | VIEW_SIDES, x0, x0 + CHUNK_SIZE, 0.0f, CHUNK_HEIGHT, z0, z0 + CHUNK_SIZE);
	if (view == VIEW_OUTSIDE) return 0;
	/* the slice boxes are padded, so it is the padded chunk that decides which planes their tests may skip. It cannot be outside: it holds the box above. */
	view = box_in_frustum(frustum, VIEW_DEPTH | VIEW_SIDES, x0 - SLICE_CULL_PAD, x0 + CHUNK_SIZE + SLICE_CULL_PAD, -SLICE_CULL_PAD, CHUNK_HEIGHT + SLICE_CULL_PAD, z0 - SLICE_CULL_PAD, z0 + CHUNK_SIZE + SLICE_CULL_PAD);
	return (u8)(view | VIEW_SEEN);
}

/*
 * A plane cuts a column of space at one height, so the column is in view between the highest of the lower cuts and the lowest of the upper
 * ones. That answers every band of the column at once: a box is outside a plane exactly when its nearer end lies past the cut.
 */
u32 column_bands_in_view(const ViewFrustum *frustum, f32 x0, f32 x1, f32 z0, f32 z1, f32 pad)
{
	const f32 tall = fabsf(player_y) + CHUNK_HEIGHT + pad;
	f32 lo = -HEIGHT_NONE, hi = HEIGHT_NONE;
	int i, first, last;
	x0 -= player_x + pad;
	x1 += pad - player_x;
	z0 -= player_z + pad;
	z1 += pad - player_z;
	for (i = 0; i < 6; ++i) {
		const f32 *n = frustum->half_n[i], inv = frustum->half_inv[i];
		const f32 c = frustum->half_d[i] + n[0] * (n[0] > 0.0f ? x1 : x0) + n[2] * (n[2] > 0.0f ? z1 : z0);
		if (inv > 0.0f) {
			f32 cut = player_y - c * inv;
			if (cut > lo) lo = cut;
		} else if (inv < 0.0f) {
			f32 cut = player_y - c * inv;
			if (cut < hi) hi = cut;
		} else if (c + UPRIGHT_PLANE * tall < 0.0f) return 0;
	}
	lo -= pad;
	hi += pad;
	if (lo > (f32)CHUNK_HEIGHT || hi < 0.0f) return 0;
	first = lo <= 0.0f ? 0 : ((int)lo - 1) / CAVE_BAND_HEIGHT; /* a band that only touches the limit counts */
	last = hi >= (f32)CHUNK_HEIGHT ? CAVE_BANDS - 1 : (int)hi / CAVE_BAND_HEIGHT;
	if (first < 0) first = 0;
	if (first >= CAVE_BANDS) first = CAVE_BANDS - 1;
	if (last >= CAVE_BANDS) last = CAVE_BANDS - 1;
	return first > last ? 0 : (0xFFu << first) & (0xFFu >> (CAVE_BANDS - 1 - last));
}

/*
 * Each slice is boxed by the height range its geometry covers, then by band: steep views tilt the side planes, so a whole-slice box
 * admits bands far outside the view. The pad keeps faces on the box edge. From one slice to the next every cut moves by the same
 * amount, so a slice costs an addition per plane instead of a box test per band.
 */
u32 chunk_slices_in_frustum(const ViewFrustum *frustum, const WorldChunk *chunk, u8 view, u8 wanted, u8 bands[CHUNK_SIZE])
{
	const f32 slice_width = 1.0f + 2.0f * SLICE_CULL_PAD;
	const f32 x0 = (f32)(chunk->chunk_x * CHUNK_SIZE) - SLICE_CULL_PAD - player_x;
	const f32 z0 = (f32)(chunk->chunk_z * CHUNK_SIZE) - SLICE_CULL_PAD - player_z, z1 = z0 + CHUNK_SIZE + 2.0f * SLICE_CULL_PAD;
	const f32 slack = UPRIGHT_PLANE * (fabsf(player_y) + CHUNK_HEIGHT + 2.0f * SLICE_CULL_PAD);
	f32 low_at[6], low_step[6], high_at[6], high_step[6], side_at[6], side_step[6];
	int lows = 0, highs = 0, sides = 0;
	u32 visible = 0;
	int slice, band, i;
	for (i = 0; i < 6; ++i) {
		const f32 *n = frustum->half_n[i], inv = frustum->half_inv[i];
		f32 c;
		if (!(view & (i < 4 ? 1u << i : VIEW_DEPTH))) continue;
		c = frustum->half_d[i] + n[0] * x0 + (n[0] > 0.0f ? n[0] * slice_width : 0.0f) + n[2] * (n[2] > 0.0f ? z1 : z0);
		if (inv > 0.0f) {
			low_at[lows] = player_y - c * inv;
			low_step[lows++] = -n[0] * inv;
		} else if (inv < 0.0f) {
			high_at[highs] = player_y - c * inv;
			high_step[highs++] = -n[0] * inv;
		} else {
			side_at[sides] = c + slack;
			side_step[sides++] = n[0];
		}
	}
	for (slice = 0; slice < CHUNK_SIZE; ++slice) {
		const int lo = chunk->slice_y_lo[slice], hi = chunk->slice_y_hi[slice];
		f32 low = -HEIGHT_NONE, high = HEIGHT_NONE;
		int outside = 0, from, to;
		u32 inside, left;
		for (i = 0; i < lows; ++i) {
			if (low_at[i] > low) low = low_at[i];
			low_at[i] += low_step[i];
		}
		for (i = 0; i < highs; ++i) {
			if (high_at[i] < high) high = high_at[i];
			high_at[i] += high_step[i];
		}
		for (i = 0; i < sides; ++i) {
			if (side_at[i] < 0.0f) outside = 1;
			side_at[i] += side_step[i];
		}
		bands[slice] = 0;
		if (lo > hi || outside) continue;
		from = height_ceil(low - (1.0f + SLICE_CULL_PAD)); /* the top block of a box in view is at least this high */
		to = height_floor(high + SLICE_CULL_PAD); /* and its bottom block at most this */
		if (hi < from || lo > to) continue;
		visible |= 1u << slice;
		inside = wanted & (0xFFu << (lo / CAVE_BAND_HEIGHT)) & (0xFFu >> (CAVE_BANDS - 1 - hi / CAVE_BAND_HEIGHT));
		if (from > lo || to < hi)
			for (left = inside; left; left &= left - 1) {
				int b0, b1;
				band = __builtin_ctz(left);
				b0 = band * CAVE_BAND_HEIGHT;
				b1 = b0 + CAVE_BAND_HEIGHT - 1;
				if (lo > b0) b0 = lo;
				if (hi < b1) b1 = hi;
				if (b1 < from || b0 > to) inside &= ~(1u << band);
			}
		bands[slice] = (u8)inside;
	}
	return visible;
}

/* Faces per layer and cell, plus the cells that have geometry, for the slice being built. Filled by build_slice_masks. The cube layers are filled in for every cell with geometry, the others where slice_cell_layers has them. */
static u8 slice_layer_faces[LAYER_COUNT][CHUNK_HEIGHT][CHUNK_SIZE];

/* Bit per layer for each cell with geometry, so emit_slice_faces can skip cells outside the layer it is emitting. */
static u16 slice_cell_layers[CHUNK_HEIGHT][CHUNK_SIZE];

static u16 slice_cells[CHUNK_HEIGHT * CHUNK_SIZE];

static u32 slice_cell_count;

/* 1 for the heights that have any of those cells. */
static u8 slice_row_used[CHUNK_HEIGHT];

/* A box for drawing: a min equal to a max makes it a plane. */
static void plane_box(ModelBox *box, int x0, int y0, int z0, int x1, int y1, int z1, int tile, int rot)
{
	memset(box, 0, sizeof *box);
	box->min[0] = (u8)x0; box->min[1] = (u8)y0; box->min[2] = (u8)z0;
	box->max[0] = (u8)x1; box->max[1] = (u8)y1; box->max[2] = (u8)z1;
	box->tile[0] = box->tile[1] = box->tile[2] = (u16)tile;
	box->rot = (u8)rot;
}

/*
 * RenderBlocks.renderBlockStainedGlassPane, which draws every pane made of glass, clear ones too (BlockPane.getRenderType: 41 for glass, 18 for iron bars): a shell two
 * pixels thick. The glass picture runs with x or z on both sides and is never mirrored, the edge art is on top and bottom also between panes that stand on each other, and
 * nothing is shaded by its side. Held against the jar quad by quad: tools/truth/Pane.java.
 */
typedef struct {
	u8 face, edge; /* the face number, and whether it shows the edge art */
	u8 lo[3], hi[3]; /* its corners, in sixteenths */
	u8 along_z; /* the picture's u runs with z, else with x */
	u8 back; /* u runs backwards */
	u8 squeezed; /* the top of an east arm without a west one: the jar shows rows 9 to 0 of the edge art on it */
} PaneQuad;
#define PANE_QUADS_MAX 22

static void pane_quad(PaneQuad *out, int face, int edge, int x0, int y0, int z0, int x1, int y1, int z1, int along_z, int back)
{
	*out = (PaneQuad){ (u8)face, (u8)edge, { (u8)x0, (u8)y0, (u8)z0 }, { (u8)x1, (u8)y1, (u8)z1 }, (u8)along_z, (u8)back, 0 };
}

/* links: west 1, east 2, north 4, south 8. covered: 1 with an opaque block on top, 2 with one below, whose side is never seen. */
static int pane_quads(unsigned links, unsigned covered, PaneQuad *out)
{
	const int alone = !(links & 15u);
	const int w = alone || (links & 1u), e = alone || (links & 2u), north = alone || (links & 4u), south = alone || (links & 8u);
	const int x0 = w ? 0 : 7, x1 = e ? 16 : 9, z0 = north ? 0 : 7, z1 = south ? 16 : 9;
	int n = 0, end;
	/* the long sides, open where an arm leaves them. Without an arm on it, the side of the post closes the end of the one across. */
	if (!north) pane_quad(&out[n++], 3, 0, x0, 0, 7, x1, 16, 7, 0, 0);
	else {
		if (w) pane_quad(&out[n++], 3, 0, 0, 0, 7, 7, 16, 7, 0, 0);
		if (e) pane_quad(&out[n++], 3, 0, 9, 0, 7, 16, 16, 7, 0, 0);
	}
	if (!south) pane_quad(&out[n++], 2, 0, x0, 0, 9, x1, 16, 9, 0, 0);
	else {
		if (w) pane_quad(&out[n++], 2, 0, 0, 0, 9, 7, 16, 9, 0, 0);
		if (e) pane_quad(&out[n++], 2, 0, 9, 0, 9, 16, 16, 9, 0, 0);
	}
	if (!w) pane_quad(&out[n++], 4, 0, 7, 0, z0, 7, 16, z1, 1, 0);
	else {
		if (north) pane_quad(&out[n++], 4, 0, 7, 0, 0, 7, 16, 7, 1, 0);
		if (south) pane_quad(&out[n++], 4, 0, 7, 0, 9, 7, 16, 16, 1, 0);
	}
	if (!e) pane_quad(&out[n++], 5, 0, 9, 0, z0, 9, 16, z1, 1, !north && !south);
	else {
		if (north) pane_quad(&out[n++], 5, 0, 9, 0, 0, 9, 16, 7, 1, 0);
		if (south) pane_quad(&out[n++], 5, 0, 9, 0, 9, 9, 16, 16, 1, 0);
	}
	if (alone) {
		pane_quad(&out[n++], 4, 0, 0, 0, 7, 0, 16, 9, 1, 0);
		pane_quad(&out[n++], 5, 0, 16, 0, 7, 16, 16, 9, 1, 1);
		pane_quad(&out[n++], 3, 0, 7, 0, 0, 9, 16, 0, 0, 0);
		pane_quad(&out[n++], 2, 0, 7, 0, 16, 9, 16, 16, 0, 0);
	}
	for (end = 0; end < 2; ++end) {
		const int at = end ? 0 : 16;
		if (covered >> end & 1u) continue;
		if (w) pane_quad(&out[n++], end, 1, 0, at, 7, 7, at, 9, 1, end);
		if (e) {
			pane_quad(&out[n], end, 1, 9, at, 7, 16, at, 9, 1, end);
			out[n++].squeezed = !end && (alone || !w);
		}
		pane_quad(&out[n++], end, 1, 7, at, z0, 9, at, z1, 0, 0);
	}
	return n;
}

static int glass_pane_quads(int block, int x, int y, int z, PaneQuad *out)
{
	return pane_quads(model_links(block, x, y, z), (is_opaque(block_at(x, y + 1, z)) ? 1u : 0u) | (is_opaque(block_at(x, y - 1, z)) ? 2u : 0u), out);
}

static int is_glass_pane(const BlockDef *def) { return (def->flags & BF_PANE) && (def->layer == LAYER_BLEND || def->layer == LAYER_PANE); }

/* RenderBlocks.renderBlockPane: iron bars are planes through the middle of the block, with a strip two pixels wide of the edge art along the top and bottom of each arm and at a loose end. */
static int pane_planes(int block, unsigned links, int x, int y, int z, ModelBox *out)
{
	const ModelBox *def = block_def(block)->model;
	int edge = def->tile[0], side = def->tile[1], n = 0, end;
	int all = !(links & 15u), w = (links & 1u) != 0, e = (links & 2u) != 0, north = (links & 4u) != 0, south = (links & 8u) != 0;
	if (all) w = e = north = south = 1;
	if (w || e) plane_box(&out[n++], w ? 0 : 8, 0, 8, e ? 16 : 8, 16, 8, side, 0);
	if (north || south) plane_box(&out[n++], 8, 0, north ? 0 : 8, 8, 16, south ? 16 : 8, side, 0);
	if ((w ^ e) && !north && !south) plane_box(&out[n++], 8, 0, 7, 8, 16, 9, edge, 0);
	if ((north ^ south) && !w && !e) plane_box(&out[n++], 7, 0, 8, 9, 16, 8, edge, 0);
	for (end = 0; end < 2; ++end) {
		int at = end ? 0 : 16, beyond = end ? y - 1 : y + 1;
		int next = block_at(x, beyond, z);
		int open = next != block;
		/* against a whole block the strip would lie in its face */
		if (is_opaque(next) || (block_def(next)->flags & BF_CLEAR)) continue;
		/* under another pane only the arms that reach past it keep their strip */
		int show_w = w && (open || block_at(x - 1, beyond, z) == BLOCK_AIR), show_e = e && (open || block_at(x + 1, beyond, z) == BLOCK_AIR);
		int show_n = north && (open || block_at(x, beyond, z - 1) == BLOCK_AIR), show_s = south && (open || block_at(x, beyond, z + 1) == BLOCK_AIR);
		if (show_w || show_e) plane_box(&out[n++], show_w ? 0 : 8, at, 7, show_e ? 16 : 8, at, 9, edge, 1);
		if (show_n || show_s) plane_box(&out[n++], 7, at, show_n ? 0 : 8, 9, at, show_s ? 16 : 8, edge, 0);
	}
	return n;
}

/* 2 east, 3 west, 4 north, 5 south for a rail that climbs that way, else 0 */
static int rail_rise(int block, unsigned data)
{
	int shape = (int)(data & RAIL_SHAPE);
	return is_rail(block) && shape >= 2 && shape <= 5 ? shape : 0;
}

/* The boxes a model block is drawn with, and the faces of each. Collision and the outline keep model_boxes; drawing differs for what 1.7.10 draws flat. */
static int render_boxes(int block, int x, int y, int z, ModelBox *out, u8 *faces_of, int *rise)
{
	static const u8 toward_arm[4] = { 1u << 4, 1u << 5, 1u << 3, 1u << 2 }; /* the post face each arm covers */
	const BlockDef *def = block_def(block);
	unsigned links = model_links(block, x, y, z);
	int count, box, axis, side;
	*rise = rail_rise(block, links);
	if ((def->flags & BF_PANE) && !is_glass_pane(def)) {
		count = pane_planes(block, links, x, y, z, out);
	} else if (*rise) {
		model_boxes(block, links, out);
		plane_box(&out[0], 0, 1, 0, 16, 1, 16, out[0].tile[0], 0);
		count = 1;
	} else {
		count = model_boxes(block, links, out);
		if (block == BLOCK_LEVER) count = 1; /* the stick leans: see emit_lever_stick */
	}
	for (box = 0; box < count; ++box) {
		ModelBox *b = &out[box];
		faces_of[box] = 0x3F;
		/* rails and dust are single quads 1/16 off what carries them */
		if (is_rail(block) || block == BLOCK_REDSTONE_WIRE)
			for (axis = 0; axis < 3; ++axis)
				if (b->max[axis] - b->min[axis] == 1) {
					if (b->min[axis] == 0) b->min[axis] = 1;
					else b->max[axis] = b->min[axis];
				}
		/* a plane is drawn once: with no cull mode in this layer two faces in one place would fight */
		if (b->min[1] == b->max[1]) faces_of[box] = 1u << 0;
		else if (b->min[0] == b->max[0]) faces_of[box] = 1u << 5;
		else if (b->min[2] == b->max[2]) faces_of[box] = 1u << 2;
	}
	/* a thick pane: no faces inside the joint of post and arms */
	if (is_glass_pane(def)) {
		box = 1;
		for (side = 0; side < 4; ++side)
			if (!(links & 15u) || ((links >> side) & 1u)) {
				faces_of[0] &= (u8)~toward_arm[side];
				faces_of[box++] &= (u8)~toward_arm[side ^ 1];
			}
	}
	/* a fence rail starts at its post, which covers that end */
	if (def->flags & BF_FENCE)
		for (box = def->model_count; box < count; ++box) {
			const ModelBox *b = &out[box];
			faces_of[box] &= (u8)~(1u << (b->min[0] == 0 ? 5 : b->max[0] == 16 ? 4 : b->min[2] == 0 ? 2 : 3));
		}
	/* a face on the edge of the cell against an opaque block, or between two of a kind, is never seen, and would fight with what it lies on */
	for (box = 0; box < count; ++box) {
		const ModelBox *b = &out[box];
		f32 lo[3], hi[3];
		int face;
		if (b->min[0] == b->max[0] || b->min[1] == b->max[1] || b->min[2] == b->max[2]) continue;
		model_bounds(block, b, lo, hi);
		for (face = 0; face < 6; ++face) {
			static const u8 axis_of[6] = { 1, 1, 2, 2, 0, 0 };
			static const s8 way[6][3] = { {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}, {-1,0,0}, {1,0,0} };
			int high = face == 0 || face == 2 || face == 5, next;
			if (high ? hi[axis_of[face]] < 0.999f : lo[axis_of[face]] > 0.001f) continue;
			next = block_at(x + way[face][0], y + way[face][1], z + way[face][2]);
			if (is_opaque(next) || (next == block && ((def->flags & (BF_CLEAR | BF_FENCE)) || ((def->flags & BF_PANE) && face < 2)))) faces_of[box] &= (u8)~(1u << face);
		}
	}
	return count;
}

int mesh_cell_boxes(int block, int x, int y, int z, ModelBox *out, u8 *faces_of, int *rise)
{
	return render_boxes(block, x, y, z, out, faces_of, rise);
}

static u32 model_quads(int block, int x, int y, int z)
{
	ModelBox boxes[FENCE_MAX_BOXES];
	u8 faces_of[FENCE_MAX_BOXES];
	int box, rise, count;
	u32 quads = 0;
	if (is_glass_pane(block_def(block))) {
		PaneQuad pane[PANE_QUADS_MAX];
		return (u32)glass_pane_quads(block, x, y, z, pane);
	}
	count = render_boxes(block, x, y, z, boxes, faces_of, &rise);
	for (box = 0; box < count; ++box) quads += (u32)__builtin_popcount(faces_of[box]);
	return quads;
}


static inline u32 mesh_face_layers(const BlockDef *def, int face)
{
	int tint_layer = ((def->tint_opaque_faces >> face) & 1u) ? LAYER_TINT_OPAQUE : LAYER_TINT;
	if (def->flags & BF_FLUID) return def->layer < LAYER_COUNT ? 1u << def->layer : 0;
	return (((def->skip_opaque >> face) & 1u) ? 0u : (1u << LAYER_OPAQUE))
		| (((def->tint_faces >> face) & 1u) ? (1u << tint_layer) : 0u);
}

/* Direction group of each face: top, bottom, +z, -z, -x, +x. */
static const u8 mesh_face_group[6] = { MESH_GROUP_UP, MESH_GROUP_DOWN, MESH_GROUP_ZP, MESH_GROUP_ZN, MESH_GROUP_XN, MESH_GROUP_XP };

static inline int face_pass(int layer, int face, int band)
{
	return mesh_pass(layer, mesh_face_group[face], band);
}

/* Inverse of mesh_pass. Non-cube passes have no group or band. */
static inline int pass_layer(int pass)
{
	if (pass >= MESH_CUBE_PASS_COUNT) return pass - MESH_CUBE_PASS_COUNT + MESH_CUBE_LAYERS;
	return pass / (MESH_GROUP_COUNT * CAVE_BANDS);
}

static inline int pass_group(int pass)
{
	if (pass >= MESH_CUBE_PASS_COUNT) return 0;
	return pass / CAVE_BANDS % MESH_GROUP_COUNT;
}

static inline int pass_band(int pass)
{
	if (pass >= MESH_CUBE_PASS_COUNT) return 0;
	return pass % CAVE_BANDS;
}

/* The list a build pass writes into. Each cube layer and group has CAVE_BANDS passes, one per band. */
static inline int pass_list(int pass)
{
	if (pass >= MESH_CUBE_PASS_COUNT) return pass - MESH_CUBE_PASS_COUNT + MESH_CUBE_LIST_COUNT;
	return pass / CAVE_BANDS;
}

/* slice_cells is filled top down, so each band is one run of it, the highest band first. */
static u32 slice_band_first[CAVE_BANDS], slice_band_count[CAVE_BANDS];

static void index_slice_bands(void)
{
	u32 n, offset = 0;
	int band;
	memset(slice_band_count, 0, sizeof(slice_band_count));
	for (n = 0; n < slice_cell_count; ++n) ++slice_band_count[slice_cells[n] / CHUNK_SIZE / CAVE_BAND_HEIGHT];
	for (band = CAVE_BANDS - 1; band >= 0; --band) {
		slice_band_first[band] = offset;
		offset += slice_band_count[band];
	}
}

/* Cells a pass emits: its band of a cube layer, or every cell of any other layer. */
static void pass_cell_range(int pass, u32 *first, u32 *count)
{
	if (pass >= MESH_CUBE_PASS_COUNT) {
		*first = 0;
		*count = slice_cell_count;
	} else {
		*first = slice_band_first[pass_band(pass)];
		*count = slice_band_count[pass_band(pass)];
	}
}

/* Faces a pass draws: one direction group of a cube layer, or every face of any other layer. */
static u8 group_face_mask(int layer, int group)
{
	u8 mask = 0;
	int face;
	if (!mesh_is_cube_layer(layer)) return 0x3F;
	for (face = 0; face < 6; ++face)
		if (mesh_face_group[face] == group) mask |= (u8)(1u << face);
	return mask;
}

/* Bit z per row: the block is opaque, in the slice being masked [1] and the slices beside it [0] and [2]. Opaque rows of the chunks north and south are kept as one bit each in slice_row_ends. */
static u16 slice_opaque_rows[3][CHUNK_HEIGHT];
static u16 slice_solid_rows[CHUNK_HEIGHT]; /* bit z: anything but air */
static u8 slice_row_ends[CHUNK_HEIGHT]; /* bit 0: the cell at z -1 is opaque, bit 1: the cell at z 16 is */

static u8 slice_has_ext; /* a cell of CELL_EXT is in the rows, whose block only a lookup tells */

/* The masks of a row: the opaque cells in the low half, anything but air in the high half. */
static u32 mask_row(const u8 *blocks)
{
	const u32 *w = (const u32 *)blocks;
	const u32 first = w[0];
	u32 bits = 0;
	int i;
	/* most rows hold one kind of block, which one compare of words settles */
	if (first == w[1] && first == w[2] && first == w[3] && first == ((first << 8) | (first >> 24))) {
		if (first == ~0u) slice_has_ext = 1;
		return mesh_row_bits[first & 255u] * 0xFFFFu;
	}
	for (i = 3; i >= 0; --i) {
		const u32 four = w[i];
		if (four == ((four << 8) | (four >> 24))) {
			if (four == ~0u) slice_has_ext = 1;
			bits = bits << 4 | mesh_row_bits[four & 255u] * 15u;
		} else {
			if ((~four - 0x01010101u) & four & 0x80808080u) slice_has_ext = 1; /* a byte of CELL_EXT */
			bits = bits << 1 | mesh_row_bits[four & 255u];
			bits = bits << 1 | mesh_row_bits[four >> 8 & 255u];
			bits = bits << 1 | mesh_row_bits[four >> 16 & 255u];
			bits = bits << 1 | mesh_row_bits[four >> 24];
		}
	}
	return bits;
}

static u32 lava_row(const u8 *blocks)
{
	const u32 *w = (const u32 *)blocks, all = BLOCK_LAVA_SOURCE * 0x01010101u;
	u32 bits = 0;
	int z;
	if (w[0] == w[1] && w[0] == w[2] && w[0] == w[3] && w[0] == ((w[0] << 8) | (w[0] >> 24))) return w[0] == all ? 0xFFFFu : 0;
	for (z = CHUNK_SIZE - 1; z >= 0; --z) bits = (bits << 1) | (blocks[z] == BLOCK_LAVA_SOURCE);
	return bits;
}

/* The Nether's sea: lava under lava hides what it touches as rock does, so the bed and shores of the sea below its surface are left out. An eye in
 * the lava sees no farther than two blocks. */
static void seal_sea_rows(const WorldChunk *chunk, int local_x)
{
	int dx, y;
	for (dx = 0; dx < 3; ++dx) {
		const int x = local_x + dx - 1;
		const WorldChunk *from = x < 0 ? slice_edge[0] : x >= CHUNK_SIZE ? slice_edge[1] : chunk;
		u32 above;
		if (!from) continue;
		above = lava_row(from->blocks[x & (CHUNK_SIZE - 1)][NETHER_SEA - 1]);
		for (y = NETHER_SEA - 2; y > 0; --y) {
			const u32 row = lava_row(from->blocks[x & (CHUNK_SIZE - 1)][y]);
			slice_opaque_rows[dx][y] |= (u16)(row & above);
			above = row;
		}
	}
	for (y = NETHER_SEA - 2; y > 0; --y) {
		const WorldChunk *north = slice_edge[2], *south = slice_edge[3];
		if (north && north->blocks[local_x][y][CHUNK_SIZE - 1] == BLOCK_LAVA_SOURCE && north->blocks[local_x][y + 1][CHUNK_SIZE - 1] == BLOCK_LAVA_SOURCE) slice_row_ends[y] |= 1;
		if (south && south->blocks[local_x][y][0] == BLOCK_LAVA_SOURCE && south->blocks[local_x][y + 1][0] == BLOCK_LAVA_SOURCE) slice_row_ends[y] |= 2;
	}
}

static u16 slice_solid_after[CHUNK_HEIGHT]; /* slice_solid_rows of the slice after, for its turn */
static const WorldChunk *rows_chunk; /* the slice the rows are those of. NULL when a block may have changed since they were read */
static int rows_x;

static void fill_slice_rows(const WorldChunk *chunk, int local_x)
{
	int dx, y;
	/* the slice before this one has read two of the three already, when nothing but meshing has been done since */
	const int follows = rows_chunk == chunk && rows_x == local_x - 1 && !slice_has_ext && !in_nether();
	if (follows) {
		memcpy(slice_opaque_rows[0], slice_opaque_rows[1], sizeof(slice_opaque_rows[0]));
		memcpy(slice_opaque_rows[1], slice_opaque_rows[2], sizeof(slice_opaque_rows[1]));
		memcpy(slice_solid_rows, slice_solid_after, sizeof(slice_solid_rows));
	}
	rows_chunk = chunk;
	rows_x = local_x;
	slice_has_ext = 0;
	for (dx = follows ? 2 : 0; dx < 3; ++dx) {
		int x = local_x + dx - 1;
		const WorldChunk *from = x < 0 ? slice_edge[0] : x >= CHUNK_SIZE ? slice_edge[1] : chunk;
		if (!from) {
			memset(slice_opaque_rows[dx], 0, sizeof(slice_opaque_rows[dx]));
			continue;
		}
		for (y = 0; y < CHUNK_HEIGHT; ++y) {
			const u32 row = mask_row(from->blocks[x & (CHUNK_SIZE - 1)][y]);
			slice_opaque_rows[dx][y] = (u16)row;
			if (dx) (dx == 1 ? slice_solid_rows : slice_solid_after)[y] = (u16)(row | row >> 16);
		}
	}
	memset(slice_row_ends, 0, sizeof(slice_row_ends));
	for (dx = 0; dx < 2; ++dx) {
		const WorldChunk *from = slice_edge[2 + dx];
		const u8 *cell;
		if (!from) continue;
		cell = &from->blocks[local_x][0][dx ? 0 : CHUNK_SIZE - 1];
		for (y = 0; y < CHUNK_HEIGHT; ++y, cell += CHUNK_SIZE) {
			slice_row_ends[y] |= (u8)(mesh_opaque[*cell] << dx);
			if (*cell == CELL_EXT) slice_has_ext = 1;
		}
	}
	if (in_nether()) seal_sea_rows(chunk, local_x);
}

/* Cells of a row that can have geometry: not air, and not an opaque cube with opaque blocks on all six sides. */
static u32 slice_open_cells(int y)
{
	u32 own = slice_opaque_rows[1][y], buried;
	if (!slice_solid_rows[y]) return 0;
	if ((y == 0 || y == CHUNK_HEIGHT - 1) && !in_nether()) return slice_solid_rows[y];
	buried = own & slice_opaque_rows[0][y] & slice_opaque_rows[2][y] & (y > 0 ? slice_opaque_rows[1][y - 1] : 0xFFFFu) & (y < CHUNK_HEIGHT - 1 ? slice_opaque_rows[1][y + 1] : 0xFFFFu)
		& ((own << 1) | (slice_row_ends[y] & 1u)) & ((own >> 1) | ((u32)(slice_row_ends[y] >> 1) << (CHUNK_SIZE - 1)));
	return slice_solid_rows[y] & ~buried;
}

static void build_slice_masks(const WorldChunk *chunk, int local_x, u32 quads[MESH_PASS_COUNT])
{
	int y, local_z, face, layer;
	const u32 sealed = in_nether() ? 0xFFFFu : 0; /* nobody gets above the roof of the Nether, or under its floor */
	const u8 *beside[4]; /* the cells of slice_edge, by height and z: this slice in the chunks north and south, the next one in those west and east or in this */
	if (!mesh_tables_ready) init_mesh_tables();
	slice_edge[0] = find_ready_chunk(chunk->chunk_x - 1, chunk->chunk_z);
	slice_edge[1] = find_ready_chunk(chunk->chunk_x + 1, chunk->chunk_z);
	slice_edge[2] = find_ready_chunk(chunk->chunk_x, chunk->chunk_z - 1);
	slice_edge[3] = find_ready_chunk(chunk->chunk_x, chunk->chunk_z + 1);
	memset(quads, 0, MESH_PASS_COUNT * sizeof(u32));
	slice_cell_count = 0;
	fill_slice_rows(chunk, local_x);
	memset(slice_row_used, 0, sizeof(slice_row_used));
	beside[0] = local_x > 0 ? chunk->blocks[local_x - 1][0] : slice_edge[0] ? slice_edge[0]->blocks[CHUNK_SIZE - 1][0] : NULL;
	beside[1] = local_x < CHUNK_SIZE - 1 ? chunk->blocks[local_x + 1][0] : slice_edge[1] ? slice_edge[1]->blocks[0][0] : NULL;
	beside[2] = slice_edge[2] ? slice_edge[2]->blocks[local_x][0] : NULL;
	beside[3] = slice_edge[3] ? slice_edge[3]->blocks[local_x][0] : NULL;
	for (y = CHUNK_HEIGHT - 1; y >= 0; --y) { /* top down: the surface draws first, so early Z rejects what lies under it when looking down */
		u32 cells = slice_solid_rows[y] ? slice_open_cells(y) : 0;
		if (!cells) continue;
		const u32 row = slice_opaque_rows[1][y];
		const u32 up = y < CHUNK_HEIGHT - 1 ? slice_opaque_rows[1][y + 1] : sealed, down = y > 0 ? slice_opaque_rows[1][y - 1] : sealed;
		const u32 ahead = row >> 1 | (u32)(slice_row_ends[y] >> 1) << (CHUNK_SIZE - 1), back = row << 1 | (slice_row_ends[y] & 1u);
		const u32 west = slice_opaque_rows[0][y], east = slice_opaque_rows[2][y];
		const int band = y / CAVE_BAND_HEIGHT;
		while (cells) {
			local_z = __builtin_ctz(cells);
			cells &= cells - 1;
			const u8 *cell = &chunk->blocks[local_x][y][local_z];
			/* bit per face that has something opaque on it */
			const u32 covered = (up >> local_z & 1u) | (down >> local_z & 1u) << 1 | (ahead >> local_z & 1u) << 2 | (back >> local_z & 1u) << 3 | (west >> local_z & 1u) << 4 | (east >> local_z & 1u) << 5;
			if (mesh_plain[*cell] && !slice_has_ext) {
				const u8 *has = cube_layer_faces[*cell];
				const u32 like = mesh_like[*cell], fluid = fluid_layer[*cell], index = (u32)(y * CHUNK_SIZE + local_z);
				u32 shown = ~covered & 0x3Fu, more;
				if ((shown & 1u) && y < CHUNK_HEIGHT - 1 && mesh_covers_top[cell[CHUNK_SIZE]]) shown &= ~1u;
				if (like && shown) {
					/* a fluid waits for the chunk next to it to load */
#define SAME_AT(there, at) ((there) ? mesh_like[(there)[at]] == like : fluid != 0)
					if ((shown & 1u) && y < CHUNK_HEIGHT - 1 && mesh_like[cell[CHUNK_SIZE]] == like) shown &= ~1u;
					if ((shown & 2u) && y > 0 && mesh_like[cell[-CHUNK_SIZE]] == like) shown &= ~2u;
					if ((shown & 4u) && (local_z < CHUNK_SIZE - 1 ? mesh_like[cell[1]] == like : SAME_AT(beside[3], index - (CHUNK_SIZE - 1)))) shown &= ~4u;
					if ((shown & 8u) && (local_z > 0 ? mesh_like[cell[-1]] == like : SAME_AT(beside[2], index + (CHUNK_SIZE - 1)))) shown &= ~8u;
					if ((shown & 16u) && SAME_AT(beside[0], index)) shown &= ~16u;
					if ((shown & 32u) && SAME_AT(beside[1], index)) shown &= ~32u;
#undef SAME_AT
				}
				if (!shown) continue;
				if (fluid) {
					for (layer = 0; layer < MESH_CUBE_LAYERS; ++layer) slice_layer_faces[layer][y][local_z] = 0;
					slice_layer_faces[fluid][y][local_z] = (u8)shown;
					slice_cell_layers[y][local_z] = (u16)(1u << fluid);
					quads[mesh_pass((int)fluid, 0, band)] += (u32)__builtin_popcount(shown);
				} else {
					u32 *pass = &quads[band], left = shown & has[LAYER_OPAQUE];
					more = left != 0;
					slice_layer_faces[LAYER_OPAQUE][y][local_z] = (u8)left;
					for (; left; left &= left - 1) ++pass[mesh_face_group[__builtin_ctz(left)] * CAVE_BANDS];
					for (layer = LAYER_OPAQUE + 1; layer < MESH_CUBE_LAYERS; ++layer) {
						left = shown & has[layer];
						slice_layer_faces[layer][y][local_z] = (u8)left;
						if (!left) continue;
						more |= 1u << layer;
						pass = &quads[mesh_pass(layer, 0, band)];
						for (; left; left &= left - 1) ++pass[mesh_face_group[__builtin_ctz(left)] * CAVE_BANDS];
					}
					if (!more) continue;
					slice_cell_layers[y][local_z] = (u16)more;
				}
				slice_cells[slice_cell_count++] = (u16)index;
				slice_row_used[y] = 1;
				continue;
			}
			int block = chunk_block(chunk, local_x, y, local_z);
			const BlockDef *def;
			u8 faces[LAYER_COUNT];
			u16 touched = 0;
			if (block == BLOCK_AIR) continue;
			if (block == BLOCK_FIRE) {
				/* fire is drawn on its own each frame, animated, so it takes no part in the mesh */
				fire_register(chunk->chunk_x * CHUNK_SIZE + local_x, y, chunk->chunk_z * CHUNK_SIZE + local_z);
				continue;
			}
			if (block == BLOCK_NETHER_PORTAL) {
				portal_register(chunk->chunk_x * CHUNK_SIZE + local_x, y, chunk->chunk_z * CHUNK_SIZE + local_z);
				continue;
			}
			if (block == BLOCK_END_PORTAL) {
				end_portal_register(chunk->chunk_x * CHUNK_SIZE + local_x, y, chunk->chunk_z * CHUNK_SIZE + local_z);
				continue;
			}
			if (block == BLOCK_SIGN_STANDING || block == BLOCK_SIGN_WALL) continue; /* signs and their text are drawn each frame */
			def = block_def(block);
			if (def->model_count) {
				/* model boxes, all in the wall layer. What is drawn depends on neighbours, so count it as the emitter will. */
				int world_x = chunk->chunk_x * CHUNK_SIZE + local_x, world_z = chunk->chunk_z * CHUNK_SIZE + local_z;
				int model_layer = def->layer == LAYER_BLEND || def->layer == LAYER_PANE ? def->layer : LAYER_WALL;
				quads[mesh_pass(model_layer, 0, band)] += (def->flags & BF_TORCH) || block == BLOCK_REDSTONE_TORCH_ON || block == BLOCK_REDSTONE_TORCH_OFF ? TORCH_QUADS
					: (def->flags & BF_CROP) ? CROP_QUADS : model_quads(block, world_x, y, world_z) + (block == BLOCK_LEVER ? LEVER_STICK_QUADS : block == BLOCK_BREWING_STAND ? STAND_ARM_QUADS : 0u);
				if (block == BLOCK_ENCHANTING_TABLE) enchant_table_register(world_x, y, world_z); /* its book is drawn each frame */
				slice_cell_layers[y][local_z] = (u16)(1u << model_layer);
				slice_cells[slice_cell_count++] = (u16)(y * CHUNK_SIZE + local_z);
				slice_row_used[y] = 1;
				for (layer = 0; layer < MESH_CUBE_LAYERS; ++layer) slice_layer_faces[layer][y][local_z] = 0;
				continue;
			}
			if (def->flags & (BF_CROSS | BF_WALL | BF_PARTIAL | BF_FLAT)) {
				/* plants are two crossed quads, wall sprites one, snow layers five, lily pads two (both windings), each in its own layer */
				int count = (def->flags & BF_CROSS) ? 2 : (def->flags & BF_WALL) ? 1 : (def->flags & BF_PARTIAL) ? 5 : 2;
				if (def->flags & BF_VINE)
					count = __builtin_popcount((u32)vine_walls(block, chunk->chunk_x * CHUNK_SIZE + local_x, y, chunk->chunk_z * CHUNK_SIZE + local_z)) + (y + 1 < CHUNK_HEIGHT && is_solid(chunk_block(chunk, local_x, y + 1, local_z)));
				quads[mesh_pass(def->layer, 0, band)] += (u32)count;
				slice_cell_layers[y][local_z] = (u16)(1u << def->layer);
				slice_cells[slice_cell_count++] = (u16)(y * CHUNK_SIZE + local_z);
				slice_row_used[y] = 1;
				for (layer = 0; layer < MESH_CUBE_LAYERS; ++layer) slice_layer_faces[layer][y][local_z] = 0;
				continue;
			}
			{
				for (face = 0; face < 6; ++face) {
					u32 layers;
					if (covered >> face & 1u) continue; /* an opaque neighbour hides the face */
					if (!face_visible_in_chunk(chunk, local_x, y, local_z, face, block)) continue;
					layers = mesh_face_layers(def, face);
					while (layers) {
						layer = __builtin_ctz(layers);
						layers &= layers - 1;
						if (!(touched & (1u << layer))) {
							faces[layer] = 0;
							touched |= (u16)(1u << layer);
						}
						faces[layer] |= (u8)(1u << face);
						++quads[face_pass(layer, face, band)];
					}
				}
			}
			if (touched) {
				u16 layers = touched;
				for (layer = 0; layer < MESH_CUBE_LAYERS; ++layer) slice_layer_faces[layer][y][local_z] = 0;
				while (layers) {
					layer = __builtin_ctz(layers);
					layers &= (u16)(layers - 1);
					slice_layer_faces[layer][y][local_z] = faces[layer];
				}
				slice_cell_layers[y][local_z] = touched;
				slice_cells[slice_cell_count++] = (u16)(y * CHUNK_SIZE + local_z);
				slice_row_used[y] = 1;
			}
		}
	}
	index_slice_bands();
}

static int mesh_range_lo, mesh_range_hi; /* heights with geometry in the slice being built */

/* Height range of the slice's geometry, read by chunk_slices_in_frustum. An empty slice gets an inverted range. */
static void store_slice_bounds(WorldChunk *chunk, int local_x)
{
	int lo = CHUNK_HEIGHT, hi = 0;
	u32 n;
	for (n = 0; n < slice_cell_count; ++n) {
		int y = slice_cells[n] / CHUNK_SIZE;
		if (y < lo) lo = y;
		if (y > hi) hi = y;
	}
	if (slice_cell_count == 0) lo = CHUNK_HEIGHT;
	chunk->slice_y_lo[local_x] = (u8)lo;
	chunk->slice_y_hi[local_x] = (u8)hi;
	mesh_range_lo = lo;
	mesh_range_hi = hi;
	lo = 255;
	hi = 0;
	for (n = 0; n < CHUNK_SIZE; ++n) {
		if (chunk->slice_y_lo[n] > chunk->slice_y_hi[n]) continue;
		if (chunk->slice_y_lo[n] < lo) lo = chunk->slice_y_lo[n];
		if (chunk->slice_y_hi[n] > hi) hi = chunk->slice_y_hi[n];
	}
	chunk->mesh_y_lo = (u8)lo;
	chunk->mesh_y_hi = (u8)hi;
}

const AtlasGrid block_grid = { TILE_COLUMNS, TILE_ROWS, TILE_REPEAT };
const AtlasGrid tint_grid = { TINT_TILE_COUNT, 1, TINT_REPEAT };
/* The item atlas uses the block atlas layout: 16 by 16 tiles, not repeated. */
const AtlasGrid item_grid = { ITEM_COLUMNS, ITEM_ROWS, 1 };

/* s 0 to 1 spans copy 0 of the tile; larger s runs into later copies in the cell, so merged faces repeat it. The thousandth of a tile inset keeps GX_NEAR from reading the neighbouring tile. */
typedef struct {
	const u16 *texels;
	int width, side, x, y; /* in texels, of the atlas and of one copy of the tile */
} TileTexels;

static int find_texels(int tile, const AtlasGrid *grid, TileTexels *t)
{
	const GXTexObj *texture = grid == &tint_grid ? &tint_texture : &block_atlas_texture;
	void *image = NULL;
	u16 width = 0, height = 0;
	u8 format = 0, wrap_s, wrap_t, mipmap;
	GX_GetTexObjAll(texture, &image, &width, &height, &format, &wrap_s, &wrap_t, &mipmap);
	if (!image || !width || !height || format != GX_TF_RGB5A3) return 0;
	t->texels = MEM_PHYSICAL_TO_K0(image);
	t->width = width;
	t->side = width / grid->columns;
	t->x = tile % grid->columns * t->side;
	t->y = tile / grid->columns * (height / grid->rows);
	t->side /= grid->copies;
	return 1;
}

/* The mean colour of some rows of a tile, and how many of their texels are not see-through. */
static u32 rows_tone(const TileTexels *t, int from, int to, u32 *covered)
{
	u32 sum[3] = { 0, 0, 0 }, count = 0;
	int x, y;
	for (y = t->y + from; y < t->y + to; ++y)
		for (x = t->x; x < t->x + t->side; ++x) {
			/* four by four texels lie together */
			const u32 texel = t->texels[(y / 4 * (t->width / 4) + x / 4) * 16 + (y & 3) * 4 + (x & 3)];
			if (texel & 0x8000u) {
				sum[0] += (texel >> 10 & 31u) * 255u / 31u;
				sum[1] += (texel >> 5 & 31u) * 255u / 31u;
				sum[2] += (texel & 31u) * 255u / 31u;
			} else {
				if (texel >> 12 < 4u) continue;
				sum[0] += (texel >> 8 & 15u) * 17u;
				sum[1] += (texel >> 4 & 15u) * 17u;
				sum[2] += (texel & 15u) * 17u;
			}
			++count;
		}
	*covered = count;
	return count ? (sum[0] / count) << 16 | (sum[1] / count) << 8 | sum[2] / count : 0x808080;
}

u32 texture_tone(int tile, const AtlasGrid *grid)
{
	TileTexels t;
	u32 covered;
	return find_texels(tile, grid, &t) ? rows_tone(&t, 0, t.side, &covered) : 0x808080;
}

void texture_shape(int tile, const AtlasGrid *grid, TileShape *shape)
{
	TileTexels t;
	u32 covered = 0;
	int first = 0, half, i;
	shape->rgb[0] = shape->rgb[1] = 0x808080;
	shape->cover[0] = shape->cover[1] = 128;
	shape->high = 16;
	if (!find_texels(tile, grid, &t)) return;
	while (first < t.side - 2 && (rows_tone(&t, first, first + 1, &covered), !covered)) ++first;
	half = (first + t.side) / 2;
	for (i = 0; i < 2; ++i) {
		const int from = i ? first : half, to = i ? half : t.side;
		shape->rgb[i] = rows_tone(&t, from, to, &covered);
		covered = covered * 256u / (u32)((to - from) * t.side);
		shape->cover[i] = covered > 255u ? 255u : (u8)covered;
	}
	shape->high = (u8)((t.side - first) * 16 / t.side);
}

f32 atlas_u(int tile, f32 s, const AtlasGrid *grid)
{
	/* the block and item atlases: dividing by a constant power of two costs one multiplication and gives the same value */
	if (grid->columns == TILE_COLUMNS) {
		f32 inset = 0.001f + s * 0.998f;
		return ((f32)(tile % TILE_COLUMNS) + (grid->copies == TILE_REPEAT ? inset / TILE_REPEAT : inset / grid->copies)) / TILE_COLUMNS;
	}
	return ((tile % grid->columns) + (0.001f + s * 0.998f) / grid->copies) / grid->columns;
}

f32 atlas_v(int tile, f32 t, const AtlasGrid *grid)
{
	if (grid->columns == TILE_COLUMNS && grid->rows == TILE_ROWS) {
		f32 inset = 0.001f + t * 0.998f;
		return ((f32)(tile / TILE_COLUMNS) + (grid->copies == TILE_REPEAT ? inset / TILE_REPEAT : inset / grid->copies)) / TILE_ROWS;
	}
	return ((tile / grid->columns) + (0.001f + t * 0.998f) / grid->copies) / grid->rows;
}

/* fire_cells by place: open addressing, an entry being an index plus one. Emptied and filled again when fires go, so it needs no tombstones. */
#define FIRE_SLOTS (FIRE_MAX * 2)
static u16 fire_slots[FIRE_SLOTS];

static u32 fire_slot(int x, int y, int z)
{
	const u32 h = ((u32)x * 0x9E3779B1u ^ (u32)z * 0x85EBCA77u ^ (u32)y * 0xC2B2AE3Du);
	return (h ^ h >> 15) & (FIRE_SLOTS - 1);
}

int fire_find(int x, int y, int z)
{
	u32 slot;
	for (slot = fire_slot(x, y, z); fire_slots[slot]; slot = (slot + 1) & (FIRE_SLOTS - 1)) {
		const s32 *cell = fire_cells[fire_slots[slot] - 1];
		if (cell[0] == x && cell[1] == y && cell[2] == z) return fire_slots[slot] - 1;
	}
	return -1;
}

static void fire_enter(int i)
{
	u32 slot = fire_slot(fire_cells[i][0], fire_cells[i][1], fire_cells[i][2]);
	while (fire_slots[slot]) slot = (slot + 1) & (FIRE_SLOTS - 1);
	fire_slots[slot] = (u16)(i + 1);
}

/* Remembers a fire block so that draw_fires can find it. A cell already known is not added twice. */
void fire_register(int x, int y, int z)
{
	if (fire_cell_count >= FIRE_MAX || fire_find(x, y, z) >= 0) return;
	fire_cells[fire_cell_count][0] = x;
	fire_cells[fire_cell_count][1] = y;
	fire_cells[fire_cell_count][2] = z;
	fire_enter(fire_cell_count++);
}

void fire_drop(int i)
{
	--fire_cell_count;
	memcpy(fire_cells[i], fire_cells[fire_cell_count], sizeof fire_cells[i]);
}

void fire_dropped(void)
{
	int i;
	memset(fire_slots, 0, sizeof fire_slots);
	for (i = 0; i < fire_cell_count; ++i) fire_enter(i);
}

/* How far a plant stands off the middle of its cell, as RenderBlocks throws it by a hash of its place: tall grass up to a quarter block and a little into the ground, flowers less. Positions are unsigned, so one at the start of the chunk stays inside it. */
static void plant_shift(int block, int wx, int wy, int wz, f32 x, f32 z, f32 shift[3])
{
	int grass = block == BLOCK_TALL_GRASS || block == BLOCK_FERN, tall = is_double_plant(block);
	u32 h;
	f32 reach;
	shift[0] = shift[1] = shift[2] = 0.0f;
	if (!grass && !tall && block != BLOCK_ROSE && block != BLOCK_DANDELION && !(block >= BLOCK_BLUE_ORCHID && block <= BLOCK_OXEYE_DAISY)) return;
	h = ((u32)wx * 3129871u) ^ ((u32)wz * 116129781u) ^ (tall ? 0u : (u32)wy);
	h = h * h * 42317861u + h * 11u;
	reach = grass ? 0.5f : 0.3f;
	shift[0] = ((f32)((h >> 16) & 15u) / 15.0f - 0.5f) * reach;
	if (grass) shift[1] = ((f32)((h >> 20) & 15u) / 15.0f - 1.0f) * 0.2f;
	shift[2] = ((f32)((h >> 24) & 15u) / 15.0f - 0.5f) * reach;
	if (x + shift[0] < -0.05f) shift[0] = -0.05f - x;
	if (z + shift[2] < -0.05f) shift[2] = -0.05f - z;
}

/* Two crossed quads 0.9 wide for flowers and tall grass. Culling is off, so both sides show. */
static void emit_cross(f32 x, f32 y, f32 z, int tile, const AtlasGrid *grid, GXColor light)
{
	static const u8 cross[2][4][3] = {
		{{0,0,0},{1,0,1},{1,1,1},{0,1,0}}, {{1,0,0},{0,0,1},{0,1,1},{1,1,0}}
	};
	static const f32 cross_uv[4][2] = { {0,1},{1,1},{1,0},{0,0} };
	int quad, i;
	for (quad = 0; quad < 2; ++quad)
		for (i = 0; i < 4; ++i) {
			f32 u = atlas_u(tile, cross_uv[i][0], grid);
			f32 v = atlas_v(tile, cross_uv[i][1], grid);
			water_vertex(x + (cross[quad][i][0] ? 0.95f : 0.05f), y + (f32)cross[quad][i][1], z + (cross[quad][i][2] ? 0.95f : 0.05f), light, u, v);
		}
}

/*
 * Light around the slice, [x][y][z] with a border of one cell. A cell holds sky light, block light << 6 and 1 << 12, so four
 * cells add up to both sums and their count in one word. LIGHT_BLOCKED marks a cell that light does not pass.
 */
#define LIGHT_ROW (CHUNK_SIZE + 2)
#define LIGHT_PLANE ((CHUNK_HEIGHT + 2) * LIGHT_ROW)
#define LIGHT_ONE (1u << 12)
#define LIGHT_BLOCKED 0x8000u
static u16 slice_light[3 * LIGHT_PLANE];

/*
 * The light of a cell in a chunk that is not there, or has no light yet: that of the nearest cell that is, as if the land went on the same. It used to be
 * none, which left the last chunks with a dark edge all round and black walls wherever the distant land next to them lies lower. Of a wall that ends the
 * chunk only what stands in the open can be seen, so there it is the sky's; and as light does not pass that cell, no corner of a cave takes any from it.
 */
static u16 light_past_edge(const WorldChunk *from, int local_x, int y, int local_z)
{
	if (!mesh_opaque[from->blocks[local_x][y][local_z]]) return light_word[from->light[local_x][y][local_z]];
	return (u16)(light_word[has_sky() ? 15 << 4 : 0] | LIGHT_BLOCKED);
}

static const WorldChunk *lit_chunk(int chunk_x, int chunk_z)
{
	const WorldChunk *chunk = find_ready_chunk(chunk_x, chunk_z);
	return chunk && chunk->light_ready ? chunk : NULL;
}

/* Reads the light once per slice build, so smooth lighting never looks up chunks per vertex. Only rows that touch geometry are filled: a corner reads its own row, the one above and the one below. */
static void fill_slice_light_cache(const WorldChunk *chunk, int local_x)
{
	int dx, dz, y, z, n, rows = 0, lo = mesh_range_lo - 1, hi = mesh_range_hi + 1;
	s16 wanted[CHUNK_HEIGHT + 2];
	if (!mesh_tables_ready) init_mesh_tables();
	fill_shade_light();
	if (!slice_cell_count) return;
	for (y = lo; y <= hi; ++y)
		if ((y > 0 && slice_row_used[y - 1]) || (y >= 0 && y < CHUNK_HEIGHT && slice_row_used[y]) || (y < CHUNK_HEIGHT - 1 && slice_row_used[y + 1])) wanted[rows++] = (s16)y;
	for (dx = 0; dx < 3; ++dx)
		for (dz = -1; dz <= 1; ++dz) {
			int world_x = chunk->chunk_x * CHUNK_SIZE + local_x + dx - 1;
			const WorldChunk *column = lit_chunk(chunk_coordinate(world_x), chunk->chunk_z + dz), *near = chunk;
			int near_x = clamp_int(local_x + dx - 1, 0, CHUNK_SIZE - 1), near_z = dz < 0 ? 0 : CHUNK_SIZE - 1;
			int z0 = dz < 0 ? CHUNK_SIZE - 1 : 0, z1 = dz > 0 ? 1 : CHUNK_SIZE, lx = world_x & (CHUNK_SIZE - 1);
			/* the masks of the slice were made from the same rows, but for the lava of the Nether's sea in them */
			const int known = !in_nether() && column == (dx == 1 || lx == local_x + dx - 1 ? chunk : slice_edge[dx ? 1 : 0]);
			if (!column && dz && near_x != local_x + dx - 1) {
				/* past a corner: one of the two chunks next to it may be there */
				const WorldChunk *beside = lit_chunk(chunk_coordinate(world_x), chunk->chunk_z), *ahead = beside ? NULL : lit_chunk(chunk->chunk_x, chunk->chunk_z + dz);
				if (beside) {
					near = beside;
					near_x = lx;
				} else if (ahead) {
					near = ahead;
					near_z = z0;
				}
			}
			for (n = 0; n < rows; ++n) {
				u16 *cells;
				y = wanted[n];
				cells = &slice_light[dx * LIGHT_PLANE + (y + 1) * LIGHT_ROW + 1 + dz * CHUNK_SIZE];
				if (y < 0 || y >= CHUNK_HEIGHT) {
					u16 fill = (u16)(LIGHT_ONE + (y >= CHUNK_HEIGHT ? 15 : 0));
					for (z = z0; z < z1; ++z) cells[z] = fill;
				} else if (!column) {
					for (z = z0; z < z1; ++z) cells[z] = light_past_edge(near, near_x, y, dz ? near_z : z);
				} else if (dz) {
					cells[z0] = (u16)(light_word[column->light[lx][y][z0]] + ((u32)mesh_opaque[column->blocks[lx][y][z0]] << 15));
				} else {
					const u8 *light = column->light[lx][y];
					const u32 *four = (const u32 *)light;
					u32 blocked = known ? slice_opaque_rows[dx][y] : mask_row(column->blocks[lx][y]) & 0xFFFFu;
					if (four[0] == four[1] && four[0] == four[2] && four[0] == four[3] && four[0] == ((four[0] << 8) | (four[0] >> 24))) {
						const u32 level = light_word[light[0]];
						if (blocked == 0 || blocked == 0xFFFFu) {
							const u32 two = (level | (blocked & LIGHT_BLOCKED)) * 0x10001u;
							for (z = 0; z < CHUNK_SIZE; z += 4) {
								put32((u8 *)&cells[z], two);
								put32((u8 *)&cells[z + 2], two);
							}
						} else {
							for (z = 0; z < CHUNK_SIZE; ++z, blocked >>= 1) cells[z] = (u16)(level | (blocked & 1u) << 15);
						}
					} else {
						for (z = 0; z < CHUNK_SIZE; ++z, blocked >>= 1) cells[z] = (u16)(light_word[light[z]] | (blocked & 1u) << 15);
					}
				}
			}
		}
}

/* Tint per slice cell: [z][kind][rgb], blended over TINT_RADIUS columns in x and z. */
static u8 slice_tint[CHUNK_SIZE][TINT_KIND_COUNT][3];

/* Biome of a column. Falls back to the nearest column of this chunk while the neighbour is not loaded. */
int column_biome(const WorldChunk *chunk, int world_x, int world_z)
{
	int base_x = chunk->chunk_x * CHUNK_SIZE, base_z = chunk->chunk_z * CHUNK_SIZE;
	const WorldChunk *column = find_ready_chunk(chunk_coordinate(world_x), chunk_coordinate(world_z));
	if (!column) {
		column = chunk;
		world_x = clamp_int(world_x, base_x, base_x + CHUNK_SIZE - 1);
		world_z = clamp_int(world_z, base_z, base_z + CHUNK_SIZE - 1);
	}
	return column->biome[world_x - column->chunk_x * CHUNK_SIZE][world_z - column->chunk_z * CHUNK_SIZE];
}

/* Box average of the biome tint around each cell of one slice. Runs once per slice build, not per vertex. */
static void fill_slice_tint(const WorldChunk *chunk, int local_x)
{
	enum { ACROSS = 2 * TINT_RADIUS + 1, ALONG = CHUNK_SIZE + 2 * TINT_RADIUS };
	u8 biomes[ACROSS][ALONG];
	int dx, dz, z, kind, side, mixed = 0;
	for (dx = 0; dx < ACROSS; ++dx) {
		/* a chunk that is not loaded lends the nearest column of this one */
		const int world_x = chunk->chunk_x * CHUNK_SIZE + local_x + dx - TINT_RADIUS, own_x = clamp_int(local_x + dx - TINT_RADIUS, 0, CHUNK_SIZE - 1);
		for (side = -1; side <= 1; ++side) {
			const int first = side < 0 ? 0 : side == 0 ? TINT_RADIUS : TINT_RADIUS + CHUNK_SIZE, count = side ? TINT_RADIUS : CHUNK_SIZE;
			const WorldChunk *column = find_ready_chunk(chunk_coordinate(world_x), chunk->chunk_z + side);
			if (column) memcpy(&biomes[dx][first], &column->biome[world_x & (CHUNK_SIZE - 1)][side < 0 ? CHUNK_SIZE - TINT_RADIUS : 0], (size_t)count);
			else if (side) memset(&biomes[dx][first], chunk->biome[own_x][side < 0 ? 0 : CHUNK_SIZE - 1], (size_t)count);
			else memcpy(&biomes[dx][first], chunk->biome[own_x], (size_t)count);
		}
		for (dz = 0; dz < ALONG; ++dz) mixed |= biomes[dx][dz] ^ biomes[0][0];
	}
	for (kind = 0; kind < TINT_KIND_COUNT; ++kind) {
		/* red and blue add up in one word, 49 of them being less than 16 bits */
		u32 red_blue[ALONG], green[ALONG], rb = 0, g = 0;
		if (!mixed) {
			const u32 colour = biome_tint(biomes[0][0], kind);
			for (z = 0; z < CHUNK_SIZE; ++z) {
				slice_tint[z][kind][0] = (u8)(colour >> 16);
				slice_tint[z][kind][1] = (u8)(colour >> 8);
				slice_tint[z][kind][2] = (u8)colour;
			}
			continue;
		}
		for (dz = 0; dz < ALONG; ++dz) {
			u32 row_rb = 0, row_g = 0;
			for (dx = 0; dx < ACROSS; ++dx) {
				const u32 colour = biome_tint(biomes[dx][dz], kind);
				row_rb += colour & 0xFF00FFu;
				row_g += colour >> 8 & 0xFFu;
			}
			red_blue[dz] = row_rb;
			green[dz] = row_g;
			rb += row_rb;
			g += row_g;
			if (dz < 2 * TINT_RADIUS) continue;
			z = dz - 2 * TINT_RADIUS;
			slice_tint[z][kind][0] = (u8)(((rb >> 16) + TINT_SAMPLES / 2) / TINT_SAMPLES);
			slice_tint[z][kind][1] = (u8)((g + TINT_SAMPLES / 2) / TINT_SAMPLES);
			slice_tint[z][kind][2] = (u8)(((rb & 0xFFFFu) + TINT_SAMPLES / 2) / TINT_SAMPLES);
			rb -= red_blue[z];
			g -= green[z];
		}
	}
}

/* Directional face brightness, as in 1.7.10. Offset is the face normal in block axes (y is up). */
static f32 face_shade(const int offset[3])
{
	if (offset[1] > 0) return 1.0f;
	if (offset[1] < 0) return 0.5f;
	return offset[0] ? 0.6f : 0.8f;
}

/* Where a face corner reads light, as offsets from the cell of the face: the cell in front, then the other three around the corner. */
static s16 light_front[6], light_side[6][4][3];
/* The same by place around the face: the cell past each corner, and the one past the edge between a corner and the next. */
static s16 light_corner[6][4], light_edge[6][4];

static void init_light_offsets(void)
{
	int face, i;
	for (face = 0; face < 6; ++face) {
		const int *o = neighbour_offsets[face];
		light_front[face] = (s16)(o[0] * LIGHT_PLANE + o[1] * LIGHT_ROW + o[2]);
		for (i = 0; i < 4; ++i) {
			const u8 *corner = box_face_corners[face][i];
			int dx = corner[0] ? LIGHT_PLANE : -LIGHT_PLANE, dy = corner[1] ? LIGHT_ROW : -LIGHT_ROW, dz = corner[2] ? 1 : -1;
			int a = o[0] ? dy : dx, b = o[2] ? dy : dz;
			light_side[face][i][0] = (s16)(light_front[face] + a);
			light_side[face][i][1] = (s16)(light_front[face] + b);
			light_side[face][i][2] = (s16)(light_front[face] + a + b);
			light_corner[face][i] = light_side[face][i][2];
		}
		for (i = 0; i < 4; ++i) {
			const s16 *own = light_side[face][i], *next = light_side[face][(i + 1) & 3];
			light_edge[face][i] = own[0] == next[0] || own[0] == next[1] ? own[0] : own[1];
		}
	}
}

/* Vertex colour by [face][sky level], block light left at 0 in the low byte. Follows the brightness setting, so it is refilled per slice. */
static u32 shade_light[6][16];

static void fill_shade_light(void)
{
	static u8 made_from[16];
	static int made;
	int face, level;
	if (made && !memcmp(made_from, light_curve_lut, sizeof(made_from))) return;
	memcpy(made_from, light_curve_lut, sizeof(made_from));
	made = 1;
	for (face = 0; face < 6; ++face)
		for (level = 0; level < 16; ++level) shade_light[face][level] = (u32)(u8)(light_curve_lut[level] * face_shade(neighbour_offsets[face]) + 0.5f) * 0x01010100u;
}

/* A cell's word, or nothing if light does not pass it. */
static inline u32 light_passed(u32 cell)
{
	return cell & (((cell >> 15) & 1u) - 1u);
}

/* Averages the four cells around a face corner. Cells that block light are skipped, except the cell in front of the face. at is the cell of the face. */
static inline u32 corner_light(const u16 *at, int face, int corner)
{
	const s16 *side = light_side[face][corner];
	u32 sum = (at[light_front[face]] & (LIGHT_BLOCKED - 1u)) + light_passed(at[side[0]]) + light_passed(at[side[1]]) + light_passed(at[side[2]]);
	const u8 *average = mesh_average[sum >> 12];
	return shade_light[face][average[sum & 63u]] | light_curve_lut[average[(sum >> 6) & 63u]];
}

static inline u32 light_shade(int face, u32 sum)
{
	const u8 *average = mesh_average[sum >> 12];
	return shade_light[face][average[sum & 63u]] | light_curve_lut[average[(sum >> 6) & 63u]];
}

static inline const u16 *light_cell(int y, int local_z)
{
	return &slice_light[LIGHT_PLANE + (y + 1) * LIGHT_ROW + local_z + 1];
}

static GXColor smooth_face_light(int y, int local_z, int face, int corner)
{
	u32 rgba = corner_light(light_cell(y, local_z), face, corner);
	GXColor light = { (u8)(rgba >> 24), (u8)(rgba >> 16), (u8)(rgba >> 8), (u8)rgba };
	return light;
}

static void emit_glass_pane(int block, int wx, int wy, int wz, f32 x, f32 y, f32 z)
{
	const BlockDef *def = block_def(block);
	const GXColor light = light_color_at(wx, wy, wz);
	PaneQuad quads[PANE_QUADS_MAX];
	int n, i, count = glass_pane_quads(block, wx, wy, wz, quads);
	for (n = 0; n < count; ++n) {
		const PaneQuad *q = &quads[n];
		const int tile = q->edge ? def->model->tile[0] : def->model->tile[1];
		for (i = 0; i < 4; ++i) {
			const u8 *corner = box_face_corners[q->face][i];
			const int px = corner[0] ? q->hi[0] : q->lo[0], py = corner[1] ? q->hi[1] : q->lo[1], pz = corner[2] ? q->hi[2] : q->lo[2];
			const int u = q->along_z ? pz : px, v = !q->edge ? 16 - py : q->squeezed ? (px == 9 ? 9 : 0) : q->along_z ? px : pz;
			water_vertex(x + px / 16.0f, y + py / 16.0f, z + pz / 16.0f, light, atlas_u(tile, (q->back ? 16 - u : u) / 16.0f, &block_grid), atlas_v(tile, v / 16.0f, &block_grid));
		}
	}
}

/* Vanilla torch, renderTorchAtAngle: four planes through the stick (only the two centre texel columns hold colour), a 2x2 texel cap at 10/16 and a foot quad. Every quad goes out in both windings, for passes that cull. */
static void crop_quad(const f32 p[4][3], const f32 uv[4][2], int tile, GXColor light)
{
	int i;
	for (i = 0; i < 4; ++i) water_vertex(p[i][0], p[i][1], p[i][2], light, atlas_u(tile, uv[i][0], &block_grid), atlas_v(tile, uv[i][1], &block_grid));
	for (i = 3; i >= 0; --i) water_vertex(p[i][0], p[i][1], p[i][2], light, atlas_u(tile, uv[i][0], &block_grid), atlas_v(tile, uv[i][1], &block_grid));
}

/* Wall torches start 0.1 off the cell centre, 0.2 up, and their foot leans 0.4 into the wall. side is the wall it hangs on, -1 for one that stands. */
static void emit_torch(int side, int tile, f32 x, f32 y, f32 z, GXColor light)
{
	static const f32 plane_uv[4][2] = { {0, 0}, {0, 1}, {1, 1}, {1, 0} };
	const f32 h = 0.0625f;
	f32 bx = x + 0.5f, by = y, bz = z + 0.5f, lx = 0.0f, lz = 0.0f, top, cap_x, cap_z;
	f32 p[4][3], uv[4][2];
	int i;
	if (side == 0) { bx -= 0.1f; lx = -0.4f; }
	else if (side == 1) { bx += 0.1f; lx = 0.4f; }
	else if (side == 2) { bz -= 0.1f; lz = -0.4f; }
	else if (side == 3) { bz += 0.1f; lz = 0.4f; }
	if (side >= 0) by += 0.2f;
	top = by + 1.0f;
	{
		/* the four planes of vanilla, each as (top a, foot a, foot b, top b); the feet shift by the lean */
		const f32 pl[4][4][2] = {
			{ { -h, -0.5f }, { -h, -0.5f }, { -h, 0.5f }, { -h, 0.5f } },
			{ { h, 0.5f }, { h, 0.5f }, { h, -0.5f }, { h, -0.5f } },
			{ { -0.5f, h }, { -0.5f, h }, { 0.5f, h }, { 0.5f, h } },
			{ { 0.5f, -h }, { 0.5f, -h }, { -0.5f, -h }, { -0.5f, -h } },
		};
		int k;
		for (k = 0; k < 4; ++k) {
			for (i = 0; i < 4; ++i) {
				int foot = (i == 1 || i == 2);
				p[i][0] = bx + pl[k][i][0] + (foot ? lx : 0.0f);
				p[i][1] = foot ? by : top;
				p[i][2] = bz + pl[k][i][1] + (foot ? lz : 0.0f);
				uv[i][0] = plane_uv[i][0];
				uv[i][1] = plane_uv[i][1];
			}
			crop_quad(p, uv, tile, light);
		}
	}
	cap_x = bx + lx * 0.375f;
	cap_z = bz + lz * 0.375f;
	{
		const f32 cx[4] = { -h, -h, h, h }, cz[4] = { -h, h, h, -h };
		const f32 cu[4] = { 7, 7, 9, 9 }, cv[4] = { 6, 8, 8, 6 };
		for (i = 0; i < 4; ++i) {
			p[i][0] = cap_x + cx[i]; p[i][1] = by + 0.625f; p[i][2] = cap_z + cz[i];
			uv[i][0] = cu[i] / 16.0f; uv[i][1] = cv[i] / 16.0f;
		}
		crop_quad(p, uv, tile, light);
	}
	{
		const f32 cx[4] = { h, h, -h, -h }, cz[4] = { -h, h, h, -h };
		const f32 cu[4] = { 9, 9, 7, 7 }, cv[4] = { 13, 15, 15, 13 };
		for (i = 0; i < 4; ++i) {
			p[i][0] = bx + lx + cx[i]; p[i][1] = by; p[i][2] = bz + lz + cz[i];
			uv[i][0] = cu[i] / 16.0f; uv[i][1] = cv[i] / 16.0f;
		}
		crop_quad(p, uv, tile, light);
	}
}

/* Crops, as renderBlockCropsImpl: two pairs of planes a quarter in from the cell edges, drawn a sixteenth low, tile from the growth age. A stem is instead two crossed planes, its pairs doubled onto the diagonals. */
static void emit_crop(int block, int wx, int wy, int wz, f32 x, f32 y, f32 z, GXColor light)
{
	static const f32 plane_uv[4][2] = { {0, 0}, {0, 1}, {1, 1}, {1, 0} };
	static const f32 at[4] = { 0.25f, 0.75f, 0.25f, 0.75f };
	/* BlockStem.getState: a grown stem beside its fruit leans to it, west, east, north or south */
	int age = bdata_get(wx, wy, wz), stem = block == BLOCK_PUMPKIN_STEM || block == BLOCK_MELON_STEM, bent = -1, tile = crop_tile(block, age), k, i;
	f32 p[4][3], uv[4][2], tall = 1.0f;
	if (stem && age >= 7) {
		int fruit = block == BLOCK_PUMPKIN_STEM ? BLOCK_PUMPKIN : BLOCK_MELON;
		for (k = 0; k < 4 && bent < 0; ++k)
			if (block_at(wx + wall_dx[k], wy, wz + wall_dz[k]) == fruit) bent = k;
		if (bent >= 0) tall = 0.5f;
	}
	y -= 0.0625f;
	if (y < 0.0f) y = 0.0f;
	for (k = 0; k < 4; ++k) {
		for (i = 0; i < 4; ++i) {
			int foot = (i == 1 || i == 2), far = (i >= 2);
			f32 along = far ? 1.0f : 0.0f;
			if (stem && k >= 2 && bent >= 0) {
				/* the stalk lying toward the fruit, one plane through the middle */
				int back = bent == 1 || bent == 2;
				p[i][0] = bent < 2 ? x + along : x + 0.5f;
				p[i][1] = foot ? y : y + 1.0f;
				p[i][2] = bent < 2 ? z + 0.5f : z + 1.0f - along;
				uv[i][0] = back ? 1.0f - plane_uv[i][0] : plane_uv[i][0];
				uv[i][1] = plane_uv[i][1];
				continue;
			}
			if (stem) { along = far ? 0.95f : 0.05f; p[i][0] = x + along; p[i][2] = z + ((k & 1) ? 1.0f - along : along); }
			else if (k < 2) { p[i][0] = x + at[k]; p[i][2] = z + along; }
			else { p[i][0] = x + along; p[i][2] = z + at[k]; }
			p[i][1] = foot ? y : y + tall;
			uv[i][0] = plane_uv[i][0]; uv[i][1] = plane_uv[i][1] * tall;
		}
		crop_quad(p, uv, stem && k >= 2 && bent >= 0 ? (block == BLOCK_PUMPKIN_STEM ? PUMPKIN_STEM_BENT_TILE : MELON_STEM_BENT_TILE) : tile, light);
	}
}

/* RenderBlocks.renderBlockLever: the stick, leaning 40 degrees one way or the other out of its base. */
static void emit_lever_stick(unsigned data, f32 x, f32 y, f32 z, GXColor light)
{
	f32 at[8][3], p[4][3], uv[4][2];
	int face, i, k;
	lever_stick(data, at);
	for (face = 0; face < 6; ++face) {
		for (i = 0; i < 4; ++i) {
			const u8 *c = box_face_corners[face][i];
			const f32 *from = at[c[0] + 2 * c[1] + 4 * c[2]];
			for (k = 0; k < 3; ++k) p[i][k] = (k == 0 ? x : k == 1 ? y : z) + from[k];
			uv[i][0] = (7.0f + 2.0f * (f32)box_face_tc[face][i][0]) / 16.0f;
			uv[i][1] = (6.0f + (face < 2 ? 2.0f : 10.0f) * (f32)box_face_tc[face][i][1]) / 16.0f;
		}
		crop_quad(p, uv, LEVER_TILE, light);
	}
}

/* RenderBlocks.renderBlockBrewingStand: three arms out from the rod, a third of a turn apart. An arm shows the left half of the texture, with a bottle on it, where the data has its bit, and the bare right half where not. */
static void emit_stand_arms(unsigned bottles, f32 x, f32 y, f32 z, GXColor light)
{
	static const f32 reach[3][2] = { { 0.5f, 0.0f }, { -0.25f, -0.4330127f }, { -0.25f, 0.4330127f } };
	int arm, i;
	for (arm = 0; arm < 3; ++arm) {
		f32 p[4][3], uv[4][2];
		for (i = 0; i < 4; ++i) {
			int foot = i == 1 || i == 2, out = i >= 2;
			p[i][0] = x + 0.5f + (out ? reach[arm][0] : 0.0f);
			p[i][1] = y + (foot ? 0.0f : 1.0f);
			p[i][2] = z + 0.5f + (out ? reach[arm][1] : 0.0f);
			uv[i][0] = !out ? 0.5f : ((bottles >> arm) & 1u) ? 0.0f : 1.0f;
			uv[i][1] = foot ? 1.0f : 0.0f;
		}
		crop_quad(p, uv, BREWING_STAND_TILE, light);
	}
}

/* One quad on a wall. Centre (cx, cz) and width direction (ax, az) are block-local, half is the half width. */
static void wall_quad(f32 x, f32 y, f32 z, f32 cx, f32 cz, f32 ax, f32 az, f32 half, f32 y0, f32 y1, int tile, const AtlasGrid *grid, GXColor light)
{
	f32 u0 = atlas_u(tile, 0.0f, grid), u1 = atlas_u(tile, 1.0f, grid);
	f32 v0 = atlas_v(tile, 0.0f, grid), v1 = atlas_v(tile, 1.0f, grid);
	water_vertex(x + cx - ax * half, y + y0, z + cz - az * half, light, u0, v1);
	water_vertex(x + cx + ax * half, y + y0, z + cz + az * half, light, u1, v1);
	water_vertex(x + cx + ax * half, y + y1, z + cz + az * half, light, u1, v0);
	water_vertex(x + cx - ax * half, y + y1, z + cz - az * half, light, u0, v0);
}

/* Ladder or vine: one flat sprite parallel to its wall. Wall torches are models. */
static void emit_wall_sprite(int block, int side, f32 x, f32 y, f32 z, GXColor light)
{
	f32 nx = (f32)wall_dx[side], nz = (f32)wall_dz[side];
	f32 reach = 0.4375f; /* distance of the plate from the cell centre, towards the wall */
	int tile = sprite_tile(block);
	const AtlasGrid *grid = is_tinted_layer(sprite_layer(block)) ? &tint_grid : &block_grid;
	wall_quad(x, y, z, 0.5f + reach * nx, 0.5f + reach * nz, -nz, nx, 0.5f, 0.0f, 1.0f, tile, grid, light);
}

/* RenderBlocks.renderBlockVine: a plate on every wall of the cell, and one under a cube right above it. */
static void emit_vine(int block, int walls, int ceiling, f32 x, f32 y, f32 z, GXColor light)
{
	int side;
	for (side = 0; side < 4; ++side) if (walls & (1 << side)) emit_wall_sprite(block, side, x, y, z, light);
	if (ceiling) {
		const int tile = sprite_tile(block);
		const AtlasGrid *grid = is_tinted_layer(sprite_layer(block)) ? &tint_grid : &block_grid;
		const f32 u0 = atlas_u(tile, 0.0f, grid), u1 = atlas_u(tile, 1.0f, grid), v0 = atlas_v(tile, 0.0f, grid), v1 = atlas_v(tile, 1.0f, grid);
		water_vertex(x, y + 0.9375f, z, light, u0, v0);
		water_vertex(x + 1.0f, y + 0.9375f, z, light, u1, v0);
		water_vertex(x + 1.0f, y + 0.9375f, z + 1.0f, light, u1, v1);
		water_vertex(x, y + 0.9375f, z + 1.0f, light, u0, v1);
	}
}

/* Lily pad: one flat plate on the floor of its cell, inset 1/16 block from each side as 1.7.10. Written once per winding so no cull mode hides it. */
static void emit_flat_plate(int block, f32 x, f32 y, f32 z, GXColor light)
{
	int tile = sprite_tile(block);
	const AtlasGrid *grid = is_tinted_layer(sprite_layer(block)) ? &tint_grid : &block_grid;
	f32 x0 = x + 0.0625f, x1 = x + 0.9375f, z0 = z + 0.0625f, z1 = z + 0.9375f;
	f32 u0 = atlas_u(tile, 0.0f, grid), u1 = atlas_u(tile, 1.0f, grid);
	f32 v0 = atlas_v(tile, 0.0f, grid), v1 = atlas_v(tile, 1.0f, grid);
	/* top side */
	water_vertex(x0, y, z0, light, u0, v0);
	water_vertex(x1, y, z0, light, u1, v0);
	water_vertex(x1, y, z1, light, u1, v1);
	water_vertex(x0, y, z1, light, u0, v1);
	/* underside, reversed winding */
	water_vertex(x0, y, z0, light, u0, v0);
	water_vertex(x0, y, z1, light, u0, v1);
	water_vertex(x1, y, z1, light, u1, v1);
	water_vertex(x1, y, z0, light, u1, v0);
}

static int plain_cube(int block)
{
	return !is_model(block) && !is_cross(block) && !is_wall_sprite(block) && !is_partial(block) && !is_flat(block);
}

/* The one face of a cube-layer direction group. */
static int group_face(int group)
{
	int face;
	for (face = 0; face < 6; ++face)
		if (mesh_face_group[face] == group) return face;
	return 0;
}

/* Light of the four corners of a face, for one that is not evenly lit. */
static __attribute__((noinline)) void face_corners_light(const u16 *at, int face, u32 light[4])
{
	const s16 *corner = light_corner[face], *edge = light_edge[face];
	const u32 front = at[light_front[face]] & (LIGHT_BLOCKED - 1u);
	u32 last = light_passed(at[edge[3]]);
	int i;
	for (i = 0; i < 4; ++i) {
		const u32 next = light_passed(at[edge[i]]), sum = front + last + next + light_passed(at[corner[i]]);
		const u8 *average = mesh_average[sum >> 12];
		light[i] = shade_light[face][average[sum & 63u]] | light_curve_lut[average[(sum >> 6) & 63u]];
		last = next;
	}
}

/*
 * Quads of one face direction of a cube layer, one per cell. Quads are never merged: a long quad beside short ones leaves
 * T-junctions, whose edges the GPU rounds apart, and the background flashes through the pinholes. One size of quad shares every corner exactly.
 * Nearly all of a chunk's vertices are written here, so what a block needs is kept from one cell to the next, and vertices go out in whole
 * words: the last word of one runs over into the next, or into what is zero anyway.
 */
static inline __attribute__((always_inline)) void cube_faces(const WorldChunk *chunk, int local_x, int layer, int face, u32 first, u32 count, const int tinted)
{
	enum { BYTES = TEXTURED_VERTEX_BYTES, TINTED_BYTES = TEXTURED_VERTEX_BYTES + 3 + TINT_VERTEX_BYTES };
	const u8 (*const corners)[3] = box_face_corners[face];
	const u8 (*const texcoords)[2] = box_face_tc[face];
	const u8 *const faces = slice_layer_faces[layer][0], *const cells = chunk->blocks[local_x][0]; /* both by height and z, as slice_cells */
	const u32 face_bit = 1u << face, spare = (u32)(list_end - list_at);
	const u32 room = spare < 4 * VERTEX_MAX_BYTES ? 0 : (spare - 4 * VERTEX_MAX_BYTES) / (4 * (tinted ? TINTED_BYTES : BYTES)) + 1;
	u32 left = (PRIMITIVE_MAX_VERTICES - list_primitive_vertices) / 4;
	const u16 *next = &slice_cells[first], *const last = next + count;
	/* where the light lies around a face, in bytes from its cell */
	const int front_at = light_front[face] * 2;
	const int c0 = light_corner[face][0] * 2, c1 = light_corner[face][1] * 2, c2 = light_corner[face][2] * 2, c3 = light_corner[face][3] * 2;
	const int e0 = light_edge[face][0] * 2, e1 = light_edge[face][1] * 2, e2 = light_edge[face][2] * 2, e3 = light_edge[face][3] * 2;
	const u32 *const shade = shade_light[face];
	u32 place[4], place_z[4], texel_high[4], texel_low[4];
	u32 known = CELL_EXT, plain = 0, has_axis = 0, kind = 0; /* of the block that the last cell held */
	u8 *at = list_at;
	int i;
	_Static_assert(BYTES == 11 && TINTED_BYTES == 17, "place, colour, tint, texcoord");
	if (room < left) left = room;
	for (i = 0; i < 4; ++i) {
		place[i] = (u32)(local_x + corners[i][0]) << 24 | (u32)corners[i][1] << 16 | (u32)corners[i][2] << 8;
		place_z[i] = 0;
	}
	for (; next != last; ++next) {
		const u32 index = *next;
		const u16 *cell;
		u32 front, v;
		if (!(faces[index] & face_bit)) continue;
		if (cells[index] != known || known == CELL_EXT || has_axis) {
			const int y = (int)(index / CHUNK_SIZE), z = (int)(index % CHUNK_SIZE), block = chunk_block(chunk, local_x, y, z);
			const BlockDef *def = block_def(block);
			const u32 *uv = atlas_edge_uv[tinted][(u16)layer_tile(block, face, layer)];
			int turned = 0, axis; /* the texture turned a quarter, on the long sides of a log that lies */
			known = cells[index];
			plain = (u32)plain_cube(block);
			has_axis = def->flags & BF_AXIS;
			kind = (u32)def->tint;
			if (has_axis && (axis = bdata_get(chunk->chunk_x * CHUNK_SIZE + local_x, y, chunk->chunk_z * CHUNK_SIZE + z)) != 0) {
				uv = atlas_edge_uv[tinted][def->tile[(axis == 1 ? face >= 4 : face == 2 || face == 3) ? 0 : 1]];
				turned = !tinted && (axis == 1 ? face < 4 : face >= 4);
			}
			for (i = 0; i < 4; ++i) {
				const u32 texel = uv[turned ? texcoords[i][1] * 2u + (1u - texcoords[i][0]) : texcoords[i][0] * 2u + texcoords[i][1]];
				texel_high[i] = texel >> (tinted ? 8 : 24);
				texel_low[i] = texel << (tinted ? 24 : 8);
			}
			if (tinted) {
				/* the tinted side of grass lies a hair in front of the dirt it covers */
				const int proud = block == BLOCK_GRASS && layer == LAYER_TINT;
				for (i = 0; i < 4; ++i) {
					place[i] = (u32)((local_x + corners[i][0]) * 128 + (proud ? neighbour_offsets[face][0] : 0)) << 16 | corners[i][1] * 128u;
					place_z[i] = (u32)(corners[i][2] * 128 + (proud ? neighbour_offsets[face][2] : 0)) << 16;
				}
			}
		}
		if (!plain) continue; /* changed since the masks were built */
		if (!left--) break;
		cell = &slice_light[LIGHT_PLANE + LIGHT_ROW + 1 + index + index / CHUNK_SIZE * (LIGHT_ROW - CHUNK_SIZE)];
#define LIGHT_AT(offset) (*(const u16 *)((const u8 *)cell + (offset)))
#define LIGHT_EVEN(offset) ((v = LIGHT_AT(offset)) == front || v >= LIGHT_BLOCKED)
		front = LIGHT_AT(front_at) & (LIGHT_BLOCKED - 1u);
		/*
		 * Where all the cells around the face that pass light are as bright as the one in front, which is so under open sky as well as in the
		 * dark, every corner has that light: the rounded mean of equal levels is the level.
		 */
		if (LIGHT_EVEN(e0) && LIGHT_EVEN(e1) && LIGHT_EVEN(e2) && LIGHT_EVEN(e3) && LIGHT_EVEN(c0) && LIGHT_EVEN(c1) && LIGHT_EVEN(c2) && LIGHT_EVEN(c3)) {
			const u32 light = shade[front & 63u] | light_curve_lut[front >> 6 & 63u];
			if (!tinted) {
				const u32 base = ((index & ~(CHUNK_SIZE - 1u)) << 12 | (index & (CHUNK_SIZE - 1u)) << 8) + (light >> 24), rest = light << 8;
#define VERTEX(n) (put32(at + (n) * BYTES, base + place[n]), put32(at + (n) * BYTES + 4, rest | texel_high[n]), put32(at + (n) * BYTES + 8, texel_low[n]))
				VERTEX(0);
				VERTEX(1);
				VERTEX(2);
				VERTEX(3);
#undef VERTEX
				at += 4 * BYTES;
			} else {
				const u8 *tint = slice_tint[index % CHUNK_SIZE][kind];
				const u32 y = index / CHUNK_SIZE * 128u, z = (index % CHUNK_SIZE * 128u << 16) + (light >> 16);
				const u32 middle = light << 16 | (u32)tint[0] << 8 | tint[1], blue = (u32)tint[2] << 24;
#define VERTEX(n) (put32(at + (n) * TINTED_BYTES, place[n] + y), put32(at + (n) * TINTED_BYTES + 4, z + place_z[n]), put32(at + (n) * TINTED_BYTES + 8, middle), put32(at + (n) * TINTED_BYTES + 12, blue | texel_high[n]), put32(at + (n) * TINTED_BYTES + 16, texel_low[n]))
				VERTEX(0);
				VERTEX(1);
				VERTEX(2);
				VERTEX(3);
#undef VERTEX
				at += 4 * TINTED_BYTES;
			}
		} else {
			u32 light[4];
			face_corners_light(cell, face, light);
			if (!tinted) {
				const u32 base = (index & ~(CHUNK_SIZE - 1u)) << 12 | (index & (CHUNK_SIZE - 1u)) << 8;
				for (i = 0; i < 4; ++i) {
					put32(at, (base + place[i]) | light[i] >> 24);
					put32(at + 4, light[i] << 8 | texel_high[i]);
					put32(at + 8, texel_low[i]);
					at += BYTES;
				}
			} else {
				const u8 *tint = slice_tint[index % CHUNK_SIZE][kind];
				const u32 y = index / CHUNK_SIZE * 128u, z = index % CHUNK_SIZE * 128u << 16;
				const u32 red_green = (u32)tint[0] << 8 | tint[1], blue = (u32)tint[2] << 24;
				for (i = 0; i < 4; ++i) {
					put32(at, place[i] + y);
					put32(at + 4, (z + place_z[i]) | light[i] >> 16);
					put32(at + 8, light[i] << 16 | red_green);
					put32(at + 12, blue | texel_high[i]);
					put32(at + 16, texel_low[i]);
					at += TINTED_BYTES;
				}
			}
		}
#undef LIGHT_EVEN
#undef LIGHT_AT
	}
	i = (at - list_at) / (tinted ? TINTED_BYTES : BYTES);
	list_primitive_vertices += (u32)i;
	emitted_vertices += (u32)i;
	list_at = at;
}

static __attribute__((noinline)) void emit_textured_faces(const WorldChunk *chunk, int local_x, int layer, int face, u32 first, u32 count)
{
	cube_faces(chunk, local_x, layer, face, first, count, 0);
}

static __attribute__((noinline)) void emit_tinted_faces(const WorldChunk *chunk, int local_x, int layer, int face, u32 first, u32 count)
{
	cube_faces(chunk, local_x, layer, face, first, count, 1);
}

/* Quads of one pass: the faces of group in layer. Group 0 of a layer without direction groups is the whole layer. */
static void emit_slice_faces(const WorldChunk *chunk, int local_x, int layer, int group, u32 first, u32 count)
{
	const u8 (*const faces)[4][3] = box_face_corners;
	const u8 (*const texcoords)[4][2] = box_face_tc;
	int base_x = chunk->chunk_x * CHUNK_SIZE, base_z = chunk->chunk_z * CHUNK_SIZE;
	const u8 group_mask = group_face_mask(layer, group);
	u32 n;
	if (group && mesh_is_cube_layer(layer)) {
		(is_tinted_layer(layer) ? emit_tinted_faces : emit_textured_faces)(chunk, local_x, layer, group_face(group), first, count);
		return;
	}
	for (n = first; n < first + count; ++n) {
		int y = slice_cells[n] / CHUNK_SIZE;
		int local_z = slice_cells[n] % CHUNK_SIZE;
		int block, face, i;
		u8 mask;
		if (!(slice_cell_layers[y][local_z] & (1u << layer))) continue; /* nothing of this cell in this layer */
		block = chunk_block(chunk, local_x, y, local_z);
		if (group && !plain_cube(block)) continue; /* direction groups hold plain cubes only; group OTHER holds the rest */
		mask = slice_layer_faces[layer][y][local_z] & group_mask;
		vertex_tint = slice_tint[local_z][tint_kind(block)];
		if (block == BLOCK_SIGN_STANDING || block == BLOCK_SIGN_WALL) continue;
		if (is_model(block)) {
			/* model boxes: every face of every box, no culling in the wall layer */
			if (layer == LAYER_WALL && (block_def(block)->flags & BF_TORCH)) {
				emit_torch(wall_side(block), sprite_tile(block), (f32)local_x, (f32)y, (f32)local_z, light_color_at(base_x + local_x, y, base_z + local_z));
			} else if (layer == LAYER_WALL && (block == BLOCK_REDSTONE_TORCH_ON || block == BLOCK_REDSTONE_TORCH_OFF)) {
				/* the data holds the face it hangs from, a face number; 0 and 1 stand */
				static const s8 side_of[8] = { -1, -1, 3, 2, 0, 1, -1, -1 };
				emit_torch(side_of[bdata_get(base_x + local_x, y, base_z + local_z) & 7], sprite_tile(block), (f32)local_x, (f32)y, (f32)local_z, light_color_at(base_x + local_x, y, base_z + local_z));
			} else if (layer == LAYER_WALL && (block_def(block)->flags & BF_CROP)) {
				emit_crop(block, base_x + local_x, y, base_z + local_z, (f32)local_x, (f32)y, (f32)local_z, light_color_at(base_x + local_x, y, base_z + local_z));
			} else if (is_glass_pane(block_def(block))) {
				emit_glass_pane(block, base_x + local_x, y, base_z + local_z, (f32)local_x, (f32)y, (f32)local_z);
			} else if (layer == LAYER_WALL || layer == LAYER_BLEND) {
				ModelBox boxes[FENCE_MAX_BOXES];
				u8 faces_of[FENCE_MAX_BOXES];
				int rise, box, count = render_boxes(block, base_x + local_x, y, base_z + local_z, boxes, faces_of, &rise);
				const int bars = (block_def(block)->flags & BF_PANE) != 0; /* renderBlockPane shades no side */
				const GXColor own = bars ? light_color_at(base_x + local_x, y, base_z + local_z) : (GXColor){ 0, 0, 0, 0 };
				if (block == BLOCK_LEVER) emit_lever_stick(bdata_get(base_x + local_x, y, base_z + local_z), (f32)local_x, (f32)y, (f32)local_z, light_color_at(base_x + local_x, y, base_z + local_z));
				if (block == BLOCK_BREWING_STAND) emit_stand_arms(bdata_get(base_x + local_x, y, base_z + local_z), (f32)local_x, (f32)y, (f32)local_z, light_color_at(base_x + local_x, y, base_z + local_z));
				for (box = 0; box < count; ++box) {
					const ModelBox *model = &boxes[box];
					f32 lo[3], hi[3];
					model_bounds(block, model, lo, hi);
					for (face = 0; face < 6; ++face) {
						int tile = model_face_tile(model, face);
						f32 st[4];
						if (!(faces_of[box] & (1u << face))) continue;
						int turned = face == 0 ? model->rot : 0;
						if (turned == 2) {
							f32 vlo[3] = { 1.0f - hi[0], lo[1], 1.0f - hi[2] }, vhi[3] = { 1.0f - lo[0], hi[1], 1.0f - lo[2] };
							model_face_texels(vlo, vhi, face, model->flip, st);
						} else if (turned == 3) {
							f32 vlo[3] = { 1.0f - hi[2], lo[1], lo[0] }, vhi[3] = { 1.0f - lo[2], hi[1], hi[0] };
							model_face_texels(vlo, vhi, face, model->flip, st);
						} else if (turned) {
							/* the top face (face 0 here) samples the unturned layout of the box turned a quarter about Y */
							f32 vlo[3] = { lo[2], lo[1], 1.0f - hi[0] }, vhi[3] = { hi[2], hi[1], 1.0f - lo[0] };
							model_face_texels(vlo, vhi, face, model->flip, st);
						} else {
							model_face_texels(lo, hi, face, model->flip, st);
						}
						for (i = 0; i < 4; ++i) {
							int j = i;
							f32 s, t;
							if (turned) {
								const int cx = faces[face][i][0] != 0, cz = faces[face][i][2] != 0;
								const int vx = turned == 1 ? cz : turned == 2 ? !cx : !cz, vz = turned == 1 ? !cx : turned == 2 ? !cz : cx;
								for (j = 0; j < 4; ++j) if (faces[face][j][0] == vx && faces[face][j][2] == vz) break;
							}
							s = (st[0] + texcoords[face][j][0] * (st[1] - st[0])) / 16.0f;
							t = (st[2] + texcoords[face][j][1] * (st[3] - st[2])) / 16.0f;
							if (model->chest) {
								f32 p[3] = { faces[face][i][0] ? hi[0] : lo[0], faces[face][i][1] ? hi[1] : lo[1], faces[face][i][2] ? hi[2] : lo[2] };
								tile = chest_texel(model, face, p, &s, &t);
							}
							f32 px = (f32)local_x + (faces[face][i][0] ? hi[0] : lo[0]);
							f32 py = (f32)y + (faces[face][i][1] ? hi[1] : lo[1]);
							/* a climbing rail is one quad, a block higher at its far end */
							if (rise && (rise <= 3 ? faces[face][i][0] == (rise == 2) : faces[face][i][2] == (rise == 5))) py += 1.0f;
							f32 pz = (f32)local_z + (faces[face][i][2] ? hi[2] : lo[2]);
							water_vertex(px, py, pz, bars ? own : smooth_face_light(y, local_z, face, i), atlas_u(tile, s, &block_grid), atlas_v(tile, t, &block_grid));
						}
					}
				}
			}
			continue;
		}
		if (is_cross(block)) {
			if (sprite_layer(block) == layer) {
				f32 shift[3];
				plant_shift(block, base_x + local_x, y, base_z + local_z, (f32)local_x, (f32)local_z, shift);
				if (y == 0 && shift[1] < 0.0f) shift[1] = 0.0f;
				emit_cross((f32)local_x + shift[0], (f32)y + shift[1], (f32)local_z + shift[2], sprite_tile(block), is_tinted_layer(layer) ? &tint_grid : &block_grid, light_color_at(base_x + local_x, y, base_z + local_z));
			}
			continue;
		}
		if (is_wall_sprite(block)) {
			if (sprite_layer(block) == layer && is_vine(block))
				emit_vine(block, vine_walls(block, base_x + local_x, y, base_z + local_z), y + 1 < CHUNK_HEIGHT && is_solid(chunk_block(chunk, local_x, y + 1, local_z)), (f32)local_x, (f32)y, (f32)local_z, light_color_at(base_x + local_x, y, base_z + local_z));
			else if (sprite_layer(block) == layer)
				emit_wall_sprite(block, wall_side(block), (f32)local_x, (f32)y, (f32)local_z, light_color_at(base_x + local_x, y, base_z + local_z));
			continue;
		}
		if (is_partial(block)) {
			/* snow layer: the cube faces with the top raised to the block height, bottom skipped. Same windings as cubes. */
			if (sprite_layer(block) == layer) {
				f32 height = block_height(block);
				for (face = 0; face < 6; ++face) {
					int tile;
					if (face == 1) continue;
					tile = layer_tile(block, face, layer);
					for (i = 0; i < 4; ++i) {
						f32 u = atlas_u(tile, texcoords[face][i][0], &block_grid);
						f32 v = atlas_v(tile, texcoords[face][i][1], &block_grid);
						f32 py = (f32)y + (faces[face][i][1] ? height : 0.0f);
						water_vertex((f32)(local_x + faces[face][i][0]), py, (f32)(local_z + faces[face][i][2]), smooth_face_light(y, local_z, face, i), u, v);
					}
				}
			}
			continue;
		}
		if (is_flat(block)) {
			if (sprite_layer(block) == layer)
				emit_flat_plate(block, (f32)local_x, (f32)y, (f32)local_z, light_color_at(base_x + local_x, y, base_z + local_z));
			continue;
		}
		if (!mask) continue;
		for (face = 0; face < 6; ++face) {
			if (!(mask & (1u << face))) continue;
			if (is_fluid_layer(layer)) {
				int kind = fluid_kind(block);
				f32 inset = 0.0f;
				if (face >= 2) {
					/* a side against a model block (farmland, a chest, a bed) lies in the same plane as that block's own face and would flicker with it, so it sits a hair inside */
					int against = block_at(base_x + local_x + neighbour_offsets[face][0], y, base_z + local_z + neighbour_offsets[face][2]);
					if (block_def(against)->model_count && !is_solid(against)) inset = 0.004f;
				}
				for (i = 0; i < 4; ++i) {
					int px = local_x + faces[face][i][0], pz = local_z + faces[face][i][2];
					f32 py = y + (faces[face][i][1] ? fluid_corner_height(kind, base_x + px, y, base_z + pz) : 0.0f);
					water_vertex((f32)px - inset * (f32)neighbour_offsets[face][0], py, (f32)pz - inset * (f32)neighbour_offsets[face][2], smooth_face_light(y, local_z, face, i), texcoords[face][i][0], texcoords[face][i][1]);
				}
				continue;
			}
			/* cubes of the other layers go through cube_faces */
		}
	}
}

/* Hardware linear depth fog. Surface water fades to the sky colour; underwater and lava use short fog. */
void set_world_fog(int water_surface)
{
	if (frame_underwater)
		GX_SetFog(GX_FOG_LIN, 0.0f, UNDERWATER_FOG_END, PROJECTION_NEAR, PROJECTION_FAR, frame_water_fog_color);
	else if (frame_in_lava)
		GX_SetFog(GX_FOG_LIN, 0.0f, LAVA_FOG_END, PROJECTION_NEAR, PROJECTION_FAR, LAVA_FOG_COLOR);
	else if (!has_sky())
		GX_SetFog(GX_FOG_LIN, in_end() ? END_FOG_START : NETHER_FOG_START, NETHER_FOG_END, PROJECTION_NEAR, PROJECTION_FAR, frame_sky_color);
	else if (water_surface)
		GX_SetFog(GX_FOG_LIN, WATER_FOG_START, FOG_END, PROJECTION_NEAR, PROJECTION_FAR, frame_sky_color);
	else
		GX_SetFog(GX_FOG_LIN, FOG_START, FOG_END, PROJECTION_NEAR, PROJECTION_FAR, frame_sky_color);
}

void setup_textured_pipeline(void)
{
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_U8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_U16, 15);
	GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_POS, GX_POS_XYZ, GX_U16, 4);
	GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_TEX0, GX_TEX_ST, GX_U16, 15);
	/* VTXFMT4 and VTXFMT5 are the tinted versions of VTXFMT0 and VTXFMT1. CLR1 holds the RGB tint. */
	GX_SetVtxAttrFmt(GX_VTXFMT4, GX_VA_POS, GX_POS_XYZ, GX_S16, 7);
	GX_SetVtxAttrFmt(GX_VTXFMT4, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT4, GX_VA_CLR1, GX_CLR_RGB, GX_RGB8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT4, GX_VA_TEX0, GX_TEX_ST, GX_U16, 15);
	GX_SetVtxAttrFmt(GX_VTXFMT5, GX_VA_POS, GX_POS_XYZ, GX_U16, 4);
	GX_SetVtxAttrFmt(GX_VTXFMT5, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT5, GX_VA_CLR1, GX_CLR_RGB, GX_RGB8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT5, GX_VA_TEX0, GX_TEX_ST, GX_U16, 15);
	GX_SetNumChans(1);
	GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, 0, GX_DF_NONE, GX_AF_NONE);
	GX_SetNumTexGens(1);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZCompLoc(GX_TRUE);
	GX_LoadTexObj(&block_atlas_texture, GX_TEXMAP0);
	GX_SetCullMode(GX_CULL_NONE);
}

/*
 * Stage 0 computes block light + sky light * daylight into TEVREG0. Untinted layers then multiply the texture by that.
 * Tinted layers multiply the texture by the per-vertex tint (CLR1) first, then by the light. Alpha always comes from the texture.
 */
void setup_lit_stages(int tinted)
{
	GX_SetTevKColor(GX_KCOLOR3, frame_daylight_color);
	GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K3);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
	GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_RASC, GX_CC_KONST, GX_CC_RASA);
	/* Night Vision lifts every light level by half */
	GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, effect_amp(FX_NIGHT_VISION) >= 0 ? GX_TB_ADDHALF : GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG0);
	GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
	GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG0);
	if (tinted) {
		GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR1A1);
		GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
		GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
		GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
		GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
		GX_SetTevOrder(GX_TEVSTAGE2, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
		GX_SetTevColorIn(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_CPREV, GX_CC_C0, GX_CC_ZERO);
		GX_SetTevColorOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
		GX_SetTevAlphaIn(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
		GX_SetTevAlphaOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
		GX_SetNumTevStages(3);
	} else {
		GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);
		GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_TEXC, GX_CC_C0, GX_CC_ZERO);
		GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
		GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
		GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
		GX_SetNumTevStages(2);
	}
}

/* Tinted layers read the per-vertex tint from CLR1 as a second colour channel. */
static void enable_tint_channel(void)
{
	GX_SetVtxDesc(GX_VA_CLR1, GX_DIRECT);
	GX_SetNumChans(2);
	GX_SetChanCtrl(GX_COLOR1A1, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, 0, GX_DF_NONE, GX_AF_NONE);
}

/* Opaque tinted faces such as grass tops: no alpha test, so depth is written early and overdraw is cheap. */
void setup_tint_opaque_pipeline(void)
{
	setup_textured_pipeline();
	enable_tint_channel();
	setup_lit_stages(1);
	GX_LoadTexObj(&tint_texture, GX_TEXMAP0);
}

/* Grass, tall grass and leaves: grayscale textures times the per-vertex biome tint, alpha-tested. */
void setup_tint_pipeline(void)
{
	setup_textured_pipeline();
	enable_tint_channel();
	setup_lit_stages(1);
	GX_SetAlphaCompare(GX_GREATER, 127, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZCompLoc(GX_FALSE); /* depth written only where the alpha test passes */
	GX_LoadTexObj(&tint_texture, GX_TEXMAP0);
}

/* Flowers: alpha-tested so transparent pixels are skipped. */
void setup_cutout_pipeline(void)
{
	setup_textured_pipeline();
	setup_lit_stages(0);
	GX_SetAlphaCompare(GX_GREATER, 127, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZCompLoc(GX_FALSE);
}

/* Water and lava: 16-bit vertex format and a scrolling texture matrix for the animation frames. Only water is tinted. */
void setup_fluid_pipeline(GXTexObj *texture, int tinted)
{
	setup_textured_pipeline();
	if (tinted) enable_tint_channel();
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
	setup_lit_stages(tinted);
	GX_LoadTexObj(texture, GX_TEXMAP0);
}

/* Vertex format per layer. Tinted layers use VTXFMT4 (textured) or VTXFMT5 (wide). */
static int layer_vtx_format(int layer)
{
	if (layer == LAYER_WATER || layer == LAYER_VINE) return GX_VTXFMT5;
	if (layer == LAYER_TINT || layer == LAYER_TINT_OPAQUE) return GX_VTXFMT4;
	return is_wide_layer(layer) ? GX_VTXFMT1 : GX_VTXFMT0;
}

static u32 vertex_bytes(int layer)
{
	if (layer == LAYER_WATER || layer == LAYER_VINE) return WATER_VERTEX_BYTES + TINT_VERTEX_BYTES;
	if (layer == LAYER_TINT || layer == LAYER_TINT_OPAQUE) return TEXTURED_VERTEX_BYTES + TINT_VERTEX_BYTES + 3;
	return is_wide_layer(layer) ? WATER_VERTEX_BYTES : TEXTURED_VERTEX_BYTES;
}

/* Display lists the GPU may still be reading. They are freed by drain_retired_lists after GX_DrawDone. */
#define RETIRED_LIST_MAX 4096
static void *retired_lists[RETIRED_LIST_MAX];
static u32 retired_count;

/* Queues a list for freeing. It stays allocated until the GPU has finished every frame that could read it. */
/*
 * The display lists of chunks near the player live in MEM1 while it holds fewer than MESH_MEM1_BUDGET bytes of them: the GPU
 * reads every drawn list each frame, and MEM1 answers faster than MEM2. Everything else, and every list when the budget is
 * spent, goes to MEM2 as before. Only a block of the C heap in MEM1 is counted, which is a pointer below the MEM2 range.
 * Lists also leave MESH_MEM1_KEEP bytes of MEM1 to the rest of the game. A list may still take room that lists held before
 * (mesh_mem1_peak): that is free inside the heap, although the arena no longer shows it.
 */
#define MESH_MEM1_BUDGET (3u * 1024u * 1024u)
#define MESH_MEM1_RANGE 32.0f /* blocks from the player to the chunk centre */
#define MESH_MEM1_KEEP (1024u * 1024u)
static u32 mesh_mem1_bytes, mesh_mem1_peak;

static int in_mem1_heap(const void *p)
{
	return (uintptr_t)p < 0x90000000u;
}

static void mesh_free(void *p)
{
	if (!p) return;
	if (in_mem1_heap(p)) {
		u32 size = (u32)malloc_usable_size(p);
		mesh_mem1_bytes = size < mesh_mem1_bytes ? mesh_mem1_bytes - size : 0;
	}
	mem2_free(p);
}

static void mesh_count_mem1(void *memory)
{
	if (!memory || !in_mem1_heap(memory)) return;
	mesh_mem1_bytes += (u32)malloc_usable_size(memory);
	if (mesh_mem1_bytes > mesh_mem1_peak) mesh_mem1_peak = mesh_mem1_bytes;
}

static int mesh_mem1_room(u32 size)
{
	if (mesh_mem1_bytes + size > MESH_MEM1_BUDGET) return 0;
	return mesh_mem1_bytes + size <= mesh_mem1_peak || SYS_GetArena1Size() >= size + MESH_MEM1_KEEP;
}

/* MEM2 first; if it is full the list lands in the C heap, and is counted so that freeing it balances. */
static void *mesh_alloc_plain(u32 size)
{
	void *memory = mem2_alloc(size);
	if (!memory) {
		memory = memalign(32, size);
		mesh_count_mem1(memory);
	}
	return memory;
}

static void *mesh_alloc_near(u32 size, const WorldChunk *chunk)
{
	void *memory = NULL;
	f32 dx = (f32)(chunk->chunk_x * CHUNK_SIZE + CHUNK_SIZE / 2) - player_x, dz = (f32)(chunk->chunk_z * CHUNK_SIZE + CHUNK_SIZE / 2) - player_z;
	if (dx * dx + dz * dz < MESH_MEM1_RANGE * MESH_MEM1_RANGE && mesh_mem1_room(size)) {
		memory = memalign(32, size);
		if (memory && !in_mem1_heap(memory)) {
			/* MEM1 is full after all, and the C heap's part of MEM2 is not for lists */
			free(memory);
			memory = NULL;
		}
		mesh_count_mem1(memory);
	}
	if (!memory) memory = mesh_alloc_plain(size);
	return memory;
}

void retire_mesh_list(void *list)
{
	if (!list) return;
	if (retired_count == RETIRED_LIST_MAX) {
		/* queue full: waiting for the GPU makes every queued list safe to free */
		GX_DrawDone();
		drain_retired_lists();
	}
	retired_lists[retired_count++] = list;
}

/* Frees queued lists. Call only after GX_DrawDone, when the GPU has finished all submitted frames. */
void drain_retired_lists(void)
{
	u32 i;
	for (i = 0; i < retired_count; ++i) mesh_free(retired_lists[i]);
	retired_count = 0;
	far_land_drain();
}

/* Most bytes one slice list may hold: band_at counts MESH_UNITs in 16 bits. */
#define MESH_LIST_MAX_BYTES (65535u * MESH_UNIT)

/* Room a band may write: its vertices, a header per primitive, the no-op bytes after them, and slack so that the last vertices never look like an overflow. A whole number of units. */
static u32 band_capacity(int layer, u32 quads)
{
	u32 vertices = quads * 4;
	return (vertices * vertex_bytes(layer) + (vertices / PRIMITIVE_MAX_VERTICES + 1) * PRIMITIVE_HEADER_BYTES + 4 * VERTEX_MAX_BYTES + MESH_UNIT + MESH_UNIT - 1) & ~(MESH_UNIT - 1);
}

/*
 * Records one band into its list. Bands are packed in build order, each padded to 32 bytes, so the bands of a list
 * are contiguous and any run of them is one display list. The lists the GPU may be reading are not touched;
 * commit_pending retires them. Returns 0 when the blocks no longer match the masks.
 */
static int build_display_list(SliceMesh *out, int band, const WorldChunk *chunk, int local_x, u32 quads, int layer, int group, u32 first, u32 count)
{
	u32 capacity, offset = out->band_at[band] * MESH_UNIT, padded;
	u8 *base;
	int after;
	if (!quads) return 1;
	if (!out->list) return 0;
	capacity = band_capacity(layer, quads);
	if (offset + capacity > MESH_LIST_MAX_BYTES) capacity = MESH_LIST_MAX_BYTES - offset;
	base = out->list + offset;
	/* claims the lines without reading them; what stays zero after the last vertex is no-ops to the GPU */
	DCZeroRange(base, capacity);
	list_at = base;
	list_end = base + capacity - MESH_UNIT;
	list_opcode = (u8)(GX_QUADS | layer_vtx_format(layer));
	emit_tint_vertices = is_tinted_layer(layer);
	emitted_vertices = 0;
	list_open_primitive();
	emit_slice_faces(chunk, local_x, layer, group, first, count);
	list_close_primitive();
	if (emitted_vertices != quads * 4) return 0;
	/* vertices of another size than the format says would have the GPU read them as commands: such a list is never handed over */
	if ((u32)(list_at - base) != emitted_vertices * vertex_bytes(layer) + ((emitted_vertices - 1) / PRIMITIVE_MAX_VERTICES + 1) * PRIMITIVE_HEADER_BYTES) return 0;
	padded = ((u32)(list_at - base) + MESH_UNIT - 1) & ~(MESH_UNIT - 1);
	DCStoreRange(base, padded);
	out->bands |= (u8)(1u << band);
	for (after = band + 1; after <= CAVE_BANDS; ++after) out->band_at[after] = (u16)((offset + padded) / MESH_UNIT);
	return 1;
}

static inline u32 slice_mesh_bytes(const SliceMesh *mesh)
{
	return mesh->band_at[CAVE_BANDS] * MESH_UNIT;
}

/* Slice being meshed in steps. Its scratch buffers are shared, so only this slice may run until it finishes. */
static WorldChunk *mesh_chunk;
static int mesh_local_x, mesh_step;
static u32 mesh_quads[MESH_PASS_COUNT];
static int mesh_retries;

/*
 * Lists built for the slice in progress. They replace the slice's lists all at once, so a block edit never shows some
 * directions rebuilt and others not. Nothing here has been submitted to the GPU, so a discarded list is freed at once.
 */
static SliceMesh mesh_pending[MESH_LIST_COUNT];

u16 mesh_list_slices[CHUNK_SLOT_COUNT][MESH_LIST_COUNT];
u16 mesh_arena_slices[CHUNK_SLOT_COUNT][MESH_LIST_COUNT];

/* Allocates one list per layer and group for the slice, sized for every band that has quads. */
static void allocate_pending_lists(void)
{
	u32 total[MESH_LIST_COUNT] = { 0 };
	int pass, list;
	memset(mesh_pending, 0, sizeof(mesh_pending));
	for (pass = 0; pass < MESH_PASS_COUNT; ++pass)
		if (mesh_quads[pass]) total[pass_list(pass)] += band_capacity(pass_layer(pass), mesh_quads[pass]);
	for (list = 0; list < MESH_LIST_COUNT; ++list) {
		void *memory;
		if (!total[list]) continue;
		if (total[list] > MESH_LIST_MAX_BYTES) total[list] = MESH_LIST_MAX_BYTES;
		memory = mesh_alloc_plain(total[list]);
		if (!memory) ++debug_mesh_null;
		mesh_pending[list].list = memory;
	}
}

static void discard_pending(void)
{
	int list;
	for (list = 0; list < MESH_LIST_COUNT; ++list)
		if (mesh_pending[list].list) mesh_free(mesh_pending[list].list);
	memset(mesh_pending, 0, sizeof(mesh_pending));
}

/* True when p lies in the arena of a list. Such a slice list is freed with its arena, not on its own. */
static int in_cube_arena(const WorldChunk *chunk, int list, const void *p)
{
	const u8 *arena, *at = p;
	if (!chunk->cube_arena[list] || !p) return 0;
	arena = chunk->cube_arena[list];
	return at >= arena && at < arena + chunk->cube_arena_size[list];
}

/* Slices of a chunk are drawn from the side nearer the camera, so their arenas are laid out in that order. */
int chunk_slices_descend(const WorldChunk *chunk)
{
	return player_x > (f32)(chunk->chunk_x * CHUNK_SIZE + CHUNK_SIZE / 2);
}

#define WATER_LIST (MESH_CUBE_LIST_COUNT + LAYER_WATER - MESH_CUBE_LAYERS)
#define ARENA_TABLE_BYTES ((u32)(sizeof(ArenaTable) + MESH_UNIT - 1) & ~(MESH_UNIT - 1))

/* Place of a piece in its arena: the highest band first. */
static inline int arena_place(const ArenaTable *table, int band, int slice)
{
	return (CAVE_BANDS - 1 - band) * CHUNK_SIZE + (table->descends ? CHUNK_SIZE - 1 - slice : slice);
}

const u8 *mesh_band_piece(const WorldChunk *chunk, int list, int slice, int band)
{
	const SliceMesh *mesh = &chunk->slice_mesh[list][slice];
	if (mesh_arena_slices[chunk->slot][list] & (1u << slice)) {
		const ArenaTable *table = mesh_arena_table(chunk, list);
		return (const u8 *)chunk->cube_arena[list] + table->at[arena_place(table, band, slice)] * MESH_UNIT;
	}
	return mesh->list + mesh->band_at[band] * MESH_UNIT;
}

static inline u32 slice_band_units(const SliceMesh *mesh, int band)
{
	return (u32)(mesh->band_at[band + 1] - mesh->band_at[band]);
}

/* Blended water has to run from the far side to the near one, so once the camera has crossed the chunk its list is laid out anew. The other lists draw right in any order. */
static void begin_cube_arenas(WorldChunk *chunk)
{
	const u8 descends = (u8)chunk_slices_descend(chunk);
	if (chunk->arena_descends != descends && mesh_list_slices[chunk->slot][WATER_LIST]) chunk->arena_stale |= 1u << WATER_LIST;
	chunk->arena_descends = descends;
}

/*
 * Copies the slices of the next changed list into one block, so a band of the whole chunk, and all the bands in view that follow one
 * another, draw as one display list. One list per call keeps the step short.
 */
static void assemble_cube_arena(WorldChunk *chunk)
{
	const int slot = chunk->slot;
	int list, slice, step, band;
	void *old;
	u32 total = 0;
	u8 *arena = NULL;
	begin_cube_arenas(chunk);
	list = __builtin_ctz(chunk->arena_stale);
	chunk->arena_stale &= chunk->arena_stale - 1;
	old = chunk->cube_arena[list];
	for (slice = 0; slice < CHUNK_SIZE; ++slice) total += slice_mesh_bytes(&chunk->slice_mesh[list][slice]);
	if (total > MESH_LIST_MAX_BYTES) return; /* past what the table can count: the slices keep their own lists */
	if (total) {
		ArenaTable *table;
		u32 unit = 0;
		int place = 0;
		arena = mesh_alloc_near(total + ARENA_TABLE_BYTES, chunk);
		if (!arena) {
			++debug_mesh_null;
			return;
		}
		table = (ArenaTable *)(arena + total);
		table->descends = (u8)(chunk->arena_descends ^ (list == WATER_LIST));
		for (band = CAVE_BANDS - 1; band >= 0; --band) {
			u32 have = 0;
			table->start[band] = (u16)unit;
			for (step = 0; step < CHUNK_SIZE; ++step) {
				const SliceMesh *mesh;
				u32 units;
				slice = table->descends ? CHUNK_SIZE - 1 - step : step;
				mesh = &chunk->slice_mesh[list][slice];
				units = slice_band_units(mesh, band);
				table->at[place++] = (u16)unit;
				if (!units) continue;
				memcpy(arena + unit * MESH_UNIT, mesh_band_piece(chunk, list, slice, band), units * MESH_UNIT);
				have |= 1u << slice;
				unit += units;
			}
			table->have[band] = (u16)have;
		}
		table->at[place] = (u16)unit;
		DCStoreRange(arena, total);
	}
	for (slice = 0; slice < CHUNK_SIZE; ++slice) {
		SliceMesh *mesh = &chunk->slice_mesh[list][slice];
		/* a build that emitted nothing may still own memory */
		if (mesh->list && !in_cube_arena(chunk, list, mesh->list)) retire_mesh_list(mesh->list);
		mesh->list = slice_mesh_bytes(mesh) ? arena : NULL;
	}
	retire_mesh_list(old);
	chunk->cube_arena[list] = arena;
	chunk->cube_arena_size[list] = total;
	mesh_arena_slices[slot][list] = 0xFFFFu;
}

/* True when a rebuilt list came out byte for byte the same, as most do when light or one block changes. */
static int same_list(const WorldChunk *chunk, int list, int slice, const SliceMesh *built)
{
	const SliceMesh *mesh = &chunk->slice_mesh[list][slice];
	int band;
	if (mesh->bands != built->bands || memcmp(mesh->band_at, built->band_at, sizeof(mesh->band_at))) return 0;
	for (band = 0; band < CAVE_BANDS; ++band) {
		u32 units = slice_band_units(mesh, band);
		if (units && memcmp(mesh_band_piece(chunk, list, slice, band), built->list + built->band_at[band] * MESH_UNIT, units * MESH_UNIT)) return 0;
	}
	return 1;
}

static void commit_pending(void)
{
	const int slot = mesh_chunk->slot;
	const u16 bit = (u16)(1u << mesh_local_x);
	int list;
	for (list = 0; list < MESH_LIST_COUNT; ++list) {
		SliceMesh *mesh = &mesh_chunk->slice_mesh[list][mesh_local_x], *pending = &mesh_pending[list];
		if (same_list(mesh_chunk, list, mesh_local_x, pending)) {
			mesh_free(pending->list);
			continue;
		}
		if (!in_cube_arena(mesh_chunk, list, mesh->list)) retire_mesh_list(mesh->list);
		*mesh = *pending;
		mesh_arena_slices[slot][list] &= (u16)~bit;
		if (mesh->bands) mesh_list_slices[slot][list] |= bit;
		else mesh_list_slices[slot][list] &= (u16)~bit;
		mesh_chunk->arena_stale |= 1u << list;
	}
	memset(mesh_pending, 0, sizeof(mesh_pending));
}

/* Drops a chunk that is unloading from the slice in progress. */
void cancel_slice_mesh(const WorldChunk *chunk)
{
	if (mesh_chunk != chunk) return;
	mesh_chunk = NULL;
	mesh_retries = 0;
	discard_pending();
}

/* Retires every list of an unloading chunk. Joined slices lie in their arenas, which are retired once each. */
void retire_chunk_lists(WorldChunk *chunk)
{
	int list, slice;
	for (list = 0; list < MESH_LIST_COUNT; ++list)
		for (slice = 0; slice < CHUNK_SIZE; ++slice) {
			SliceMesh *mesh = &chunk->slice_mesh[list][slice];
			if (!in_cube_arena(chunk, list, mesh->list)) retire_mesh_list(mesh->list);
			memset(mesh, 0, sizeof(*mesh));
		}
	for (list = 0; list < MESH_LIST_COUNT; ++list) {
		retire_mesh_list(chunk->cube_arena[list]);
		chunk->cube_arena[list] = NULL;
		chunk->cube_arena_size[list] = 0;
	}
	chunk->arena_stale = 0;
	memset(mesh_list_slices[chunk->slot], 0, sizeof(mesh_list_slices[0]));
	memset(mesh_arena_slices[chunk->slot], 0, sizeof(mesh_arena_slices[0]));
}

int mesh_slice_current(int x, int z)
{
	const WorldChunk *chunk = find_ready_chunk(chunk_coordinate(x), chunk_coordinate(z));
	const int local_x = x & (CHUNK_SIZE - 1);
	return !chunk || (!(chunk->slice_dirty & (1u << local_x)) && !(mesh_chunk == chunk && mesh_local_x == local_x));
}

/* Cells whose block a piston is still moving read as air while a slice is built, lit like the cells around them. Called again with 0 they are put back, so nothing else ever sees them. */
static void hide_sliding_cells(int hide)
{
	static struct { u8 *block, *light, was_block, was_light; } kept[SLIDE_MAX];
	static int count;
	int i, d;
	if (!hide) {
		while (count > 0) {
			--count;
			*kept[count].block = kept[count].was_block;
			*kept[count].light = kept[count].was_light;
		}
		return;
	}
	for (i = 0, count = 0; i < SLIDE_MAX; ++i) {
		const PistonSlide *s = &piston_slides[i];
		WorldChunk *chunk;
		int lx, lz, sky = 0, lamp = 0;
		if (!s->active || !s->hide || s->age >= SLIDE_TICKS) continue;
		chunk = find_ready_chunk(chunk_coordinate(s->x), chunk_coordinate(s->z));
		if (!chunk) continue;
		lx = s->x & (CHUNK_SIZE - 1);
		lz = s->z & (CHUNK_SIZE - 1);
		for (d = 0; d < 6; ++d) {
			int nx = lx + neighbour_offsets[d][0], ny = s->y + neighbour_offsets[d][1], nz = lz + neighbour_offsets[d][2], v;
			if (nx < 0 || nx >= CHUNK_SIZE || nz < 0 || nz >= CHUNK_SIZE || ny < 0 || ny >= CHUNK_HEIGHT) continue;
			v = chunk->light[nx][ny][nz];
			if ((v >> 4) > sky) sky = v >> 4;
			if ((v & 15) > lamp) lamp = v & 15;
		}
		if (sky) --sky;
		if (lamp) --lamp;
		kept[count].block = &chunk->blocks[lx][s->y][lz];
		kept[count].light = &chunk->light[lx][s->y][lz];
		kept[count].was_block = *kept[count].block;
		kept[count].was_light = *kept[count].light;
		*kept[count].block = BLOCK_AIR;
		if (*kept[count].light < (sky << 4 | lamp)) *kept[count].light = (u8)(sky << 4 | lamp);
		++count;
	}
}

/* Mesh steps -3 to -1 prepare masks, light and tint. Steps from 0 build one non-empty pass per call. */
static int build_slice_step(void)
{
	if (mesh_step == -3) {
		mesh_chunk->slice_dirty &= ~(1u << mesh_local_x);
		mesh_chunk->seam_dirty &= ~(1u << mesh_local_x);
		build_slice_masks(mesh_chunk, mesh_local_x, mesh_quads);
		allocate_pending_lists();
		store_slice_bounds(mesh_chunk, mesh_local_x);
		mesh_step = -2;
		return 1;
	}
	if (mesh_step == -2) {
		fill_slice_light_cache(mesh_chunk, mesh_local_x);
		mesh_step = -1;
		return 1;
	}
	if (mesh_step == -1) {
		fill_slice_tint(mesh_chunk, mesh_local_x);
		mesh_step = 0;
		return 1;
	}
	for (; mesh_step < MESH_PASS_COUNT; ++mesh_step) {
		int layer, group;
		u32 first, count;
		if (!mesh_quads[mesh_step]) continue;
		layer = pass_layer(mesh_step);
		group = pass_group(mesh_step);
		pass_cell_range(mesh_step, &first, &count);
		if (!build_display_list(&mesh_pending[pass_list(mesh_step)], pass_band(mesh_step), mesh_chunk, mesh_local_x, mesh_quads[mesh_step], layer, group, first, count)) {
			++debug_mesh_fail;
			/* blocks changed while this slice was meshing: mark it dirty so it is rebuilt from current blocks (bounded retries) */
			if (mesh_retries < 3) {
				++mesh_retries;
				mesh_chunk->slice_dirty |= 1u << mesh_local_x;
				discard_pending();
				mesh_step = MESH_PASS_COUNT;
				return 0;
			}
		}
		++mesh_step;
		return 1;
	}
	commit_pending();
	mesh_retries = 0;
	return 0;
}

/* Stage name shown on the debug overlay. */
static const char *world_job_name(WorldJob job)
{
	switch (job) {
	case JOB_PREFETCH: return "PREFETCH";
	case JOB_TERRAIN: return "TERRAIN";
	case JOB_CARVE: return "CARVE";
	case JOB_DECORATE: return "DECORATE";
	case JOB_LIGHT: return "LIGHT";
	case JOB_CAVE: return "CAVE";
	case JOB_MESH: return "MESH";
	default: return "NONE";
	}
}

static const char *mesh_step_name(void)
{
	static const char *const names[LAYER_COUNT] = {
		"MESH OPAQUE", "MESH TINT", "MESH TINT OPAQUE", "MESH CUTOUT", "MESH LAVA",
		"MESH LAVA FLOW", "MESH WATER", "MESH WALL", "MESH VINE", "MESH BLEND", "MESH PANE"
	};
	int pass = mesh_step;
	if (pass == -3) return "MESH MASKS";
	if (pass == -2) return "MESH LIGHT";
	if (pass == -1) return "MESH TINT CACHE";
	while (pass < MESH_PASS_COUNT && !mesh_quads[pass]) ++pass;
	return pass < MESH_PASS_COUNT ? names[pass_layer(pass)] : "MESH FINISH";
}

/* Longest recent step per job kind, decaying when it is not the longest, so a step is only started when it is predicted to fit. */
static u32 job_cost_us[JOB_MESH + 1];

static int world_job_fits(u64 start, u32 budget_us, u32 cost_us)
{
	return !budget_us || ticks_to_microsecs(diff_ticks(start, gettime())) + cost_us < budget_us;
}

/*
 * Chunks that are only looked at get no more than world_far_budget_us of a frame, which is what is left once some of it has been kept free for
 * whatever the player does next. A frame with nothing to spare does none. The first step of a frame may run over, or a dear one would never come.
 * While a chunk in play has no mesh yet the limit is off: it may be waiting for the ground or the light of one further out.
 */
static int play_chunk_waits;

static int world_far_fits(u64 start, u32 budget_us, u32 cost_us, int did_work)
{
	if (!budget_us || play_chunk_waits) return 1;
	if (world_far_budget_us < WORLD_JOB_FAR_LEAST_US) return 0;
	return !did_work || ticks_to_microsecs(diff_ticks(start, gettime())) + cost_us < world_far_budget_us;
}

/* Squared distance in chunks from the loaded centre. Used to put nearer chunks first. */
static int chunk_distance_sq(const WorldChunk *chunk)
{
	int dx = chunk->chunk_x - loaded_center_x, dz = chunk->chunk_z - loaded_center_z;
	return dx * dx + dz * dz;
}

/* True while a chunk within URGENT_LOAD_DISTANCE_SQ of the loaded centre has no mesh yet, so the player is looking at a hole. */
int world_load_urgent(void)
{
	int slot;
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		const WorldChunk *chunk = chunk_slots[slot];
		if (chunk->valid && !chunk->mesh_ready && chunk_distance_sq(chunk) <= URGENT_LOAD_DISTANCE_SQ) return 1;
	}
	return 0;
}

static int chunk_job_precedes(const WorldChunk *candidate, int distance, const WorldChunk *best, int best_distance)
{
	return !best || distance < best_distance || (distance == best_distance && !candidate->mesh_ready && best->mesh_ready);
}

/* A chunk is first meshed once every neighbour in the load circle is lit, so its seams are built once instead of once per neighbour. Chunks this close (squared, in chunks) mesh at once, because waiting shows nothing near the player. */
#define NEAR_MESH_DISTANCE_SQ 9
static int chunk_neighbours_lit(const WorldChunk *chunk)
{
	int dx, dz;
	for (dx = -1; dx <= 1; ++dx)
		for (dz = -1; dz <= 1; ++dz) {
			const WorldChunk *near = find_loaded_chunk(chunk->chunk_x + dx, chunk->chunk_z + dz);
			if (near && !near->light_ready) return 0;
		}
	return 1;
}

/* True when the ring around a decorated chunk has filled in past what its trees were built with. Two rings out covers nearly every canopy, three the largest. */
static int chunk_retree_due(WorldChunk *chunk)
{
	if (in_end()) return 0;
	if (in_nether()) {
		if (chunk->tree_level) return 0;
		chunk_tree_neighbourhood_ready(chunk);
		return chunk->tree_gate_level;
	}
	if (chunk->tree_level >= 7) return 0;
	chunk_tree_neighbourhood_ready(chunk);
	return chunk->tree_gate_level >= 4 && chunk->tree_gate_level > chunk->tree_level;
}

/* Earliest stage this chunk still needs. Light waits for terrain and meshing waits for light. */
static WorldJob chunk_next_job(WorldChunk *chunk)
{
	if (!chunk->valid) return JOB_NONE;
	if (!chunk->terrain_ready) return chunk->columns_ready ? JOB_TERRAIN : JOB_PREFETCH;
	if (!chunk->carve_ready) return JOB_CARVE;
	if (!chunk->data_ready) {
		/* Decorate starts only when the trees' neighbourhood is ready, so a chunk's trees never depend on load order. */
		if (chunk->decorate_cursor == 0 && !chunk_tree_neighbourhood_ready(chunk)) return JOB_NONE;
		return JOB_DECORATE;
	}
	if (!chunk->light_ready) return JOB_LIGHT;
	if (chunk->retree_cursor || chunk_retree_due(chunk)) return JOB_DECORATE;
	if (chunk->cave_dirty || !chunk->cave_ready) return JOB_CAVE;
	if (chunk->arena_stale && !chunk->slice_dirty) return JOB_MESH;
	if (chunk->slice_dirty && (chunk->mesh_ready || chunk_distance_sq(chunk) <= NEAR_MESH_DISTANCE_SQ || chunk_neighbours_lit(chunk))) return JOB_MESH;
	return JOB_NONE;
}

static int promote_seam_dirty(u64 now, int force)
{
	int slot, promoted = 0;
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		WorldChunk *chunk = chunk_slots[slot];
		if (!chunk->valid || !chunk->seam_dirty) continue;
		if (!force && ticks_to_millisecs(diff_ticks(chunk->seam_dirty_since, now)) < SEAM_DEFER_MS) continue;
		chunk->slice_dirty |= chunk->seam_dirty;
		chunk->seam_dirty = 0;
		promoted = 1;
	}
	return promoted;
}

/*
 * Each step picks the nearest chunk with pending work and runs its earliest stage. Far chunks can no longer hold up
 * the mesh of a near chunk. Neighbours mesh against light that is still settling, and mark_seams_dirty rebuilds
 * their seams once it is final. budget_us of 0 runs all pending work. Returns 1 when it ran any step.
 */
int process_world_jobs(u32 budget_us)
{
	u64 start = gettime();
	int did_work = 0;
	WorldChunk *current = NULL;
	WorldJob current_job = JOB_NONE;
	debug_world_call_peak_us = 0;
	rows_chunk = NULL;
	promote_seam_dirty(start, !budget_us);
	for (;;) {
		WorldChunk *next = NULL;
		WorldJob job = JOB_NONE;
		int best = 0, slot;
		u64 step_start, step_ticks;
		u32 step_us;
		const char *step_name;
		int far = 0;
		if (mesh_chunk) {
			next = mesh_chunk; /* also a far one: a slice begun has to end before another can be built */
			job = JOB_MESH;
		} else if (current && (current_job == JOB_MESH ? current->slice_dirty || current->arena_stale : chunk_next_job(current) == current_job)) { /* building a mesh changes nothing else that chunk_next_job asks about */
			/* Stay on the chunk and stage until it finishes; scanning every slot per step costs more than the steps. */
			next = current;
			job = current_job;
			far = chunk_far[next->slot];
		}
		if (!next) play_chunk_waits = 0;
		if (!next) for (slot = 0; slot < chunk_order_count; ++slot) {
			WorldChunk *chunk = chunk_slots[chunk_order[slot]];
			WorldJob pending;
			const int distance = chunk_distance_sq(chunk);
			if (next && distance > best) break; /* the list runs from near to far */
			if (chunk_far[chunk->slot] && !world_far_fits(start, budget_us, 0, did_work)) break;
			pending = chunk_next_job(chunk);
			if (!chunk->mesh_ready && !chunk_far[chunk->slot]) play_chunk_waits = 1;
			if (pending == JOB_NONE) continue;
			if (chunk_job_precedes(chunk, distance, next, best)) {
				next = chunk;
				best = distance;
				job = pending;
				far = chunk_far[chunk->slot];
			}
		}
		if (!next) {
			if (!budget_us && promote_seam_dirty(gettime(), 1)) continue;
			return did_work;
		}
		if (did_work && !world_job_fits(start, budget_us, job_cost_us[job])) return did_work;
		if (far && !world_far_fits(start, budget_us, job_cost_us[job], did_work)) return did_work;
		step_start = gettime();
		step_name = world_job_name(job);
		int remeshing = job == JOB_MESH && next->mesh_ready;
		if (job != JOB_MESH || piston_slide_count) rows_chunk = NULL;
		if (job == JOB_PREFETCH) {
			/* One part of a cold node column per step keeps each budget check short. */
			if (!(in_nether() ? nether_prefetch_step : in_end() ? end_prefetch_step : terrain_prefetch_step)(next->chunk_x, next->chunk_z)) next->columns_ready = 1;
		} else if (job == JOB_TERRAIN) {
			generate_chunk_terrain(next);
		} else if (job == JOB_CARVE) {
			generate_chunk_carve(next);
		} else if (job == JOB_DECORATE) {
			step_name = in_nether() ? nether_decorate_name(next) : in_end() ? "END PILLARS" : decorate_step_name(next);
			generate_chunk_decorate(next);
		} else if (job == JOB_LIGHT) {
			/* Light is its own unit so one chunk's flood never stacks on top of its terrain work in the same frame. */
			if (!light_init_step(next)) {
				next->light_ready = 1;
				/* Neighbours mesh against this chunk's light, so their seams are rebuilt only once it is final. */
				mark_seams_dirty(next->chunk_x, next->chunk_z);
			}
		} else if (job == JOB_CAVE) {
			/* One band of air search per step, so a chunk's search never holds up a frame for long. */
			cave_update_step(next);
		} else if (!mesh_chunk && !next->slice_dirty) {
			/* Every slice is built: join each list into one block, so whole bands draw in one call. */
			step_name = "MESH ARENA";
			assemble_cube_arena(next);
		} else {
			if (!mesh_chunk) {
				int local_x;
				for (local_x = 0; local_x < CHUNK_SIZE; ++local_x)
					if (next->slice_dirty & (1u << local_x)) break;
				mesh_chunk = next;
				mesh_local_x = local_x;
				mesh_step = -3;
			}
			step_name = mesh_step_name();
			int more;
			if (piston_slide_count) hide_sliding_cells(1);
			more = build_slice_step();
			if (piston_slide_count) hide_sliding_cells(0);
			if (!more) {
				mesh_chunk = NULL;
				++chunk_update_count;
				if (!next->slice_dirty) {
					if (!next->mesh_ready && budget_us) ++first_chunk_count;
					next->mesh_ready = 1;
					++chunk_done_count;
				}
			}
		}
		step_ticks = diff_ticks(step_start, gettime());
		if (budget_us) world_job_ticks[job] += step_ticks;
		if (budget_us && remeshing) remesh_ticks += step_ticks;
		current = next;
		current_job = job;
		step_us = (u32)ticks_to_microsecs(step_ticks);
		if (budget_us) job_cost_us[job] = step_us > job_cost_us[job] ? step_us : job_cost_us[job] - job_cost_us[job] / 16;
		if (step_us > debug_world_call_peak_us) {
			debug_world_call_peak_us = step_us;
			debug_world_call_peak_stage = step_name;
		}
		if (step_us > debug_step_peak_us) {
			debug_step_peak_us = step_us;
			debug_step_peak_stage = step_name;
		}
		did_work = 1;
	}
}

/* Blocks until every chunk within distance_sq of the loaded centre has a mesh. The rest of the window streams in afterwards. */
void load_world_near(int distance_sq)
{
	int slot, missing;
	do {
		missing = 0;
		for (slot = 0; slot < chunk_slot_count; ++slot) {
			const WorldChunk *chunk = chunk_slots[slot];
			if (chunk->valid && !chunk->mesh_ready && chunk_distance_sq(chunk) <= distance_sq) missing = 1;
		}
	} while (missing && process_world_jobs(4000));
}

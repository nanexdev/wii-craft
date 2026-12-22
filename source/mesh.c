#include <malloc.h>
#include <stdint.h>
#include "mesh.h"
#include "effects.h"
#include "blockdata.h"
#include "farming.h"
#include "caves.h"
#include "mem2.h"
#include "blocks.h"
#include "chunks.h"
#include "lighting.h"
#include "state.h"
#include "terrain.h"
#include "world.h"
#include "world_edit.h"
#include "worldgen.h"
#include "sd_assets.h"

void vertex(f32 x, f32 y, f32 z, GXColor color)
{
	GX_Position3f32(x, y, z);
	GX_Color4u8(color.r, color.g, color.b, color.a);
}

#define CROP_QUADS 8u /* four planes, each in both windings */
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

/* Attribute order is position, colour, tint, texcoord. */
static void textured_vertex(u8 x, u8 y, u8 z, GXColor light, f32 u, f32 v)
{
	u8 *at;
	if (!list_vertex()) return;
	at = list_at;
	if (emit_tint_vertices) {
		put16(at, (u16)(x * 128));
		put16(at + 2, (u16)(y * 128));
		put16(at + 4, (u16)(z * 128));
		at += 6;
	} else {
		at[0] = x;
		at[1] = y;
		at[2] = z;
		at += 3;
	}
	list_at = put_attributes(at, light, u, v);
}

/* Water uses 16-bit positions in 1/16 block units so surface heights can be fractional. */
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
	if (!sd_asset_open_tpl(&achievement_texture_tpl, "achievement.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&item_texture_tpl, "items.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&legacy_ui_texture_tpl, "legacy_ui.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&container_texture_tpl, "container_ui.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&skin_texture_tpl, "skin.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&xp_orb_texture_tpl, "xp_orb.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&particle_texture_tpl, "particles.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&fire_texture_tpl, "fire_strip.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&explosion_texture_tpl, "explosion.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&shadow_texture_tpl, "shadow.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&underwater_texture_tpl, "underwater.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&glint_texture_tpl, "glint.tpl", NULL)) return 0;
	if (!sd_asset_open_tpl(&book_texture_tpl, "book.tpl", NULL)) return 0;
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
	if (TPL_GetTexture(&achievement_texture_tpl, 0, &achievement_texture) < 0) return 0;
	if (TPL_GetTexture(&item_texture_tpl, 0, &item_atlas_texture) < 0) return 0;
		if (TPL_GetTexture(&legacy_ui_texture_tpl, 0, &legacy_ui_texture) < 0) return 0;
	if (TPL_GetTexture(&container_texture_tpl, 0, &container_texture) < 0) return 0;
	if (TPL_GetTexture(&skin_texture_tpl, 0, &skin_texture) < 0) return 0;
	if (TPL_GetTexture(&xp_orb_texture_tpl, 0, &xp_orb_texture) < 0) return 0;
	if (TPL_GetTexture(&particle_texture_tpl, 0, &particle_texture) < 0) return 0;
	if (TPL_GetTexture(&fire_texture_tpl, 0, &fire_texture) < 0) return 0;
	if (TPL_GetTexture(&explosion_texture_tpl, 0, &explosion_texture) < 0) return 0;
	if (TPL_GetTexture(&shadow_texture_tpl, 0, &shadow_texture) < 0) return 0;
	if (TPL_GetTexture(&underwater_texture_tpl, 0, &underwater_texture) < 0) return 0;
	if (TPL_GetTexture(&glint_texture_tpl, 0, &glint_texture) < 0) return 0;
	if (TPL_GetTexture(&book_texture_tpl, 0, &book_texture) < 0) return 0;
	GX_InitTexObjFilterMode(&book_texture, GX_NEAR, GX_NEAR);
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
	GX_InitTexObjWrapMode(&fire_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&particle_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&particle_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&destroy_stages_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&destroy_stages_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&hud_icons_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&hud_icons_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&hud_widgets_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&hud_widgets_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&achievement_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&achievement_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&item_atlas_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&item_atlas_texture, GX_CLAMP, GX_CLAMP);
	GX_InitTexObjFilterMode(&container_texture, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&container_texture, GX_CLAMP, GX_CLAMP);
		GX_InitTexObjFilterMode(&legacy_ui_texture, GX_NEAR, GX_NEAR);
		GX_InitTexObjWrapMode(&legacy_ui_texture, GX_CLAMP, GX_CLAMP);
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

static void init_mesh_tables(void)
{
	int block, count, sum, tile, edge;
	for (block = 0; block < 256; ++block) mesh_opaque[block] = (u8)is_opaque(cell_block(block));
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
	frustum->tan_v = tanf(view_fov * PI / 360.0f);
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

/* Faces per layer and cell, plus the cells that have geometry, for the slice being built. Filled by build_slice_masks. */
static u8 slice_layer_faces[LAYER_COUNT][CHUNK_HEIGHT][CHUNK_SIZE];

/* Bit per layer for each cell with geometry, so emit_slice_faces can skip cells outside the layer it is emitting. */
static u16 slice_cell_layers[CHUNK_HEIGHT][CHUNK_SIZE];

static u16 slice_cells[CHUNK_HEIGHT * CHUNK_SIZE];

static u32 slice_cell_count;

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

static u32 opaque_row(const u8 *blocks)
{
	const u32 *w = (const u32 *)blocks;
	u32 first = w[0], bits = 0;
	int z;
	/* most rows hold one kind of block, which one compare of words settles */
	if (first == w[1] && first == w[2] && first == w[3] && first == ((first << 8) | (first >> 24))) return mesh_opaque[first & 255u] ? 0xFFFFu : 0;
	for (z = CHUNK_SIZE - 1; z >= 0; --z) bits = (bits << 1) | mesh_opaque[blocks[z]];
	return bits;
}

static void fill_slice_rows(const WorldChunk *chunk, int local_x)
{
	int dx, y, z;
	for (dx = 0; dx < 3; ++dx) {
		int x = local_x + dx - 1;
		const WorldChunk *from = x < 0 ? slice_edge[0] : x >= CHUNK_SIZE ? slice_edge[1] : chunk;
		if (!from) {
			memset(slice_opaque_rows[dx], 0, sizeof(slice_opaque_rows[dx]));
			continue;
		}
		for (y = 0; y < CHUNK_HEIGHT; ++y) slice_opaque_rows[dx][y] = (u16)opaque_row(from->blocks[x & (CHUNK_SIZE - 1)][y]);
	}
	for (y = 0; y < CHUNK_HEIGHT; ++y) {
		const u8 *row = chunk->blocks[local_x][y];
		const u32 *w = (const u32 *)row;
		u32 solid = slice_opaque_rows[1][y];
		if (solid != 0xFFFFu && (w[0] | w[1] | w[2] | w[3]))
			for (z = 0; z < CHUNK_SIZE; ++z) if (row[z] != BLOCK_AIR) solid |= 1u << z;
		slice_solid_rows[y] = (u16)solid;
		slice_row_ends[y] = (u8)((slice_edge[2] ? mesh_opaque[slice_edge[2]->blocks[local_x][y][CHUNK_SIZE - 1]] : 0) | (slice_edge[3] ? mesh_opaque[slice_edge[3]->blocks[local_x][y][0]] << 1 : 0));
	}
}

/* Cells of a row that can have geometry: not air, and not an opaque cube with opaque blocks on all six sides. */
static u32 slice_open_cells(int y)
{
	u32 own = slice_opaque_rows[1][y], buried;
	if (!slice_solid_rows[y]) return 0;
	if (y == 0 || y == CHUNK_HEIGHT - 1) return slice_solid_rows[y];
	buried = own & slice_opaque_rows[0][y] & slice_opaque_rows[2][y] & slice_opaque_rows[1][y - 1] & slice_opaque_rows[1][y + 1]
		& ((own << 1) | (slice_row_ends[y] & 1u)) & ((own >> 1) | ((u32)(slice_row_ends[y] >> 1) << (CHUNK_SIZE - 1)));
	return slice_solid_rows[y] & ~buried;
}

static void build_slice_masks(const WorldChunk *chunk, int local_x, u32 quads[MESH_PASS_COUNT])
{
	int y, local_z, face, layer;
	int interior_x = local_x > 0 && local_x < CHUNK_SIZE - 1;
	if (!mesh_tables_ready) init_mesh_tables();
	slice_edge[0] = find_chunk(chunk->chunk_x - 1, chunk->chunk_z);
	slice_edge[1] = find_chunk(chunk->chunk_x + 1, chunk->chunk_z);
	slice_edge[2] = find_chunk(chunk->chunk_x, chunk->chunk_z - 1);
	slice_edge[3] = find_chunk(chunk->chunk_x, chunk->chunk_z + 1);
	memset(quads, 0, MESH_PASS_COUNT * sizeof(u32));
	slice_cell_count = 0;
	fill_slice_rows(chunk, local_x);
	for (y = CHUNK_HEIGHT - 1; y >= 0; --y) { /* top down: the surface draws first, so early Z rejects what lies under it when looking down */
		u32 cells = slice_open_cells(y);
		while (cells) {
			local_z = __builtin_ctz(cells);
			cells &= cells - 1;
			int block = chunk_block(chunk, local_x, y, local_z);
			int band = y / CAVE_BAND_HEIGHT;
			const BlockDef *def;
			u8 faces[LAYER_COUNT];
			u16 touched = 0;
			if (block == BLOCK_AIR) continue;
			if (block == BLOCK_FIRE) {
				/* fire is drawn on its own each frame, animated, so it takes no part in the mesh */
				fire_register(chunk->chunk_x * CHUNK_SIZE + local_x, y, chunk->chunk_z * CHUNK_SIZE + local_z);
				continue;
			}
			if (block == BLOCK_SIGN_STANDING || block == BLOCK_SIGN_WALL) continue; /* signs and their text are drawn each frame */
			def = block_def(block);
			if (def->model_count) {
				/* model boxes: six quads per box, all in the wall layer. Fence rails depend on neighbours, so count them as the emitter will. */
				ModelBox boxes[FENCE_MAX_BOXES];
				int world_x = chunk->chunk_x * CHUNK_SIZE + local_x, world_z = chunk->chunk_z * CHUNK_SIZE + local_z;
				int model_layer = def->layer == LAYER_BLEND ? LAYER_BLEND : LAYER_WALL;
				quads[mesh_pass(model_layer, 0, band)] += (def->flags & BF_TORCH) ? TORCH_QUADS : (def->flags & BF_CROP) ? CROP_QUADS : 6u * (u32)model_boxes(block, model_links(block, world_x, y, world_z), boxes);
				slice_cell_layers[y][local_z] = (u16)(1u << model_layer);
				slice_cells[slice_cell_count++] = (u16)(y * CHUNK_SIZE + local_z);
				continue;
			}
			if (def->flags & (BF_CROSS | BF_WALL | BF_PARTIAL | BF_FLAT)) {
				/* plants are two crossed quads, wall sprites one, snow layers five, lily pads two (both windings), each in its own layer */
				int count = (def->flags & BF_CROSS) ? 2 : (def->flags & BF_WALL) ? 1 : (def->flags & BF_PARTIAL) ? 5 : 2;
				quads[mesh_pass(def->layer, 0, band)] += (u32)count;
				slice_cell_layers[y][local_z] = (u16)(1u << def->layer);
				slice_cells[slice_cell_count++] = (u16)(y * CHUNK_SIZE + local_z);
				continue;
			}
			{
				static const int face_stride[6] = { CHUNK_SIZE, -CHUNK_SIZE, 1, -1, -CHUNK_HEIGHT * CHUNK_SIZE, CHUNK_HEIGHT * CHUNK_SIZE };
				const u8 *at = (interior_x && local_z > 0 && local_z < CHUNK_SIZE - 1 && y > 0 && y < CHUNK_HEIGHT - 1) ? &chunk->blocks[local_x][y][local_z] : NULL;
				for (face = 0; face < 6; ++face) {
					u32 layers;
					if (at && mesh_opaque[at[face_stride[face]]]) continue; /* an opaque neighbour hides the face */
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
				while (layers) {
					layer = __builtin_ctz(layers);
					layers &= (u16)(layers - 1);
					slice_layer_faces[layer][y][local_z] = faces[layer];
				}
				slice_cell_layers[y][local_z] = touched;
				slice_cells[slice_cell_count++] = (u16)(y * CHUNK_SIZE + local_z);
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

/* Remembers a fire block so that draw_fires can find it. A cell already known is not added twice. */
void fire_register(int x, int y, int z)
{
	int i;
	for (i = 0; i < fire_cell_count; ++i)
		if (fire_cells[i][0] == x && fire_cells[i][1] == y && fire_cells[i][2] == z) return;
	if (fire_cell_count >= FIRE_MAX) return;
	fire_cells[fire_cell_count][0] = x;
	fire_cells[fire_cell_count][1] = y;
	fire_cells[fire_cell_count][2] = z;
	++fire_cell_count;
}

/* Two crossed quads for flowers and tall grass. Culling is off, so both sides show. */
static void emit_cross(int x, int y, int z, int tile, const AtlasGrid *grid, GXColor light, int wide)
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
			int px = x + cross[quad][i][0], py = y + cross[quad][i][1], pz = z + cross[quad][i][2];
			if (wide) water_vertex((f32)px, (f32)py, (f32)pz, light, u, v);
			else textured_vertex((u8)px, (u8)py, (u8)pz, light, u, v);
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

/* Reads the light once per slice build, so smooth lighting never looks up chunks per vertex. Only rows that touch geometry are filled. */
static void fill_slice_light_cache(const WorldChunk *chunk, int local_x)
{
	int dx, dz, y, z, lo = mesh_range_lo - 1, hi = mesh_range_hi + 1;
	if (!mesh_tables_ready) init_mesh_tables();
	fill_shade_light();
	if (!slice_cell_count) return;
	for (dx = 0; dx < 3; ++dx)
		for (dz = -1; dz <= 1; ++dz) {
			int world_x = chunk->chunk_x * CHUNK_SIZE + local_x + dx - 1;
			const WorldChunk *column = find_chunk(chunk_coordinate(world_x), chunk->chunk_z + dz);
			int z0 = dz < 0 ? CHUNK_SIZE - 1 : 0, z1 = dz > 0 ? 1 : CHUNK_SIZE, lx = world_x & (CHUNK_SIZE - 1);
			for (y = lo; y <= hi; ++y) {
				u16 *cells = &slice_light[dx * LIGHT_PLANE + (y + 1) * LIGHT_ROW + 1 + dz * CHUNK_SIZE];
				if (y < 0 || y >= CHUNK_HEIGHT || !column) {
					u16 fill = (u16)(LIGHT_ONE + (y >= CHUNK_HEIGHT ? 15 : 0));
					for (z = z0; z < z1; ++z) cells[z] = fill;
				} else {
					const u8 *light = column->light[lx][y], *blocks = column->blocks[lx][y];
					for (z = z0; z < z1; ++z) cells[z] = (u16)((light[z] >> 4) + ((light[z] & 15u) << 6) + LIGHT_ONE + ((u32)mesh_opaque[blocks[z]] << 15));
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
	const WorldChunk *column = find_chunk(chunk_coordinate(world_x), chunk_coordinate(world_z));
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
	int sums[CHUNK_SIZE + 2 * TINT_RADIUS][TINT_KIND_COUNT][3];
	const WorldChunk *neighbours[3][3];
	int base_x = chunk->chunk_x * CHUNK_SIZE + local_x, base_z = chunk->chunk_z * CHUNK_SIZE - TINT_RADIUS;
	int dx, dz, z, kind, c, nx, nz;
	for (nx = 0; nx < 3; ++nx)
		for (nz = 0; nz < 3; ++nz)
			neighbours[nx][nz] = find_chunk(chunk->chunk_x + nx - 1, chunk->chunk_z + nz - 1);
	for (dz = 0; dz < CHUNK_SIZE + 2 * TINT_RADIUS; ++dz) {
		for (kind = 0; kind < TINT_KIND_COUNT; ++kind)
			for (c = 0; c < 3; ++c) sums[dz][kind][c] = 0;
		for (dx = -TINT_RADIUS; dx <= TINT_RADIUS; ++dx) {
			int world_x = base_x + dx, world_z = base_z + dz;
			const WorldChunk *column = neighbours[chunk_coordinate(world_x) - chunk->chunk_x + 1][chunk_coordinate(world_z) - chunk->chunk_z + 1];
			int biome;
			if (!column) {
				column = chunk;
				world_x = clamp_int(world_x, chunk->chunk_x * CHUNK_SIZE, (chunk->chunk_x + 1) * CHUNK_SIZE - 1);
				world_z = clamp_int(world_z, chunk->chunk_z * CHUNK_SIZE, (chunk->chunk_z + 1) * CHUNK_SIZE - 1);
			}
			biome = column->biome[world_x - column->chunk_x * CHUNK_SIZE][world_z - column->chunk_z * CHUNK_SIZE];
			for (kind = 0; kind < TINT_KIND_COUNT; ++kind) {
				u32 colour = biome_tint(biome, kind);
				sums[dz][kind][0] += (colour >> 16) & 0xFF;
				sums[dz][kind][1] += (colour >> 8) & 0xFF;
				sums[dz][kind][2] += colour & 0xFF;
			}
		}
	}
	for (z = 0; z < CHUNK_SIZE; ++z)
		for (kind = 0; kind < TINT_KIND_COUNT; ++kind)
			for (c = 0; c < 3; ++c) {
				int total = 0;
				for (dz = z; dz <= z + 2 * TINT_RADIUS; ++dz) total += sums[dz][kind][c];
				slice_tint[z][kind][c] = (u8)((total + TINT_SAMPLES / 2) / TINT_SAMPLES);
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
		}
	}
}

/* Vertex colour by [face][sky level], block light left at 0 in the low byte. Follows the brightness setting, so it is refilled per slice. */
static u32 shade_light[6][16];

static void fill_shade_light(void)
{
	int face, level;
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

/* Vanilla torch, renderTorchAtAngle: four planes through the stick (only the two centre texel columns hold colour), a 2x2 texel cap at 10/16 and a foot quad. Every quad goes out in both windings because the layer culls. */
static void torch_quad(const f32 p[4][3], const f32 uv[4][2], GXColor light)
{
	int i;
	for (i = 0; i < 4; ++i) water_vertex(p[i][0], p[i][1], p[i][2], light, atlas_u(TORCH_TILE, uv[i][0], &block_grid), atlas_v(TORCH_TILE, uv[i][1], &block_grid));
	for (i = 3; i >= 0; --i) water_vertex(p[i][0], p[i][1], p[i][2], light, atlas_u(TORCH_TILE, uv[i][0], &block_grid), atlas_v(TORCH_TILE, uv[i][1], &block_grid));
}

static void crop_quad(const f32 p[4][3], const f32 uv[4][2], int tile, GXColor light)
{
	int i;
	for (i = 0; i < 4; ++i) water_vertex(p[i][0], p[i][1], p[i][2], light, atlas_u(tile, uv[i][0], &block_grid), atlas_v(tile, uv[i][1], &block_grid));
	for (i = 3; i >= 0; --i) water_vertex(p[i][0], p[i][1], p[i][2], light, atlas_u(tile, uv[i][0], &block_grid), atlas_v(tile, uv[i][1], &block_grid));
}

/* Wall torches start 0.1 off the cell centre, 0.2 up, and their foot leans 0.4 into the wall. */
static void emit_torch(int block, f32 x, f32 y, f32 z, GXColor light)
{
	static const f32 plane_uv[4][2] = { {0, 0}, {0, 1}, {1, 1}, {1, 0} };
	const f32 h = 0.0625f;
	int side = is_wall_sprite(block) ? wall_side(block) : -1;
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
			torch_quad(p, uv, light);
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
		torch_quad(p, uv, light);
	}
	{
		const f32 cx[4] = { h, h, -h, -h }, cz[4] = { -h, h, h, -h };
		const f32 cu[4] = { 9, 9, 7, 7 }, cv[4] = { 13, 15, 15, 13 };
		for (i = 0; i < 4; ++i) {
			p[i][0] = bx + lx + cx[i]; p[i][1] = by; p[i][2] = bz + lz + cz[i];
			uv[i][0] = cu[i] / 16.0f; uv[i][1] = cv[i] / 16.0f;
		}
		torch_quad(p, uv, light);
	}
}

/* Crops, as renderBlockCropsImpl: two pairs of planes a quarter in from the cell edges, drawn a sixteenth low, tile from the growth age. A stem is instead two crossed planes, its pairs doubled onto the diagonals. */
static void emit_crop(int block, int wx, int wy, int wz, f32 x, f32 y, f32 z, GXColor light)
{
	static const f32 plane_uv[4][2] = { {0, 0}, {0, 1}, {1, 1}, {1, 0} };
	static const f32 at[4] = { 0.25f, 0.75f, 0.25f, 0.75f };
	int tile = crop_tile(block, bdata_get(wx, wy, wz)), k, i;
	f32 p[4][3], uv[4][2];
	y -= 0.0625f;
	for (k = 0; k < 4; ++k) {
		for (i = 0; i < 4; ++i) {
			int foot = (i == 1 || i == 2), far = (i >= 2);
			f32 along = far ? 1.0f : 0.0f;
			if (block == BLOCK_PUMPKIN_STEM || block == BLOCK_MELON_STEM) { p[i][0] = x + along; p[i][2] = z + ((k & 1) ? 1.0f - along : along); }
			else if (k < 2) { p[i][0] = x + at[k]; p[i][2] = z + along; }
			else { p[i][0] = x + along; p[i][2] = z + at[k]; }
			p[i][1] = foot ? y : y + 1.0f;
			uv[i][0] = plane_uv[i][0]; uv[i][1] = plane_uv[i][1];
		}
		crop_quad(p, uv, tile, light);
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
static void emit_wall_sprite(int block, f32 x, f32 y, f32 z, GXColor light)
{
	int side = wall_side(block);
	f32 nx = (f32)wall_dx[side], nz = (f32)wall_dz[side];
	f32 reach = 0.4375f; /* distance of the plate from the cell centre, towards the wall */
	int tile = sprite_tile(block);
	const AtlasGrid *grid = is_tinted_layer(sprite_layer(block)) ? &tint_grid : &block_grid;
	wall_quad(x, y, z, 0.5f + reach * nx, 0.5f + reach * nz, -nz, nx, 0.5f, 0.0f, 1.0f, tile, grid, light);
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

/*
 * Quads of one face direction of a cube layer, one per cell. Quads are never merged: a long quad beside short ones leaves
 * T-junctions, whose edges the GPU rounds apart, and the background flashes through the pinholes. One size of quad shares every corner exactly.
 */
static void emit_cube_faces(const WorldChunk *chunk, int local_x, int layer, int face, u32 first, u32 count)
{
	const u8 (*const corners)[3] = box_face_corners[face];
	const u8 (*const texcoords)[2] = box_face_tc[face];
	const u32 (*const tile_uv)[4] = atlas_edge_uv[is_tinted_layer(layer)];
	const int tinted = is_tinted_layer(layer);
	u32 n, uv_edge[4];
	u8 *at = list_at;
	int i;
	for (i = 0; i < 4; ++i) uv_edge[i] = texcoords[i][0] * 2u + texcoords[i][1];
	for (n = first; n < first + count; ++n) {
		int y = slice_cells[n] / CHUNK_SIZE, local_z = slice_cells[n] % CHUNK_SIZE, block;
		const u32 *uv;
		const u16 *cell;
		if (!(slice_cell_layers[y][local_z] & (1u << layer)) || !(slice_layer_faces[layer][y][local_z] & (1u << face))) continue;
		block = chunk_block(chunk, local_x, y, local_z);
		if (!plain_cube(block)) continue; /* changed since the masks were built */
		if (list_end - at < 4 * VERTEX_MAX_BYTES || list_primitive_vertices == PRIMITIVE_MAX_VERTICES) break;
		uv = tile_uv[(u16)layer_tile(block, face, layer)];
		cell = light_cell(y, local_z);
		if (!tinted) {
			for (i = 0; i < 4; ++i) {
				at[0] = (u8)(local_x + corners[i][0]);
				at[1] = (u8)(y + corners[i][1]);
				at[2] = (u8)(local_z + corners[i][2]);
				put32(at + 3, corner_light(cell, face, i));
				put32(at + 7, uv[uv_edge[i]]);
				at += TEXTURED_VERTEX_BYTES;
			}
		} else {
			const u8 *tint = slice_tint[local_z][tint_kind(block)];
			int x = local_x * 128, z = local_z * 128;
			/* the tinted side of grass lies a hair in front of the dirt it covers */
			if (block == BLOCK_GRASS && layer == LAYER_TINT) {
				x += neighbour_offsets[face][0];
				z += neighbour_offsets[face][2];
			}
			for (i = 0; i < 4; ++i) {
				put16(at, (u16)(x + corners[i][0] * 128));
				put16(at + 2, (u16)((y + corners[i][1]) * 128));
				put16(at + 4, (u16)(z + corners[i][2] * 128));
				put32(at + 6, corner_light(cell, face, i));
				at[10] = tint[0];
				at[11] = tint[1];
				at[12] = tint[2];
				put32(at + 13, uv[uv_edge[i]]);
				at += TEXTURED_VERTEX_BYTES + 3 + TINT_VERTEX_BYTES;
			}
		}
		list_primitive_vertices += 4;
		emitted_vertices += 4;
	}
	list_at = at;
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
		emit_cube_faces(chunk, local_x, layer, group_face(group), first, count);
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
				emit_torch(block, (f32)local_x, (f32)y, (f32)local_z, light_color_at(base_x + local_x, y, base_z + local_z));
			} else if (layer == LAYER_WALL && (block_def(block)->flags & BF_CROP)) {
				emit_crop(block, base_x + local_x, y, base_z + local_z, (f32)local_x, (f32)y, (f32)local_z, light_color_at(base_x + local_x, y, base_z + local_z));
			} else if (layer == LAYER_WALL || layer == LAYER_BLEND) {
				ModelBox boxes[FENCE_MAX_BOXES];
				int box, count = model_boxes(block, model_links(block, base_x + local_x, y, base_z + local_z), boxes);
				for (box = 0; box < count; ++box) {
					const ModelBox *model = &boxes[box];
					f32 lo[3], hi[3];
					model_bounds(block, model, lo, hi);
					for (face = 0; face < 6; ++face) {
						int tile = model_face_tile(model, face);
						f32 st[4];
						/* no faces between two blocks of glass of one colour */
						if ((block_def(block)->flags & BF_CLEAR) && block_at(base_x + local_x + neighbour_offsets[face][0], y + neighbour_offsets[face][1], base_z + local_z + neighbour_offsets[face][2]) == block) continue;
						int turned = model->rot && face == 0;
						if (turned) {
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
								int vx = faces[face][i][2], vz = !faces[face][i][0];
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
							f32 pz = (f32)local_z + (faces[face][i][2] ? hi[2] : lo[2]);
							water_vertex(px, py, pz, smooth_face_light(y, local_z, face, i), atlas_u(tile, s, &block_grid), atlas_v(tile, t, &block_grid));
						}
					}
				}
			}
			continue;
		}
		if (is_cross(block)) {
			if (sprite_layer(block) == layer)
				emit_cross(local_x, y, local_z, sprite_tile(block), is_tinted_layer(layer) ? &tint_grid : &block_grid, light_color_at(base_x + local_x, y, base_z + local_z), is_wide_layer(layer));
			continue;
		}
		if (is_wall_sprite(block)) {
			if (sprite_layer(block) == layer)
				emit_wall_sprite(block, (f32)local_x, (f32)y, (f32)local_z, light_color_at(base_x + local_x, y, base_z + local_z));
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
			/* cubes of the other layers go through emit_cube_faces */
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
 * spent, goes to MEM2 as before. Only a block of the C heap is counted, which is a pointer below the MEM2 range.
 */
#define MESH_MEM1_BUDGET (3u * 1024u * 1024u)
#define MESH_MEM1_RANGE 32.0f /* blocks from the player to the chunk centre */
static u32 mesh_mem1_bytes;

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

/* MEM2 first; if it is full the list lands in the C heap, and is counted so that freeing it balances. */
static void *mesh_alloc_plain(u32 size)
{
	void *memory = mem2_alloc(size);
	if (!memory) {
		memory = memalign(32, size);
		if (memory) mesh_mem1_bytes += (u32)malloc_usable_size(memory);
	}
	return memory;
}

static void *mesh_alloc_near(u32 size, const WorldChunk *chunk)
{
	void *memory = NULL;
	f32 dx = (f32)(chunk->chunk_x * CHUNK_SIZE + CHUNK_SIZE / 2) - player_x, dz = (f32)(chunk->chunk_z * CHUNK_SIZE + CHUNK_SIZE / 2) - player_z;
	if (dx * dx + dz * dz < MESH_MEM1_RANGE * MESH_MEM1_RANGE && mesh_mem1_bytes + size <= MESH_MEM1_BUDGET) {
		memory = memalign(32, size);
		if (memory) mesh_mem1_bytes += (u32)malloc_usable_size(memory);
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
	if (mesh_arena_slices[chunk - world_chunks][list] & (1u << slice)) {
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
	if (chunk->arena_descends != descends && mesh_list_slices[chunk - world_chunks][WATER_LIST]) chunk->arena_stale |= 1u << WATER_LIST;
	chunk->arena_descends = descends;
}

/*
 * Copies the slices of the next changed list into one block, so a band of the whole chunk, and all the bands in view that follow one
 * another, draw as one display list. One list per call keeps the step short.
 */
static void assemble_cube_arena(WorldChunk *chunk)
{
	const int slot = (int)(chunk - world_chunks);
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
	const int slot = (int)(mesh_chunk - world_chunks);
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
	memset(mesh_list_slices[chunk - world_chunks], 0, sizeof(mesh_list_slices[0]));
	memset(mesh_arena_slices[chunk - world_chunks], 0, sizeof(mesh_arena_slices[0]));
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
		int layer = pass_layer(mesh_step), group = pass_group(mesh_step);
		u32 first, count;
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
		if (mesh_quads[mesh_step]) {
			++mesh_step;
			return 1;
		}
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
		"MESH LAVA FLOW", "MESH WATER", "MESH WALL", "MESH VINE", "MESH BLEND"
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
	for (slot = 0; slot < CHUNK_SLOT_COUNT; ++slot) {
		const WorldChunk *chunk = &world_chunks[slot];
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
	for (slot = 0; slot < CHUNK_SLOT_COUNT; ++slot) {
		WorldChunk *chunk = &world_chunks[slot];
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
	promote_seam_dirty(start, !budget_us);
	for (;;) {
		WorldChunk *next = NULL;
		WorldJob job = JOB_NONE;
		int best = 0, slot;
		u64 step_start, step_ticks;
		u32 step_us;
		const char *step_name;
		if (mesh_chunk) {
			next = mesh_chunk;
			job = JOB_MESH;
		} else if (current && chunk_next_job(current) == current_job) {
			/* Stay on the chunk and stage until it finishes; scanning every slot per step costs more than the steps. */
			next = current;
			job = current_job;
		}
		if (!next) for (slot = 0; slot < CHUNK_SLOT_COUNT; ++slot) {
			WorldChunk *chunk = &world_chunks[slot];
			WorldJob pending = chunk_next_job(chunk);
			int distance;
			if (pending == JOB_NONE) continue;
			distance = chunk_distance_sq(chunk);
			if (chunk_job_precedes(chunk, distance, next, best)) {
				next = chunk;
				best = distance;
				job = pending;
			}
		}
		if (!next) {
			if (!budget_us && promote_seam_dirty(gettime(), 1)) continue;
			return did_work;
		}
		if (did_work && !world_job_fits(start, budget_us, job_cost_us[job])) return did_work;
		step_start = gettime();
		step_name = world_job_name(job);
		int remeshing = job == JOB_MESH && next->mesh_ready;
		if (job == JOB_PREFETCH) {
			/* One part of a cold node column per step keeps each budget check short. */
			if (!terrain_prefetch_step(next->chunk_x, next->chunk_z)) next->columns_ready = 1;
		} else if (job == JOB_TERRAIN) {
			generate_chunk_terrain(next);
		} else if (job == JOB_CARVE) {
			generate_chunk_carve(next);
		} else if (job == JOB_DECORATE) {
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
			if (!build_slice_step()) {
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
		for (slot = 0; slot < CHUNK_SLOT_COUNT; ++slot) {
			const WorldChunk *chunk = &world_chunks[slot];
			if (chunk->valid && !chunk->mesh_ready && chunk_distance_sq(chunk) <= distance_sq) missing = 1;
		}
	} while (missing && process_world_jobs(4000));
}

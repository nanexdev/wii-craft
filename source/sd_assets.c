#include "sd_assets.h"
#include "mem2.h"
#include <stdio.h>
#include <string.h>
#include <ogc/system.h>

#define SD_TEXTURE_DIR "sd:/wii-blocks/textures/"

/* Textures the world draws every frame are kept in MEM1, whose lower latency helps the GX texture cache refills; menu art and the rest go to MEM2. MEM1 is used only while at least MEM1_RESERVE bytes of its heap stay free for everything else. */
#define MEM1_RESERVE (3u * 1024u * 1024u)

static int texture_is_hot(const char *name)
{
	static const char *const hot[] = { "block_tiles.tpl", "tint_tiles.tpl", "water_strip.tpl", "lava_strip.tpl", "items.tpl", "sky_sprites.tpl", "hud_icons.tpl", "hud_widgets.tpl", "font.tpl", "destroy_stages.tpl", "cloud_tile.tpl", "xp_orb.tpl", "particles.tpl", "fire_strip.tpl", "explosion.tpl", "shadow.tpl", "underwater.tpl" };
	size_t i;
	if (!strncmp(name, "mob_", 4)) return 1;
	for (i = 0; i < sizeof hot / sizeof hot[0]; ++i) {
		if (!strcmp(name, hot[i])) return 1;
	}
	return 0;
}

/* GX reads texture data in 32-byte units, so the buffer is aligned. A hot texture takes MEM1 when there is room, anything else MEM2 first. */
static void *read_file_aligned(const char *path, size_t *size, int hot)
{
	FILE *file = fopen(path, "rb");
	long length;
	void *data;
	if (!file) return NULL;
	if (fseek(file, 0, SEEK_END) != 0 || (length = ftell(file)) <= 0 || fseek(file, 0, SEEK_SET) != 0) {
		fclose(file);
		return NULL;
	}
	data = NULL;
	if (hot && (u32)length + MEM1_RESERVE < SYS_GetArena1Size()) data = memalign(32, (size_t)length);
	if (!data) data = mem2_alloc((size_t)length);
	if (!data) data = memalign(32, (size_t)length);
	if (!data || fread(data, 1, (size_t)length, file) != (size_t)length) {
		mem2_free(data);
		fclose(file);
		return NULL;
	}
	fclose(file);
	DCFlushRange(data, (size_t)length);
	*size = (size_t)length;
	return data;
}

int sd_asset_open_tpl(TPLFile *tpl, const char *name, void **data)
{
	char path[128];
	size_t size = 0;
	void *buffer;
	snprintf(path, sizeof path, SD_TEXTURE_DIR "%s", name);
	buffer = read_file_aligned(path, &size, texture_is_hot(name));
	if (!buffer) return 0;
	if (TPL_OpenTPLFromMemory(tpl, buffer, size) < 0) {
		mem2_free(buffer);
		return 0;
	}
	if (data) *data = buffer;
	GX_InvalidateTexAll(); /* the memory may have held another texture that the GPU still has cached */
	return 1;
}

GXTexObj *sd_late_texture(LateTexture *late, u8 filter)
{
	if (!late->state) {
		late->state = 2;
		if (sd_asset_open_tpl(&late->tpl, late->name, NULL) && TPL_GetTexture(&late->tpl, 0, &late->tex) >= 0) {
			GX_InitTexObjFilterMode(&late->tex, filter, filter);
			GX_InitTexObjWrapMode(&late->tex, GX_CLAMP, GX_CLAMP);
			late->state = 1;
		}
	}
	return late->state == 1 ? &late->tex : NULL;
}

#pragma once
#include "common.h"

/* Reads sd:/wii-blocks/textures/NAME into MEM2 and opens it as a TPL; *data receives the buffer when given. */
int sd_asset_open_tpl(TPLFile *tpl, const char *name, void **data);

/* A texture few sessions ever show: read from the card when it is first asked for, and kept from then on. */
typedef struct {
	const char *name;
	TPLFile tpl;
	GXTexObj tex;
	u8 state; /* 0 not asked for yet, 1 here, 2 cannot be read */
} LateTexture;
/* NULL when it cannot be read: draw nothing then. */
GXTexObj *sd_late_texture(LateTexture *late, u8 filter);

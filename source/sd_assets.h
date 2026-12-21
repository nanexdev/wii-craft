#pragma once
#include "common.h"

/* Reads sd:/wii-blocks/textures/NAME into MEM2 and opens it as a TPL; *data receives the buffer when given. */
int sd_asset_open_tpl(TPLFile *tpl, const char *name, void **data);

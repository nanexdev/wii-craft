#pragma once
#include "common.h"

#define SIGN_MAX 64
#define SIGN_LINES 4
#define SIGN_LINE_CHARS 15
#define SIGN_LINE_WIDTH 90 /* font pixels, as TileEntitySign's line limit on the board */

int signs_load_textures(void);
void signs_reset(void);
/* A sign was just put at the cell: it gets an empty text and the editor opens. */
void sign_placed(int x, int y, int z);
void sign_removed(int x, int y, int z);
/* The four lines of the sign being edited, or NULL. */
char (*sign_editing(void))[SIGN_LINE_CHARS + 1];
void sign_edit_close(void);
void sign_editor_input(const InputState *in);
void signs_draw(void);
u8 *signs_pack(u32 *bytes);
void signs_unpack(const u8 *data, u32 bytes);

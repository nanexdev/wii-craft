#pragma once
#include "common.h"

/* The vanilla box unwrap, shared by the entity models. Corner bits of a box are x = 1, y = 2, z = 4. */
extern const u8 model_box_corners[6][4];
void model_box_uv(f32 u, f32 v, f32 w, f32 h, f32 d, int face, f32 tex_w, f32 tex_h, f32 uv[4][2]);

#pragma once
#include "common.h"

extern u8 chunk_drawable[CHUNK_SLOT_COUNT];
void render_world(void);
void mark_gpu_pass(int pass);
void draw_target_outline(void);
void draw_break_overlay(void);
void draw_entities(void);
void draw_particles(void);

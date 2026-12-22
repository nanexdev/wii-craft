#pragma once
#include "common.h"

void draw_debug_overlay(void);
void update_debug_stats(u64 frame_start, u64 update_start, u64 world_start, u64 render_start, u64 wait_start, u64 gpu_done, u64 flip_done, u64 frame_end);
void show_status(const char *message);
void begin_gui(void);
void end_gui(void);
void gui_text_centered(const char *text, f32 center_x, f32 y, GXColor color);
void add_slot(f32 x, f32 y, f32 w, f32 h, int row, int col, int kind, int action, int value, const char *label);
int menu_current_index(void);
void ensure_world_visible(void);
void draw_slot_sprites(int current);
void draw_slot_labels(int current);
void draw_list_box(const MenuSlot *list);
void draw_world_list(const MenuSlot *list);
f32 panorama_ticks(void);
void draw_panorama(void);
void draw_dirt_background(void);
void draw_world_dim(void);
void draw_death_screen_text(u32 score);
void draw_logo(void);
void draw_splash(void);
void draw_controls_panel(void);
void draw_title_footer(void);
void draw_title_timing(const char *text, u32 row);
void draw_loading_bar(f32 center_x, f32 y, f32 width, f32 fraction);
int font_text_width(const char *text);
void draw_menu_caption(const char *text, f32 x, f32 y);
/* The on-screen keyboard over a menu screen. */
void draw_menu_keyboard(f32 gui_width, f32 gui_height);
void gui_world_text_begin(void);
void gui_world_text(const char *text, const f32 origin[3], const f32 right[3], const f32 down[3]);
void gui_world_text_end(void);
void draw_hud(void);
void draw_achievement_toast(void);
void draw_inventory_screen(void);
void draw_status_message(void);
/* The achievement tree and the statistics lists, over the paused world. */
void draw_achievements_screen(void);
void draw_stats_screen(void);
/* The held map: parchment with the survey on it and the holder's place, as a fraction across and down, turned the way they look. */
void gui_map(GXTexObj *tex, f32 x, f32 y, f32 size, f32 at_x, f32 at_y, f32 heading);

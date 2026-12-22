#pragma once
#include "common.h"

extern int ui_screen ;
extern MenuSlot menu_slots[MENU_MAX_SLOTS];
extern int menu_slot_count;
extern int menu_sel_row ;
extern int menu_sel_col;
extern f32 menu_width, menu_height;
extern int world_scroll;
extern int world_selection;
extern SavedWorld saved_worlds[MAX_SAVED_WORLDS];
extern int saved_world_count;
extern WorldSettings world_settings;
extern int sd_ready;
extern int world_active;
extern const char *status_message;
extern u64 status_time;
extern GXTexObj logo_texture, widgets_texture, panorama_texture, options_texture, controls_wii_texture, controls_gc_texture;
extern int controls_tab;
void set_screen(int screen);
void save_from_game(void);
void open_pause_menu(void);
void show_death_screen(u32 score);
void show_loading_screen(const char *text, int with_progress);
void wait_for_world_chunks(const char *text); /* the loading screen, until the chunks about the player are ready */
void run_menu_frame(const InputState *in);
void present_init(void);
void present_submit(void);
void present_mark_pass(int pass); /* a token in the GPU's queue at the end of a GPU_PASS, or GPU_PASS_START before the first; read back as debug_gpu_pass_us */
void present_wait_frame(void);
void present_wait_gpu(void);
void present_show(void);
void present_frame(void);
void handle_inventory_input(const InputState *in);

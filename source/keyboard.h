#pragma once
#include "common.h"

/* The on-screen keyboard of signs and the anvil: four rows of characters with a shift, then a row of actions. */
#define KEY_COLUMNS 13
#define KEY_ROWS 4
enum { KEY_SHIFT, KEY_SPACE, KEY_DELETE, KEY_NEXT, KEY_DONE, KEY_ACTION_COUNT };
extern int key_row, key_column, key_line, key_shift;

/* Edits lines strings of stride bytes each. A line takes max_chars characters and, when max_width is not 0, that many font pixels. */
void keyboard_open(char *text, int lines, int stride, int max_chars, int max_width);
/* 1 when the player is done. */
int keyboard_input(const InputState *in);
int keyboard_lines(void);
const char *keyboard_text(int line);
char keyboard_key(int row, int column);
/* The actions of the bottom row, left to right; a single line has no next line. */
int keyboard_actions(int actions[KEY_ACTION_COUNT]);

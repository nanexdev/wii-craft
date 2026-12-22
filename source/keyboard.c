#include "keyboard.h"
#include "gui.h"
#include "input.h"
#include <string.h>

static const char rows[KEY_ROWS][KEY_COLUMNS + 1] = { "abcdefghijklm", "nopqrstuvwxyz", "1234567890.,!", "?'-+:;()/=_<>" };
static char *target;
static int line_count, line_stride, char_limit, width_limit;
int key_row, key_column, key_line, key_shift;

void keyboard_open(char *text, int lines, int stride, int max_chars, int max_width)
{
	target = text;
	line_count = lines;
	line_stride = stride;
	char_limit = max_chars;
	width_limit = max_width;
	key_row = key_column = key_line = key_shift = 0;
}

int keyboard_lines(void) { return line_count; }

const char *keyboard_text(int line) { return target + line * line_stride; }

char keyboard_key(int row, int column)
{
	char c = rows[row][column];
	return key_shift && c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

int keyboard_actions(int actions[KEY_ACTION_COUNT])
{
	int a, n = 0;
	for (a = 0; a < KEY_ACTION_COUNT; ++a)
		if (a != KEY_NEXT || line_count > 1) actions[n++] = a;
	return n;
}

static void type_char(char c)
{
	char *line = target + key_line * line_stride;
	size_t n = strlen(line);
	if (n >= (size_t)char_limit) return;
	line[n] = c;
	line[n + 1] = 0;
	if (width_limit && font_text_width(line) > width_limit) line[n] = 0;
}

static void delete_char(void)
{
	char *line = target + key_line * line_stride;
	size_t n = strlen(line);
	if (n) line[n - 1] = 0;
	else if (key_line > 0) --key_line;
}

int keyboard_input(const InputState *in)
{
	int actions[KEY_ACTION_COUNT], count = keyboard_actions(actions);
	int columns = key_row == KEY_ROWS ? count : KEY_COLUMNS, done = 0;
	/* shift: a light press of L or R on the GameCube pad, 2 or C on the Wii Remote (there A is select alone) */
	int shift = (in->pressed & (IN_TAB_PREV | IN_TAB_NEXT)) || (!input_gamecube && (in->pressed & IN_JUMP));
	if (in->pressed & (IN_UP | IN_DOWN)) {
		int was = key_row;
		key_row = (key_row + (in->pressed & IN_UP ? KEY_ROWS : 1)) % (KEY_ROWS + 1);
		/* the wide action keys keep the cursor under the same stretch of the board */
		if (key_row == KEY_ROWS && was != KEY_ROWS) key_column = key_column * count / KEY_COLUMNS;
		else if (was == KEY_ROWS && key_row != KEY_ROWS) key_column = key_column * KEY_COLUMNS / count + 1;
		columns = key_row == KEY_ROWS ? count : KEY_COLUMNS;
	}
	if (in->pressed & IN_LEFT) key_column = (key_column + columns - 1) % columns;
	if (in->pressed & IN_RIGHT) key_column = (key_column + 1) % columns;
	if (shift) key_shift = !key_shift;
	else if (in->pressed & IN_SELECT) {
		if (key_row < KEY_ROWS) type_char(keyboard_key(key_row, key_column));
		else switch (actions[key_column]) {
			case KEY_SHIFT: key_shift = !key_shift; break;
			case KEY_SPACE: type_char(' '); break;
			case KEY_DELETE: delete_char(); break;
			case KEY_NEXT: key_line = (key_line + 1) % line_count; break;
			default: done = 1; break;
		}
	}
	if (in->pressed & IN_CYCLE) delete_char();
	if (in->pressed & (IN_QUICK | IN_CLIMB_DOWN)) key_line = (key_line + 1) % line_count;
	if (in->pressed & IN_BACK) done = 1;
	return done;
}

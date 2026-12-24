#include "books.h"
#include "sound.h"
#include <stdlib.h>
#include <string.h>
#include "container.h"
#include "gui.h"
#include "items.h"
#include "keyboard.h"
#include "names.h"
#include "state.h"

#define PAGE_BYTES (BOOK_LINES * (BOOK_LINE_CHARS + 1))

typedef struct {
	u8 pages;
	char text[BOOK_PAGES][BOOK_LINES][BOOK_LINE_CHARS + 1];
} Book;

static Book *books[BOOK_MAX]; /* made as books are first opened to write in */
static int open_book, open_page, open_mode; /* open_book is the number, 0 when none is open */
static char title[BOOK_TITLE_CHARS + 1];

static Book *book_of(int number)
{
	return number > 0 && number <= BOOK_MAX ? books[number - 1] : NULL;
}

static int book_new(void)
{
	int i;
	for (i = 0; i < BOOK_MAX; ++i) {
		if (books[i]) continue;
		books[i] = calloc(1, sizeof(Book));
		if (!books[i]) return 0;
		books[i]->pages = 1;
		return i + 1;
	}
	return 0;
}

int books_use(int pressed)
{
	ItemStack *held = &inventory[hotbar_selection];
	if (!pressed || !held->count || (held->item != ITEM_WRITABLE_BOOK && held->item != ITEM_WRITTEN_BOOK)) return 0;
	if (!book_of(held->wear)) {
		int number;
		if (held->item == ITEM_WRITTEN_BOOK) {
			show_status("There is nothing written in it");
			return 1;
		}
		number = book_new();
		if (!number) {
			show_status("Too many books in this world for another");
			return 1;
		}
		held->wear = (u8)number;
	}
	open_book = held->wear;
	open_page = 0;
	open_mode = held->item == ITEM_WRITABLE_BOOK ? BOOK_VIEW : BOOK_READ;
	container_open(UI_BOOK, NULL);
	return 1;
}

void book_close(void)
{
	open_book = 0;
}

/* The book in the hand becomes a written one under its title. */
static void sign_book(void)
{
	ItemStack *held = &inventory[hotbar_selection];
	if (!title[0] || held->item != ITEM_WRITABLE_BOOK || held->wear != open_book) return;
	held->item = ITEM_WRITTEN_BOOK;
	held->name = name_intern(title);
	close_inventory();
}

int book_typing(void)
{
	return open_mode == BOOK_TYPE || open_mode == BOOK_SIGN;
}

void book_input(const InputState *in)
{
	Book *b = book_of(open_book);
	if (!b) {
		close_inventory();
		return;
	}
	if (open_mode == BOOK_TYPE) {
		if (keyboard_input(in)) open_mode = BOOK_VIEW;
		return;
	}
	if (open_mode == BOOK_SIGN) {
		if (!keyboard_input(in)) return;
		open_mode = BOOK_VIEW;
		sign_book();
		return;
	}
	if (in->pressed & (IN_BACK | IN_INVENTORY)) {
		close_inventory();
		return;
	}
	const int was = open_page;
	if ((in->pressed & (IN_LEFT | IN_TAB_PREV)) && open_page > 0) --open_page;
	if (in->pressed & (IN_RIGHT | IN_TAB_NEXT)) {
		if (open_page + 1 < b->pages) ++open_page;
		else if (open_mode == BOOK_VIEW && b->pages < BOOK_PAGES) open_page = b->pages++; /* turning past the last page adds one */
	}
	if (open_page != was) sound_play_click();
	if (open_mode != BOOK_VIEW) return;
	if (in->pressed & (IN_SELECT | IN_CYCLE)) sound_play_click();
	if (in->pressed & IN_SELECT) {
		keyboard_open(b->text[open_page][0], BOOK_LINES, BOOK_LINE_CHARS + 1, BOOK_LINE_CHARS, BOOK_LINE_WIDTH);
		open_mode = BOOK_TYPE;
	} else if (in->pressed & IN_CYCLE) {
		title[0] = 0;
		keyboard_open(title, 1, sizeof title, BOOK_TITLE_CHARS, BOOK_LINE_WIDTH);
		open_mode = BOOK_SIGN;
	}
}

int book_view(int *mode, int *page, int *count, const char (**lines)[BOOK_LINE_CHARS + 1])
{
	const Book *b = book_of(open_book);
	if (!b) return 0;
	*mode = open_mode;
	*page = open_page;
	*count = b->pages;
	*lines = (const char (*)[BOOK_LINE_CHARS + 1])b->text[open_page];
	return 1;
}

void books_reset(void)
{
	int i;
	for (i = 0; i < BOOK_MAX; ++i) {
		free(books[i]);
		books[i] = NULL;
	}
	open_book = 0;
}

/* Each book as its number, its page count and that many pages. */
u8 *books_pack(u32 *bytes)
{
	u32 total = 0;
	u8 *out, *at;
	int i;
	for (i = 0; i < BOOK_MAX; ++i)
		if (books[i]) total += 2 + (u32)books[i]->pages * PAGE_BYTES;
	*bytes = total;
	out = at = malloc(total ? total : 1);
	if (!out) return NULL;
	for (i = 0; i < BOOK_MAX; ++i) {
		if (!books[i]) continue;
		*at++ = (u8)(i + 1);
		*at++ = books[i]->pages;
		memcpy(at, books[i]->text, (size_t)books[i]->pages * PAGE_BYTES);
		at += (size_t)books[i]->pages * PAGE_BYTES;
	}
	return out;
}

void books_unpack(const u8 *data, u32 bytes)
{
	u32 at = 0;
	books_reset();
	while (at + 2 <= bytes) {
		int number = data[at], pages = data[at + 1], p, line;
		u32 size = (u32)pages * PAGE_BYTES;
		Book *b;
		at += 2;
		if (number < 1 || number > BOOK_MAX || pages < 1 || pages > BOOK_PAGES || size > bytes - at || books[number - 1]) return;
		b = calloc(1, sizeof *b);
		if (!b) return;
		b->pages = (u8)pages;
		memcpy(b->text, data + at, size);
		for (p = 0; p < pages; ++p)
			for (line = 0; line < BOOK_LINES; ++line) b->text[p][line][BOOK_LINE_CHARS] = 0;
		books[number - 1] = b;
		at += size;
	}
}

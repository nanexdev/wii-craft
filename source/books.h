#pragma once
#include "common.h"

/* Book and Quill and Written Book, as GuiScreenBook. A stack keeps the number of its text in wear, 0 for a blank one; the texts are saved with the world. */
#define BOOK_MAX 64
#define BOOK_PAGES 50
#define BOOK_LINES 13
#define BOOK_LINE_CHARS 20
#define BOOK_LINE_WIDTH 116 /* font pixels, the width of a page */
#define BOOK_TITLE_CHARS 16

enum { BOOK_READ, BOOK_VIEW, BOOK_TYPE, BOOK_SIGN };

/* Use with a book in the hand: opens it. Returns 1 when it did. */
int books_use(int pressed);
void book_input(const InputState *in);
int book_typing(void);
void book_close(void);
/* The mode, the page shown from 0, how many there are, and its lines. 0 when no book is open. */
int book_view(int *mode, int *page, int *count, const char (**lines)[BOOK_LINE_CHARS + 1]);
void books_reset(void);
u8 *books_pack(u32 *bytes);
void books_unpack(const u8 *data, u32 bytes);

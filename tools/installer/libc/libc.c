/* The few C library functions the converter needs. Memory is one heap that is thrown away whole between two files. sin, cos, exp, log and pow come from the browser. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FROM_JS(name) __attribute__((import_module("Math"), import_name(#name))) double js_##name(double); double name(double v) { return js_##name(v); }
/* the compiler makes the float ones out of a cast */
float sinf(float v) { return (float)sin(v); }
float cosf(float v) { return (float)cos(v); }
float expf(float v) { return (float)exp(v); }
float logf(float v) { return (float)log(v); }
FROM_JS(sin)
FROM_JS(cos)
FROM_JS(exp)
FROM_JS(log)
FROM_JS(atan)
FROM_JS(acos)
__attribute__((import_module("Math"), import_name("pow"))) double js_pow(double, double);
double pow(double a, double b) { return js_pow(a, b); }
double __powidf2(double a, int n) { return js_pow(a, (double)n); } /* the compiler calls it */

extern unsigned char __heap_base;
static unsigned long heap_at;
typedef struct { size_t size, pad; } Head;

void wasm_heap_reset(void) { heap_at = 0; }

void *malloc(size_t size)
{
	Head *head;
	unsigned long end, have = __builtin_wasm_memory_size(0) * 65536ul;
	if (!heap_at) heap_at = ((unsigned long)&__heap_base + 15u) & ~15ul;
	size = (size + 15u) & ~(size_t)15u;
	end = heap_at + sizeof *head + size;
	if (end < heap_at) return NULL;
	if (end > have && __builtin_wasm_memory_grow(0, (end - have + 65535u) / 65536u + 64u) == (size_t)-1) return NULL;
	head = (Head *)heap_at;
	head->size = size;
	heap_at = end;
	return head + 1;
}

/* Only the newest block goes back at once. */
void free(void *p)
{
	Head *head = (Head *)p - 1;
	if (p && (unsigned long)p + head->size == heap_at) heap_at = (unsigned long)head;
}

void *calloc(size_t n, size_t size)
{
	void *p = malloc(n * size);
	if (p) memset(p, 0, n * size);
	return p;
}

void *realloc(void *p, size_t size)
{
	void *more;
	if (!p) return malloc(size);
	if (((Head *)p - 1)->size >= size) return p;
	if ((unsigned long)p + ((Head *)p - 1)->size == heap_at) { /* the newest block grows where it is */
		heap_at = (unsigned long)p;
		size = (size + 15u) & ~(size_t)15u;
		if (size > ((Head *)p - 1)->size) {
			const unsigned long end = heap_at + size, have = __builtin_wasm_memory_size(0) * 65536ul;
			if (end < heap_at || (end > have && __builtin_wasm_memory_grow(0, (end - have + 65535u) / 65536u + 64u) == (size_t)-1)) return NULL;
			((Head *)p - 1)->size = size;
			heap_at = end;
		}
		return p;
	}
	more = malloc(size);
	if (more) memcpy(more, p, ((Head *)p - 1)->size);
	return more;
}

void *memcpy(void *to, const void *from, size_t n) { char *t = to; const char *f = from; while (n--) *t++ = *f++; return to; }
void *memmove(void *to, const void *from, size_t n) { char *t = to; const char *f = from; if (t < f) while (n--) *t++ = *f++; else while (n--) t[n] = f[n]; return to; }
void *memset(void *to, int v, size_t n) { char *t = to; while (n--) *t++ = (char)v; return to; }
int memcmp(const void *a, const void *b, size_t n)
{
	const unsigned char *x = a, *y = b;
	for (; n--; ++x, ++y) if (*x != *y) return *x - *y;
	return 0;
}
void *memchr(const void *s, int c, size_t n)
{
	const unsigned char *p = s;
	for (; n--; ++p) if (*p == (unsigned char)c) return (void *)p;
	return NULL;
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) ++n; return n; }
char *strcpy(char *to, const char *from) { memcpy(to, from, strlen(from) + 1); return to; }
char *strcat(char *to, const char *from) { strcpy(to + strlen(to), from); return to; }
int abs(int v) { return v < 0 ? -v : v; }
long labs(long v) { return v < 0 ? -v : v; }
void exit(int code) { (void)code; __builtin_trap(); }

double ldexp(double v, int e) { for (; e > 0; --e) v *= 2.0; for (; e < 0; ++e) v *= 0.5; return v; }
double frexp(double v, int *e)
{
	*e = 0;
	if (v == 0.0) return v;
	while (fabs(v) >= 1.0) { v *= 0.5; ++*e; }
	while (fabs(v) < 0.5) { v *= 2.0; --*e; }
	return v;
}

/* A heap sort: the order of equal items is the caller's business, and every use in libvorbis and stb_vorbis has a full order. */
static void swap(char *a, char *b, size_t size) { while (size--) { char t = *a; *a++ = *b; *b++ = t; } }
static void sift(char *base, size_t root, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
	for (;;) {
		size_t child = root * 2 + 1;
		if (child >= n) return;
		if (child + 1 < n && cmp(base + child * size, base + (child + 1) * size) < 0) ++child;
		if (cmp(base + root * size, base + child * size) >= 0) return;
		swap(base + root * size, base + child * size, size);
		root = child;
	}
}
void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
	size_t i;
	for (i = n / 2; i-- > 0;) sift(base, i, n, size, cmp);
	for (i = n; i-- > 1;) {
		swap(base, (char *)base + i * size, size);
		sift(base, 0, i, size, cmp);
	}
}
int toupper(int c) { return c >= 97 && c <= 122 ? c - 32 : c; }

#pragma once
#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);
int abs(int);
long labs(long);
__attribute__((noreturn)) void exit(int);
void qsort(void *, size_t, size_t, int (*)(const void *, const void *));
#define alloca __builtin_alloca

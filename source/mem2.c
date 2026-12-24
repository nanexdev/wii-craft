#include "mem2.h"

#include <stdint.h>
#include <stdlib.h>

#define MEM2_ALIGN 32u
#define MEM2_HEADER 32u
#define MEM2_MIN_BLOCK (MEM2_HEADER + MEM2_ALIGN)

/* Each block carries its size in a footer so a freed block can find and merge its predecessor. */
typedef struct Block {
	uint32_t size;
	uint32_t used;
	struct Block *prev_free, *next_free;
} Block;

static uint8_t *pool_begin, *pool_end;
static Block *free_list;
static size_t pool_total, pool_in_use;

static uint32_t round_up_align(size_t n)
{
	return (uint32_t)((n + MEM2_ALIGN - 1) & ~(size_t)(MEM2_ALIGN - 1));
}

static void set_footer(Block *b)
{
	*(uint32_t *)((uint8_t *)b + b->size - sizeof(uint32_t)) = b->size;
}

static void list_insert(Block *b)
{
	b->used = 0;
	b->prev_free = NULL;
	b->next_free = free_list;
	if (free_list) free_list->prev_free = b;
	free_list = b;
	set_footer(b);
}

static void list_remove(Block *b)
{
	if (b->prev_free) b->prev_free->next_free = b->next_free;
	else free_list = b->next_free;
	if (b->next_free) b->next_free->prev_free = b->prev_free;
}

static int owns(const void *ptr)
{
	return pool_begin && (const uint8_t *)ptr >= pool_begin + MEM2_HEADER && (const uint8_t *)ptr < pool_end;
}

void mem2_init(void *base, size_t bytes)
{
	uintptr_t begin = ((uintptr_t)base + MEM2_ALIGN - 1) & ~(uintptr_t)(MEM2_ALIGN - 1);
	uintptr_t end = ((uintptr_t)base + bytes) & ~(uintptr_t)(MEM2_ALIGN - 1);
	free_list = NULL;
	pool_in_use = 0;
	pool_begin = pool_end = NULL;
	pool_total = 0;
	if (end < begin + MEM2_MIN_BLOCK) return;
	pool_begin = (uint8_t *)begin;
	pool_end = (uint8_t *)end;
	pool_total = (size_t)(end - begin);
	((Block *)pool_begin)->size = (uint32_t)pool_total;
	list_insert((Block *)pool_begin);
}

void *mem2_alloc(size_t size)
{
	uint32_t need;
	Block *b;
	if (!pool_begin || size > pool_total) return NULL;
	need = MEM2_HEADER + round_up_align(size + sizeof(uint32_t));
	for (b = free_list; b && b->size < need; b = b->next_free) {}
	if (!b) return NULL;
	list_remove(b);
	if (b->size - need >= MEM2_MIN_BLOCK) {
		Block *rest = (Block *)((uint8_t *)b + need);
		rest->size = b->size - need;
		list_insert(rest);
		b->size = need;
	}
	b->used = 1;
	set_footer(b);
	pool_in_use += b->size;
	return (uint8_t *)b + MEM2_HEADER;
}

void mem2_free(void *ptr)
{
	Block *b, *next, *prev;
	if (!ptr) return;
	if (!owns(ptr)) {
		free(ptr);
		return;
	}
	b = (Block *)((uint8_t *)ptr - MEM2_HEADER);
	pool_in_use -= b->size;
	next = (Block *)((uint8_t *)b + b->size);
	if ((uint8_t *)next < pool_end && !next->used) {
		list_remove(next);
		b->size += next->size;
	}
	if ((uint8_t *)b > pool_begin) {
		prev = (Block *)((uint8_t *)b - *(uint32_t *)((uint8_t *)b - sizeof(uint32_t)));
		if (!prev->used) {
			list_remove(prev);
			prev->size += b->size;
			b = prev;
		}
	}
	list_insert(b);
}

size_t mem2_pool_used(void)
{
	return pool_in_use;
}

size_t mem2_pool_size(void)
{
	return pool_total;
}

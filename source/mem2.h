#ifndef MEM2_H
#define MEM2_H

#include <stddef.h>

/* Gives the allocator the MEM2 range it manages. Call once before any mem2_alloc. The range must be out of the libogc arena, or malloc hands it out too. */
void mem2_init(void *base, size_t bytes);

/* Returns a 32-byte aligned block from the pool, or NULL when the pool has no room. */
void *mem2_alloc(size_t size);

/* Frees a block from mem2_alloc; any other pointer is passed to free(). */
void mem2_free(void *ptr);

size_t mem2_pool_used(void);
size_t mem2_pool_size(void);

#endif

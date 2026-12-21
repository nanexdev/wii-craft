#!/usr/bin/env python3
"""Stress test for the MEM2 pool allocator in source/mem2.c, compiled on the host."""

import os
import subprocess
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

HARNESS = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mem2.h"

#define SLOTS 256
#define STEPS 200000
#define CAP ((size_t)1 << 20)

typedef struct { unsigned char *p; size_t n; unsigned char tag; } Slot;

static unsigned rng = 12345u;
static unsigned next_rand(void) { rng = rng * 1103515245u + 12345u; return (rng >> 8) & 0xffffffu; }

static int fail(const char *what) { fprintf(stderr, "mem2 test failed: %s\n", what); return 1; }

static int intact(const Slot *s)
{
	size_t k;
	for (k = 0; k < s->n; ++k) if (s->p[k] != s->tag) return 0;
	return 1;
}

int main(void)
{
	unsigned char *raw = malloc(CAP + 64);
	unsigned char *base = raw + 8;
	uintptr_t begin, end;
	size_t pool, n;
	Slot slots[SLOTS];
	int i, j, step;
	void *p;
	if (!raw) return fail("malloc");
	memset(slots, 0, sizeof(slots));
	mem2_init(base, CAP - 16);
	begin = ((uintptr_t)base + 31) & ~(uintptr_t)31;
	end = ((uintptr_t)base + CAP - 16) & ~(uintptr_t)31;
	pool = (size_t)(end - begin);
	for (step = 0; step < STEPS; ++step) {
		i = (int)(next_rand() % SLOTS);
		if (slots[i].p) {
			if (!intact(&slots[i])) return fail("contents overwritten");
			mem2_free(slots[i].p);
			slots[i].p = NULL;
		} else {
			n = 1 + next_rand() % 40000;
			slots[i].p = mem2_alloc(n);
			if (slots[i].p) {
				if ((uintptr_t)slots[i].p & 31) return fail("alignment");
				if ((uintptr_t)slots[i].p < begin || (uintptr_t)slots[i].p + n > end) return fail("out of range");
				slots[i].n = n;
				slots[i].tag = (unsigned char)((step | 1) & 0xff);
				memset(slots[i].p, slots[i].tag, n);
			}
		}
	}
	for (i = 0; i < SLOTS; ++i) {
		if (!slots[i].p) continue;
		for (j = i + 1; j < SLOTS; ++j) {
			uintptr_t a, b;
			if (!slots[j].p) continue;
			a = (uintptr_t)slots[i].p;
			b = (uintptr_t)slots[j].p;
			if (a < b + slots[j].n && b < a + slots[i].n) return fail("overlapping blocks");
		}
	}
	for (i = 0; i < SLOTS; ++i) {
		if (!slots[i].p) continue;
		if (!intact(&slots[i])) return fail("contents overwritten");
		mem2_free(slots[i].p);
		slots[i].p = NULL;
	}
	if (mem2_pool_used() != 0) return fail("bytes left in use");
	p = mem2_alloc(pool - 36);
	if (!p) return fail("pool did not coalesce back into one block");
	if (mem2_alloc(pool - 35)) return fail("oversized block allocated");
	mem2_free(p);
	free(raw);
	printf("mem2 cases passed\n");
	return 0;
}
"""


def main():
    with tempfile.TemporaryDirectory() as tmp:
        harness = os.path.join(tmp, "mem2_test.c")
        exe = os.path.join(tmp, "mem2_test")
        with open(harness, "w") as f:
            f.write(HARNESS)
        subprocess.run(
            ["cc", "-std=c99", "-O2", "-Wall", "-Werror", "-I", os.path.join(ROOT, "source"),
             harness, os.path.join(ROOT, "source", "mem2.c"), "-o", exe],
            check=True,
        )
        subprocess.run([exe], check=True)


if __name__ == "__main__":
    main()

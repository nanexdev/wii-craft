#pragma once
#include "common.h"

/* java.util.Random, ported bit for bit so seeded sequences match Minecraft 1.7.10. */
typedef struct {
	u64 seed;
} JavaRandom;

void jrand_set_seed(JavaRandom *rand, u64 seed);

#define JRAND_MULT 0x5DEECE66DULL
#define JRAND_ADD 0xBULL
#define JRAND_MASK ((1ULL << 48) - 1)

/* One generator step, inline because world generation draws millions of values. */
static inline s32 jrand_next(JavaRandom *rand, int bits)
{
	rand->seed = (rand->seed * JRAND_MULT + JRAND_ADD) & JRAND_MASK;
	return (s32)(rand->seed >> (48 - bits));
}

s32 jrand_next_int(JavaRandom *rand, s32 bound);

/* Advances a seed exactly as nextInt(5) does when the result is not needed. Only draws that nextInt(5) would reject repeat. */
static inline u64 jrand_seed_skip_int5(u64 seed)
{
	do seed = (seed * JRAND_MULT + JRAND_ADD) & JRAND_MASK;
	while (seed >= 2147483645ULL << 17);
	return seed;
}
f64 jrand_next_double(JavaRandom *rand);

#define NOISE_COLUMN_MAX 33

/* awj, NoiseGeneratorImproved. Offsets xo, yo, zo and a 512 entry permutation (256 values repeated). */
typedef struct {
	f64 xo, yo, zo;
	u8 d[512];
	/* What the y samples of a column come to, which is the same for every column of a world. Kept from the last column with the same Y, fy and sy. */
	int column_count; /* 0 when nothing is kept */
	f64 column_y, column_step;
	f64 column_frac[NOISE_COLUMN_MAX], column_fade[NOISE_COLUMN_MAX];
	u8 column_cell[NOISE_COLUMN_MAX];
	u8 column_run[NOISE_COLUMN_MAX]; /* the first of the samples in a row that share this one's cell: the gradients are worked out there */
} ImprovedNoise;

void improved_init(ImprovedNoise *noise, JavaRandom *rand);

/* Adds one octave into arr, then divides by amp. Layout arr[(x * sz + z) * sy + y]. sy == 1 selects the 2D path. */
void improved_populate(ImprovedNoise *noise, f64 *arr, f64 X, f64 Y, f64 Z, int sx, int sy, int sz, f64 fx, f64 fy, f64 fz, f64 amp);

/* awk, NoiseGeneratorOctaves. */
#define OCTAVE_MAX 16

typedef struct {
	s32 count;
	ImprovedNoise octaves[OCTAVE_MAX];
} OctaveNoise;

void octave_init(OctaveNoise *noise, JavaRandom *rand, int count);
/* The same without the first octaves, which are the finest and the weakest: octave o counts 2^o. For land seen from far off. */
void octave_populate_from(OctaveNoise *noise, int first, f64 *arr, f64 x, f64 y, f64 z, int sx, int sy, int sz, f64 fx, f64 fy, f64 fz);
/*
 * One column of the same noise from y 0 up, at the heights whose bit is set in want alone: every one of them comes to the bit what octave_populate
 * gives there. The others are left as they are in arr. count is how many heights the whole column has. Height 32 and above are always worked out.
 */
void octave_column(OctaveNoise *noise, int first, f64 *arr, f64 x, f64 z, int count, u32 want, f64 fx, f64 fy, f64 fz);
void octave_column_add(OctaveNoise *noise, int first, int end, f64 *arr, f64 x, f64 z, int count, u32 want, f64 fx, f64 fy, f64 fz); /* only the octaves before end, on top of what is there */
/* awk.a(double[], x, y, z, sx, sy, sz, fx, fy, fz). Zeroes arr first. */
void octave_populate(OctaveNoise *noise, f64 *arr, f64 x, f64 y, f64 z, int sx, int sy, int sz, f64 fx, f64 fy, f64 fz);
/* 2D awk.a(double[], x, z, sx, sz, fx, fz, amp). y is fixed at 10 and fy at 1.0, as in 1.7.10. amp is not used. */
void octave_populate2d(OctaveNoise *noise, f64 *arr, f64 x, f64 z, int sx, int sz, f64 fx, f64 fz);

/* awo, SimplexNoise. Offsets xo, zo and a 512 entry permutation. */
typedef struct {
	f64 xo, zo;
	u8 d[512];
} SimplexNoise;

/* awl, NoiseGeneratorPerlin: a stack of simplex octaves. */
#define PERLIN_OCTAVE_MAX 4

typedef struct {
	s32 count;
	SimplexNoise octaves[PERLIN_OCTAVE_MAX];
} PerlinNoise;

void perlin_init(PerlinNoise *noise, JavaRandom *rand, int count);
/* awl.a(double[], x, z, sx, sz, fx, fz, lacunarity, persistence). Zeroes arr first. Layout arr[iz * sx + ix]. */
void perlin_populate(const PerlinNoise *noise, f64 *arr, f64 x, f64 z, int sx, int sz, f64 fx, f64 fz, f64 lacunarity, f64 persistence);
f64 perlin_point(const PerlinNoise *noise, f64 x, f64 z);

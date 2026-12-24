#include "javarand.h"

void jrand_set_seed(JavaRandom *rand, u64 seed)
{
	rand->seed = (seed ^ JRAND_MULT) & JRAND_MASK;
}

/* Same rejection loop as java.util.Random.nextInt(int). */
s32 jrand_next_int(JavaRandom *rand, s32 bound)
{
	s32 r = jrand_next(rand, 31);
	s32 m = bound - 1;
	if ((bound & m) == 0) return (s32)(((s64)bound * (s64)r) >> 31);
	for (s32 u = r; (s32)((u32)u - (u32)(r = u % bound) + (u32)m) < 0; u = jrand_next(rand, 31)) {
	}
	return r;
}

f64 jrand_next_double(JavaRandom *rand)
{
	/* 26 bits above 27, which a double holds exactly: put together there, since turning a 64-bit integer into one is a library call */
	f64 high = (f64)jrand_next(rand, 26);
	f64 low = (f64)jrand_next(rand, 27);
	return (high * 134217728.0 + low) * (1.0 / 9007199254740992.0);
}

/* Gradient tables of 1.7.10 NoiseGeneratorImproved (e, f, g) indexed by hash & 15. */
/* Doubles, because they only ever multiply doubles and this CPU converts an integer through memory. */
static const f64 grad_e[16] = { 1, -1, 1, -1, 1, -1, 1, -1, 0, 0, 0, 0, 1, 0, -1, 0 };
static const f64 grad_f[16] = { 1, 1, -1, -1, 0, 0, 0, 0, 1, -1, 1, -1, 1, -1, 1, -1 };
static const f64 grad_g[16] = { 0, 0, 0, 0, 1, 1, -1, -1, 1, 1, -1, -1, 0, 1, 0, -1 };

/* 12 entry 2D gradient table of SimplexNoise (awo). */
static const f64 simplex_grad[12][2] = {
	{ 1, 1 }, { -1, 1 }, { 1, -1 }, { -1, -1 }, { 1, 0 }, { -1, 0 },
	{ 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 0, 1 }, { 0, -1 }
};

/* Fills xo, yo, zo from three nextDouble() calls, then a 256 value shuffle, as in the 1.7.10 constructors. */
static void init_permutation(u8 *d, JavaRandom *rand)
{
	int i, j;
	u8 swap;
	u8 perm[256];
	for (i = 0; i < 256; ++i) perm[i] = (u8)i;
	for (i = 0; i < 256; ++i) {
		j = jrand_next_int(rand, 256 - i) + i;
		swap = perm[i];
		perm[i] = perm[j];
		perm[j] = swap;
	}
	for (i = 0; i < 256; ++i) {
		d[i] = perm[i];
		d[i + 256] = perm[i];
	}
}

void improved_init(ImprovedNoise *noise, JavaRandom *rand)
{
	noise->xo = jrand_next_double(rand) * 256.0;
	noise->yo = jrand_next_double(rand) * 256.0;
	noise->zo = jrand_next_double(rand) * 256.0;
	init_permutation(noise->d, rand);
	noise->column_count = 0;
}

void octave_init(OctaveNoise *noise, JavaRandom *rand, int count)
{
	int i;
	if (count > OCTAVE_MAX) count = OCTAVE_MAX;
	noise->count = count;
	for (i = 0; i < count; ++i) improved_init(&noise->octaves[i], rand);
}

void perlin_init(PerlinNoise *noise, JavaRandom *rand, int count)
{
	int i;
	if (count > PERLIN_OCTAVE_MAX) count = PERLIN_OCTAVE_MAX;
	noise->count = count;
	for (i = 0; i < count; ++i) {
		SimplexNoise *s = &noise->octaves[i];
		s->xo = jrand_next_double(rand) * 256.0;
		s->zo = jrand_next_double(rand) * 256.0;
		jrand_next_double(rand); /* third offset, unused by simplex */
		init_permutation(s->d, rand);
	}
}

static f64 fade(f64 t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }

/* floor() for values far inside the s32 range. The libm call is slow on the Wii and the noise loops floor every sample. */
static inline f64 floor_fast(f64 v)
{
	f64 t = (f64)(s32)v;
	return t > v ? t - 1.0 : t;
}

static f64 lerp(f64 t, f64 a, f64 b) { return a + t * (b - a); }

/* The gradient dot product without its y part. */
static inline f64 grad_flat(int hash, f64 x, f64 z)
{
	const int h = hash & 15;
	return __builtin_fma(grad_g[h], z, grad_e[h] * x);
}

/*
 * Every gradient takes two of x, y and z, each plain or negated. So all but the y part of a corner's sixteen possible gradients can be laid out once
 * for a column, and the y part is added after: only one of the two sums of grad3 ever rounds, and it is the same one either way. The products with 0,
 * 1 and -1 are exact, which is why a fused multiply-add gives the same bits as the two steps, here and in grad_flat.
 */
static void gradients_without_y(f64 *out, f64 x, f64 z)
{
	const f64 sum = x + z, across = z - x;
	out[0] = x; out[1] = -x; out[2] = x; out[3] = -x;
	out[4] = sum; out[5] = across; out[6] = -across; out[7] = -sum;
	out[8] = z; out[9] = z; out[10] = -z; out[11] = -z;
	out[12] = x; out[13] = z; out[14] = -x; out[15] = -z;
}

#define GRAD_AT(corner, hash, y) __builtin_fma(grad_f[(hash) & 15], (y), (corner)[(hash) & 15])

/* The y samples of a column, which are the same for every column of a world. */
static void noise_column_samples(ImprovedNoise *noise, f64 Y, int sy, f64 fy)
{
	int y;
	if (noise->column_count == sy && noise->column_y == Y && noise->column_step == fy) return;
	for (y = 0; y < sy; ++y) {
		f64 yy = Y + y * fy + noise->yo;
		f64 yfl = floor_fast(yy);
		noise->column_cell[y] = (u8)((int)yfl & 255);
		noise->column_frac[y] = yy - yfl;
		noise->column_fade[y] = fade(yy - yfl);
		noise->column_run[y] = (u8)(y && noise->column_cell[y] == noise->column_cell[y - 1] ? noise->column_run[y - 1] : y);
	}
	noise->column_count = sy;
	noise->column_y = Y;
	noise->column_step = fy;
}

/*
 * One octave of a column, added to out at the heights in want. The y-cache (d29..d35 in 1.7.10) is only rebuilt when the integer y cell changes, so
 * when it is unchanged the cached values are reused even though yf differs. This stale reuse is part of 1.7.10 output, so a height that is asked for
 * alone takes the yf of the sample its cell began with.
 */
static inline __attribute__((always_inline)) void noise_column(const ImprovedNoise *noise, f64 *out, f64 xx, f64 zz, int sy, u32 want, f64 inv)
{
	const u8 *p = noise->d;
	const f64 xfl = floor_fast(xx), zfl = floor_fast(zz), xf = xx - xfl, zf = zz - zfl, u = fade(xf), v = fade(zf);
	const u8 *slab = p + ((int)xfl & 255), *row = p + ((int)zfl & 255);
	f64 near_near[16], far_near[16], near_far[16], far_far[16];
	f64 d29 = 0.0, d31 = 0.0, d33 = 0.0, d35 = 0.0;
	int y, built = -1;

	gradients_without_y(near_near, xf, zf);
	gradients_without_y(far_near, xf - 1.0, zf);
	gradients_without_y(near_far, xf, zf - 1.0);
	gradients_without_y(far_far, xf - 1.0, zf - 1.0);
	for (y = 0; y < sy; ++y, want = want >> 1 | 0x80000000u) {
		int run;
		if (!(want & 1)) continue;
		run = noise->column_run[y];
		if (run != built) {
			const f64 low = noise->column_frac[run], high = low - 1.0;
			const u8 *a = p + slab[0] + noise->column_cell[run], *b = p + slab[1] + noise->column_cell[run];
			const u8 *a0 = row + a[0], *a1 = row + a[1], *b0 = row + b[0], *b1 = row + b[1];
			d29 = lerp(u, GRAD_AT(near_near, a0[0], low), GRAD_AT(far_near, b0[0], low));
			d31 = lerp(u, GRAD_AT(near_near, a1[0], high), GRAD_AT(far_near, b1[0], high));
			d33 = lerp(u, GRAD_AT(near_far, a0[1], low), GRAD_AT(far_far, b0[1], low));
			d35 = lerp(u, GRAD_AT(near_far, a1[1], high), GRAD_AT(far_far, b1[1], high));
			built = run;
		}
		{
			const f64 w = noise->column_fade[y];
			out[y] += lerp(v, lerp(w, d29, d31), lerp(w, d33, d35)) * inv;
		}
	}
}

/* One octave of a flat map, which has no y. */
static inline __attribute__((always_inline)) f64 noise_flat(const ImprovedNoise *noise, f64 xx, f64 zz)
{
	const u8 *p = noise->d;
	const f64 xfl = floor_fast(xx), zfl = floor_fast(zz), xf = xx - xfl, zf = zz - zfl, u = fade(xf);
	const u8 *slab = p + ((int)xfl & 255), *row = p + ((int)zfl & 255);
	const u8 *a = row + p[slab[0]], *b = row + p[slab[1]];
	return lerp(fade(zf), lerp(u, grad_flat(a[0], xf, zf), grad_flat(b[0], xf - 1.0, zf)), lerp(u, grad_flat(a[1], xf, zf - 1.0), grad_flat(b[1], xf - 1.0, zf - 1.0)));
}

void improved_populate(ImprovedNoise *noise, f64 *arr, f64 X, f64 Y, f64 Z, int sx, int sy, int sz, f64 fx, f64 fy, f64 fz, f64 amp)
{
	f64 inv = 1.0 / amp;
	int x, z;

	if (sy == 1) {
		for (x = 0; x < sx; ++x)
			for (z = 0; z < sz; ++z) arr[x * sz + z] += noise_flat(noise, X + x * fx + noise->xo, Z + z * fz + noise->zo) * inv;
		return;
	}

	if (sy > NOISE_COLUMN_MAX) return; /* no caller asks for more */
	noise_column_samples(noise, Y, sy, fy);
	for (x = 0; x < sx; ++x)
		for (z = 0; z < sz; ++z)
			noise_column(noise, &arr[(x * sz + z) * sy], X + x * fx + noise->xo, Z + z * fz + noise->zo, sy, ~0u, inv);
}

/* The game takes whole turns of 16777216 out of a coordinate, so that the noise stays sharp far out. floor and fmod are slow library calls, and nearer in neither changes anything. */
static f64 noise_wrap_far(f64 v)
{
	f64 whole;
	if (v > -16777216.0 && v < 16777216.0) {
		whole = floor_fast(v);
		if (whole > -16777216.0) return v - whole + whole;
	}
	whole = floor(v);
	return v - whole + fmod(whole, 16777216.0);
}

/* Down to 0 and from -1 on, taking the whole part off and putting it back changes nothing. In between it costs a bit or two, which are part of the terrain. */
static inline f64 noise_wrap(f64 v)
{
	return v >= 0.0 ? v < 16777216.0 ? v : noise_wrap_far(v) : v <= -1.0 && v >= -16777215.0 ? v : noise_wrap_far(v);
}

void octave_column(OctaveNoise *noise, int first, f64 *arr, f64 x, f64 z, int count, u32 want, f64 fx, f64 fy, f64 fz)
{
	int y;
	if (count > NOISE_COLUMN_MAX) return;
	for (y = 0; y < count; ++y)
		if (y > 31 || want >> y & 1) arr[y] = 0.0;
	octave_column_add(noise, first, noise->count, arr, x, z, count, want, fx, fy, fz);
}

void octave_column_add(OctaveNoise *noise, int first, int end, f64 *arr, f64 x, f64 z, int count, u32 want, f64 fx, f64 fy, f64 fz)
{
	f64 amp = 1.0 / (f64)(1 << first);
	int o;
	if (count > NOISE_COLUMN_MAX || !want) return;
	for (o = first; o < end; ++o) {
		ImprovedNoise *octave = &noise->octaves[o];
		noise_column_samples(octave, 0.0, count, fy * amp);
		/* a sample is X + 0 * step + offset there */
		noise_column(octave, arr, noise_wrap(x * amp * fx) + octave->xo, noise_wrap(z * amp * fz) + octave->zo, count, want, 1.0 / amp);
		amp /= 2.0;
	}
}

void octave_populate(OctaveNoise *noise, f64 *arr, f64 x, f64 y, f64 z, int sx, int sy, int sz, f64 fx, f64 fy, f64 fz)
{
	octave_populate_from(noise, 0, arr, x, y, z, sx, sy, sz, fx, fy, fz);
}

void octave_populate_from(OctaveNoise *noise, int first, f64 *arr, f64 x, f64 y, f64 z, int sx, int sy, int sz, f64 fx, f64 fy, f64 fz)
{
	int n = sx * sy * sz, o, i;
	f64 amp = 1.0 / (f64)(1 << first);
	if (n == 1) {
		f64 sum = 0.0;
		for (o = first; o < noise->count; ++o) {
			const ImprovedNoise *octave = &noise->octaves[o];
			/* a sample is X + 0 * step + offset there */
			sum += noise_flat(octave, noise_wrap(x * amp * fx) + octave->xo, noise_wrap(z * amp * fz) + octave->zo) * (1.0 / amp);
			amp /= 2.0;
		}
		arr[0] = sum;
		return;
	}
	for (i = 0; i < n; ++i) arr[i] = 0.0;
	for (o = first; o < noise->count; ++o) {
		f64 X = (x * amp) * fx;
		f64 Y = (y * amp) * fy;
		f64 Z = (z * amp) * fz;
		X = noise_wrap(X);
		Z = noise_wrap(Z);
		improved_populate(&noise->octaves[o], arr, X, Y, Z, sx, sy, sz, fx * amp, fy * amp, fz * amp, amp);
		amp /= 2.0;
	}
}

void octave_populate2d(OctaveNoise *noise, f64 *arr, f64 x, f64 z, int sx, int sz, f64 fx, f64 fz)
{
	octave_populate(noise, arr, x, 10.0, z, sx, 1, sz, fx, 1.0, fz);
}

/* Java floor-to-int used by awo: (int)d for d > 0, otherwise (int)d - 1. */
static int simplex_fl(f64 d)
{
	return d > 0.0 ? (int)d : (int)d - 1;
}

/* One simplex corner contribution: falloff t^4 times the gradient dot product. */
static inline f64 simplex_corner(u32 hash, f64 dx, f64 dy, f64 t)
{
	static const u8 gradient_of[12 * 22] = { /* hash % 12 */
#define G 0,1,2,3,4,5,6,7,8,9,10,11,
		G G G G G G G G G G G G G G G G G G G G G G
#undef G
	};
	const u32 gi = gradient_of[hash];
	t = t * t;
	return (t * t) * (simplex_grad[gi][0] * dx + simplex_grad[gi][1] * dy);
}

/* awo.a: one simplex octave at a place that has its offset added. */
static inline __attribute__((always_inline)) f64 simplex_value(const u8 *f, f64 xx, f64 zz)
{
	const f64 skew = 0.5 * (sqrt(3.0) - 1.0), unskew = (3.0 - sqrt(3.0)) / 6.0;
	const f64 sum = (xx + zz) * skew;
	const int i0 = simplex_fl(xx + sum), j0 = simplex_fl(zz + sum);
	const f64 t = (f64)(i0 + j0) * unskew;
	const f64 dx0 = xx - (i0 - t), dy0 = zz - (j0 - t);
	const int o1x = dx0 > dy0, o1y = !o1x, ii = i0 & 255, jj = j0 & 255;
	const f64 dx1 = dx0 - (o1x ? 1.0 : 0.0) + unskew, dy1 = dy0 - (o1x ? 0.0 : 1.0) + unskew;
	const f64 dx2 = dx0 - 1.0 + 2.0 * unskew, dy2 = dy0 - 1.0 + 2.0 * unskew;
	const f64 t0 = 0.5 - dx0 * dx0 - dy0 * dy0, t1 = 0.5 - dx1 * dx1 - dy1 * dy1, t2 = 0.5 - dx2 * dx2 - dy2 * dy2;
	f64 n0 = 0.0, n1 = 0.0, n2 = 0.0;
	/* a corner past its reach adds nothing */
	if (!(t0 < 0.0)) n0 = simplex_corner(f[ii + f[jj]], dx0, dy0, t0);
	if (!(t1 < 0.0)) n1 = simplex_corner(f[ii + o1x + f[jj + o1y]], dx1, dy1, t1);
	if (!(t2 < 0.0)) n2 = simplex_corner(f[ii + 1 + f[jj + 1]], dx2, dy2, t2);
	return 70.0 * (n0 + n1 + n2);
}

/* Adds an octave into arr, scaled by amp. Layout arr[iz * sx + ix]. */
static void simplex_add(const SimplexNoise *s, f64 *arr, f64 x, f64 z, int sx, int sz, f64 fx, f64 fz, f64 amp)
{
	int ix, iz, i = 0;
	f64 across[CHUNK_SIZE]; /* the same for every row */
	for (ix = 0; ix < sx && ix < CHUNK_SIZE; ++ix) across[ix] = (x + ix) * fx + s->xo;
	for (iz = 0; iz < sz; ++iz) {
		const f64 zz = (z + iz) * fz + s->zo;
		for (ix = 0; ix < sx; ++ix) arr[i++] += simplex_value(s->d, ix < CHUNK_SIZE ? across[ix] : (x + ix) * fx + s->xo, zz) * amp;
	}
}

void perlin_populate(const PerlinNoise *noise, f64 *arr, f64 x, f64 z, int sx, int sz, f64 fx, f64 fz, f64 lacunarity, f64 persistence)
{
	int n = sx * sz, o, i;
	f64 freq = 1.0, amp = 1.0;
	for (i = 0; i < n; ++i) arr[i] = 0.0;
	for (o = 0; o < noise->count; ++o) {
		simplex_add(&noise->octaves[o], arr, x, z, sx, sz, fx * freq * amp, fz * freq * amp, 0.55 / amp);
		freq *= lacunarity;
		amp *= persistence;
	}
}

/* awl.a(DD): point sample, sum of octaves awo.a(x * f, z * f) / f with f doubling per octave. */
f64 perlin_point(const PerlinNoise *noise, f64 x, f64 z)
{
	f64 sum = 0.0, freq = 1.0;
	int o;
	for (o = 0; o < noise->count; ++o) {
		const SimplexNoise *s = &noise->octaves[o];
		sum += simplex_value(s->d, x * freq + s->xo, z * freq + s->zo) / freq;
		freq *= 2.0;
	}
	return sum;
}


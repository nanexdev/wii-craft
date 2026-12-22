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
	s64 high = (s64)jrand_next(rand, 26);
	s64 low = (s64)jrand_next(rand, 27);
	return (f64)((high << 27) + low) * (1.0 / 9007199254740992.0);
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

/* a2: 2D gradient dot product, grad_e * x + grad_g * y. */
static f64 grad2(int hash, f64 x, f64 y)
{
	int h = hash & 15;
	return grad_e[h] * x + grad_g[h] * y;
}

/* a3: 3D gradient dot product. */
static f64 grad3(int hash, f64 x, f64 y, f64 z)
{
	int h = hash & 15;
	return grad_e[h] * x + grad_f[h] * y + grad_g[h] * z;
}

void improved_populate(ImprovedNoise *noise, f64 *arr, f64 X, f64 Y, f64 Z, int sx, int sy, int sz, f64 fx, f64 fy, f64 fz, f64 amp)
{
	const u8 *p = noise->d;
	f64 inv = 1.0 / amp;
	int x, y, z, idx;

	if (sy == 1) {
		for (x = 0; x < sx; ++x) {
			f64 xx = X + x * fx + noise->xo;
			f64 xfl = floor_fast(xx);
			int xi = (int)xfl & 255;
			f64 xf = xx - xfl;
			f64 u = fade(xf);
			int A = p[xi];
			int B = p[xi + 1];
			for (z = 0; z < sz; ++z) {
				f64 zz = Z + z * fz + noise->zo;
				f64 zfl = floor_fast(zz);
				int zi = (int)zfl & 255;
				f64 zf = zz - zfl;
				f64 v = fade(zf);
				int i20 = p[A] + zi;
				int i22 = p[B] + zi;
				f64 n1 = grad2(p[i20], xf, zf);
				f64 n2 = grad3(p[i22], xf - 1.0, 0.0, zf);
				f64 t1 = lerp(u, n1, n2);
				f64 n3 = grad3(p[i20 + 1], xf, 0.0, zf - 1.0);
				f64 n4 = grad3(p[i22 + 1], xf - 1.0, 0.0, zf - 1.0);
				f64 t2 = lerp(u, n3, n4);
				f64 r = lerp(v, t1, t2);
				idx = x * sz + z;
				arr[idx] += r * inv;
			}
		}
		return;
	}

	if (sy > NOISE_COLUMN_MAX) return; /* no caller asks for more */
	if (noise->column_count != sy || noise->column_y != Y || noise->column_step != fy) {
		for (y = 0; y < sy; ++y) {
			f64 yy = Y + y * fy + noise->yo;
			f64 yfl = floor_fast(yy);
			noise->column_cell[y] = (u8)((int)yfl & 255);
			noise->column_frac[y] = yy - yfl;
			noise->column_fade[y] = fade(yy - yfl);
		}
		noise->column_count = sy;
		noise->column_y = Y;
		noise->column_step = fy;
	}

	/* 3D path. The y-cache (d29..d35 in 1.7.10) is only rebuilt when the integer y cell changes, so when yi is
	 * unchanged the cached values are reused even though yf differs. This stale reuse is part of 1.7.10 output. */
	for (x = 0; x < sx; ++x) {
		f64 xx = X + x * fx + noise->xo;
		f64 xfl = floor_fast(xx);
		int xi = (int)xfl & 255;
		f64 xf = xx - xfl;
		f64 u = fade(xf);
		for (z = 0; z < sz; ++z) {
			f64 zz = Z + z * fz + noise->zo;
			f64 zfl = floor_fast(zz);
			int zi = (int)zfl & 255;
			f64 zf = zz - zfl;
			f64 v = fade(zf);
			int prev_yi = -1;
			f64 d29 = 0.0, d31 = 0.0, d33 = 0.0, d35 = 0.0;
			f64 *out = &arr[(x * sz + z) * sy];
			for (y = 0; y < sy; ++y) {
				int yi = noise->column_cell[y];
				f64 yf = noise->column_frac[y];
				f64 w = noise->column_fade[y];
				if (y == 0 || yi != prev_yi) {
					int i23 = p[xi] + yi;
					int i24 = p[i23] + zi;
					int i25 = p[i23 + 1] + zi;
					int i26b = p[xi + 1] + yi;
					int i27 = p[i26b] + zi;
					int i28 = p[i26b + 1] + zi;
					d29 = lerp(u, grad3(p[i24], xf, yf, zf), grad3(p[i27], xf - 1.0, yf, zf));
					d31 = lerp(u, grad3(p[i25], xf, yf - 1.0, zf), grad3(p[i28], xf - 1.0, yf - 1.0, zf));
					d33 = lerp(u, grad3(p[i24 + 1], xf, yf, zf - 1.0), grad3(p[i27 + 1], xf - 1.0, yf, zf - 1.0));
					d35 = lerp(u, grad3(p[i25 + 1], xf, yf - 1.0, zf - 1.0), grad3(p[i28 + 1], xf - 1.0, yf - 1.0, zf - 1.0));
					prev_yi = yi;
				}
				{
					f64 d58 = lerp(w, d29, d31);
					f64 d60 = lerp(w, d33, d35);
					f64 d62 = lerp(v, d58, d60);
					out[y] += d62 * inv;
				}
			}
		}
	}
}

void octave_populate(OctaveNoise *noise, f64 *arr, f64 x, f64 y, f64 z, int sx, int sy, int sz, f64 fx, f64 fy, f64 fz)
{
	int n = sx * sy * sz, o, i;
	f64 amp = 1.0;
	for (i = 0; i < n; ++i) arr[i] = 0.0;
	for (o = 0; o < noise->count; ++o) {
		f64 X = (x * amp) * fx;
		f64 Y = (y * amp) * fy;
		f64 Z = (z * amp) * fz;
		f64 lx = floor(X);
		f64 lz = floor(Z);
		X -= lx;
		Z -= lz;
		lx = fmod(lx, 16777216.0);
		lz = fmod(lz, 16777216.0);
		X += lx;
		Z += lz;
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
static f64 simplex_corner(int gi, f64 dx, f64 dy)
{
	f64 t = 0.5 - dx * dx - dy * dy;
	if (t < 0.0) return 0.0;
	t = t * t;
	return (t * t) * (simplex_grad[gi][0] * dx + simplex_grad[gi][1] * dy);
}

/* awo.a: adds one simplex octave into arr, scaled by amp. Layout arr[iz * sx + ix]. */
static void simplex_add(const SimplexNoise *s, f64 *arr, f64 x, f64 z, int sx, int sz, f64 fx, f64 fz, f64 amp)
{
	const u8 *f = s->d;
	f64 skew = 0.5 * (sqrt(3.0) - 1.0);
	f64 unskew = (3.0 - sqrt(3.0)) / 6.0;
	int ix, iz, i = 0;
	for (iz = 0; iz < sz; ++iz) {
		f64 zz = (z + iz) * fz + s->zo;
		for (ix = 0; ix < sx; ++ix) {
			f64 xx = (x + ix) * fx + s->xo;
			f64 sum = (xx + zz) * skew;
			int i0 = simplex_fl(xx + sum);
			int j0 = simplex_fl(zz + sum);
			f64 t = (f64)(i0 + j0) * unskew;
			f64 dx0 = xx - (i0 - t);
			f64 dy0 = zz - (j0 - t);
			int o1x, o1y, ii, jj, gi0, gi1, gi2;
			f64 dx1, dy1, dx2, dy2, n0, n1, n2;
			if (dx0 > dy0) { o1x = 1; o1y = 0; } else { o1x = 0; o1y = 1; }
			dx1 = dx0 - o1x + unskew;
			dy1 = dy0 - o1y + unskew;
			dx2 = dx0 - 1.0 + 2.0 * unskew;
			dy2 = dy0 - 1.0 + 2.0 * unskew;
			ii = i0 & 255;
			jj = j0 & 255;
			gi0 = f[ii + f[jj]] % 12;
			gi1 = f[ii + o1x + f[jj + o1y]] % 12;
			gi2 = f[ii + 1 + f[jj + 1]] % 12;
			n0 = simplex_corner(gi0, dx0, dy0);
			n1 = simplex_corner(gi1, dx1, dy1);
			n2 = simplex_corner(gi2, dx2, dy2);
			arr[i] += 70.0 * (n0 + n1 + n2) * amp;
			++i;
		}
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
		f64 v = 0.0;
		simplex_add(&noise->octaves[o], &v, x * freq, z * freq, 1, 1, 1.0, 1.0, 1.0);
		sum += v / freq;
		freq *= 2.0;
	}
	return sum;
}


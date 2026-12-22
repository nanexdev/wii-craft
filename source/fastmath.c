#include <math.h>
#include "common.h"

/*
 * Replaces the sqrtf of the C library. The Wii's CPU has no square root instruction, so the library works one out bit by bit,
 * about 200 cycles. This starts from the hardware estimate of 1 / sqrt and refines it in double precision. The result is the
 * correctly rounded one, so it equals the library's for every input: tools/perf/test_sqrtf.sh compares all of them.
 */
float sqrtf(float value)
{
	const f64 x = value, half = 0.5 * x;
	f64 y, s;
	if (!(value > 0.0f) || value > 3.4028234663852886e38f) return value == 0.0f || value > 0.0f || value != value ? value : __builtin_nanf("");
	__asm__("frsqrte %0,%1" : "=d"(y) : "d"(x));
	/* Each step doubles the good bits: at least 5, 9, 18, 36, then all of them. */
	y *= 1.5 - half * y * y;
	y *= 1.5 - half * y * y;
	y *= 1.5 - half * y * y;
	y *= 1.5 - half * y * y;
	s = x * y;
	s += (x - s * s) * (0.5 * y);
	return (f32)s;
}

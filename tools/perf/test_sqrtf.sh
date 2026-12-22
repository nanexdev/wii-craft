#!/bin/bash
# Compares sqrtf of source/fastmath.c with the C library's, for every mantissa and both exponent parities, and for the special values.
# SKEW rows start from an estimate made worse than any PowerPC may return, since the emulated estimate is not the Wii's own.
HERE="$(cd "$(dirname "$0")" && pwd)"; T="$(mktemp -d)"; P=/opt/devkitpro/devkitPPC/bin/powerpc-eabi-
cat > "$T/t.c" <<'C'
typedef unsigned int u32;
typedef float f32; typedef double f64;
extern float __ieee754_sqrtf(float);
float sqrtf(float);
static f64 skew = 1.0;
#define float_bits(u) ((union { u32 i; float f; }){ .i = (u) }).f
#define bits_of(v) ((union { float f; u32 i; }){ .f = (v) }).i
#include "fm.c"
static long sys(long n, long a, long b, long c) { register long r0 __asm__("0") = n, r3 __asm__("3") = a, r4 __asm__("4") = b, r5 __asm__("5") = c; __asm__ volatile("sc" : "+r"(r3), "+r"(r0), "+r"(r4), "+r"(r5) : : "memory", "cr0"); return r3; }
static void put(const char *s) { int n = 0; while (s[n]) ++n; sys(4, 1, (long)s, n); }
extern char _SDA_BASE_[], _SDA2_BASE_[];
int *__errno(void) { static int e; return &e; }
void run(void) {
	static const u32 special[] = { 0, 0x80000000u, 1, 2, 3, 0x7FFFFF, 0x800000, 0x7F7FFFFF, 0x7F800000 };
	u32 part = PART, i, bad = 0;
	for (i = 0; i < 9; ++i) if (bits_of(sqrtf(float_bits(special[i]))) != bits_of(__ieee754_sqrtf(float_bits(special[i])))) ++bad;
	if (sqrtf(-1.0f) == sqrtf(-1.0f) || sqrtf(float_bits(0x7FC00000)) == 0.0f) ++bad;
	for (i = part; i < (1u << 24); i += 4) {
		float x = float_bits(0x3F000000u + i);
		if (bits_of(sqrtf(x)) != bits_of(__ieee754_sqrtf(x))) ++bad;
	}
	for (i = part; i < (1u << 24); i += 64) {
		float x = float_bits(0x3F000000u + i); u32 want = bits_of(__ieee754_sqrtf(x));
		skew = 1.0 + 1.0 / 32; if (bits_of(sqrtf(x)) != want) ++bad;
		skew = 1.0 - 1.0 / 32; if (bits_of(sqrtf(x)) != want) ++bad;
		skew = 1.0;
	}
	put(bad ? "FAIL\n" : "ok\n"); sys(1, bad != 0, 0, 0);
}
__asm__(".globl _start\n_start: lis 13,_SDA_BASE_@ha\n addi 13,13,_SDA_BASE_@l\n lis 2,_SDA2_BASE_@ha\n addi 2,2,_SDA2_BASE_@l\n b run\n");
C
grep -v '#include' "$HERE/../../source/fastmath.c" | sed 's/	y \*= 1.5/	y *= skew;\n&/;' | awk '/y \*= skew;/{ if (n++) next } 1' > "$T/fm.c"
for p in 0 1 2 3; do
	"${P}gcc" -DPART=$p -O2 -ffp-contract=off -mcpu=750 -meabi -mhard-float -nostartfiles -Wl,-Ttext=0x10000000 -I"$T" "$T/t.c" -o "$T/t$p" -lm -lc && qemu-ppc -cpu 750cl "$T/t$p" &
done
wait; rm -rf "$T"

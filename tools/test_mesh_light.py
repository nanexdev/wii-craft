import pathlib
import subprocess
import tempfile

mesh = (pathlib.Path(__file__).resolve().parent.parent / "source/mesh.c").read_text()
start = mesh.index("static f32 face_shade(")
end = mesh.index("/* One quad on a wall", start)
implementation = mesh[start:end]

prefix = r"""
#include <stdint.h>
#include <stdio.h>
typedef uint8_t u8;
typedef float f32;
typedef struct { u8 r, g, b, a; } GXColor;
typedef struct { u8 sky, block, passable; } SliceLightCell;
static SliceLightCell slice_light_cache[3][18][130];
static u8 light_curve(int value) { return (u8)(value * 17); }
"""

test = r"""
static GXColor reference(const int cell[3], const int offset[3], const u8 corner[3])
{
	int steps[2][3] = { { 0, 0, 0 }, { 0, 0, 0 } };
	int tangent = 0, axis, i, sky = 0, block = 0, count = 0;
	GXColor light;
	for (axis = 0; axis < 3; ++axis) {
		if (offset[axis]) continue;
		steps[tangent][axis] = corner[axis] ? 1 : -1;
		++tangent;
	}
	for (i = 0; i < 4; ++i) {
		int p[3];
		const SliceLightCell *side;
		for (axis = 0; axis < 3; ++axis)
			p[axis] = cell[axis] + offset[axis] + ((i & 1) ? steps[0][axis] : 0) + ((i & 2) ? steps[1][axis] : 0);
		side = &slice_light_cache[p[0]][p[2]][p[1]];
		if (i && !side->passable) continue;
		sky += side->sky;
		block += side->block;
		++count;
	}
	sky = (sky + count / 2) / count;
	block = (block + count / 2) / count;
	light.r = light.g = light.b = (u8)(light_curve(sky) * face_shade(offset) + 0.5f);
	light.a = light_curve(block);
	return light;
}

int main(void)
{
	static const int offsets[6][3] = { {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}, {-1,0,0}, {1,0,0} };
	static const int ys[] = { 1, 64, 128 }, zs[] = { 1, 8, 16 };
	uint32_t random = 1;
	int round, x, y, z, face, bits, yi, zi, checks = 0;
	for (round = 0; round < 20; ++round) {
		for (x = 0; x < 3; ++x) for (z = 0; z < 18; ++z) for (y = 0; y < 130; ++y) {
			SliceLightCell *sample = &slice_light_cache[x][z][y];
			random = random * 1664525u + 1013904223u;
			sample->sky = (random >> 16) & 15;
			sample->block = (random >> 20) & 15;
			sample->passable = (random >> 24) & 1;
		}
		for (face = 0; face < 6; ++face) for (bits = 0; bits < 8; ++bits)
			for (yi = 0; yi < 3; ++yi) for (zi = 0; zi < 3; ++zi) {
				int cell[3] = { 1, ys[yi], zs[zi] };
				u8 corner[3] = { bits & 1, (bits >> 1) & 1, (bits >> 2) & 1 };
				GXColor actual = smooth_face_light(cell, offsets[face], corner);
				GXColor expected = reference(cell, offsets[face], corner);
				if (actual.r != expected.r || actual.g != expected.g || actual.b != expected.b || actual.a != expected.a) return 1;
				++checks;
			}
	}
	printf("%d smooth-lighting cases matched\n", checks);
	return 0;
}
"""

with tempfile.TemporaryDirectory() as directory:
	executable = pathlib.Path(directory) / "mesh_light_test"
	subprocess.run(["cc", "-std=c99", "-O2", "-Wall", "-Werror", "-x", "c", "-", "-o", str(executable)],
		input=prefix + implementation + test, text=True, check=True)
	subprocess.run([str(executable)], check=True)
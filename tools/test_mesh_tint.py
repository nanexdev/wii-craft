import pathlib
import subprocess
import tempfile

mesh = (pathlib.Path(__file__).resolve().parent.parent / "source/mesh.c").read_text()
start = mesh.index("int column_biome(")
end = mesh.index("/* Directional face brightness", start)

source = r"""
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
typedef uint32_t u32;
#define CHUNK_SIZE 16
#define TINT_RADIUS 3
#define TINT_SAMPLES 49
#define TINT_KIND_COUNT 3
typedef struct { int chunk_x, chunk_z; u8 biome[CHUNK_SIZE][CHUNK_SIZE]; } WorldChunk;
typedef struct { u32 tint[TINT_KIND_COUNT]; } BiomeDef;
static WorldChunk chunks[3][3];
static BiomeDef biomes[256];
static unsigned available;
static u8 slice_tint[CHUNK_SIZE][TINT_KIND_COUNT][3];
static int chunk_coordinate(int x) { return x >= 0 ? x / CHUNK_SIZE : -((-x + CHUNK_SIZE - 1) / CHUNK_SIZE); }
static int clamp_int(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static const WorldChunk *find_chunk(int x, int z)
{
	int dx = x - chunks[1][1].chunk_x + 1, dz = z - chunks[1][1].chunk_z + 1;
	if (dx < 0 || dx >= 3 || dz < 0 || dz >= 3 || !(available & (1u << (dx * 3 + dz)))) return NULL;
	return &chunks[dx][dz];
}
static const BiomeDef *biome_def(int biome) { return &biomes[biome]; }
""" + mesh[start:end] + r"""
static void reference(const WorldChunk *chunk, int local_x, u8 out[CHUNK_SIZE][TINT_KIND_COUNT][3])
{
	int z, dx, dz, kind, color;
	for (z = 0; z < CHUNK_SIZE; ++z)
		for (kind = 0; kind < TINT_KIND_COUNT; ++kind)
			for (color = 0; color < 3; ++color) {
				int sum = 0;
				for (dx = -TINT_RADIUS; dx <= TINT_RADIUS; ++dx)
					for (dz = -TINT_RADIUS; dz <= TINT_RADIUS; ++dz) {
						int biome = column_biome(chunk, chunk->chunk_x * CHUNK_SIZE + local_x + dx,
							chunk->chunk_z * CHUNK_SIZE + z + dz);
						u32 tint = biome_def(biome)->tint[kind];
						sum += (tint >> (16 - color * 8)) & 255;
					}
				out[z][kind][color] = (u8)((sum + TINT_SAMPLES / 2) / TINT_SAMPLES);
			}
}
int main(void)
{
	uint32_t random = 1;
	u8 expected[CHUNK_SIZE][TINT_KIND_COUNT][3];
	int cx, cz, x, z, biome, kind, local_x, checks = 0;
	for (biome = 0; biome < 256; ++biome)
		for (kind = 0; kind < TINT_KIND_COUNT; ++kind) {
			random = random * 1664525u + 1013904223u;
			biomes[biome].tint[kind] = random & 0xffffffu;
		}
	for (cx = 0; cx < 3; ++cx) for (cz = 0; cz < 3; ++cz) {
		chunks[cx][cz].chunk_x = cx - 3;
		chunks[cx][cz].chunk_z = cz - 2;
		for (x = 0; x < CHUNK_SIZE; ++x) for (z = 0; z < CHUNK_SIZE; ++z) {
			random = random * 1664525u + 1013904223u;
			chunks[cx][cz].biome[x][z] = random >> 24;
		}
	}
	for (available = 0; available < 512; ++available)
		for (local_x = 0; local_x < CHUNK_SIZE; ++local_x) {
			reference(&chunks[1][1], local_x, expected);
			fill_slice_tint(&chunks[1][1], local_x);
			if (memcmp(slice_tint, expected, sizeof expected)) return 1;
			++checks;
		}
	printf("%d tint slices matched\n", checks);
	return 0;
}
"""

with tempfile.TemporaryDirectory() as directory:
	executable = pathlib.Path(directory) / "mesh_tint_test"
	subprocess.run(["cc", "-std=c99", "-O2", "-Wall", "-Werror", "-x", "c", "-", "-o", str(executable)],
		input=source, text=True, check=True)
	subprocess.run([str(executable)], check=True)
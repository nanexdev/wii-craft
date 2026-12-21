import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parent.parent
mesh = (root / "source/mesh.c").read_text()
blocks = (root / "source/blocks.c").read_text()
mesh_start = mesh.index("static inline u32 mesh_face_layers(")
mesh_end = mesh.index("static void build_slice_masks(", mesh_start)
fluid_start = blocks.index("int is_fluid_layer(")
fluid_end = blocks.index("/* Layers whose vertices", fluid_start)
face_start = blocks.index("int face_in_layer(")
face_end = blocks.index("/* Atlas tile", face_start)

source = r"""
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32;
enum { LAYER_OPAQUE, LAYER_TINT, LAYER_CUTOUT, LAYER_LAVA, LAYER_LAVA_FLOW, LAYER_WATER, LAYER_WALL, LAYER_VINE, LAYER_COUNT };
#define BF_FLUID (1u << 1)
typedef struct { unsigned flags, layer, tint_faces, skip_opaque; } BlockDef;
static BlockDef test_def;
static const BlockDef *block_def(int block) { (void)block; return &test_def; }
""" + blocks[fluid_start:fluid_end] + blocks[face_start:face_end] + mesh[mesh_start:mesh_end] + r"""
int main(void)
{
	unsigned tint, skip, fluid, fluid_layer;
	int face, layer, checks = 0;
	for (fluid = 0; fluid < 2; ++fluid)
		for (fluid_layer = 0; fluid_layer <= LAYER_COUNT; ++fluid_layer)
			for (tint = 0; tint < 64; ++tint)
				for (skip = 0; skip < 64; ++skip) {
					test_def.flags = fluid ? BF_FLUID : 0;
					test_def.layer = fluid_layer;
					test_def.tint_faces = tint;
					test_def.skip_opaque = skip;
					for (face = 0; face < 6; ++face) {
						u32 expected = 0;
						for (layer = 0; layer < LAYER_COUNT; ++layer)
							if (face_in_layer(0, face, layer)) expected |= 1u << layer;
						if (mesh_face_layers(&test_def, face) != expected) return 1;
						++checks;
					}
				}
	printf("%d face-layer cases matched\n", checks);
	return 0;
}
"""

with tempfile.TemporaryDirectory() as directory:
	executable = pathlib.Path(directory) / "mesh_layers_test"
	subprocess.run(["cc", "-std=c99", "-O2", "-Wall", "-Werror", "-x", "c", "-", "-o", str(executable)],
		input=source, text=True, check=True)
	subprocess.run([str(executable)], check=True)
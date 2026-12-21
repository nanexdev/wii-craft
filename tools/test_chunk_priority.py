import pathlib
import subprocess
import tempfile

mesh = (pathlib.Path(__file__).resolve().parent.parent / "source/mesh.c").read_text()
start = mesh.index("static int chunk_job_precedes(")
end = mesh.index("/* Earliest stage", start)
implementation = mesh[start:end]

test = r"""
#include <stdio.h>
#include <stddef.h>
typedef struct { int mesh_ready; } WorldChunk;
""" + implementation + r"""
int main(void)
{
	WorldChunk unseen = { 0 }, visible = { 1 };
	if (!chunk_job_precedes(&visible, 25, NULL, 0)) return 1;
	if (!chunk_job_precedes(&unseen, 1, &visible, 25)) return 2;
	if (chunk_job_precedes(&unseen, 25, &visible, 1)) return 3;
	if (!chunk_job_precedes(&unseen, 4, &visible, 4)) return 4;
	if (chunk_job_precedes(&visible, 4, &unseen, 4)) return 5;
	if (chunk_job_precedes(&unseen, 4, &unseen, 4)) return 6;
	puts("chunk job priority cases passed");
	return 0;
}
"""

with tempfile.TemporaryDirectory() as directory:
	executable = pathlib.Path(directory) / "chunk_priority_test"
	subprocess.run(["cc", "-std=c99", "-O2", "-Wall", "-Werror", "-x", "c", "-", "-o", str(executable)],
		input=test, text=True, check=True)
	subprocess.run([str(executable)], check=True)
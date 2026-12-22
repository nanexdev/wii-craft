#!/bin/bash
# Proves that the working tree simulates and draws the same as an older commit.
#   compare.sh prepare [commit]   build the commit and store its hashes (default 910a5c5, the last one before the optimisation work)
#   compare.sh                    build the working tree and list every line that differs
#   compare.sh raw                the same without undoing the two drawing rules below
# Work files go to $PERF_WORK (default /tmp/wii-perf). Each command takes one to two minutes.
#
# Two changes since 910a5c5 send less to the GPU on purpose: light changes no longer reopen hidden cave bands, and mobs out of view
# are skipped. The plain command puts the old rules back in a copy of the source, so everything else has to match byte for byte.
# If a sed below stops matching, the script stops: update it with the code.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"; ROOT="$HERE/../.."; W="${PERF_WORK:-/tmp/wii-perf}"; mkdir -p "$W"
if [ "$1" = prepare ]; then
	rm -rf "$W/base"; mkdir -p "$W/base" "$W/ref"
	git -C "$ROOT" archive "${2:-910a5c5}" source | tar x -C "$W/base"
	"$HERE/build.sh" "$W/base/source" "$W/base-build" | tail -1
	for a in "41 0 0" "71 100 -200" "541 -900 340"; do
		set -- $a
		"$HERE/run.sh" "$W/base-build" hash $1 $2 $3 > "$W/ref/h$1" 2>&1 &
	done
	wait
	wc -l "$W"/ref/h*
	exit
fi
[ -s "$W/ref/h541" ] || { echo "run '$0 prepare' first"; exit 1; }
mkdir -p "$W/tree"; rsync -rc --delete "$ROOT/source/" "$W/tree/"
if [ "$1" != raw ]; then
	python3 - "$W/tree" <<'P'
import sys
def sub(name, a, b):
    p = sys.argv[1] + "/" + name
    t = open(p).read()
    assert t.count(a) == 1, "compare.sh: pattern not found in " + name
    open(p, "w").write(t.replace(a, b))
sub("world.c", "{\n\tif (!defer || !chunk->mesh_ready) {", "{\n\tcave_mark_dirty(chunk);\n\tif (!defer || !chunk->mesh_ready) {")
sub("world.c", '#include "blocks.h"\n', '#include "blocks.h"\n#include "caves.h"\n')
sub("mob_models.c", "MOB_DRAW_RANGE * MOB_DRAW_RANGE) return 0;\n", "MOB_DRAW_RANGE * MOB_DRAW_RANGE) return 0;\n\treturn 1;\n")
P
fi
"$HERE/build.sh" "$W/tree" "$W/tree-build" | tail -1
"$HERE/check.sh" "$W/ref" "$W/tree-build" "$W/out"

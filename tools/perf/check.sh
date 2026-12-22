#!/bin/bash
# Compares two builds in three worlds at once. Usage: check.sh <reference dir of hash output> <build dir> <output dir>
# Every line that differs is something the game would show, store or simulate differently.
HERE="$(cd "$(dirname "$0")" && pwd)"
REF="$1"; B="$2"; O="$3"; mkdir -p "$O"; ulimit -c 0
for a in "41 0 0" "71 100 -200" "541 -900 340"; do
	set -- $a
	timeout 110 "$HERE/run.sh" "$B" hash $1 $2 $3 > "$O/h$1" 2>&1 &
done
wait
for k in 41 71 541; do
	echo "seed $k: $(diff "$REF/h$k" "$O/h$k" | grep -c '^>') of $(wc -l < "$REF/h$k") lines differ"
	diff "$REF/h$k" "$O/h$k" | grep '^>' | head -${LINES_SHOWN:-12}
done

#!/bin/bash
# Tests saving, loading and recovery from cut or damaged saves, in a throwaway copy of the SD folder. Usage: tools/perf/test_save.sh <build dir>
HERE="$(cd "$(dirname "$0")" && pwd)"; T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
cp -r "$HERE/../../build/sd/." "$T/"; mkdir -p "$T/wii-blocks"; rm -f "$T"/wii-blocks/world_*
export SDROOT="$T" PROFILE=save.txt
"$HERE/run.sh" "$1" save 41 0 0 || exit 1
# a file size limit below the size of the new save stands in for a full card
trap '' XFSZ
( ulimit -f 200; "$HERE/run.sh" "$1" save 41 0 0 full )

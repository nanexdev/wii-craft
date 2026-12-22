#!/bin/sh
# Runs a built harness. SDROOT picks another SD folder than build/sd. Usage: tools/perf/run.sh <build dir> hash|bench SEED X Z [scenario]
HERE=$(cd "$(dirname "$0")" && pwd)
B=$(cd "$1" && pwd)
shift
exec qemu-ppc -cpu 750cl ${QEMU_OPTS:-} -plugin "$B/wiicost.so,$(cat "$B/free_range"),model=0,out=$B/${PROFILE:-wiicost.txt}${STREAM:+,stream=$STREAM}${NTH:+,nth=$NTH}" "$B/harness.run" "${SDROOT:-$HERE/../../build/sd}" "$@"

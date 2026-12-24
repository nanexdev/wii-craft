#!/bin/sh
# Builds the harness from a source folder. Usage: tools/perf/build.sh <source dir> <output dir>
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
SRC=$(cd "$1" && pwd)
mkdir -p "$2"
OUT=$(cd "$2" && pwd)
: "${DEVKITPRO:=/opt/devkitpro}"
P="$DEVKITPRO/devkitPPC/bin/powerpc-eabi"
gcc -O2 -Wall -fPIC -shared $(pkg-config --cflags glib-2.0) "$HERE/wiicost.c" -o "$OUT/wiicost.so" $(pkg-config --libs glib-2.0)
# libogc headers with the time base replaced by the harness clock
if [ ! -d "$OUT/inc" ]; then
cp -r "$DEVKITPRO/libogc/include" "$OUT/inc"
python3 - "$OUT/inc/ogc/lwp_watchdog.h" <<'PY'
import sys, re
p = sys.argv[1]
t = open(p).read()
t2 = t.replace("return PPCGetTickCount();", "extern u64 harness_ticks(void); return harness_ticks();")
assert t != t2
open(p, "w").write(t2)
# the sync after a cache flush uses instructions a Linux process may not run
c = p.replace("ogc/lwp_watchdog.h", "tuxedo/ppc/cache.h")
t = open(c).read()
t2 = re.sub(r"(PPCDCache(?:Flush|Store)Async\(buf, size\);)[^}]*}", r"\1\n}", t)
assert t != t2
open(c, "w").write(t2)
PY
fi
CFLAGS="-g1 -O2 -ffp-contract=off -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -I../inc -I. -Itools/perf"
# the harness includes ../../source, so the tree under test is linked beside a copy of the harness
rm -rf "$OUT/tree"
HEADERS=$(cat "$SRC"/*.h "$SRC"/*.inc "$HERE"/*.h "$HERE/build.sh" | cksum)
[ "$HEADERS" = "$(cat "$OUT/headers" 2>/dev/null)" ] || rm -rf "$OUT/obj"
echo "$HEADERS" > "$OUT/headers"
mkdir -p "$OUT/tree/tools/perf" "$OUT/obj"
ln -s "$SRC" "$OUT/tree/source"
cp "$HERE/harness.c" "$HERE/stub.h" "$OUT/tree/tools/perf/"
cp "$ROOT"/*.h "$OUT/tree/" 2>/dev/null || true
[ -d "$ROOT/third_party" ] && ln -s "$ROOT/third_party" "$OUT/tree/third_party"
cd "$OUT/tree"
for f in source/*.c; do
	b=$(basename "$f" .c)
	[ "$b" = sound ] && continue
	extra=
	sum=$(cksum < "$f")
	[ -f "../obj/$b.o" ] && [ "$sum" = "$(cat "../obj/$b.sum" 2>/dev/null)" ] && continue
	echo "$sum" > "../obj/$b.sum"
	[ "$b" = app ] && extra="-Dmain=game_main"
	echo "$P-gcc $CFLAGS $extra -c $f -o ../obj/$b.o"
done > ../jobs
echo "$P-gcc $CFLAGS -Wall -c tools/perf/harness.c -o ../obj/zz_harness.o" >> ../jobs
xargs -P "$(nproc)" -d '\n' -n 1 sh -c < ../jobs
cd "$OUT"
rm -f obj/gx_stubs.o obj/sound_stubs.o obj/stubs.o
"$P-nm" -u obj/*.o | awk '$1=="U"{print $2}' | sort -u > undef
"$P-nm" obj/*.o | awk '$2 ~ /^[TDBRCSG]$/{print $3}' | sort -u > def
SPECIAL="GX_LoadPosMtxImm GX_LoadTexMtxImm GX_LoadProjectionMtx GX_LoadTexObj GX_InitTexObjFilterMode GX_InitTexObjWrapMode GX_CallDispList GX_Begin GX_BeginDispList GX_EndDispList GX_SetDrawSyncCallback GX_SetDrawSync GX_DrawDone GX_Init GX_GetYScaleFactor"
GX=$(comm -23 undef def | grep '^GX_' | while read -r n; do case " $SPECIAL " in *" $n "*) ;; *) echo "$n";; esac; done)
python3 "$HERE/gen_gx_stubs.py" "$OUT/inc" $GX > gx_stubs.c
# sound does nothing
{ echo '#include "source/sound.h"'
  python3 - "$SRC/sound.h" <<'PY'
import re, sys
t = re.sub(r"/\*.*?\*/", "", open(sys.argv[1]).read(), flags=re.S)
for m in re.finditer(r"^(void|int|u8|u32)\s+(\w+)\(([^;]*)\);", t, re.M):
    r, n, a = m.groups()
    print("%s %s(%s) { %s}" % (r, n, a, "" if r == "void" else "return 0; "))
PY
} > sound_stubs.c
cp "$HERE/stubs.c" .
cd tree
for f in gx_stubs sound_stubs stubs; do "$P-gcc" $CFLAGS -w -c ../$f.c -o ../obj/$f.o; done
cd ..
[ -f obj/stubs.o ]
# the stubs are linked side by side, so one address range covers them and the plugin charges nothing for it
GAME=$(ls obj/*.o | grep -vE 'obj/(gx_stubs|sound_stubs|stubs)\.o')
"$P-gcc" -mrvl -mcpu=750 -meabi -mhard-float -nostartfiles -Wl,-Map,harness.map -Wl,-e,_start -Wl,--nmagic -Wl,--no-warn-rwx-segments $GAME obj/gx_stubs.o obj/sound_stubs.o obj/stubs.o -lm -o harness.elf
"$P-nm" obj/gx_stubs.o obj/sound_stubs.o obj/stubs.o | awk '$2=="T"{print $3}' | sort -u > stub_names
"$P-nm" harness.elf | sort | awk 'NR==FNR{s[$1]=1;next} ($3 in s) && $1 ~ /^8/{if(!lo)lo=$1; hi=$1} END{print "free_lo=0x" lo ",free_hi=0x" hi}' stub_names - > free_range
python3 "$HERE/repack.py" harness.elf harness.run
chmod +x harness.run
echo built "$OUT/harness.elf" "$(cat free_range)"

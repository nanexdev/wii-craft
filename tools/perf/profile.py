#!/usr/bin/env python3
"""Cost per function from a wiicost.txt. Usage: profile.py <build dir> <file> <region number> [lines] [function to list by line]
Regions: 4 world, 5 render, 6 entities, 7 mobs, 9 particles, 11 fluid, 1 load, 13 player."""
import bisect, collections, subprocess, sys
d, name, region = sys.argv[1], sys.argv[2], int(sys.argv[3])
top = int(sys.argv[4]) if len(sys.argv) > 4 else 25
P = "/opt/devkitpro/devkitPPC/bin/powerpc-eabi-"
syms = []
for l in subprocess.run([P + "nm", d + "/harness.elf"], capture_output=True, text=True).stdout.splitlines():
    f = l.split()
    if len(f) == 3 and f[1] in "tT":
        syms.append((int(f[0], 16), f[2]))
syms.sort()
addrs = [s[0] for s in syms]
cost, miss, detail = collections.Counter(), collections.Counter(), {}
frames = 1
for l in open(d + "/" + name):
    f = l.split()
    if f[0] == "R" and int(f[1]) == region:
        frames = int(f[2]); print("n %s avg %.0f us  insns/frame %d  L1 misses/frame %d  L2 misses/frame %d" % (f[2], int(f[3]) / 4 / 729 / frames, int(f[5]) / frames, int(f[6]) / frames, int(f[7]) / frames))
    if f[0] == "P" and int(f[1]) == region:
        pc = int(f[2], 16)
        s = syms[bisect.bisect_right(addrs, pc) - 1][1]
        cost[s] += int(f[3]); miss[s] += int(f[4])
        if len(sys.argv) > 5 and s == sys.argv[5]:
            detail[pc] = (int(f[3]), int(f[4]))
u = 4 * 729 * frames
for s, c in sorted(((s, cost[s] + miss[s]) for s in cost), key=lambda x: -x[1])[:top]:
    print("%8.1f us  %8.1f in misses  %s" % (c / u, miss[s] / u, s))
if detail:
    # grouped by source line, inlined code under the line it came from
    out = subprocess.run([P + "addr2line", "-e", d + "/harness.elf"], input="\n".join("%x" % pc for pc in detail), capture_output=True, text=True).stdout.splitlines()
    lines = collections.Counter()
    for where, (c, m) in zip(out, detail.values()):
        lines[where.split("/")[-1].split(" ")[0]] += c + m
    for where, c in lines.most_common(32):
        print("%8.1f us  %s" % (c / u, where))

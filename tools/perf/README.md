# tools/perf

Runs the game's own PowerPC code on the PC, without a Wii or Dolphin, to answer two questions: did a change alter anything, and what does it cost.
Needs devkitPPC, `qemu-ppc` with plugin support, gcc and glib. Start with `handoff/PERF_HANDOFF.md`.

| File | What |
|---|---|
| `compare.sh` | Compares the working tree with an older commit. Run `compare.sh prepare` once, then `compare.sh` after each change |
| `build.sh <source dir> <out dir>` | Builds a harness from a source folder, 2 s when little changed |
| `run.sh <build dir> hash\|bench\|save\|mobs SEED X Z [n]` | Runs it. `PROFILE=name` names the profile file in the build folder, `SDROOT=dir` picks the SD folder |
| `check.sh <ref dir> <build dir> <out dir>` | The three-world comparison `compare.sh` uses |
| `profile.py <build dir> <file> <region> [lines] [function]` | Cost by function, or by source line of one function |
| `test_save.sh <build dir>` | Saving, loading, cut and damaged saves, a full card. Works in a throwaway folder |
| `test_sqrtf.sh` | `sqrtf` against the C library, all cases, 30 s |
| `harness.c` | The scenarios. `wiicost.c` is the cost model and GPU stream hash, `stubs.c` and `gen_gx_stubs.py` stand in for libogc |

Bench scenarios: 0 stand, 1 turn, 2 fly 50 blocks, 3 dig, 4 water, 5 20 mobs, 6 200 items, 7 explosion, 8 load the near chunks, 9 90 TNT,
10 fly with 200,000 edits, 11 edit list full, 12 every kind of mob.

Profile regions: 1 load, 4 world, 5 render, 6 entities, 7 mobs, 8 shots and blasts, 9 particles, 11 fluid, 13 player. Example:

```sh
tools/perf/build.sh "$PWD/source" /tmp/hn
PROFILE=p2.txt tools/perf/run.sh /tmp/hn bench 41 0 0 2
python3 tools/perf/profile.py /tmp/hn p2.txt 4 20                       # WORLD by function
python3 tools/perf/profile.py /tmp/hn p2.txt 4 0 process_world_jobs     # one function by line
```

Limits: the times are a model (instruction costs, L1 and L2 misses), good for comparing two builds and not for predicting a Wii to the millisecond.
There is no GPU, sound, input or SD timing. Four runs at once is right for a 4-core machine.

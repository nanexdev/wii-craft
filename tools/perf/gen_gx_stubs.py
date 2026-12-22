#!/usr/bin/env python3
"""Writes recording stubs for the libogc GX state calls the game uses. Usage: gen_gx_stubs.py <libogc include dir> <name>..."""
import re, sys
inc, names = sys.argv[1], sys.argv[2:]
text = open(inc + "/ogc/gx.h", encoding="utf-8", errors="replace").read()
text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
print('#include <gccore.h>\n#include "stub.h"')
for i, name in enumerate(names):
    m = re.search(r"^\s*(?:extern\s+)?([\w \*]+?)\b%s\s*\(([^)]*)\)\s*;" % name, text, re.M)
    if not m:
        sys.exit("no prototype for " + name)
    ret, args = m.group(1).strip(), m.group(2).strip()
    body, params = ["REC(0x47580000u + %du);" % i], []
    for k, a in enumerate([] if args in ("", "void") else args.split(",")):
        a = a.strip()
        params.append(a)
        arg = re.search(r"(\w+)\s*(?:\[\w*\])*$", a).group(1)
        kind = a[: a.rindex(arg)].strip()
        if "*" in a or "[" in a:
            body.append("(void)%s;" % arg) # addresses differ between builds
        elif kind == "f32":
            body.append("REC_F(%s);" % arg)
        elif kind == "GXColor":
            body.append("REC_COLOR(%s);" % arg)
        else:
            body.append("REC((u32)%s);" % arg)
    body.append("CHARGE(20);")
    if ret != "void":
        body.append("return 0;")
    print("%s %s(%s) { %s }" % (ret, name, ", ".join(params) or "void", " ".join(body)))

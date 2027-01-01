#!/usr/bin/env python3
# Apply D15/D17 foundation_min integration to a PRIVATE copy of compat/.
# Never run this against the repository's live compat/ directory; run.sh and
# integration builds pass a temp/private copy. Idempotent.
import sys
import os

def main():
    if len(sys.argv) != 3:
        print("usage: apply_integration.py PRIVATE_COMPAT_DIR FOUNDATION_DIR", file=sys.stderr)
        return 2
    compat_dir = os.path.abspath(sys.argv[1])
    fx_dir = os.path.abspath(sys.argv[2])

    bpath = os.path.join(compat_dir, "bindings.cpp")
    with open(bpath, "r", encoding="utf-8") as f:
        b = f.read()
    if '#include "foundation_min.h"' not in b:
        if '#include "objc_rt.h"\n' in b:
            b = b.replace('#include "objc_rt.h"\n', '#include "objc_rt.h"\n#include "foundation_min.h"\n', 1)
        else:
            b = b.replace('#include "bindings.h"\n', '#include "bindings.h"\n#include "foundation_min.h"\n', 1)
    anchor = "const Binding bindings[] = {\n"
    assert anchor in b, "bindings array anchor missing"
    with open(os.path.join(fx_dir, "bindings.txt"), "r", encoding="utf-8") as f:
        bind_lines = [ln.strip() for ln in f if ln.strip().startswith("BIND(")]
    missing = [ln for ln in bind_lines if ln not in b]
    if missing:
        b = b.replace(anchor, anchor + "".join("    " + ln + "\n" for ln in missing), 1)
    with open(bpath, "w", encoding="utf-8") as f:
        f.write(b)

    mpath = os.path.join(compat_dir, "Makefile")
    with open(mpath, "r", encoding="utf-8") as f:
        m = f.read()
    if "$(OUT)/foundation_min.o" not in m:
        if "$(OUT)/objc_rt.o " in m:
            m = m.replace("$(OUT)/objc_rt.o ", "$(OUT)/objc_rt.o $(OUT)/foundation_min.o ", 1)
        elif "$(OUT)/macho_exports.o " in m:
            m = m.replace("$(OUT)/macho_exports.o ", "$(OUT)/macho_exports.o $(OUT)/foundation_min.o ", 1)
        else:
            raise AssertionError("Makefile OBJS anchor missing")
    with open(mpath, "w", encoding="utf-8") as f:
        f.write(m)
    return 0

if __name__ == "__main__":
    sys.exit(main())

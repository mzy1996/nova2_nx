#!/usr/bin/env python3
"""Dump the disassembly of the classes that drive the engine's entry points."""
import sys, os, logging
logging.disable(logging.CRITICAL)
from androguard.core.dex import DEX

ROOT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx"
dex = DEX(open(os.path.join(ROOT, "work", "apk", "classes.dex"), "rb").read())

WANT = sys.argv[1:] or ["GameRenderer", "GLGame", "GameGLSurfaceView", "GLResLoader",
                        "GLUtils", "Device"]

for c in dex.get_classes():
    name = c.get_name()
    if not any(w in name for w in WANT):
        continue
    print("=" * 78)
    print(name, "extends", c.get_superclassname())
    for f in c.get_fields():
        print("   field %s %s" % (f.get_name(), f.get_descriptor()))
    for m in c.get_methods():
        print("  --- %s%s  [%s]" % (m.get_name(), m.get_descriptor(), m.get_access_flags_string()))
        code = m.get_code()
        if code is None:
            continue
        for ins in code.get_bc().get_instructions():
            print("      %-6s %s" % (ins.get_name(), ins.get_output()))

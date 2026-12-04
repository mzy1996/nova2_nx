#!/usr/bin/env python3
"""Dump the disassembly of the engine-driving Java classes to a file."""
import sys, os
from androguard.core.dex import DEX
from androguard.util import set_log

set_log("ERROR")

ROOT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx"
OUT = os.path.join(ROOT, "docs", "analysis", "dex_disasm.txt")
os.makedirs(os.path.dirname(OUT), exist_ok=True)

dex = DEX(open(os.path.join(ROOT, "work", "apk", "classes.dex"), "rb").read())

WANT = ["GameRenderer", "GLGame", "GameGLSurfaceView", "GLResLoader", "GLUtils",
        "Musicplayer", "GLMediaPlayer", "GameInstaller", "GDRMPolicy", "GLiveMain",
        "GloftN2HP/GL", "Nova", "IGPActivity", "GameActivity", "MyVideoView"]

with open(OUT, "w", encoding="utf-8") as f:
    for c in dex.get_classes():
        name = c.get_name()
        if not any(w in name for w in WANT):
            continue
        f.write("=" * 78 + "\n")
        f.write("%s  extends %s\n" % (name, c.get_superclassname()))
        for fl in c.get_fields():
            f.write("   field %s %s\n" % (fl.get_name(), fl.get_descriptor()))
        for m in c.get_methods():
            f.write("  --- %s%s  [%s]\n" % (m.get_name(), m.get_descriptor(),
                                            m.get_access_flags_string()))
            code = m.get_code()
            if code is None:
                continue
            for ins in code.get_bc().get_instructions():
                f.write("      %-8s %s\n" % (ins.get_name(), ins.get_output()))
print("wrote", OUT, os.path.getsize(OUT))

# also: every class, one per line (for classes.txt)
with open(os.path.join(ROOT, "docs", "analysis", "all_classes.txt"), "w", encoding="utf-8") as f:
    for c in dex.get_classes():
        f.write(c.get_name().lstrip("L").rstrip(";").replace("/", ".") + "\n")
print("classes written")

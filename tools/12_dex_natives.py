#!/usr/bin/env python3
"""Extract every native method declaration from classes.dex, plus the classes
and the calls into them."""
import sys, os
from androguard.core.dex import DEX

ROOT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx"
APK = os.path.join(ROOT, "work", "apk")
dex = DEX(open(os.path.join(APK, "classes.dex"), "rb").read())

print("### native methods")
n = 0
for c in dex.get_classes():
    cls = c.get_name()
    for m in c.get_methods():
        code = m.get_code()
        if code is None or code.get_bc() is None:
            # no code offset: could be abstract/native
            pass
        flags = m.get_access_flags_string()
        if "native" in (flags or "").split():
            n += 1
            print("%-70s %s%s" % (cls, m.get_name(), m.get_descriptor()))
print("total native:", n)

print()
print("### classes loaded with System.loadLibrary / <clinit> strings")
for s in dex.get_strings():
    v = s.get()
    if v.endswith(".so") or "loadLibrary" in v:
        print("  ", v)

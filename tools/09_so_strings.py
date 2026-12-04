#!/usr/bin/env python3
"""Extract JNI-relevant strings from libnova2.so: class descriptors, method
names, signatures, and data paths."""
import re, sys, os

ROOT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx"
SO = os.path.join(ROOT, "work", "apk", "lib", "armeabi-v7a", "libnova2.so")
data = open(SO, "rb").read()

runs = [(m.start(), m.group().decode("latin1")) for m in re.finditer(rb"[\x20-\x7e]{3,}", data)]


def show(label, pred, limit=400):
    print("=" * 78)
    print(label)
    seen, out = set(), []
    for off, s in runs:
        if s in seen:
            continue
        if pred(s):
            seen.add(s)
            out.append((off, s))
    for off, s in out[:limit]:
        print("  %08x  %s" % (off, s[:140]))
    print("  total:", len(out))


show("JNI class descriptors (com/gameloft ...)", lambda s: "com/gameloft" in s or "com.gameloft" in s)
show("JNI type signatures", lambda s: re.fullmatch(r"\([^)]*\)[^)]*", s) and len(s) < 40)
show("data paths", lambda s: ("/sdcard" in s or "/data/" in s or s.startswith("/") ) and len(s) < 160)
show("gameloft/games paths", lambda s: "gameloft" in s.lower())
show("glaze/gla extensions", lambda s: ".gla" in s or ".glza" in s or ".bar" in s or ".mp4" in s)

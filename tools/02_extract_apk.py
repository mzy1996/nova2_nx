#!/usr/bin/env python3
"""Extract the APK to work/apk."""
import zipfile, os, shutil

ROOT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx"
APK = os.path.join(ROOT, "NOVA 2 HD .apk")
OUT = os.path.join(ROOT, "work", "apk")

if os.path.isdir(OUT):
    shutil.rmtree(OUT)
os.makedirs(OUT, exist_ok=True)

with zipfile.ZipFile(APK) as z:
    z.extractall(OUT)
    print("extracted", len(z.infolist()), "entries to", OUT)

for dirpath, dirnames, filenames in os.walk(OUT):
    for f in sorted(filenames):
        p = os.path.join(dirpath, f)
        rel = os.path.relpath(p, OUT)
        if os.path.getsize(p) > 30000 or rel.startswith("lib"):
            print("%10d  %s" % (os.path.getsize(p), rel))

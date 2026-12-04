#!/usr/bin/env python3
"""Inventory the NOVA 2 HD APK."""
import zipfile, sys, os

APK = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx\NOVA 2 HD .apk"

z = zipfile.ZipFile(APK)
infos = z.infolist()
print("entries:", len(infos))
total = sum(i.file_size for i in infos)
print("uncompressed total: %.1f MiB" % (total / 1048576))

print()
print(f"{'size':>10} {'comp':>10}  name")
for i in sorted(infos, key=lambda i: -i.file_size)[:60]:
    print(f"{i.file_size:>10} {i.compress_size:>10}  {i.filename}")

# group by top-level dir + extension
print()
from collections import Counter
c = Counter()
for i in infos:
    ext = os.path.splitext(i.filename)[1].lower()
    c[ext or "<none>"] += 1
print("by extension:", dict(c.most_common(30)))

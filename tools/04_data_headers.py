#!/usr/bin/env python3
"""Peek at the .gla / .glza / .bar data containers."""
import os, struct, binascii

ROOT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx"
DATA = os.path.join(ROOT, "gameloft", "games", "GloftN2HP")

for name in sorted(os.listdir(DATA)):
    p = os.path.join(DATA, name)
    if not os.path.isfile(p):
        continue
    sz = os.path.getsize(p)
    with open(p, "rb") as f:
        head = f.read(128)
    print("=" * 78)
    print(f"{name}  ({sz} bytes)")
    print("  hex :", binascii.hexlify(head[:64]).decode())
    print("  asc :", "".join(chr(b) if 32 <= b < 127 else "." for b in head[:64]))
    # try to interpret first dwords
    if len(head) >= 16:
        print("  u32 :", [hex(x) for x in struct.unpack("<4I", head[:16])])
        print("  u32b:", [hex(x) for x in struct.unpack(">4I", head[:16])])

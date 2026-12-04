#!/usr/bin/env python3
"""Extract every .gla entry by offset/size (names are ciphered) and classify by magic."""
import os, struct, collections

ROOT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx"
DATA = os.path.join(ROOT, "gameloft", "games", "GloftN2HP")

MAGICS = [
    (b"\x89PNG", "PNG"), (b"DDS ", "DDS"), (b"RIFF", "RIFF"), (b"OggS", "OGG"),
    (b"PK\x03\x04", "ZIP"), (b"%PDF", "PDF"), (b"glTF", "GLTF"), (b"\x1bLua", "LuaBC"),
    (b"LuaQ", "LuaQ"), (b"\x00\x00\x00\x0cJXL", "JXL"), (b"GLS", "GLS"), (b"GLX", "GLX"),
]


def classify(b):
    for m, name in MAGICS:
        if b.startswith(m):
            return name
    # printable ascii?
    if all(32 <= c < 127 or c in (9, 10, 13) for c in b[:32]) and b[:1].strip():
        return "TEXT?"
    return None


for fname in sorted(os.listdir(DATA)):
    if not fname.endswith(".gla"):
        continue
    p = os.path.join(DATA, fname)
    with open(p, "rb") as f:
        data = f.read()
    h0, dstart, tend, count = struct.unpack(">4I", data[:16])
    if 16 + 16 * count != tend:
        print(f"{fname}: BAD HEADER {h0:x} {dstart:x} {tend:x} {count}")
        continue
    kinds = collections.Counter()
    info = []
    for i in range(count):
        off, sz, nm, fl = struct.unpack(">4I", data[16 + i * 16: 32 + i * 16])
        chunk = data[off:off + min(sz, 32)]
        k = classify(chunk) or "??"
        kinds[k] += 1
        info.append((i, off, sz, fl, k, chunk[:8].hex()))
    print("=" * 78)
    print(f"{fname}  count={count}  kinds={dict(kinds)}")
    for row in info[:10]:
        print("   #%-3d off=%08x sz=%8d fl=%d %-6s %s" % row)

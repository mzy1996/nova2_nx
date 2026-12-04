#!/usr/bin/env python3
"""Dump full small entries and heads of larger ones to identify inner formats."""
import os, struct, zipfile, io

ROOT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx"
DATA = os.path.join(ROOT, "gameloft", "games", "GloftN2HP")


def recs(fname):
    p = os.path.join(DATA, fname)
    data = open(p, "rb").read()
    h0, ds, te, cnt = struct.unpack(">4I", data[:16])
    out = []
    for i in range(cnt):
        off, sz, nm, fl = struct.unpack(">4I", data[16 + i * 16: 32 + i * 16])
        out.append((off, sz, fl))
    return data, out


def dump(b, base=0, n=None):
    n = len(b) if n is None else n
    for i in range(0, min(n, len(b)), 16):
        c = b[i:i + 16]
        print("  %08x  %-47s  %s" % (base + i, " ".join("%02x" % x for x in c),
                                     "".join(chr(x) if 32 <= x < 127 else "." for x in c)))


print("### particlesystems.gla entry #2 (32x32, 708B) FULL")
d, r = recs("particlesystems.gla")
dump(d[r[2][0]:r[2][0] + 708])

print()
print("### weapons.gla entry #0 (493B) FULL")
d, r = recs("weapons.gla")
dump(d[r[0][0]:r[0][0] + 493])

print()
print("### sprites.gla entry #0 (51249B) head 160")
d, r = recs("sprites.gla")
dump(d[r[0][0]:r[0][0] + 160])

print()
print("### menus.gla entry #4 (256x256 43716B) head 96")
d, r = recs("menus.gla")
dump(d[r[4][0]:r[4][0] + 96])

print()
print("### effects.gla entry #0 ZIP contents")
d, r = recs("effects.gla")
b = d[r[0][0]:r[0][0] + r[0][1]]
z = zipfile.ZipFile(io.BytesIO(b))
for i in z.infolist():
    print("   %8d -> %8d  %s" % (i.compress_size, i.file_size, i.filename))
name = z.infolist()[0].filename
data0 = z.read(name)
dump(data0[:96])

print()
print("### levels.gla entry #1 (446B, flag=1) FULL")
d, r = recs("levels.gla")
dump(d[r[1][0]:r[1][0] + 446])

print()
print("### strings.gla entry #0 (1619B, flag=1) head 200")
d, r = recs("strings.gla")
dump(d[r[0][0]:r[0][0] + 200])

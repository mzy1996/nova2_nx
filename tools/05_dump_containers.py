#!/usr/bin/env python3
"""Dump head/tail of a container and hunt for embedded file signatures."""
import os, re, binascii, collections

ROOT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx"
DATA = os.path.join(ROOT, "gameloft", "games", "GloftN2HP")


def dump(p, off, n, base=0):
    with open(p, "rb") as f:
        f.seek(off)
        b = f.read(n)
    for i in range(0, len(b), 16):
        chunk = b[i:i + 16]
        hx = " ".join("%02x" % c for c in chunk)
        asc = "".join(chr(c) if 32 <= c < 127 else "." for c in chunk)
        print("  %08x  %-47s  %s" % (base + i, hx, asc))


def strings_in(p, minlen=5, limit=None, alph=r"[\x20-\x7e]{%d,}"):
    with open(p, "rb") as f:
        data = f.read()
    out = []
    for m in re.finditer((alph % minlen).encode(), data):
        out.append((m.start(), m.group().decode("latin1")))
        if limit and len(out) >= limit:
            break
    return out


for name in ["strings.gla", "menus.gla"]:
    p = os.path.join(DATA, name)
    print("=" * 78)
    print(name, os.path.getsize(p))
    print("-- head 512 --")
    dump(p, 0, 512)
    print("-- tail 256 --")
    sz = os.path.getsize(p)
    dump(p, sz - 256, 256, base=sz - 256)
    print("-- first 60 printable runs >=6 --")
    for off, s in strings_in(p, 6, limit=60):
        print("   %9d  %r" % (off, s[:110]))

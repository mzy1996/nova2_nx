#!/usr/bin/env python3
"""Reverse the .gla container: 16-byte BE header + N x 16-byte records + name blob."""
import os, struct, binascii

ROOT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx"
DATA = os.path.join(ROOT, "gameloft", "games", "GloftN2HP")


def dump_region(b, base=0, n=256):
    for i in range(0, min(n, len(b)), 16):
        chunk = b[i:i + 16]
        hx = " ".join("%02x" % c for c in chunk)
        asc = "".join(chr(c) if 32 <= c < 127 else "." for c in chunk)
        print("  %08x  %-47s  %s" % (base + i, hx, asc))


for name in ["strings.gla", "menus.gla"]:
    p = os.path.join(DATA, name)
    with open(p, "rb") as f:
        data = f.read()
    h0, dstart, tend, count = struct.unpack(">4I", data[:16])
    print("=" * 78)
    print(f"{name}  size={len(data)}")
    print(f"  h0=0x{h0:x} dataStart=0x{dstart:x} tableEnd=0x{tend:x} count={count}")
    print(f"  check tableEnd == 16+16*count -> {16 + 16 * count} (match={16 + 16 * count == tend})")
    recs = []
    for i in range(count):
        off, sz, nm, fl = struct.unpack(">4I", data[16 + i * 16: 32 + i * 16])
        recs.append((off, sz, nm, fl))
    for r in recs[:6]:
        print("   rec off=%08x sz=%08x nameoff=%08x flag=%08x" % r)
    print("  -- name blob (tableEnd..tableEnd+320) --")
    dump_region(data[tend:tend + 320], base=tend)
    print("  sizes unique flags:", sorted({r[3] for r in recs}))
    print("  max nameoff:", max(r[2] for r in recs), " blob len:", dstart - tend)
    # check contiguity
    ok = all(recs[i][0] + recs[i][1] == recs[i + 1][0] for i in range(len(recs) - 1))
    print("  contiguous:", ok, " first off", hex(recs[0][0]), " last end",
          hex(recs[-1][0] + recs[-1][1]), " filesize", hex(len(data)))

#!/usr/bin/env python3
"""convert_atc_to_dxt.py -- turn the Adreno data set's textures into DXT5.

The "MaxGraphics" Adreno data pack stores its textures as DDS files whose
fourCC is ATCA (ATI's ATC, the Adreno hardware format). A Switch GPU has no ATC
decoder, so the engine would have to expand them in software; DXT5 (BC3) it
supports in hardware, and the container stays the same DDS, which the engine
already reads (its string table has DDS, DXT1, DXT5 and ATC, so it picks the
path from the fourCC).

Both formats are 4x4 blocks of 16 bytes, and the alpha half is bit-identical
(DXT5's alpha block is not what ATCA varies), so only the colour half needs
work: decode ATCA's two RGB555 endpoints and 2-bit indices, then re-encode as a
DXT5 colour block (two RGB565 endpoints plus indices chosen per pixel).

    python3 tools/convert_atc_to_dxt.py <in.pak> <out.pak> [...]

A .pak is the zip the game reads; every *.tga in it that is really an ATCA DDS
is rewritten, and the archive is written back with the same entries.
"""
import io
import struct
import sys
import zipfile

DDS_MAGIC = b"DDS "
FOURCC_OFF = 84


def _unpack565(v):
    r = (v >> 11) & 0x1F
    g = (v >> 5) & 0x3F
    b = v & 0x1F
    return (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)


def _unpack555(v):
    r = (v >> 10) & 0x1F
    g = (v >> 5) & 0x1F
    b = v & 0x1F
    return (r << 3 | r >> 2, g << 3 | g >> 2, b << 3 | b >> 2)


def _pack565(c):
    r = max(0, min(255, c[0])) >> 3
    g = max(0, min(255, c[1])) >> 2
    b = max(0, min(255, c[2])) >> 3
    return (r << 11) | (g << 5) | b


def atc_block_to_rgba(blk):
    """One ATCA colour block (8 bytes) -> 16 (r,g,b) tuples, row major."""
    c0, c1 = struct.unpack_from("<HH", blk, 0)
    bits = int.from_bytes(blk[4:8], "little")
    a = _unpack555(c0)
    b = _unpack555(c1)
    if c0 > c1:
        c2 = ((5 * a[0] + 3 * b[0]) // 8, (5 * a[1] + 3 * b[1]) // 8, (5 * a[2] + 3 * b[2]) // 8)
        c3 = ((3 * a[0] + 5 * b[0]) // 8, (3 * a[1] + 5 * b[1]) // 8, (3 * a[2] + 5 * b[2]) // 8)
    else:
        c2 = ((a[0] + b[0]) // 2, (a[1] + b[1]) // 2, (a[2] + b[2]) // 2)
        c3 = (0, 0, 0)
    pal = (a, b, c2, c3)
    return [pal[(bits >> (2 * i)) & 3] for i in range(16)]


def encode_dxt5_colour(px):
    """16 (r,g,b) tuples -> DXT5 colour block: 565 endpoints + 2-bit indices."""
    rmin = gmin = bmin = 255
    rmax = gmax = bmax = 0
    for r, g, b in px:
        if r < rmin: rmin = r
        if r > rmax: rmax = r
        if g < gmin: gmin = g
        if g > gmax: gmax = g
        if b < bmin: bmin = b
        if b > bmax: bmax = b
    c0 = _pack565((rmax, gmax, bmax))
    c1 = _pack565((rmin, gmin, bmin))
    if c0 == c1:
        return struct.pack("<HHI", c0, c1, 0)
    a = _unpack565(c0)
    b = _unpack565(c1)
    pal = (
        a,
        b,
        ((2 * a[0] + b[0]) // 3, (2 * a[1] + b[1]) // 3, (2 * a[2] + b[2]) // 3),
        ((a[0] + 2 * b[0]) // 3, (a[1] + 2 * b[1]) // 3, (a[2] + 2 * b[2]) // 3),
    )
    bits = 0
    for i, (r, g, b) in enumerate(px):
        best, bd = 0, 1 << 30
        for k, (pr, pg, pb) in enumerate(pal):
            d = (r - pr) ** 2 + (g - pg) ** 2 + (b - pb) ** 2
            if d < bd:
                bd, best = d, k
        bits |= best << (2 * i)
    return struct.pack("<HHI", c0, c1, bits)


def convert_dds(data):
    """An ATCA DDS -> DXT5 DDS (same header, new fourCC and blocks)."""
    if data[:4] != DDS_MAGIC or data[FOURCC_OFF:FOURCC_OFF + 4] != b"ATCA":
        return None
    h = bytearray(data[:128])
    struct.pack_into("<4s", h, FOURCC_OFF, b"DXT5")
    body = data[128:]
    out = bytearray(len(body))
    for off in range(0, len(body), 16):
        blk = body[off:off + 16]
        if len(blk) < 16:
            break
        # ATCA: colour first (8), then the DXT5-compatible alpha (8).
        out[off:off + 8] = encode_dxt5_colour(atc_block_to_rgba(blk[0:8]))
        out[off + 8:off + 16] = blk[8:16]
    return bytes(h) + bytes(out)


def convert_pak(src, dst):
    zin = zipfile.ZipFile(src)
    n_ok = n_skip = 0
    with zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED, 6) as zout:
        for info in zin.infolist():
            data = zin.read(info.filename)
            if info.filename.lower().endswith(".tga"):
                new = convert_dds(data)
                if new is not None:
                    data = new
                    n_ok += 1
                else:
                    n_skip += 1
            zout.writestr(info.filename, data, zipfile.ZIP_DEFLATED)
    zin.close()
    print("%-28s ATCA->DXT5 %4d   other %4d   -> %s" % (src.split("/")[-1], n_ok, n_skip, dst))


if __name__ == "__main__":
    if len(sys.argv) < 3 or len(sys.argv) % 2:
        print(__doc__)
        sys.exit(1)
    for i in range(1, len(sys.argv), 2):
        convert_pak(sys.argv[i], sys.argv[i + 1])

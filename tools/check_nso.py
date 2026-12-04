#!/usr/bin/env python3
"""check_nso.py -- validate an NSO the way a loader reads it.

Reads the 0x100-byte header, checks the magic and every segment's file range,
decodes each segment's LZ4 block (literal/match token stream) and compares it
with the SHA-256 the header carries. Exit 0 when it all holds.

  python3 tools/check_nso.py build/mc2bp_nx.nso [expected.elf]
"""
import hashlib
import struct
import sys


def lz4_block_decode(src, expected_len):
    """Decode one LZ4 block (the format the NSO segments use)."""
    out = bytearray()
    i = 0
    n = len(src)
    while i < n:
        token = src[i]
        i += 1
        lit = token >> 4
        if lit == 15:
            while True:
                b = src[i]
                i += 1
                lit += b
                if b != 255:
                    break
        out += src[i:i + lit]
        i += lit
        if i >= n:
            break
        offset = src[i] | (src[i + 1] << 8)
        i += 2
        if offset == 0:
            raise ValueError("zero match offset")
        mlen = token & 0x0F
        if mlen == 15:
            while True:
                b = src[i]
                i += 1
                mlen += b
                if b != 255:
                    break
        mlen += 4
        start = len(out) - offset
        if start < 0:
            raise ValueError("match before the start")
        for k in range(mlen):
            out.append(out[start + k])
    if len(out) != expected_len:
        raise ValueError(f"decoded {len(out)} bytes, header says {expected_len}")
    return bytes(out)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    path = sys.argv[1]
    data = open(path, "rb").read()

    if len(data) < 0x100 or data[:4] != b"NSO0":
        sys.exit("not an NSO (magic)")
    unk1, unk2, unk3 = struct.unpack_from("<III", data, 4)
    segs = [struct.unpack_from("<IIII", data, 0x10 + 16 * i) for i in range(3)]
    comp = struct.unpack_from("<III", data, 0x60)
    hashes = [data[0xA0 + 32 * i:0xA0 + 32 * (i + 1)] for i in range(3)]

    print(f"{path}: {len(data)} bytes, unk={unk1},{unk2},0x{unk3:x}")
    total = 0
    for i, (foff, dst, dsz, extra) in enumerate(segs):
        csz = comp[i]
        blob = data[foff:foff + csz]
        if len(blob) != csz:
            sys.exit(f"segment {i}: compressed size runs past the file")
        if i == 2:
            bss = extra
            print(f"  seg{i}: file 0x{foff:X} dst 0x{dst:X} data 0x{dsz:X} bss 0x{bss:X} comp 0x{csz:X}")
        else:
            print(f"  seg{i}: file 0x{foff:X} dst 0x{dst:X} data 0x{dsz:X} comp 0x{csz:X}")
            if extra != 1:
                sys.exit(f"segment {i}: align field should be 1")
        try:
            raw = lz4_block_decode(blob, dsz)
        except Exception as e:
            sys.exit(f"segment {i}: LZ4: {e}")
        digest = hashlib.sha256(raw).digest()
        if digest != hashes[i]:
            sys.exit(f"segment {i}: SHA-256 mismatch")
        total = foff + csz
    if total != len(data):
        print(f"  note: segments end at 0x{total:X}, file is 0x{len(data):X}")

    if len(sys.argv) > 2:
        with open(sys.argv[2], "rb") as f:
            elf = f.read()
        e_phoff, = struct.unpack_from("<I", elf, 0x1C)
        e_phentsize, e_phnum = struct.unpack_from("<HH", elf, 0x2A)
        loads = []
        for i in range(e_phnum):
            p = struct.unpack_from("<IIIIIIII", elf, e_phoff + i * e_phentsize)
            if p[0] == 1:
                loads.append((p[1], p[2], p[4], p[5]))
        for i, (off, va, fsz, msz) in enumerate(loads[:3]):
            foff, dst, dsz, extra = segs[i]
            raw = lz4_block_decode(data[foff:foff + comp[i]], dsz)
            if raw != elf[off:off + fsz] or dst != va:
                sys.exit(f"segment {i}: does not match the ELF's PT_LOAD")
        print("  segments match the ELF's program headers")
    print("OK")


if __name__ == "__main__":
    main()

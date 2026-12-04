#!/usr/bin/env python3
"""elf2nso32.py -- ELF32 (ARM) -> NSO, the 32-bit program the ExeFS override
holds. devkitPro's elf2nso refuses anything but AArch64; the container the
upstream ports build in has one that takes AArch32.

The NSO layout is the one switch-tools' elf2nso.c writes (0x100-byte header,
three LZ4-compressed segments). Segments are stored as literal-only LZ4
blocks: a valid block for incompressible data, ~0.4% larger than the input,
and it needs no LZ4 library here.

  python3 tools/elf2nso32.py <input.elf> <output.nso>
"""
import hashlib
import struct
import sys

PT_LOAD = 1
SHT_NOTE = 7
NT_GNU_BUILD_ID = 3


def lz4_literal_block(data):
    """A single-sequence LZ4 block holding only literals (the fallback)."""
    n = len(data)
    out = bytearray()
    if n < 15:
        out.append(n << 4)
    else:
        out.append(0xF0)
        rem = n - 15
        while rem >= 255:
            out.append(255)
            rem -= 255
        out.append(rem)
    out += data
    return bytes(out)


def lz4_compress(data):
    """A real LZ4 block: greedy matching on a 4-byte hash table.

    Literal-only blocks round-trip correctly but come out slightly *larger*
    than the input, which no tool that produces real NSOs ever emits; if the
    loader sanity-checks the compressed size against the segment size, that
    alone refuses the program. This compresses like lz4_compress_default does
    (about 2-3x on code), with the format's end-of-block rules: the last five
    bytes stay literals and no match starts within the last twelve.
    """
    n = len(data)
    if n < 13:
        return lz4_literal_block(data)
    out = bytearray()
    table = {}
    anchor = 0
    i = 0
    limit = n - 12
    while i < limit:
        key = data[i:i + 4]
        cand = table.get(key)
        table[key] = i
        if cand is None or i - cand > 65535:
            i += 1
            continue
        mlen = 4
        while i + mlen < n - 5 and data[cand + mlen] == data[i + mlen]:
            mlen += 1
        lit = i - anchor
        out.append(((lit if lit < 15 else 15) << 4) | (min(mlen - 4, 15)))
        if lit >= 15:
            rem = lit - 15
            while rem >= 255:
                out.append(255)
                rem -= 255
            out.append(rem)
        out += data[anchor:i]
        off = i - cand
        out.append(off & 0xFF)
        out.append(off >> 8)
        if mlen - 4 >= 15:
            rem = mlen - 4 - 15
            while rem >= 255:
                out.append(255)
                rem -= 255
            out.append(rem)
        i += mlen
        anchor = i
    # the tail: always literals, as the format requires
    lit = n - anchor
    out.append(((lit if lit < 15 else 15) << 4))
    if lit >= 15:
        rem = lit - 15
        while rem >= 255:
            out.append(255)
            rem -= 255
        out.append(rem)
    out += data[anchor:]
    return bytes(out) if len(out) < n else lz4_literal_block(data)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    src, dst = sys.argv[1], sys.argv[2]
    with open(src, "rb") as f:
        elf = f.read()

    if elf[:4] != b"\x7fELF":
        sys.exit(f"{src}: not an ELF")
    if elf[4] != 1:
        sys.exit(f"{src}: not ELF32")
    e_machine, = struct.unpack_from("<H", elf, 0x12)
    if e_machine != 40:  # EM_ARM
        sys.exit(f"{src}: not ARM (e_machine {e_machine})")
    e_phoff, = struct.unpack_from("<I", elf, 0x1C)
    e_phentsize, e_phnum = struct.unpack_from("<HH", elf, 0x2A)

    loads = []
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        p_type, p_offset, p_vaddr, _paddr, p_filesz, p_memsz, _flags, _align = struct.unpack_from(
            "<IIIIIIII", elf, off)
        if p_type == PT_LOAD:
            loads.append((p_offset, p_vaddr, p_filesz, p_memsz))
    if len(loads) != 3:
        sys.exit(f"{src}: expected 3 PT_LOAD segments, found {len(loads)}")

    hdr = bytearray(0x100)
    hdr[0:4] = b"NSO0"
    struct.pack_into("<III", hdr, 4, 0, 0, 0x3F)

    file_off = 0x100
    comp, hashes = [], []
    for i, (p_offset, p_vaddr, p_filesz, p_memsz) in enumerate(loads):
        data = elf[p_offset:p_offset + p_filesz]
        if len(data) != p_filesz:
            sys.exit(f"{src}: segment {i} runs past the end of the file")
        c = lz4_compress(data)
        struct.pack_into("<IIII", hdr, 0x10 + 16 * i, file_off, p_vaddr, p_filesz,
                         (p_memsz - p_filesz) if i == 2 else 1)
        file_off += len(c)
        comp.append(c)
        hashes.append(hashlib.sha256(data).digest())

    # Build id: the GNU note if the link made one (--build-id=sha1).
    e_shoff, = struct.unpack_from("<I", elf, 0x20)
    e_shentsize, e_shnum = struct.unpack_from("<HH", elf, 0x2E)
    build_id = b""
    for i in range(e_shnum):
        sh_type, = struct.unpack_from("<I", elf, e_shoff + i * e_shentsize + 4)
        if sh_type != SHT_NOTE:
            continue
        sh_offset, = struct.unpack_from("<I", elf, e_shoff + i * e_shentsize + 16)
        n_namesz, n_descsz, n_type = struct.unpack_from("<III", elf, sh_offset)
        if n_type == NT_GNU_BUILD_ID:
            build_id = elf[sh_offset + 12 + n_namesz: sh_offset + 12 + n_namesz + n_descsz][:0x20]
    hdr[0x40:0x60] = build_id.ljust(0x20, b"\0")

    for i in range(3):
        struct.pack_into("<I", hdr, 0x60 + 4 * i, len(comp[i]))
    # 0x6C..0x8F padding (zero), 0x90/0x98 unknown (zero)
    for i in range(3):
        hdr[0xA0 + 32 * i:0xA0 + 32 * (i + 1)] = hashes[i]

    with open(dst, "wb") as f:
        f.write(hdr)
        for c in comp:
            f.write(c)
    print(f"{dst}: {len(loads)} segments, {file_off} bytes")


if __name__ == "__main__":
    main()

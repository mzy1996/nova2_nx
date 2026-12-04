#!/usr/bin/env python3
"""elf_thunks.py -- section 7: cheap, high-value patch points.

Does NOT disassemble the whole library.  It does one linear pass over .text
looking only for the two branch forms that can reach a PLT stub:

  ARM   BL  imm24        (0xEB......)      caller is ARM
  Thumb BLX imm24<<1     (hw2 & 0xD000 == 0xC000)   caller is Thumb
        -- Thumb code cannot `bl` an ARM PLT stub, it must BLX, so both
           forms are needed; on the first attempt only ARM BL was scanned and
           every Thumb call site was missed.

The target has to land exactly on a 12-byte stub, so the scan is exact.

Then it separates the two very different kinds of PLT entry:

  * IMPORT stubs: the .rel.plt symbol is SHN_UNDEF -- these are the calls the
    port must satisfy, and each has exactly ONE .got word that every call site
    goes through;
  * SELF stubs: the symbol is defined by the module itself -- the linker kept
    the call preemptible (default visibility, no -Bsymbolic), so intra-module
    calls also go through the PLT.  Those must resolve back to the module, and
    a loader that searches the global scope first can bind them elsewhere.

  python elf_thunks.py
"""
import array
import struct
import sys

from elf_common import (LIBS, open_elf, plt_entries, read_cstr, vaddr_to_off)

CHOKE = ["__android_log_print", "__android_log_write", "fopen", "open",
         "fclose", "fread", "fwrite", "fseek", "chdir", "getenv", "system",
         "uname", "pthread_create", "pthread_mutex_lock", "pthread_mutex_unlock",
         "malloc", "free", "mmap", "ioctl", "socket", "connect", "dlopen",
         "dlsym", "memcpy", "memset", "printf", "sprintf", "snprintf",
         "strlen", "setlocale", "sigaction", "fcntl", "fstat", "read", "write",
         "lseek", "close", "remove", "rename", "nanosleep", "usleep",
         "localtime", "gettimeofday", "time", "glGetString", "glGetIntegerv",
         "glViewport", "glDrawElements", "glDrawArrays"]


def scan(elf, data, plts):
    """-> {symbol: [(call_site_vaddr, 'arm'|'thumb'), ...]}"""
    text = elf.get_section_by_name(".text")
    base, off, size = text["sh_addr"], text["sh_offset"], text["sh_size"]
    stubs = {s: n for s, g, n, i in plts}
    hits = {}

    words = array.array("I")
    words.frombytes(data[off:off + size - (size % 4)])
    for i, w in enumerate(words):
        if (w & 0xFF000000) != 0xEB000000 and (w & 0xFE000000) != 0xFA000000:
            continue
        imm = w & 0xFFFFFF
        if imm & 0x800000:
            imm -= 0x1000000
        tgt = (base + i * 4 + 8 + (imm << 2)) & 0xFFFFFFFF
        n = stubs.get(tgt)
        if n:
            hits.setdefault(n, []).append((base + i * 4, "arm"))

    hw = array.array("H")
    hw.frombytes(data[off:off + size - (size % 2)])

    def thumb_imm(h1, h2):
        s = (h1 >> 10) & 1
        i1 = ~((h2 >> 13) & 1) & 1
        i2 = ~((h2 >> 11) & 1) & 1
        return s, i1, i2

    for i in range(len(hw) - 1):
        h1 = hw[i]
        if (h1 & 0xF800) != 0xF000:
            continue
        h2 = hw[i + 1]
        addr = base + i * 2
        s, i1, i2 = thumb_imm(h1, h2)
        # BL: bit12 of hw2 set -- target = addr + 4 + imm (odd => Thumb callee)
        if (h2 & 0xD000) == 0xD000:
            imm = (s << 24) | ((i1 ^ s) << 23) | ((i2 ^ s) << 22) \
                  | ((h1 & 0x3FF) << 12) | ((h2 & 0x7FF) << 1)
            if s:
                imm -= 0x2000000
            tgt = (addr + 4 + imm) & 0xFFFFFFFF
        # BLX: bit12 clear -- target = Align(addr+4,4) + imm, low two bits 00
        elif (h2 & 0xD000) == 0xC000 and not (h2 & 1):
            imm = (s << 24) | ((i1 ^ s) << 23) | ((i2 ^ s) << 22) \
                  | ((h1 & 0x3FF) << 12) | (((h2 >> 1) & 0x3FF) << 2)
            if s:
                imm -= 0x2000000
            tgt = (((addr + 4) & ~3) + imm) & 0xFFFFFFFF
        else:
            continue
        n = stubs.get(tgt)
        if n:
            hits.setdefault(n, []).append((addr, "thumb"))
    return hits


def preceding_strings(elf, data, addr, back=64, fwd=200):
    """Strings a call site materialises nearby, decoded from the instruction
    pairs GCC/clang emit for a PIC string argument:

        ldr rN, [pc, #pool]     ; rN = literal (a base-relative offset)
        add rN, pc, rN          ; rN = &"..."  (pc = address of the add + 8)

    The pool word normally sits AFTER the call (end-of-function literal pool),
    which is why scanning backwards from the call finds nothing -- the first
    version of this function did exactly that and reported "(no literal)"
    everywhere.  So the window is searched in both directions and the ldr/add
    pair is matched on the destination register.
    """
    words = {}
    lo, hi = max(0, addr - back), addr + fwd
    for a in range(lo, hi, 4):
        o = vaddr_to_off(elf, a)
        if o is None:
            continue
        words[a] = struct.unpack_from("<I", data, o)[0]
    ldr = {}          # reg -> [(ldr_addr, literal)]
    add = []          # (add_addr, reg)
    for a, w in words.items():
        if (w & 0xFFFFF000) == 0xE59F0000:          # ldr rD, [pc, #imm]
            imm = w & 0xFFF
            po = vaddr_to_off(elf, a + 8 + imm)
            if po is not None:
                ldr.setdefault((w >> 12) & 0xF, []).append(
                    (a, struct.unpack_from("<I", data, po)[0]))
        elif (w & 0xFFFFF000) == 0xE08F0000:        # add rD, pc, rD
            add.append((a, (w >> 12) & 0xF))
    out = []
    for a, reg in add:
        for la, lit in ldr.get(reg, ()):
            if not (0 <= a - la < 64):
                continue
            tgt = (a + 8 + lit) & 0xFFFFFFFF
            o = vaddr_to_off(elf, tgt)
            if o is None:
                continue
            s = read_cstr(data, o, 96)
            if len(s) >= 4 and all(32 <= c < 127 or c == 9 for c in s):
                out.append((tgt, s.decode("latin-1")))
    return out


def report(lib):
    img, path = open_elf(lib)
    elf, data = img.elf, img.data
    sys.setrecursionlimit(10000)
    sec = elf.get_section_by_name(".dynsym")
    sym_defined = {}
    for s in sec.iter_symbols():
        if s.name:
            sym_defined[s.name] = s["st_shndx"] != "SHN_UNDEF"
    plts = plt_entries(elf, data)
    imp = [p for p in plts if not sym_defined.get(p[2], True)]
    own = [p for p in plts if sym_defined.get(p[2], False)]
    hits = scan(elf, data, plts)
    ihits = {n: v for n, v in hits.items() if n not in {p[2] for p in own}}

    print("=" * 78)
    print("%s: %d PLT stubs = %d import stubs + %d self (preemptible, defined here)"
          % (lib, len(plts), len(imp), len(own)))
    print("=" * 78)
    arm = sum(1 for v in hits.values() for a, m in v if m == "arm")
    th = sum(1 for v in hits.values() for a, m in v if m == "thumb")
    print("PLT call sites found: %d  (ARM BL %d, Thumb BLX %d)" % (
        sum(len(v) for v in hits.values()), arm, th))
    print("  of which to import stubs: %d sites over %d symbols" % (
        sum(len(v) for v in ihits.values()), len(ihits)))
    print("  of which to self stubs:   %d sites over %d symbols" % (
        sum(len(v) for v in hits.values()) - sum(len(v) for v in ihits.values()),
        len(hits) - len(ihits)))
    if ihits:
        top = sorted(((n, len(v)) for n, v in ihits.items()), key=lambda kv: -kv[1])[:8]
        print("  busiest self-referencing exports: %s" % ", ".join(
            "%s(%d)" % kv for kv in
            sorted(((n, len(v)) for n, v in hits.items()
                    if n in {p[2] for p in own}), key=lambda kv: -kv[1])[:5]))

    got = {n: g for s, g, n, i in plts}
    stub = {n: s for s, g, n, i in plts}
    ranked = sorted(ihits.items(), key=lambda kv: -len(kv[1]))
    print("\n-- busiest imports --")
    for n, sites in ranked[:22]:
        print("  %-34s %5d sites  stub=%#08x got=%#08x" % (
            n, len(sites), stub[n], got[n]))

    print("\n-- chokepoints: ONE .got word to patch, plus first call sites --")
    for n in CHOKE:
        if n not in ihits:
            continue
        print("  %-30s %4d sites  got=%#08x  %s" % (
            n, len(ihits[n]), got[n],
            " ".join("%#x%s" % (a, "t" if m == "thumb" else "")
                     for a, m in ihits[n][:5])))

    never = [p[2] for p in imp if p[2] not in ihits]
    print("\n-- import stubs with no call site (%d): bound but never branched to --" %
          len(never))
    print("   " + (" ".join(never[:40]) or "none") + (" ..." if len(never) > 40 else ""))

    for logname in ("__android_log_print", "__android_log_write"):
        if logname not in ihits:
            continue
        print("\n-- %s: %d call sites, nearest literal strings --" % (
            logname, len(ihits[logname])))
        for a, m in ihits[logname][:14]:
            refs = preceding_strings(elf, data, a)
            shown = "  |  ".join("%r" % s for _, s in refs) or "(no literal)"
            print("   %#08x%s %s" % (a, "t" if m == "thumb" else " ", shown))
    print()


def main():
    for lib in LIBS:
        report(lib)
    return 0


if __name__ == "__main__":
    sys.exit(main())

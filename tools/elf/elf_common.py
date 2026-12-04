#!/usr/bin/env python3
"""elf_common.py -- shared helpers for the nova2 ELF analysis scripts.

Python: C:\\Users\\Administrator\\AppData\\Local\\Programs\\Python\\Python313\\python.exe
Needs pyelftools 0.33 (+ capstone for the thunk scanner).

Everything here is read-only: the scripts parse the two shipped .so files and
print / write reports. No file outside docs/analysis and tools/elf is written.
"""
import os
import struct
import sys

from elftools.elf.elffile import ELFFile
from elftools.elf.sections import SymbolTableSection
from elftools.elf.relocation import RelocationSection

ROOT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx"
LIBDIR = os.path.join(ROOT, "work", "apk", "lib", "armeabi-v7a")
DOCS = os.path.join(ROOT, "docs", "analysis")

LIBS = ["libnova2.so", "libStormGLOFT.so"]

# DT_* tag names we care to spell out; anything else is reported by number.
EXOTIC_TAGS = {
    "DT_INIT", "DT_FINI", "DT_INIT_ARRAY", "DT_FINI_ARRAY",
    "DT_INIT_ARRAYSZ", "DT_FINI_ARRAYSZ", "DT_PREINIT_ARRAY",
    "DT_PREINIT_ARRAYSZ", "DT_TEXTREL", "DT_BIND_NOW", "DT_FLAGS",
    "DT_FLAGS_1", "DT_RUNPATH", "DT_RPATH", "DT_SONAME", "DT_NEEDED",
    "DT_HASH", "DT_GNU_HASH", "DT_STRTAB", "DT_SYMTAB", "DT_STRSZ",
    "DT_SYMENT", "DT_PLTGOT", "DT_PLTRELSZ", "DT_PLTREL", "DT_JMPREL",
    "DT_REL", "DT_RELSZ", "DT_RELENT", "DT_RELA", "DT_RELASZ", "DT_RELAENT",
    "DT_RELR", "DT_RELRSZ", "DT_RELRENT", "DT_ANDROID_REL",
    "DT_ANDROID_RELSZ", "DT_ANDROID_RELA", "DT_ANDROID_RELASZ",
    "DT_ANDROID_RELR", "DT_ANDROID_RELRSZ", "DT_ANDROID_RELRENT",
    "DT_SYMBOLIC", "DT_DEBUG", "DT_VERNEED", "DT_VERNEEDNUM",
    "DT_VERSYM", "DT_VERDEF", "DT_VERDEFNUM", "DT_NULL",
}

PT_ARM_EXIDX = 0x70000001
PT_ARM_UNWIND = 0x70000001
SHT_ARM_EXIDX = 0x70000001
SHT_ARM_ATTRIBUTES = 0x70000003
SHT_GNU_HASH = 0x6ffffff6
SHT_GNU_verdef = 0x6ffffffd
SHT_GNU_verneed = 0x6ffffffe
SHT_GNU_versym = 0x6fffffff
SHT_RELR = 19
SHT_ANDROID_REL = 0x60000001
SHT_ANDROID_RELA = 0x60000002
SHT_ANDROID_RELR = 0x6fffff00

SHT_NAMES = {
    SHT_ARM_EXIDX: "SHT_ARM_EXIDX",
    SHT_ARM_ATTRIBUTES: "SHT_ARM_ATTRIBUTES",
    SHT_GNU_HASH: "SHT_GNU_HASH",
    SHT_GNU_verdef: "SHT_GNU_verdef",
    SHT_GNU_verneed: "SHT_GNU_verneed",
    SHT_GNU_versym: "SHT_GNU_versym",
    SHT_RELR: "SHT_RELR",
    SHT_ANDROID_REL: "SHT_ANDROID_REL",
    SHT_ANDROID_RELA: "SHT_ANDROID_RELA",
    SHT_ANDROID_RELR: "SHT_ANDROID_RELR",
}

PT_NAMES = {
    "PT_LOAD": "PT_LOAD", "PT_DYNAMIC": "PT_DYNAMIC", "PT_NOTE": "PT_NOTE",
    "PT_INTERP": "PT_INTERP", "PT_PHDR": "PT_PHDR", "PT_TLS": "PT_TLS",
    "PT_GNU_STACK": "PT_GNU_STACK", "PT_GNU_RELRO": "PT_GNU_RELRO",
    PT_ARM_EXIDX: "PT_ARM_EXIDX",
}


def sht_name(sh):
    n = sh["sh_type"]
    if isinstance(n, str):
        return n
    return SHT_NAMES.get(n, "0x%x" % n)


def ptype_name(seg):
    t = seg["p_type"]
    if isinstance(t, str):
        return t
    return PT_NAMES.get(t, "0x%x" % t)


def open_elf(name):
    """-> (ELFImage, path).  ELFImage has .elf and .data (the whole file).

    The whole file is read first and parsed from BytesIO on purpose: pyelftools
    seeks the stream while parsing, so afterwards f.read() would return the
    tail from an arbitrary offset -- which silently shifted every raw byte
    access by 16 bytes in the first version of these scripts.
    """
    path = name if os.path.isabs(name) else os.path.join(LIBDIR, name)
    with open(path, "rb") as f:
        raw = f.read()

    class ELFImage:
        def __init__(self, data, path):
            self.data = data
            self.path = path
            import io
            self.elf = ELFFile(io.BytesIO(data))

        def close(self):
            pass

    return ELFImage(raw, path), path


def vaddr_to_off(elf, vaddr):
    """vaddr -> file offset, via sections then via PT_LOAD (page aligned)."""
    for a, b, off, _name in _section_ranges(elf):
        if a <= vaddr < b:
            return off + (vaddr - a)
    return _load_vaddr_to_off(elf, vaddr)


_SECT_RANGES = {}
_LOAD_RANGES = {}


def _section_ranges(elf):
    """[(addr, addr+size, file_off)] flattened once per ELF object.

    pyelftools rebuilds a Section object -- with its own seek+read -- on every
    iter_sections() call, so calling it per string is quadratic in practice;
    this cache is what makes the string scan fast.
    """
    key = id(elf)
    if key not in _SECT_RANGES:
        rows = []
        for s in elf.iter_sections():
            if s["sh_type"] == "SHT_NOBITS" or s["sh_addr"] == 0:
                continue
            if s["sh_size"] == 0:
                continue
            rows.append((s["sh_addr"], s["sh_addr"] + s["sh_size"],
                         s["sh_offset"], s.name))
        _SECT_RANGES[key] = rows
    return _SECT_RANGES[key]


def _load_ranges(elf):
    key = id(elf)
    if key not in _LOAD_RANGES:
        rows = []
        for seg in elf.iter_segments():
            if seg["p_type"] != "PT_LOAD":
                continue
            rows.append((seg["p_vaddr"], seg["p_vaddr"] + seg["p_filesz"],
                         seg["p_offset"]))
        _LOAD_RANGES[key] = rows
    return _LOAD_RANGES[key]


def _load_vaddr_to_off(elf, vaddr):
    for a, b, off in _load_ranges(elf):
        if a <= vaddr < b:
            return off + (vaddr - a)
    return None


def off_to_vaddr(elf, off):
    for a, b, o in _load_ranges(elf):
        if o <= off < o + (b - a):
            return a + (off - o), None
    return None, None


def section_of(elf, off):
    for a, b, o, nm in _section_ranges(elf):
        if o <= off < o + (b - a):
            return nm
    return "?"


def read_cstr(data, off, limit=4096):
    end = data.find(b"\0", off, off + limit)
    if end < 0:
        end = min(len(data), off + limit)
    return data[off:end]


def dynsym(elf):
    sec = elf.get_section_by_name(".dynsym")
    if sec is None:
        return None
    return sec


def iter_dynsyms(elf):
    """(index, symbol) for every entry of .dynsym."""
    sec = dynsym(elf)
    if sec is None:
        return
    for i, s in enumerate(sec.iter_symbols()):
        yield i, s


def undefined_symbols(elf):
    """[(name, bind, type, weak)] for SHN_UNDEF, non-empty names."""
    out = []
    for _, s in iter_dynsyms(elf):
        if not s.name:
            continue
        if s["st_shndx"] == "SHN_UNDEF":
            out.append((s.name, s["st_info"]["bind"], s["st_info"]["type"],
                        s["st_info"]["bind"] == "STB_WEAK"))
    return out


def defined_dynsyms(elf):
    """[(name, value, size, bind, type, shndx)] for defined dynamic symbols."""
    out = []
    for _, s in iter_dynsyms(elf):
        if not s.name:
            continue
        if s["st_shndx"] == "SHN_UNDEF":
            continue
        if s["st_info"]["bind"] == "STB_LOCAL":
            continue
        out.append((s.name, s["st_value"], s["st_size"],
                    s["st_info"]["bind"], s["st_info"]["type"], s["st_shndx"]))
    return out


def dynamic_tags(elf):
    """[(tag_name, value_or_needed_string)] in file order."""
    out = []
    seg = None
    for p in elf.iter_segments():
        if p["p_type"] == "PT_DYNAMIC":
            seg = p
            break
    if seg is None:
        return out
    for t in seg.iter_tags():
        tag = t.entry.d_tag
        if tag == "DT_NEEDED":
            out.append((tag, t.needed))
        elif tag in ("DT_SONAME", "DT_RPATH", "DT_RUNPATH", "DT_AUXILIARY",
                     "DT_FILTER"):
            out.append((tag, getattr(t, "soname", None) or getattr(t, "rpath", None)
                        or getattr(t, "runpath", None) or "?"))
        else:
            out.append((tag, t.entry.d_val))
    return out


def align_page(x, page=0x1000):
    return (x + page - 1) & ~(page - 1)


# ---------------------------------------------------------------------------
# PLT / GOT: the single indirection every imported function call goes through.
# .plt is PLT0 (20 bytes) + 12 bytes per JUMP_SLOT, in .rel.plt order; the
# size check below proves the layout for both libraries, and the stub pattern
# check proves the mapping.
# ---------------------------------------------------------------------------
PLT_HDR = 0x14
PLT_ENT = 12


def _ror_imm(imm12):
    """ARM rotated-immediate encoding -> 32-bit value."""
    rot = (imm12 >> 8) * 2
    v = imm12 & 0xFF
    if not rot:
        return v
    return ((v >> rot) | (v << (32 - rot))) & 0xFFFFFFFF


def plt_entries(elf, data):
    """-> [(stub_vaddr, got_vaddr, symbol_name, index)] or [] if no PLT.

    got_vaddr is the .got slot the relocation writes: patching that one word
    redirects every call site of that import at once.

    The stub shape in both libraries is (ARM, 12 bytes each, after a 20-byte
    PLT0):

        add  r12, pc, #imm_a        ; (pc+8) + imm_a + imm_b + imm_c == GOT slot
        add  r12, r12, #imm_b
        ldr  pc, [r12, #imm_c]!

    so the GOT slot is recoverable from the bytes and is checked against the
    matching R_ARM_JUMP_SLOT r_offset -- that check is what proves the
    stub-index == relocation-index mapping instead of assuming it.
    """
    plt = elf.get_section_by_name(".plt")
    rel = elf.get_section_by_name(".rel.plt")
    if plt is None or rel is None:
        return []
    names = {}
    sec = elf.get_section_by_name(".dynsym")
    for i, s in enumerate(sec.iter_symbols()):
        names[i] = s.name
    relocs = list(rel.iter_relocations())
    n = len(relocs)
    if plt["sh_size"] != PLT_HDR + n * PLT_ENT:
        print("warning: .plt size %#x != %#x + %d*%d" % (
            plt["sh_size"], PLT_HDR, n, PLT_ENT))
    base = plt["sh_addr"]
    out = []
    bad = 0
    for i, r in enumerate(relocs):
        stub = base + PLT_HDR + i * PLT_ENT
        sym = names.get(r["r_info_sym"], "?")
        w0, w1, w2 = struct.unpack_from("<III", data, vaddr_to_off(elf, stub))
        got = None
        if (w0 & 0xFFFFF000) == 0xE28FC000 and (w1 & 0xFFFFF000) == 0xE28CC000 \
                and (w2 & 0xFFFFF000) == 0xE5BCF000:
            got = (stub + 8 + _ror_imm(w0 & 0xFFF) + _ror_imm(w1 & 0xFFF)
                   + (w2 & 0xFFF)) & 0xFFFFFFFF
            if got != r["r_offset"]:
                bad += 1
        out.append((stub, got if got is not None else r["r_offset"], sym, i))
    if bad:
        print("warning: %d/%d PLT stubs do not compute to their GOT slot" % (bad, n))
    return out


def symbol_at(elf, vaddr):
    """Best-effort defined-symbol name covering vaddr (for annotating calls)."""
    key = "_symranges%d" % id(elf)
    cache = globals().get(key)
    if cache is None:
        cache = []
        for name, value, size, bind, typ, shndx in defined_dynsyms(elf):
            if typ in ("STT_FUNC", "STT_NOTYPE") and value and size:
                cache.append((value, value + size, name))
        cache.sort()
        globals()[key] = cache
    import bisect
    i = bisect.bisect_right(cache, (vaddr, float("inf"), "")) - 1
    if i >= 0 and cache[i][0] <= vaddr < cache[i][1]:
        return cache[i][2]
    return None


def is_pie(elf):
    """ET_DYN + PT_DYNAMIC and no PT_INTERP => shared object loadable as PIE."""
    if elf["e_type"] != "ET_DYN":
        return False, "not ET_DYN"
    has_interp = any(p["p_type"] == "PT_INTERP" for p in elf.iter_segments())
    has_dyn = any(p["p_type"] == "PT_DYNAMIC" for p in elf.iter_segments())
    if has_interp:
        return False, "ET_DYN with PT_INTERP (real executable PIE)"
    if not has_dyn:
        return False, "ET_DYN without PT_DYNAMIC (static PIE?)"
    return True, "ET_DYN + PT_DYNAMIC, no PT_INTERP"


def pfn(func):
    """Run func(elf, data, path) for each library, printing a banner."""
    for name in LIBS:
        f, elf, path = open_elf(name)
        data = f.read()
        print("=" * 78)
        print("%s  (%d bytes)" % (name, len(data)))
        print("=" * 78)
        func(name, elf, data, path)
        f.close()

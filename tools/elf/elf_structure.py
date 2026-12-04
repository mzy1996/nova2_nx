#!/usr/bin/env python3
"""elf_structure.py -- section 1: ELF structure of the two nova2 libraries.

Per library: ELF header + ABI flags, all program headers, PT_LOAD map, the
dynamic section (DT_NEEDED / DT_SONAME / DT_SYMBOLIC / TEXTREL / BIND_NOW /
FLAGS / FLAGS_1 / RELR / ANDROID_REL* / symbol versioning), the section table,
init_array / fini_array presence and contents, TLS usage, .ARM.attributes,
relocation census, and the loadability verdict for a simple 32-bit PIE loader.

  C:\\Users\\Administrator\\AppData\\Local\\Programs\\Python\\Python313\\python.exe elf_structure.py
"""
import struct
import sys

from elf_buildinfo import arm_attributes
from elf_common import (LIBS, SHT_ANDROID_REL, SHT_ANDROID_RELA, SHT_ARM_ATTRIBUTES,
                        SHT_ARM_EXIDX, SHT_GNU_HASH, SHT_GNU_verdef, SHT_GNU_verneed,
                        SHT_GNU_versym, SHT_RELR, dynamic_tags, is_pie, open_elf,
                        ptype_name, sht_name, vaddr_to_off)

DT_FLAGS_BITS = [(0x1, "DF_ORIGIN"), (0x2, "DF_SYMBOLIC"), (0x4, "DF_TEXTREL"),
                 (0x8, "DF_BIND_NOW"), (0x10, "DF_STATIC_TLS")]
DT_FLAGS1_BITS = [(0x1, "DF_1_NOW"), (0x2, "DF_1_GLOBAL"), (0x4, "DF_1_GROUP"),
                  (0x8, "DF_1_NODELETE"), (0x10, "DF_1_LOADFLTR"),
                  (0x40, "DF_1_NOOPEN"), (0x100, "DF_1_ORIGIN"),
                  (0x400, "DF_1_PIE")]

# ARM EABI e_flags (EF_ARM_EABI_VER5 world)
EF_ARM = [(0x1, "EF_ARM_RELEXEC"), (0x2, "EF_ARM_HASENTRY"),
          (0x4, "EF_ARM_SYMSARESORTED"), (0x8, "EF_ARM_DYNSYMSUSESEGIDX"),
          (0x10, "EF_ARM_MAPSYMSFIRST"), (0x20, "EF_ARM_LE8"),
          (0x40, "EF_ARM_BE8"), (0x80, "EF_ARM_EABIMASK-lo"),
          (0x200, "EF_ARM_ABI_FLOAT_SOFTFP"), (0x400, "EF_ARM_ABI_FLOAT_HARD"),
          (0x800, "EF_ARM_VFP_FLOAT")]

RELOC_NAMES = {
    0: "R_ARM_NONE", 2: "R_ARM_ABS32", 3: "R_ARM_REL32", 4: "R_ARM_LDR_PC_G0",
    5: "R_ARM_ABS16", 6: "R_ARM_ABS12", 7: "R_ARM_THM_ABS5", 8: "R_ARM_ABS8",
    10: "R_ARM_SBREL32", 17: "R_ARM_TLS_DTPMOD32", 18: "R_ARM_TLS_DTPOFF32",
    19: "R_ARM_TLS_TPOFF32", 20: "R_ARM_COPY", 21: "R_ARM_GLOB_DAT",
    22: "R_ARM_JUMP_SLOT", 23: "R_ARM_RELATIVE", 24: "R_ARM_GOTOFF32",
    25: "R_ARM_BASE_PREL", 26: "R_ARM_GOT_BREL", 27: "R_ARM_PLT32",
    28: "R_ARM_CALL", 29: "R_ARM_JUMP24", 30: "R_ARM_THM_JUMP24",
    31: "R_ARM_BASE_ABS", 38: "R_ARM_TARGET1", 39: "R_ARM_SBREL31",
    40: "R_ARM_V4BX", 42: "R_ARM_PREL31", 43: "R_ARM_MOVW_ABS_NC",
    44: "R_ARM_MOVT_ABS", 45: "R_ARM_MOVW_PREL_NC", 46: "R_ARM_MOVT_PREL",
    47: "R_ARM_THM_MOVW_ABS_NC", 48: "R_ARM_THM_MOVT_ABS",
    49: "R_ARM_THM_MOVW_PREL_NC", 50: "R_ARM_THM_MOVT_PREL",
    53: "R_ARM_GOT_PREL", 102: "R_ARM_THM_JUMP11", 103: "R_ARM_THM_JUMP8",
    104: "R_ARM_TLS_GD32", 105: "R_ARM_TLS_LDM32", 106: "R_ARM_TLS_LDO32",
    107: "R_ARM_TLS_IE32", 108: "R_ARM_TLS_LE32", 109: "R_ARM_TLS_LDO12",
    110: "R_ARM_TLS_LE12", 111: "R_ARM_TLS_IE12GP",
}


def bits(v, table):
    return "|".join(n for b, n in table if v & b) or "-"


def dump(name, elf, data, path):
    P = "  "
    print(P + "ELF%d  %s  %s  entry=%#x  phnum=%d  shnum=%d  size=%d" % (
        elf.elfclass, elf["e_type"], elf.get_machine_arch(), elf["e_entry"],
        elf.num_segments(), elf.num_sections(), len(data)))
    ef = elf["e_flags"]
    print(P + "e_flags=%#010x  eabi_ver=%d  [%s]" % (
        ef, (ef >> 24) & 0xFF, bits(ef, EF_ARM)))
    attr = elf.get_section_by_name(".ARM.attributes")
    print(P + ".ARM.attributes: " + (", ".join(
        arm_attributes(data, attr["sh_offset"], attr["sh_size"])) if attr else "  (absent)"))

    print("\n" + P + "-- program headers --")
    loads = []
    for i, seg in enumerate(elf.iter_segments()):
        t = ptype_name(seg)
        extra = ""
        if t == "PT_LOAD":
            fl = "".join(c for c, b in (("R", 4), ("W", 2), ("X", 1))
                         if seg["p_flags"] & b)
            extra = "  align=%#x %s%s" % (seg["p_align"], fl,
                                          "  EXEC" if seg["p_flags"] & 1 else "")
            loads.append(seg)
        elif t == "PT_DYNAMIC":
            extra = "  %d entries" % sum(1 for _ in seg.iter_tags())
        elif t == "PT_TLS":
            extra = "  memsz=%#x filesz=%#x" % (seg["p_memsz"], seg["p_filesz"])
        print(P + "  %-2d %-12s off=%#08x vaddr=%#08x filesz=%#08x "
              "memsz=%#08x fl=%#x%s" % (i, t, seg["p_offset"], seg["p_vaddr"],
                                        seg["p_filesz"], seg["p_memsz"],
                                        seg["p_flags"], extra))

    print("\n" + P + "-- PT_LOAD map --")
    for seg in loads:
        fl = "".join(c for c, b in (("R", 4), ("W", 2), ("X", 1))
                     if seg["p_flags"] & b)
        print(P + "  %#08x..%#08x  filesz=%#08x memsz=%#08x off=%#08x %-3s bss=%#x" % (
            seg["p_vaddr"], seg["p_vaddr"] + seg["p_memsz"], seg["p_filesz"],
            seg["p_memsz"], seg["p_offset"], fl, seg["p_memsz"] - seg["p_filesz"]))
    top = max(s["p_vaddr"] + s["p_memsz"] for s in loads)
    print(P + "  span %#x..%#x = %#x bytes (%.2f MiB); mprotect classes: %d" % (
        loads[0]["p_vaddr"], top, top - loads[0]["p_vaddr"],
        (top - loads[0]["p_vaddr"]) / 1048576.0, len(loads)))
    same = all(s["p_vaddr"] == s["p_offset"] for s in loads)
    cong = all((s["p_vaddr"] - s["p_offset"]) % 0x1000 == 0 for s in loads)
    print(P + "  p_vaddr==p_offset: %s (page-congruent %s) -> %s" % (
        same, cong, "single mmap at base works" if same else "map per PT_LOAD"))

    print("\n" + P + "-- dynamic --")
    tags = dynamic_tags(elf)
    needed = []
    exotic = []
    d = {}
    for tag, val in tags:
        d.setdefault(tag, []).append(val)
        if tag == "DT_NEEDED":
            needed.append(val)
            print(P + "  DT_NEEDED      %s" % val)
        elif tag == "DT_SONAME":
            print(P + "  DT_SONAME      %s" % val)
        elif tag in ("DT_RPATH", "DT_RUNPATH"):
            print(P + "  %-14s %s" % (tag, val))
            exotic.append(tag)
        elif tag == "DT_FLAGS":
            print(P + "  DT_FLAGS       %#x [%s]" % (val, bits(val, DT_FLAGS_BITS)))
            exotic.append("DT_FLAGS=%#x" % val)
        elif tag == "DT_FLAGS_1":
            print(P + "  DT_FLAGS_1     %#x [%s]" % (val, bits(val, DT_FLAGS1_BITS)))
            exotic.append("DT_FLAGS_1=%#x" % val)
        elif tag in ("DT_INIT", "DT_FINI", "DT_INIT_ARRAY", "DT_FINI_ARRAY",
                     "DT_PREINIT_ARRAY"):
            print(P + "  %-14s %#x" % (tag, val))
        elif tag in ("DT_INIT_ARRAYSZ", "DT_FINI_ARRAYSZ", "DT_PREINIT_ARRAYSZ"):
            print(P + "  %-14s %d entries (%#x bytes)" % (tag, val // 4, val))
        elif tag in ("DT_TEXTREL", "DT_BIND_NOW", "DT_SYMBOLIC", "DT_DEBUG"):
            print(P + "  %-14s PRESENT  <-- notable" % tag)
            exotic.append(tag)
        elif tag in ("DT_RELR", "DT_RELRSZ", "DT_RELRENT", "DT_ANDROID_REL",
                     "DT_ANDROID_RELSZ", "DT_ANDROID_RELA", "DT_ANDROID_RELASZ",
                     "DT_ANDROID_RELR", "DT_ANDROID_RELRSZ", "DT_ANDROID_RELRENT"):
            print(P + "  %-14s %#x   <-- EXOTIC (packed/RELR relocations)" % (tag, val))
            exotic.append(tag)
        elif tag in ("DT_VERNEED", "DT_VERNEEDNUM", "DT_VERSYM", "DT_VERDEF",
                     "DT_VERDEFNUM"):
            print(P + "  %-14s %#x   <-- symbol versioning" % (tag, val))
            exotic.append(tag)
    print(P + "  DT_NEEDED (%d): %s" % (len(needed), " ".join(needed)))
    print(P + "  DT_SONAME: %s" % (d.get("DT_SONAME", ["(none)"])[0]))
    print(P + "  exotic tags: %s" % (" ".join(exotic) if exotic else "none"))
    print(P + "  DT_INIT: %s  DT_FINI: %s" % (
        hex(d["DT_INIT"][0]) if "DT_INIT" in d else "absent",
        hex(d["DT_FINI"][0]) if "DT_FINI" in d else "absent"))

    print("\n" + P + "-- sections (%d) --" % elf.num_sections())
    for s in elf.iter_sections():
        print(P + "  %-18s %-18s addr=%#08x off=%#08x size=%#08x" % (
            s.name, sht_name(s), s["sh_addr"], s["sh_offset"], s["sh_size"]))

    print("\n" + P + "-- init_array / fini_array --")
    res = {}
    for nm in (".preinit_array", ".init_array", ".fini_array"):
        s = elf.get_section_by_name(nm)
        if s is None or s["sh_size"] == 0:
            print(P + "  %-14s ABSENT" % nm)
            res[nm] = []
            continue
        ents = s["sh_size"] // 4
        vals = list(struct.unpack_from("<%dI" % ents, data, s["sh_offset"]))
        res[nm] = vals
        zero = sum(1 for v in vals if v == 0)
        thumb = sum(1 for v in vals if v & 1)
        outside = sum(1 for v in vals if v and vaddr_to_off(elf, v & ~1) is None)
        print(P + "  %-14s %d entries @ %#x  (thumb=%d zero=%d outside=%d)" % (
            nm, ents, s["sh_addr"], thumb, zero, outside))
        print(P + "      first 6: %s   last 4: %s" % (
            " ".join("%#x" % v for v in vals[:6]),
            " ".join("%#x" % v for v in vals[-4:])))
    has_init = bool(res.get(".init_array"))
    has_fini = bool(res.get(".fini_array"))
    print(P + "  => has_init_array=%s  has_fini_array=%s" % (has_init, has_fini))

    print("\n" + P + "-- TLS --")
    tls_segs = [s for s in elf.iter_segments() if s["p_type"] == "PT_TLS"]
    tls_syms = [s.name for _, s in _dyn(elf) if s["st_info"]["type"] == "STT_TLS"]
    tls_und = [s.name for _, s in _dyn(elf)
               if s["st_shndx"] == "SHN_UNDEF" and s["st_info"]["type"] == "STT_TLS"]
    tls_rel = 0
    for sec in elf.iter_sections():
        if sec["sh_type"] in ("SHT_REL", "SHT_RELA"):
            for r in sec.iter_relocations():
                if r["r_info_type"] in (17, 18, 19, 104, 105, 106, 107, 108):
                    tls_rel += 1
    print(P + "  PT_TLS segments: %d   STT_TLS defined: %d   STT_TLS imports: %s" % (
        len(tls_segs), len(tls_syms), tls_und or "none"))
    print(P + "  TLS relocations: %d   __tls_get_addr import: %s" % (
        tls_rel, any(n == "__tls_get_addr" for n, _, _, _ in
                     [] ) or ("__tls_get_addr" in [x for x in
                     (s.name for _, s in _dyn(elf))])))

    print("\n" + P + "-- relocations --")
    total = 0
    for sec in elf.iter_sections():
        if sec["sh_type"] not in ("SHT_REL", "SHT_RELA"):
            continue
        cnt, kinds = 0, {}
        for r in sec.iter_relocations():
            cnt += 1
            t = r["r_info_type"]
            kinds[RELOC_NAMES.get(t, "type%d" % t)] = \
                kinds.get(RELOC_NAMES.get(t, "type%d" % t), 0) + 1
        total += cnt
        top = sorted(kinds.items(), key=lambda kv: -kv[1])
        print(P + "  %-10s %6d relocs: %s" % (
            sec.name, cnt, "  ".join("%s=%d" % kv for kv in top)))
    print(P + "  total: %d" % total)

    print("\n" + P + "-- notable sections --")
    ex = []
    for s in elf.iter_sections():
        if s["sh_type"] in (SHT_ARM_EXIDX, SHT_ARM_ATTRIBUTES, SHT_GNU_HASH,
                            SHT_GNU_verdef, SHT_GNU_verneed, SHT_GNU_versym,
                            SHT_RELR, SHT_ANDROID_REL, SHT_ANDROID_RELA):
            ex.append("%s(%s,%#x)" % (s.name, sht_name(s), s["sh_size"]))
    print(P + "  " + ("; ".join(ex) or "none"))
    print(P + "  .symtab: %s  .comment: %s  .gnu.version: %s" % (
        elf.get_section_by_name(".symtab") is not None,
        elf.get_section_by_name(".comment") is not None,
        elf.get_section_by_name(".gnu.version") is not None))

    print("\n" + P + "-- loadability --")
    ok, why = is_pie(elf)
    print(P + "  PIE/shared: %s (%s)" % (ok, why))
    blockers = []
    if not ok:
        blockers.append(why)
    if tls_segs:
        blockers.append("PT_TLS present (needs a %d-byte TLS block)" %
                        tls_segs[0]["p_memsz"])
    if tls_rel:
        blockers.append("%d TLS relocations" % tls_rel)
    if "DT_VERNEED" in d:
        blockers.append("DT_VERNEED symbol versioning")
    print(P + "  verdict: %s" % (
        "LOADABLE by a simple 32-bit PIE loader "
        "(mmap/anon PT_LOADs, apply R_ARM_RELATIVE + R_ARM_ABS32/GLOB_DAT/"
        "JUMP_SLOT, run %d init_array ctors)" % len(res.get(".init_array", []))
        if not blockers else "NEEDS RUNTIME SUPPORT: " + "; ".join(blockers)))
    print()


def _dyn(elf):
    from elf_common import iter_dynsyms
    return iter_dynsyms(elf)


def main():
    for nm in LIBS:
        img, path = open_elf(nm)
        dump(nm, img.elf, img.data, path)
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""elf_buildinfo.py -- build identity + component census (evidence for the
engine-identity section).

  * ELF notes: .note.android.ident (NDK API level / build number),
    .note.gnu.build-id, .note.gnu.gold-version
  * .comment (toolchain versions, de-duplicated)
  * .ARM.attributes (Tag_CPU_arch, Tag_FP_arch, Tag_ABI_VFP_args ...)
  * DT_VERNEED: which libraries the versioned imports are versioned against
  * a census of the exported symbols by component namespace, which is what
    identifies the third-party code baked into the binary
  * loader-relevant facts: hash style, .plt scheme, init/fini arrays

  python elf_buildinfo.py
"""
import struct
import sys
from collections import Counter

from elf_common import (LIBS, defined_dynsyms, dynamic_tags, iter_dynsyms,
                        open_elf, plt_entries, section_of, vaddr_to_off)


def parse_note(data, off, size):
    out = []
    p = off
    while p + 12 <= off + size:
        namesz, descsz, ntype = struct.unpack_from("<III", data, p)
        name = data[p + 12:p + 12 + namesz].rstrip(b"\0").decode("latin-1")
        d = data[p + 12 + ((namesz + 3) & ~3):][:descsz]
        out.append((name, ntype, d))
        p += 12 + ((namesz + 3) & ~3) + ((descsz + 3) & ~3)
    return out


def arm_attributes(data, off, size):
    """Decode .ARM.attributes (format 'A').

    Encoding, per the ARM build-attributes ABI: byte 0 is 'A', bytes 1..4 the
    section length, then "aeabi\\0", then a stream of
        Tag_File/Section/Symbol (1/2/3)          -> 4-byte subsection length
        Tag_CPU_raw_name / Tag_CPU_name (4/5)    -> NUL-terminated string
        every other tag                          -> ULEB128 value, no length
    Getting this wrong made the first attempts print an empty list or a
    misparsed blob, so the three cases are spelled out.
    """
    sub = {4: "CPU_raw_name", 5: "CPU_name", 6: "CPU_arch", 7: "CPU_arch_profile",
           8: "ARM_ISA_use", 9: "THUMB_ISA_use", 10: "FP_arch", 11: "WMMX_arch",
           12: "Advanced_SIMD_arch", 13: "PCS_config", 14: "ABI_PCS_R9_use",
           15: "ABI_PCS_RW_data", 16: "ABI_PCS_RO_data", 17: "ABI_PCS_GOT_use",
           18: "ABI_PCS_wchar_t", 19: "ABI_FP_rounding", 20: "ABI_FP_denormal",
           21: "ABI_FP_exceptions", 22: "ABI_FP_user_exceptions",
           23: "ABI_FP_number_model", 24: "ABI_align_needed",
           25: "ABI_align_preserved", 26: "ABI_32_bit_intregs",
           27: "ABI_enum_size", 28: "ABI_HardFP_use", 29: "ABI_VFP_args",
           30: "ABI_WMMX_args", 31: "ABI_optimization_goals",
           32: "ABI_FP_optimization_goals", 34: "CPU_unaligned_access",
           36: "FP_HP_extension", 38: "ABI_FP_16bit_format",
           42: "MPextension_use", 44: "DIV_use", 65: "conformance",
           67: "Virtualization_use"}
    CPU_ARCH = {0: "Pre-v4", 1: "v4", 2: "v4T", 3: "v5T", 4: "v5TE", 5: "v5TEJ",
                6: "v6", 7: "v6KZ", 8: "v6T2", 9: "v6K", 10: "v7", 11: "v6-M",
                12: "v6S-M", 13: "v7E-M", 14: "v8"}
    FP_ARCH = {0: "none", 1: "VFPv1", 2: "VFPv2", 3: "VFPv3", 4: "VFPv3-D16",
               5: "VFPv4", 6: "VFPv4-D16", 7: "FP-ARMv8", 8: "FPv5/FP-D16"}
    VFP_ARGS = {0: "base AAPCS (soft)", 1: "VFP registers (hard)",
                2: "compatible with both", 3: "toolchain-specific"}

    raw = data[off:off + size]
    if not raw or raw[0] != 0x41:
        return ["(bad format byte %#x)" % (raw[0] if raw else 0)]

    def uleb(b, i):
        r = s = 0
        while i < len(b):
            c = b[i]
            i += 1
            r |= (c & 0x7f) << s
            s += 7
            if not c & 0x80:
                break
        return r, i

    k = raw.find(b"aeabi")
    i = (k + 6) if k >= 0 else 5
    out = []
    while i < len(raw):
        tag, i = uleb(raw, i)
        if tag in (1, 2, 3):
            i += 4
            continue
        if tag in (4, 5):
            e = raw.find(b"\0", i)
            if e < 0:
                break
            out.append("%s=%r" % (sub[tag], raw[i:e].decode("latin-1")))
            i = e + 1
            continue
        val, i = uleb(raw, i)
        nm = sub.get(tag, "tag%d" % tag)
        if tag == 6:
            out.append("%s=%d(%s)" % (nm, val, CPU_ARCH.get(val, "?")))
        elif tag == 10:
            out.append("%s=%d(%s)" % (nm, val, FP_ARCH.get(val, "?")))
        elif tag == 29:
            out.append("%s=%d(%s)" % (nm, val, VFP_ARGS.get(val, "?")))
        elif tag == 7:
            out.append("%s=%d(%r)" % (nm, val, chr(val) if 32 <= val < 127 else "?"))
        else:
            out.append("%s=%d" % (nm, val))
    return out


COMPONENTS = [
    ("glitch:: (Irrlicht fork)", lambda n: n.startswith("_ZN6glitch") or
     n.startswith("_ZNK6glitch") or n.startswith("_ZTVN6glitch") or
     n.startswith("_ZTIN6glitch") or n.startswith("_ZTSN6glitch") or
     n.startswith("_Z12Glitch") or n.startswith("_Z10Glitch") or
     n.startswith("_Z11Glitch")),
    ("vox:: (Gameloft audio engine)", lambda n: "3vox" in n[:12] or n.startswith("_ZN3vox")),
    ("Mesa / glsl-optimizer", lambda n: n.startswith(("_mesa_", "glslopt_", "glcpp_",
                                                      "ralloc_", "rzalloc_",
                                                      "reralloc_", "hash_table_")) or
     n.startswith(("_ZN9glsl_type", "_ZN11ir_", "_ZN13ir_", "_ZN10ir_", "_ZN14ir_",
                   "_ZN23ir_", "_ZN17glsl_symbol_table", "_ZN22_mesa_glsl_parse_state",
                   "_Z16_mesa_", "_ZNK9glsl_type")) or "ir_print_glsl_visitor" in n),
    ("Lua 5.1", lambda n: n.startswith(("lua_", "luaL_", "luaopen_")) or n == "lua_ident"),
    ("zlib", lambda n: n.startswith(("deflate", "inflate", "compress", "uncompress",
                                     "crc32", "adler32", "zlibVersion"))),
    ("libpng", lambda n: n.startswith("png_")),
    ("stb_vorbis / ogg", lambda n: "stb_vorbis" in n),
    ("libstdc++ / stlport", lambda n: n.startswith(("_ZSt", "_ZNSt", "_ZNKSt", "_ZdlPv",
                                                    "_Znwj", "_Znaj", "_ZdaPv", "_ZTVSt",
                                                    "_ZTIS", "__cxa_", "__gxx_", "_Unwind_"))),
    ("Gameloft hook framework", lambda n: n.startswith(("custom_hook_info_",
                                                        "_shellcode_", "_hookstub_",
                                                        "_old_function_"))),
    ("JNI exports (Java_*)", lambda n: n.startswith("Java_")),
    ("JNI entry (JNI_OnLoad)", lambda n: n.startswith("JNI_")),
    ("other C++ (game engine)", lambda n: n.startswith(("_Z", "_ZNK", "_ZTV", "_ZTI", "_ZTS"))),
]


def report(lib):
    img, path = open_elf(lib)
    elf, data = img.elf, img.data
    print("=" * 78)
    print(lib)
    print("=" * 78)

    print("\n-- notes --")
    for s in elf.iter_sections():
        if s.name.startswith(".note"):
            for name, ntype, d in parse_note(data, s["sh_offset"], s["sh_size"]):
                extra = ""
                if name == "Android":
                    api, ndk = struct.unpack_from("<II", d + b"\0" * 8, 0)
                    extra = "  api_level=%d  ndk_build=%d" % (api, ndk)
                elif name == "GNU" and s.name.endswith("gold-version"):
                    extra = "  %s" % d.rstrip(b"\0").decode("latin-1")
                elif name == "GNU" and "build-id" in s.name:
                    extra = "  %s" % d.hex()
                print("  %-24s type=%-3d %-10s%s" % (s.name, ntype, name, extra))

    print("\n-- .comment (toolchain) --")
    c = elf.get_section_by_name(".comment")
    if c:
        blob = data[c["sh_offset"]:c["sh_offset"] + c["sh_size"]]
        for s in sorted({x.decode("latin-1") for x in blob.split(b"\0") if len(x) > 3}):
            print("   %s" % s)

    print("\n-- .ARM.attributes --")
    a = elf.get_section_by_name(".ARM.attributes")
    if a:
        print("   " + ", ".join(arm_attributes(data, a["sh_offset"], a["sh_size"])))

    print("\n-- DT_VERNEED (versioned import providers) --")
    vn = elf.get_section_by_name(".gnu.version_r")
    if vn is None:
        print("   none")
    else:
        dstr = elf.get_section_by_name(".dynstr")
        p, end = vn["sh_offset"], vn["sh_offset"] + vn["sh_size"]
        while p < end:
            ver, cnt, fo, ao, no = struct.unpack_from("<HHIII", data, p)
            s0 = dstr["sh_offset"] + fo
            fname = data[s0:data.find(b"\0", s0)].decode("latin-1")
            names = []
            a2 = p + ao
            for _ in range(cnt):
                h, fl, other, noff, anext = struct.unpack_from("<IHHII", data, a2)
                s1 = dstr["sh_offset"] + noff
                names.append(data[s1:data.find(b"\0", s1)].decode("latin-1"))
                if not anext:
                    break
                a2 += anext
            print("   %-16s version(s): %s" % (fname, ", ".join(names)))
            if not no:
                break
            p += no

    print("\n-- exported symbols by component --")
    defs = defined_dynsyms(elf)
    taken = set()
    for label, pred in COMPONENTS:
        hits = [d for d in defs if d[0] not in taken and pred(d[0])]
        taken.update(d[0] for d in hits)
        if hits:
            print("   %-32s %6d   e.g. %s" % (label, len(hits),
                                              ", ".join(sorted(h[0] for h in hits)[:3])))
    rest = [d for d in defs if d[0] not in taken]
    if rest:
        print("   %-32s %6d   e.g. %s" % ("unclassified", len(rest),
                                          ", ".join(sorted(r[0] for r in rest)[:3])))

    print("\n-- loader-relevant --")
    print("   exports: %d (%s)" % (len(defs), ", ".join(
        "%s=%d" % kv for kv in sorted(Counter(d[3] for d in defs).items()))))
    print("   hash style: .hash=%s  .gnu.hash=%s" % (
        elf.get_section_by_name(".hash") is not None,
        elf.get_section_by_name(".gnu.hash") is not None))
    plts = plt_entries(elf, data)
    print("   PLT: %d stubs at %s..%s (ARM, 12 bytes each)" % (
        len(plts), hex(plts[0][0]) if plts else "-", hex(plts[-1][0]) if plts else "-"))
    print("   init_array: %s  fini_array: %s" % (
        elf.get_section_by_name(".init_array") is not None,
        elf.get_section_by_name(".fini_array") is not None))
    print()


def main():
    for lib in LIBS:
        report(lib)
    return 0


if __name__ == "__main__":
    sys.exit(main())

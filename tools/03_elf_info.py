#!/usr/bin/env python3
"""Inspect the two native libs: ELF headers, sections, symbols, NEON/arm features."""
import os, sys
from elftools.elf.elffile import ELFFile

ROOT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx"
LIBS = ["lib/armeabi-v7a/libnova2.so", "lib/armeabi-v7a/libStormGLOFT.so"]

for rel in LIBS:
    p = os.path.join(ROOT, "work", "apk", rel)
    print("=" * 78)
    print(rel, os.path.getsize(p), "bytes")
    with open(p, "rb") as f:
        elf = ELFFile(f)
        print("  class:", elf.elfclass, "machine:", elf.get_machine_arch(),
              "type:", elf["e_type"], "entry:", hex(elf["e_entry"]))
        for seg in elf.iter_segments():
            if seg["p_type"] in ("PT_LOAD", "PT_DYNAMIC", "PT_NOTE"):
                print("  seg %-10s vaddr=%08x filesz=%8x memsz=%8x flags=%s" % (
                    seg["p_type"], seg["p_vaddr"], seg["p_filesz"], seg["p_memsz"],
                    seg["p_flags"]))
        # dynamic
        dyn = elf.get_section_by_name(".dynamic")
        needed = []
        if dyn:
            for tag in dyn.iter_tags():
                if tag.entry.d_tag == "DT_NEEDED":
                    needed.append(tag.needed)
        print("  NEEDED:", needed)
        # symbols
        symtab = elf.get_section_by_name(".symtab")
        dynsym = elf.get_section_by_name(".dynsym")
        for nm, tbl in (("symtab", symtab), ("dynsym", dynsym)):
            if tbl:
                syms = [s for s in tbl.iter_symbols() if s.name]
                print(f"  {nm}: {len(syms)} named; first 40:")
                for s in syms[:40]:
                    print("     %-50s %s %s" % (s.name, s["st_info"]["type"], hex(s["st_value"])))

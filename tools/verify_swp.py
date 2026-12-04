#!/usr/bin/env python3
"""Simulate nova2_fix_swp() on the .so file and check the result with objdump.

The C code runs on the loaded image with the module at its final address; here
the module sits at 0, so every address is a vaddr and the branch arithmetic is
the same. Writes work/swp_patched.so.
"""
import os
import struct
import subprocess

ROOT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx"
SO = os.path.join(ROOT, "work", "apk", "lib", "armeabi-v7a", "libnova2.so")
OUT = os.path.join(ROOT, "work", "swp_patched.so")
OD = r"C:\devkitPro\devkitARM\bin\arm-none-eabi-objdump.exe"

SWP_MASK, SWP_VAL = 0x0FB00FF0, 0x01000090
PUSH, POP, BX = 0xE92D5007, 0xE8BD5007, 0xE12FFF1E


def mov(dst, src):
    return 0xE1A00000 | (dst << 12) | src


def bl(frm, to):
    return 0xEB000000 | (((to - (frm + 8)) >> 2) & 0x00FFFFFF)


from elftools.elf.elffile import ELFFile
elf = ELFFile(open(SO, "rb"))
dynsym = elf.get_section_by_name(".dynsym")
funcs = [(s["st_value"], s["st_size"]) for s in dynsym.iter_symbols()
         if s["st_info"]["type"] == "STT_FUNC" and s["st_value"] and s["st_size"]]


def in_arm_function(va):
    for v, sz in funcs:
        if v & 1:
            continue                      # Thumb
        if v <= va < v + sz:
            return True
    return False


data = bytearray(open(SO, "rb").read())

# first executable PT_LOAD
e_phoff, = struct.unpack_from("<I", data, 0x1C)
e_phentsize, e_phnum = struct.unpack_from("<HH", data, 0x2A)
text = None
for i in range(e_phnum):
    off = e_phoff + i * e_phentsize
    p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align = \
        struct.unpack_from("<8I", data, off)
    if p_type == 1 and (p_flags & 1):
        text = (p_offset, p_vaddr, p_filesz, p_memsz)
        break
p_offset, p_vaddr, p_filesz, p_memsz = text
text_end = p_vaddr + p_memsz
page_end = (text_end + 0xFFF) & ~0xFFF
slack = page_end - text_end
print("RX segment vaddr %08x filesz %08x memsz %08x -> slack %d bytes at %08x"
      % (p_vaddr, p_filesz, p_memsz, slack, text_end))


def foff(va):
    return p_offset + (va - p_vaddr)


helper_code = [0xE1912F9F, 0xE1813F90, 0xE3530000, 0x1AFFFFFB, 0xE1A00002, 0xE12FFF1E]
pool = text_end
helper_va = pool
for i, w in enumerate(helper_code):
    struct.pack_into("<I", data, foff(pool) + 4 * i, w)
pool += 4 * len(helper_code)

stubs, patched, sites = [], 0, 0
for va in range(p_vaddr, p_vaddr + p_filesz, 4):
    w, = struct.unpack_from("<I", data, foff(va))
    if (w & SWP_MASK) != SWP_VAL:
        continue
    rd, rn, rm = (w >> 12) & 0xF, (w >> 16) & 0xF, w & 0xF
    if 15 in (rd, rn, rm) or ((w >> 22) & 1):
        continue
    if not in_arm_function(va):
        continue                          # Thumb function: two halfwords, not a swp
    sites += 1
    stub_va = next((s[3] for s in stubs if s[:3] == (rd, rm, rn)), 0)
    if not stub_va:
        stub_va = pool
        words = [PUSH, mov(0, rm), mov(1, rn), bl(stub_va + 12, helper_va),
                 mov(rd, 0), POP, BX]
        for i, ww in enumerate(words):
            struct.pack_into("<I", data, foff(pool) + 4 * i, ww)
        stubs.append((rd, rm, rn, stub_va))
        pool += 4 * len(words)
    struct.pack_into("<I", data, foff(va), bl(va, stub_va))
    patched += 1

open(OUT, "wb").write(data)
print("sites %d, patched %d, stubs %d, pool %d bytes used of %d"
      % (sites, patched, len(stubs), pool - text_end, slack))
print("helper at %08x, stubs at %s" % (helper_va, ["%08x" % s[3] for s in stubs]))

print("\n--- helper ---")
out = subprocess.run([OD, "-d", "--start-address=%d" % helper_va,
                      "--stop-address=%d" % (helper_va + 24), OUT],
                     capture_output=True, text=True).stdout
print("\n".join(l for l in out.splitlines() if ":\t" in l))

print("\n--- first stub ---")
out = subprocess.run([OD, "-d", "--start-address=%d" % stubs[0][3],
                      "--stop-address=%d" % (stubs[0][3] + 28), OUT],
                     capture_output=True, text=True).stdout
print("\n".join(l for l in out.splitlines() if ":\t" in l))

print("\n--- a patched site (was swp r3, r6, [r5]) ---")
out = subprocess.run([OD, "-d", "--start-address=0x4f3bd0", "--stop-address=0x4f3be0", OUT],
                     capture_output=True, text=True).stdout
print("\n".join(l for l in out.splitlines() if ":\t" in l))

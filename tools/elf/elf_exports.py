#!/usr/bin/env python3
"""elf_exports.py -- section 3: exported (JNI and other) entry points.

Per library: export census, every `Java_*` export with its exact mangled name,
address, size, binding and type (plus the Java class/method it decodes to),
`JNI_OnLoad` / `JNI_OnUnload`, `ANativeActivity_onCreate`, every `native*`
export, and - for libnova2.so - the direct evidence for the "are the natives
registered or looked up by name?" question:

  * a Java_* export means the JVM resolves the native method by dlsym on the
    mangled name, so no registration is needed;
  * a registration-style module instead calls JNIEnv->RegisterNatives from
    JNI_OnLoad with a JNINativeMethod[] table, which shows up as (a) the
    "RegisterNatives" string, (b) a .data/.data.rel.ro array of
    {name, sig, fn} triples whose entries are relocated R_ARM_RELATIVE to
    .rodata + .text, and (c) no Java_* exports.

JNI_OnLoad is disassembled (it is tiny) to show which JNI version it demands
and whether it registers anything.  That matters directly to the port: the
runtime must supply a JNIEnv whose functions the engine calls.

  python elf_exports.py
"""
import struct
import sys

from elf_common import (DOCS, LIBS, defined_dynsyms, iter_dynsyms, open_elf,
                        plt_entries, read_cstr, symbol_at, vaddr_to_off)


def demangle_java(name):
    """Java_com_x_Y_Class_method -> ('com.x.Y.Class', 'method')."""
    parts = name.split("_")
    if len(parts) < 3 or parts[0] != "Java":
        return None, None
    rest = parts[1:]
    # the class part is the leading package/class components; the method is the
    # last, unless an argument signature follows (__) -- good enough for a label
    if "__" in "_".join(rest):
        cls, meth = "_".join(rest).split("__", 1)
    else:
        cls, meth = "_".join(rest), ""
    return cls.replace("_", "."), meth


def disasm(elf, data, addr, size, plts, limit=40):
    """Tiny linear disassembly of one function, annotated with PLT targets."""
    from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_THUMB, CS_MODE_LITTLE_ENDIAN
    thumb = bool(addr & 1)
    start = addr & ~1            # the low bit is the Thumb flag, not an address bit
    off = vaddr_to_off(elf, start)
    if off is None:
        return "      (address %#x is not inside the image)" % start
    code = data[off:off + size]
    out = []
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB if thumb else CS_MODE_ARM)
    md.detail = False
    plt_by_stub = {s: n for s, g, n, i in plts}
    n = 0
    last_lit = 0
    for ins in md.disasm(code, start):
        note = ""
        if ins.mnemonic in ("bl", "blx", "b") and ins.op_str.startswith("#"):
            try:
                t = int(ins.op_str[1:], 0)
            except ValueError:
                t = None
            if t is not None:
                if t in plt_by_stub:
                    note = "  -> PLT %s" % plt_by_stub[t]
                else:
                    nm = symbol_at(elf, t)
                    if nm:
                        note = "  -> %s" % nm
        elif ins.mnemonic == "ldr" and "[pc," in ins.op_str:
            try:
                imm = int(ins.op_str.split("#")[1].rstrip("]"), 0)
                lo = vaddr_to_off(elf, ins.address + 8 + imm)
                if lo is not None:
                    last_lit = struct.unpack_from("<I", data, lo)[0]
                    note = "  ; = %#x" % last_lit
            except Exception:
                pass
        elif ins.mnemonic == "add" and ", pc," in ins.op_str and last_lit:
            # ldr rN,[pc,#x] ; add rN, pc, rN  == a base-relative string address
            try:
                tgt = (ins.address + 8 + last_lit) & 0xFFFFFFFF
                lo = vaddr_to_off(elf, tgt)
                if lo:
                    s = read_cstr(data, lo)
                    if len(s) >= 4 and all(32 <= c < 127 for c in s[:8]):
                        note = "  ; -> %#x %r" % (tgt, s[:40].decode("latin-1"))
            except Exception:
                pass
        out.append("      %08x  %-8s %s%s" % (ins.address, ins.mnemonic,
                                              ins.op_str, note))
        n += 1
        if n >= limit:
            out.append("      ...")
            break
    if not out:
        out.append("      (could not decode; thumb=%d)" % thumb)
    return "\n".join(out)


def report(lib):
    img, path = open_elf(lib)
    elf, data = img.elf, img.data
    defs = defined_dynsyms(elf)
    plts = plt_entries(elf, data)

    print("=" * 78)
    print("%s: %d exported dynamic symbols" % (lib, len(defs)))
    print("=" * 78)
    by_bind = {}
    for d in defs:
        by_bind[d[3]] = by_bind.get(d[3], 0) + 1
    print("binding: %s" % ", ".join("%s=%d" % kv for kv in sorted(by_bind.items())))

    java = [d for d in defs if d[0].startswith("Java_")]
    jni_on = [d for d in defs if d[0] in ("JNI_OnLoad", "JNI_OnUnload")]
    anative = [d for d in defs if d[0].startswith("ANativeActivity_")]
    native = [d for d in defs if d[0].startswith("native")]
    reg = [d for d in defs if "RegisterNatives" in d[0] or d[0] == "JNI_RegisterNatives"]

    print("\n-- Java_* exports: %d --" % len(java))
    for name, value, size, bind, typ, shndx in sorted(java, key=lambda d: d[1]):
        cls, meth = demangle_java(name)
        print("  %08x  size=%-5d %-10s %-9s %s" % (value, size, bind, typ, name))
        if cls:
            print("             -> %s . %s" % (cls, meth))
    if not java:
        print("  NONE")

    print("\n-- JNI_OnLoad / JNI_OnUnload: %d --" % len(jni_on))
    for name, value, size, bind, typ, shndx in jni_on:
        print("  %08x  size=%-5d %-10s %-9s %s" % (value, size, bind, typ, name))
        print(disasm(elf, data, value, size, plts, 30))

    print("\n-- ANativeActivity_* : %d --" % len(anative))
    for d in anative:
        print("  %08x size=%-5d %s" % (d[1], d[2], d[0]))
    if not anative:
        print("  NONE (not a native-activity library)")

    print("\n-- native* exports: %d --" % len(native))
    for name, value, size, bind, typ, shndx in sorted(native, key=lambda d: d[0]):
        print("   %08x size=%-5d %-10s %s" % (value, size, bind, name))
    if not native:
        print("  NONE")

    print("\n-- registration-style evidence --")
    dstr = elf.get_section_by_name(".dynstr")
    blob = data[dstr["sh_offset"]:dstr["sh_offset"] + dstr["sh_size"]]
    for probe in (b"RegisterNatives", b"FindClass", b"GetEnv", b"JNI_OnLoad",
                  b"JNINativeMethod", b"GetJavaVM", b"AttachCurrentThread"):
        print("   string %-18s %s" % (probe.decode(), "PRESENT" if probe in blob else "absent"))
    print("   Java_* exports:%d   JNI_OnLoad:%d   exported RegisterNatives symbol:%d" % (
        len(java), len(jni_on), len(reg)))
    print("   => %s" % (
        "name-based JNI: the JVM finds each native method by dlsym on the "
        "mangled Java_* name; no table is registered" if java and not reg else
        "registration-style: natives are declared in a JNINativeMethod[] and "
        "handed to RegisterNatives" if reg else
        "no Java_* and no RegisterNatives: the module is not a JNI target"))
    print()


def main():
    for lib in LIBS:
        report(lib)
    return 0


if __name__ == "__main__":
    sys.exit(main())

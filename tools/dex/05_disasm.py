#!/usr/bin/env python3
"""Filtered disassembler / xref tool for classes.dex.

Usage:
  python 05_disasm.py --class REGEX [--method REGEX] [--limit N]
  python 05_disasm.py --xrefs  METHODDESC_REGEX      # who invokes what
  python 05_disasm.py --fields REGEX                 # field get/put sites
  python 05_disasm.py --methods                      # method index only

Prints to stdout. Nothing is written to disk.
"""
import argparse
import logging
import re
import sys

logging.disable(logging.CRITICAL)

# Windows consoles default to a legacy code page (GBK/cp1252); DEX string
# literals contain CJK/Korean text, so force UTF-8 on stdout.
try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
except Exception:
    pass

from androguard.core.dex import DEX  # noqa: E402

DEXPATH = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx\work\apk\classes.dex"


def get_dex():
    with open(DEXPATH, "rb") as fh:
        return DEX(fh.read())


def fmt_flags(f):
    names = []
    for b, n in [(0x1, "public"), (0x2, "private"), (0x4, "protected"), (0x8, "static"),
                 (0x10, "final"), (0x20, "synchronized"), (0x100, "native"),
                 (0x400, "abstract"), (0x1000, "synthetic"), (0x2000, "ctor")]:
        if f & b:
            names.append(n)
    return " ".join(names)


def dump_method(m, show_addr=True):
    addr = 0
    sig = m.get_descriptor().replace(" ", "")
    print("  %s %s%s   [flags: %s]"
          % ("static" if m.get_access_flags() & 0x8 else "instance",
             m.get_name(), sig, fmt_flags(m.get_access_flags())))
    code = m.get_code()
    if code is None:
        print("      <no code: native/abstract>")
        return
    regs = code.get_registers_size()
    ins = code.get_ins_size()
    outs = code.get_outs_size()
    print("      registers=%d ins=%d outs=%d insns=%d"
          % (regs, ins, outs, len(list(code.get_bc().get_instructions()))))
    for i in code.get_bc().get_instructions():
        a = ("%04x: " % addr) if show_addr else ""
        out = i.get_output()
        if len(out) > 160:
            out = out[:160] + "...[truncated]"
        print("      %s%-26s %s" % (a, i.get_name(), out))
        addr += i.get_length()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--class", dest="cls", default=None)
    ap.add_argument("--method", dest="meth", default=None)
    ap.add_argument("--xrefs", dest="xrefs", default=None)
    ap.add_argument("--fields", dest="fields", default=None)
    ap.add_argument("--methods", dest="index", action="store_true")
    ap.add_argument("--limit", type=int, default=0)
    a = ap.parse_args()
    d = get_dex()
    classes = sorted(d.get_classes(), key=lambda c: c.get_name())

    if a.index:
        for c in classes:
            print("== %s  (super %s)" % (c.get_name(), c.get_superclassname()))
            for m in sorted(c.get_methods(), key=lambda m: (m.get_name(), m.get_descriptor())):
                print("   %-8s %s%s"
                      % ("static" if m.get_access_flags() & 0x8 else "inst",
                         m.get_name(), m.get_descriptor().replace(" ", "")))
        return 0

    if a.xrefs:
        rx = re.compile(a.xrefs)
        print("### call sites matching %r" % a.xrefs)
        for c in classes:
            for m in c.get_methods():
                code = m.get_code()
                if code is None:
                    continue
                for i in code.get_bc().get_instructions():
                    if i.get_name().startswith("invoke") and rx.search(i.get_output()):
                        print("%s;->%s%s"
                              % (c.get_name(), m.get_name(),
                                 m.get_descriptor().replace(" ", "")))
                        print("    %s" % (i.get_output(),))
        return 0

    if a.fields:
        rx = re.compile(a.fields)
        print("### field access sites matching %r" % a.fields)
        for c in classes:
            for m in c.get_methods():
                code = m.get_code()
                if code is None:
                    continue
                for i in code.get_bc().get_instructions():
                    if re.match(r"(s|i)get|(s|i)put", i.get_name()) and rx.search(i.get_output()):
                        print("%s;->%s%s" % (c.get_name(), m.get_name(),
                                             m.get_descriptor().replace(" ", "")))
                        print("    %s" % (i.get_output(),))
        return 0

    crx = re.compile(a.cls) if a.cls else None
    mrx = re.compile(a.meth) if a.meth else None
    n = 0
    for c in classes:
        if crx and not crx.search(c.get_name()):
            continue
        print("\n================================================================")
        print("CLASS %s   extends %s   implements %s"
              % (c.get_name(), c.get_superclassname(), c.get_interfaces()))
        print("================================================================")
        print("  fields:")
        for f in sorted(c.get_fields(), key=lambda f: f.get_name()):
            print("     %-8s %s %s"
                  % ("static" if f.get_access_flags() & 0x8 else "inst",
                     f.get_descriptor().replace(" ", ""), f.get_name()))
        print("  methods:")
        for m in sorted(c.get_methods(), key=lambda m: (m.get_name(), m.get_descriptor())):
            if mrx and not mrx.search(m.get_name()):
                continue
            print()
            dump_method(m)
            n += 1
            if a.limit and n >= a.limit:
                return 0
    return 0


if __name__ == "__main__":
    sys.exit(main())

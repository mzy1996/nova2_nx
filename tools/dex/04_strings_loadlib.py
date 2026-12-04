#!/usr/bin/env python3
"""Scan classes.dex for:
  (a) every System.loadLibrary / System.load / Runtime.load / *.loadLibrary call site
      (class + method + exact literal library name)
  (b) every const-string literal that looks like a filesystem path / URL / package id,
      reported with the containing class + method
  (c) the whole string pool (raw) for cross-checking

Prints a report to stdout (nothing written to disk).
"""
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

# string opcodes
STR_OPS = {"const-string", "const-string/jumbo"}

INTERESTING = re.compile(
    r"(/sdcard|/storage|/mnt|/data/data|/data/|/obb|/Android/|"
    r"gameloft|Gloft|GAND|NOVA|nova|"
    r"http://|https://|ftp://|www\.|\.com|\.net|\.glof|"
    r"\.gla\b|\.glza|\.mp4|\.save|\.dat|\.bar|\.zip|"
    r"\.so\b|libnova|libStorm|"
    r"getExternal|externalFilesDir|"
    r"\.installer|\.GLGame|GloftN2HP)", re.I)

LOADLIBS = re.compile(r"(loadLibrary|System;->load|Runtime;->load|dlopen)")


def unescape(s):
    """androguard prints string literals inside double quotes, python-ish."""
    out = []
    i = 0
    while i < len(s):
        c = s[i]
        if c == "\\" and i + 1 < len(s):
            n = s[i + 1]
            mp = {"n": "\n", "t": "\t", "r": "\r", "0": "\0", "\\": "\\", '"': '"', "'": "'"}
            if n in mp:
                out.append(mp[n])
                i += 2
                continue
            out.append(c)
            i += 1
            continue
        out.append(c)
        i += 1
    return "".join(out)


def string_of(ins):
    """Return the literal of a const-string instruction, or None."""
    name = ins.get_name()
    if name not in STR_OPS:
        return None
    out = ins.get_output()
    # format: const-string vX, "...."
    q = out.find('"')
    if q < 0:
        return None
    return unescape(out[q + 1:out.rindex('"')])


def main():
    with open(DEXPATH, "rb") as fh:
        d = DEX(fh.read())

    loadlib_sites = []
    path_hits = []
    allstr = []

    for c in d.get_classes():
        cname = c.get_name()
        for m in c.get_methods():
            code = m.get_code()
            if code is None:
                continue
            for ins in code.get_bc().get_instructions():
                out = ins.get_output()
                if ins.get_name().startswith("invoke"):
                    if LOADLIBS.search(out):
                        loadlib_sites.append((cname, m.get_name(), m.get_descriptor(),
                                              ins.get_name(), out))
                s = string_of(ins)
                if s is None:
                    continue
                allstr.append((cname, m.get_name(), s))
                if INTERESTING.search(s):
                    path_hits.append((cname, m.get_name(), m.get_descriptor(), s))

    print("=" * 78)
    print("(a) LIBRARY LOADING CALL SITES")
    print("=" * 78)
    for cname, mname, mdesc, op, out in loadlib_sites:
        print("%s  ->  %s" % (cname, mname + mdesc))
        print("    %s" % out)
    if not loadlib_sites:
        print("NONE FOUND")
    print()

    print("=" * 78)
    print("(b) PATH / URL / PACKAGE-LIKE STRING LITERALS (%d hits)" % len(path_hits))
    print("=" * 78)
    cur = None
    for cname, mname, mdesc, s in path_hits:
        if cname != cur:
            print("\n## %s" % cname)
            cur = cname
        print("   %-46s %-40s %r" % (mname + mdesc, "", s))
    print()

    print("=" * 78)
    print("(c) FULL const-string LITERAL COUNT = %d" % len(allstr))
    print("=" * 78)
    return 0


if __name__ == "__main__":
    sys.exit(main())

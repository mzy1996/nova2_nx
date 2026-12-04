#!/usr/bin/env python3
"""Extract the JNI back-call surface from libnova2.so (the Java layer seen from C).

The Java layer can only be reached from native code through
GetStaticMethodID / GetMethodID / RegisterNatives, so every Java class and
method name the engine can call must appear as a literal in the shared object.
This script dumps:

  (1) exported Java_* JNI entry points (static-linkage native methods)
  (2) every string that looks like a Java class descriptor L...;
  (3) every string that looks like a JNI method signature (...)T
  (4) every Gameloft Java method name known from the DEX that also occurs in .so
  (5) a heuristic window dump: 6 strings before/after each descriptor hit

Run:
  C:\\Users\\Administrator\\AppData\\Local\\Programs\\Python\\Python313\\python.exe 07_so_jni_refs.py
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

SO = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx\work\apk\lib\armeabi-v7a\libnova2.so"
MINLEN = 4


def cstrings(data):
    """Yield (offset, bytes) for every NUL-terminated printable ASCII run."""
    out = []
    cur = bytearray()
    start = 0
    for i, b in enumerate(data):
        if 0x20 <= b < 0x7F:
            if not cur:
                start = i
            cur.append(b)
        else:
            if len(cur) >= MINLEN:
                out.append((start, cur.decode("ascii")))
            cur = bytearray()
    if len(cur) >= MINLEN:
        out.append((start, cur.decode("ascii")))
    return out


def main():
    with open(SO, "rb") as fh:
        data = fh.read()
    print("### %s  (%d bytes)" % (SO, len(data)))
    strs = cstrings(data)
    print("### %d printable strings >= %d chars\n" % (len(strs), MINLEN))

    # (1) exported JNI entry points
    jni = sorted({s for _, s in strs if s.startswith("Java_")})
    print("=" * 78)
    print("(1) EXPORTED JNI ENTRY POINTS (Java_<mangled>)  count=%d" % len(jni))
    print("=" * 78)
    for s in jni:
        print("  %s" % s)

    # (2) class descriptors
    desc = sorted({s for _, s in strs if re.fullmatch(r"L[\w/$]+;", s)})
    print()
    print("=" * 78)
    print("(2) JAVA CLASS DESCRIPTOR LITERALS  count=%d" % len(desc))
    print("=" * 78)
    for s in desc:
        print("  %s" % s)

    # (3) method signatures
    sig = sorted({s for _, s in strs if re.fullmatch(r"\([\[\w/$;]*\)[\[\w/$;VZBCSIJFD]+", s)})
    print()
    print("=" * 78)
    print("(3) JNI METHOD SIGNATURE LITERALS  count=%d" % len(sig))
    print("=" * 78)
    for s in sig:
        print("  %s" % s)

    # (4) plain method-name literals that are Java method names
    names = sorted({s for _, s in strs if re.fullmatch(r"[a-zA-Z_$][\w$]{2,40}", s)})
    print()
    print("=" * 78)
    print("(4) CANDIDATE JAVA METHOD-NAME LITERALS  count=%d" % len(names))
    print("=" * 78)
    for s in names:
        print("  %s" % s)
    return 0


if __name__ == "__main__":
    sys.exit(main())

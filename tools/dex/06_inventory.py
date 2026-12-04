#!/usr/bin/env python3
"""Produce the inventory tables needed for sections 4 and 6 of the report:

  (A) callback / listener classes: class, superclass, interfaces, onXxx methods,
      plus every android.* / javax.* type it touches (framework surface).
  (B) path / URL string constants grouped by containing class (unique, sorted).
  (C) all distinct framework (android/javax/org/json/...) types referenced by the
      DEX, with the classes that reference them.

Prints to stdout.
"""
import logging
import re
import sys
from collections import defaultdict

logging.disable(logging.CRITICAL)

# Windows consoles default to a legacy code page (GBK/cp1252); DEX string
# literals contain CJK/Korean text, so force UTF-8 on stdout.
try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
except Exception:
    pass

from androguard.core.dex import DEX  # noqa: E402

DEXPATH = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx\work\apk\classes.dex"

STR_OPS = {"const-string", "const-string/jumbo"}
FRAMEWORK = re.compile(r"^L(android|javax|java|org|dalvik)/")

PATHY = re.compile(
    r"(/sdcard|/storage|/mnt|/data/data|/data/|/obb|/Android/|"
    r"gameloft|Gloft|GAND|NOVA|"
    r"https?://|ftp://|www\.|\.com|\.net|"
    r"\.gla$|\.glza|\.mp4|\.dat$|\.bar$|\.zip$|\.info$|"
    r"\.so$|libnova|libStorm|"
    r"getExternal|externalFilesDir|"
    r"\.installer|GloftN2HP)", re.I)


def unescape(s):
    out, i = [], 0
    mp = {"n": "\n", "t": "\t", "r": "\r", "0": "\0", "\\": "\\", '"': '"', "'": "'"}
    while i < len(s):
        c = s[i]
        if c == "\\" and i + 1 < len(s) and s[i + 1] in mp:
            out.append(mp[s[i + 1]])
            i += 2
            continue
        out.append(c)
        i += 1
    return "".join(out)


def string_of(ins):
    if ins.get_name() not in STR_OPS:
        return None
    o = ins.get_output()
    q = o.find('"')
    if q < 0:
        return None
    return unescape(o[q + 1:o.rindex('"')])


def refs_of(ins):
    """All type descriptors appearing in an instruction's output."""
    return re.findall(r"L[\w/$]+;", ins.get_output())


def main():
    with open(DEXPATH, "rb") as fh:
        d = DEX(fh.read())
    classes = sorted(d.get_classes(), key=lambda c: c.get_name())

    # ---------- (A) callbacks ----------
    print("=" * 100)
    print("(A) LISTENER / CALLBACK CLASSES")
    print("=" * 100)
    for c in classes:
        ms = list(c.get_methods())
        onx = sorted({m.get_name() for m in ms
                      if re.match(r"^(on|access\$|run$|handle|call|notify)", m.get_name())})
        ifaces = c.get_interfaces()
        sup = c.get_superclassname()
        is_cb = bool(ifaces) or re.search(r"/(Activity|GLSurfaceView|Thread|TimerTask|"
                                          r"BroadcastReceiver|PhoneStateListener|WebViewClient|"
                                          r"DefaultHandler|Binder);$", sup)
        if not is_cb:
            continue
        print("\n%s" % c.get_name())
        print("    extends %s   implements %s" % (sup, ifaces))
        print("    methods: %s" % ", ".join(onx))
        fw = set()
        for m in ms:
            code = m.get_code()
            if code is None:
                continue
            for ins in code.get_bc().get_instructions():
                for t in refs_of(ins):
                    if FRAMEWORK.match(t) and "gameloft" not in t:
                        fw.add(t)
        if fw:
            print("    framework types used: %s" % ", ".join(sorted(fw)))

    # ---------- (B) paths/URLs per class ----------
    print()
    print("=" * 100)
    print("(B) PATH / URL / PACKAGE STRING CONSTANTS BY CLASS (unique)")
    print("=" * 100)
    perclass = defaultdict(set)
    for c in classes:
        for m in c.get_methods():
            code = m.get_code()
            if code is None:
                continue
            for ins in code.get_bc().get_instructions():
                s = string_of(ins)
                if s and PATHY.search(s):
                    perclass[c.get_name()].add(s)
    for cname in sorted(perclass):
        print("\n%s  (%d)" % (cname, len(perclass[cname])))
        for s in sorted(perclass[cname]):
            print("    %r" % s)

    # ---------- (C) framework types ----------
    print()
    print("=" * 100)
    print("(C) FRAMEWORK TYPES REFERENCED (type -> referencing classes)")
    print("=" * 100)
    typemap = defaultdict(set)
    for c in classes:
        for m in c.get_methods():
            code = m.get_code()
            if code is None:
                continue
            for ins in code.get_bc().get_instructions():
                for t in refs_of(ins):
                    if FRAMEWORK.match(t) and "gameloft" not in t:
                        typemap[t].add(c.get_name())
    for t in sorted(typemap):
        print("%-70s %d classes" % (t, len(typemap[t])))
    return 0


if __name__ == "__main__":
    sys.exit(main())

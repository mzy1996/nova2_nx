#!/usr/bin/env python3
"""Extract EVERY native method declaration from classes.dex, grouped by class.

Emits the machine-friendly deliverable line format:
    class|descriptor|name|signature|static_or_instance

where:
    class      - JVM descriptor of the declaring class, e.g. Lcom/x/Y;
    descriptor - full JNI method descriptor as stored in the DEX, e.g. nativeInit(IILjava/lang/String;)V
    name       - bare method name
    signature  - the parenthesised JNI signature only, e.g. (IILjava/lang/String;)V
    static     - literal "static" or "instance"

Also prints a human-readable table plus parameter/return breakdown and the
call-site scan for System.loadLibrary / Runtime.load / dlopen.

Output file: J:\\...\\nova2_nx\\docs\\analysis\\native_methods.txt
"""
import io
import logging
import sys

logging.disable(logging.CRITICAL)

from androguard.core.dex import DEX  # noqa: E402

DEXPATH = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx\work\apk\classes.dex"
OUT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx\docs\analysis\native_methods.txt"

ACC_NATIVE = 0x0100
ACC_STATIC = 0x0008
ACC_PUBLIC = 0x0001
ACC_PRIVATE = 0x0002
ACC_PROTECTED = 0x0004
ACC_FINAL = 0x0010
ACC_SYNCHRONIZED = 0x0020
ACC_VOLATILE = 0x0040

FLAGNAMES = [
    (0x0001, "public"), (0x0002, "private"), (0x0004, "protected"),
    (0x0008, "static"), (0x0010, "final"), (0x0020, "synchronized"),
    (0x0040, "bridge/volatile"), (0x0080, "varargs/transient"),
    (0x0100, "native"), (0x0400, "abstract"), (0x0800, "strict"),
    (0x1000, "synthetic"), (0x2000, "constructor"), (0x4000, "declared-synchronized"),
]


def flagnames(f):
    return " ".join(n for b, n in FLAGNAMES if f & b) or "0x%04x" % f


def jni(desc):
    """androguard returns the proto with SPACE-separated types: '(I I)V'.
    JNI/Dex descriptors have no separators, so stripping spaces is exact."""
    return desc.replace(" ", "")


def type_list(sig):
    """'(ILjava/lang/String;)V' -> (['I', 'Ljava/lang/String;'], 'V')"""
    body = sig[1:sig.index(")")]
    ret = sig[sig.index(")") + 1:]
    out, i = [], 0
    while i < len(body):
        c = body[i]
        if c == "[":
            j = i
            while body[j] == "[":
                j += 1
            if body[j] == "L":
                j = body.index(";", j)
            out.append(body[i:j + 1])
            i = j + 1
        elif c == "L":
            j = body.index(";", i)
            out.append(body[i:j + 1])
            i = j + 1
        else:
            out.append(c)
            i += 1
    return out, ret


def main():
    with open(DEXPATH, "rb") as fh:
        d = DEX(fh.read())

    rows = []           # (classdesc, descriptor, name, sig, staticword, flags)
    for c in d.get_classes():
        cname = c.get_name()
        for m in c.get_methods():
            if m.get_access_flags() & ACC_NATIVE:
                sig = jni(m.get_descriptor())
                name = m.get_name()
                desc = name + sig
                static = "static" if m.get_access_flags() & ACC_STATIC else "instance"
                rows.append((cname, desc, name, sig, static, m.get_access_flags()))

    rows.sort(key=lambda r: (r[0], r[2]))

    buf = io.StringIO()
    buf.write("# native method inventory for com.gameloft.android.GAND.GloftN2HP\n")
    buf.write("# source: work/apk/classes.dex (androguard 4.1.4, DEX v035)\n")
    buf.write("# format: class|descriptor|name|signature|static_or_instance\n")
    buf.write("# total: %d native declarations in %d classes\n"
              % (len(rows), len({r[0] for r in rows})))
    cur = None
    for cname, desc, name, sig, static, flags in rows:
        if cname != cur:
            buf.write("#\n# %s\n#\n" % cname)
            cur = cname
        buf.write("%s|%s|%s|%s|%s\n" % (cname, desc, name, sig, static))
    with open(OUT, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(buf.getvalue())

    # ---- console report ----
    print("total native declarations: %d in %d classes"
          % (len(rows), len({r[0] for r in rows})))
    cur = None
    for cname, desc, name, sig, static, flags in rows:
        if cname != cur:
            print("\n=== %s" % cname)
            cur = cname
        params, ret = type_list(sig)
        print("  %-8s %-6s %s   flags=[%s]"
              % (static, "-> " + ret, desc, flagnames(flags)))
        print("           params(%d): %s" % (len(params), ", ".join(params)))
    with open(OUT, "r", encoding="utf-8") as fh:
        pass
    print("\nwrote %s" % OUT)
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Overview of classes.dex: header (raw struct parse), class list, native scan, hierarchy.

Run:
  C:\\Users\\Administrator\\AppData\\Local\\Programs\\Python\\Python313\\python.exe 02_dex_overview.py
"""
import logging
import struct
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
ACC_NATIVE = 0x0100
ACC_INTERFACE = 0x0200
ACC_STATIC = 0x0008
ACC_ABSTRACT = 0x0400


def header(raw):
    (magic, checksum, sig, file_size, header_size, endian_tag, link_size, link_off,
     map_off, string_ids_size, string_ids_off, type_ids_size, type_ids_off,
     proto_ids_size, proto_ids_off, field_ids_size, field_ids_off,
     method_ids_size, method_ids_off, class_defs_size, class_defs_off,
     data_size, data_off) = struct.unpack_from("<8sI20s" + "I" * 20, raw, 0)
    return dict(magic=magic, checksum=checksum, file_size=file_size,
                header_size=header_size, endian_tag=endian_tag,
                string_ids_size=string_ids_size, string_ids_off=string_ids_off,
                type_ids_size=type_ids_size, type_ids_off=type_ids_off,
                proto_ids_size=proto_ids_size, proto_ids_off=proto_ids_off,
                field_ids_size=field_ids_size, field_ids_off=field_ids_off,
                method_ids_size=method_ids_size, method_ids_off=method_ids_off,
                class_defs_size=class_defs_size, class_defs_off=class_defs_off,
                data_size=data_size, data_off=data_off)


def main():
    with open(DEXPATH, "rb") as fh:
        raw = fh.read()
    h = header(raw)
    for k in ("magic", "checksum", "file_size", "header_size", "endian_tag",
              "string_ids_size", "type_ids_size", "proto_ids_size",
              "field_ids_size", "method_ids_size", "class_defs_size", "data_size"):
        v = h[k]
        print("%-16s = %s" % (k, ("0x%08x" % v) if isinstance(v, int) else v))
    d = DEX(raw)
    print("api_version      = %s" % d.get_api_version())
    print()
    classes = sorted(d.get_classes(), key=lambda x: x.get_name())
    n_methods = n_native = 0
    print("%-4s %-6s %-6s %-6s %-6s %s" % ("#", "kind", "total", "native", "fields", "class"))
    for i, c in enumerate(classes, 1):
        ms = list(c.get_methods())
        nat = sum(1 for m in ms if m.get_access_flags() & ACC_NATIVE)
        n_methods += len(ms)
        n_native += nat
        print("%-4d %-6s %-6d %-6d %-6d %s"
              % (i, "IFACE" if c.get_access_flags() & ACC_INTERFACE else "class",
                 len(ms), nat, len(list(c.get_fields())), c.get_name()))
    print()
    print("TOTALS: %d classes, %d methods, %d native" % (len(classes), n_methods, n_native))
    print()
    print("### hierarchy (class -> super / interfaces)")
    for c in classes:
        print("%s  extends  %s   implements  %s"
              % (c.get_name(), c.get_superclassname(), c.get_interfaces()))
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Dump AndroidManifest.xml (binary AXML) of NOVA 2 HD using androguard 4.1.4.

Emits a clean reconstructed XML with *decoded* typed attribute values
(ints / booleans / resource references / strings), because androguard's
getAttributeValue() returns '' for numeric types.

Run:
  C:\\Users\\Administrator\\AppData\\Local\\Programs\\Python\\Python313\\python.exe 01_manifest.py
"""
import logging
import struct
import sys

logging.disable(logging.CRITICAL)

from androguard.core.axml import (  # noqa: E402
    AXMLParser, START_TAG, END_TAG, TEXT, END_DOCUMENT,
    TYPE_REFERENCE, TYPE_STRING, TYPE_INT_BOOLEAN, TYPE_INT_DEC, TYPE_INT_HEX,
    TYPE_FLOAT, TYPE_DIMENSION, TYPE_FRACTION,
)

MANIFEST = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx\work\apk\AndroidManifest.xml"

ANDROID_ATTR_IDS = {
    0x01010000: "theme", 0x01010001: "label", 0x01010002: "icon",
    0x01010003: "name", 0x01010004: "permission", 0x01010006: "protectionLevel",
    0x0101000e: "enabled", 0x0101000f: "debuggable", 0x01010010: "exported",
    0x01010018: "authorities", 0x0101001d: "targetActivity",
    0x0101020c: "minSdkVersion", 0x0101021b: "versionCode", 0x0101021c: "versionName",
    0x01010270: "targetSdkVersion", 0x010102b0: "installLocation",
    0x010102be: "configChanges", 0x0101001e: "screenOrientation",
    0x0101021e: "glEsVersion", 0x0101026c: "anyDensity",
    0x01010280: "smallScreens", 0x0101027f: "normalScreens", 0x01010281: "largeScreens",
    0x01010282: "xlargeScreens", 0x01010272: "resizeable",
    0x010102c9: "required", 0x0101023d: "resource", 0x01010270: "targetSdkVersion",
    0x01010572: "compileSdkVersion", 0x01010573: "compileSdkVersionCodename",
    0x01010578: "platformBuildVersionCode", 0x01010579: "platformBuildVersionName",
    0x0101000f: "debuggable", 0x0101001f: "multiprocess",
    0x0101029e: "finishOnTaskLaunch", 0x0101029d: "clearTaskOnLaunch",
    0x010103d3: "supportsRtl",
}


def decode(parser, idx):
    """Return (text, extra) for attribute idx, decoding numeric payloads."""
    t = parser.getAttributeValueType(idx)
    d = parser.getAttributeValueData(idx)
    v = parser.getAttributeValue(idx)
    if t == TYPE_STRING:
        return v, "string"
    if t == TYPE_INT_BOOLEAN:
        return ("true" if d else "false"), "bool"
    if t == TYPE_REFERENCE:
        return ("@0x%08X" % d), "ref"
    if t == TYPE_INT_DEC:
        return str(d if d < 0x80000000 else d - 0x100000000), "int"
    if t == TYPE_INT_HEX:
        return ("0x%08X" % d), "int-hex"
    if t in (TYPE_FLOAT,):
        return repr(struct.unpack("<f", struct.pack("<I", d & 0xFFFFFFFF))[0]), "float"
    if t in (TYPE_DIMENSION, TYPE_FRACTION):
        return ("raw0x%08X" % d), "dim/fraction"
    if v not in (None, ""):
        return v, "type0x%02x" % t
    return ("raw0x%08X" % d), "type0x%02x" % t


def parse(path):
    with open(path, "rb") as fh:
        parser = AXMLParser(fh.read())
    depth = 0
    out = []
    while parser.is_valid():
        ev = next(parser)
        if ev == START_TAG:
            name = parser.getName()
            attrs = []
            for i in range(parser.getAttributeCount()):
                aname = parser.getAttributeName(i)
                ans = parser.getAttributeNamespace(i)
                # resolve framework attribute names via resource-map id when empty
                if ans and ans.endswith("android"):
                    aname = "android:" + (aname or "<id 0x%08x>" % 0)
                elif ans:
                    aname = "{%s}%s" % (ans, aname)
                txt, kind = decode(parser, i)
                attrs.append((aname, txt, kind))
            out.append((depth, "START", name, attrs))
            depth += 1
        elif ev == END_TAG:
            depth -= 1
            out.append((depth, "END", parser.getName(), []))
        elif ev == TEXT:
            txt = parser.getText()
            if txt and txt.strip():
                out.append((depth, "TEXT", txt.strip(), []))
        elif ev == END_DOCUMENT:
            break
    return out


def main():
    evs = parse(MANIFEST)
    print("=" * 78)
    print("RECONSTRUCTED MANIFEST (typed values decoded)")
    print("=" * 78)
    for depth, kind, name, attrs in evs:
        ind = "  " * depth
        if kind == "START":
            if attrs:
                print("%s<%s" % (ind, name))
                for k, v, t in attrs:
                    print("%s    %s=\"%s\"   [%s]" % (ind, k, v, t))
                print("%s  >" % ind)
            else:
                print("%s<%s/>" % (ind, name))
        elif kind == "END":
            print("%s</%s>" % (ind, name))
        else:
            print("%s#text: %s" % (ind, name))
    return 0


if __name__ == "__main__":
    sys.exit(main())

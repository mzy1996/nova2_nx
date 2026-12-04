#!/usr/bin/env python3
"""Dump the JNI method-name / signature string region of libnova2.so in offset order."""
import re, os

ROOT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx"
SO = os.path.join(ROOT, "work", "apk", "lib", "armeabi-v7a", "libnova2.so")
data = open(SO, "rb").read()

START, END = 0x699000, 0x69D500

for m in re.finditer(rb"[\x20-\x7e]{2,}", data[START:END]):
    off = START + m.start()
    s = m.group().decode("latin1")
    print("%08x  %s" % (off, s))

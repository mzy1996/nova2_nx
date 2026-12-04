#!/usr/bin/env python3
"""package.py -- assemble the SD-card zip from the built artifacts.

The zip is what a player copies to the SD card, so its layout is a contract:

    switch/nova2_nx/nova2_nx.nro
    switch/nova2_nx/README.txt
    switch/nova2_nx/check_data.py     (verify the data folder on the PC)
    docs/FIRST_TEST.txt               (the bring-up guide, for the PC side)

and nothing else: no sources, no game files, no build output. The version
comes from the README's first line and the NRO from launcher/, so this cannot
package a stale one by accident if the build ran first.

  python3 tools/package.py [out.zip]
"""
import os
import re
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NRO = os.path.join(ROOT, "launcher", "nova2_nx.nro")
README = os.path.join(ROOT, "dist", "README.txt")
CONFIG = os.path.join(ROOT, "config.ini")
CHECKER = os.path.join(ROOT, "tools", "check_data.py")
GUIDE = os.path.join(ROOT, "docs", "FIRST_TEST.md")


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "dist", "nova2_nx_sd.zip")
    for p in (NRO, README):
        if not os.path.exists(p):
            sys.exit(f"missing {p} -- run ./build.sh and ./launcher/build.sh first")

    with open(README, encoding="utf-8") as f:
        first = f.readline().strip()
        rest = f.read()
    m = re.search(r"([0-9]+\.[0-9]+\.[0-9]+)", first + rest[:200])
    version = m.group(1) if m else "unknown"

    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.write(NRO, "switch/nova2_nx/nova2_nx.nro")
        # the annotated settings file: the game writes one on first run, but
        # shipping it means the recommended values are visible before that.
        z.write(CONFIG, "switch/nova2_nx/config.ini")
        z.write(README, "switch/nova2_nx/README.txt")
        if os.path.exists(CHECKER):
            z.write(CHECKER, "switch/nova2_nx/check_data.py")
        if os.path.exists(GUIDE):
            z.write(GUIDE, "docs/FIRST_TEST.txt")

    size = os.path.getsize(out)
    print(f"{out}: {version}, {size / 1048576:.2f} MB, "
          f"{len(zipfile.ZipFile(out).namelist())} files")


if __name__ == "__main__":
    main()

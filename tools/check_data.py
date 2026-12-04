#!/usr/bin/env python3
"""check_data.py -- verify a N.O.V.A. 2 HD data folder for nova2_nx.

The engine reads its archives straight from
  <SD>/switch/nova2_nx/gameloft/games/GloftN2HP/
by the absolute names compiled into libnova2.so, which the runtime maps into
the game folder. This checks that the folder has the archives the engine opens
unconditionally and that each one really is a Gameloft GLA container (the
format is documented in docs/analysis/GLA_FORMAT.md).

  python3 tools/check_data.py <the GloftN2HP folder>
  python3 tools/check_data.py            (the default SD-card layout)

Exit status 0 when everything needed is present and well formed, 1 otherwise.
"""
import os
import struct
import sys

# The archives Application::Init opens unconditionally (the order is the one
# libnova2.so's own string table has them in), then the ones a level needs.
REQUIRED = ["sprites.gla", "strings.gla", "effects.gla", "menus.gla", "levels.gla"]
LEVELS = ["location_001_DesertPlanet.gla", "location_002_Jungle.gla",
          "location_003_winter.gla", "location_004_ship.gla",
          "location_005_SpaceCity.gla", "location_sandbox.gla"]
MORE = ["actors.gla", "weapons.gla", "particlesystems.gla",
        "sounds_hi.glza"]  # the engine opens it for its audio (0x69ca28 in the .so)

DEFAULT_DIR = r"sdmc:/switch/nova2_nx/gameloft/games/GloftN2HP"

# Files the engine asks for BY NAME, outside the archives. The first hardware
# run that reached the menus showed it failing on these:
#   [io] fopen /sdcard/gameloft/games/GloftN2HP/gameloft.tga rb -> MISSING
#   Texture not found gameloft.tga / menu_font_big.tga / menu_font_medium.tga /
#                     menu_font_sm.tga / 2D_menu_elements.tga / jungle01.tga ...
#   Can not load font interface.bsprite
# and then crashing, because the menu's font module is the NULL that
# CMenuSprite::GetHyperFrameFromFModule dereferences. A data set that has only
# the 14 archives is missing them; a complete OBB copy has them next to the
# archives. They are not fatal at boot, so this only warns.
LOOSE = ["interface.bsprite", "menu_font_big.bsprite", "menu_font_medium.bsprite",
         "menu_font_sm.bsprite", "menu_font_big.tga", "menu_font_medium.tga",
         "menu_font_sm.tga", "hud3d.bsprite", "gameloft.tga", "2D_menu_elements.tga"]


def gla_header(path):
    """(h0, data_start, table_end, count) of a GLA container, or None."""
    try:
        with open(path, "rb") as f:
            head = f.read(16)
    except OSError:
        return None
    if len(head) < 16:
        return None
    h0, data_start, table_end, count = struct.unpack(">4I", head)
    if 16 + 16 * count != table_end:
        return None
    size = os.path.getsize(path)
    if data_start + 0 > size or (count and data_start < table_end):
        return None
    return h0, data_start, table_end, count


def check(dirpath, required_only=False):
    names = REQUIRED if required_only else REQUIRED + MORE + LEVELS
    ok = True
    total = 0
    for name in names:
        path = os.path.join(dirpath, name)
        if not os.path.isfile(path):
            print("  MISSING  %-32s" % name)
            ok = False
            continue
        hdr = gla_header(path) if name.endswith(".gla") else (True,)
        size = os.path.getsize(path)
        total += size
        if hdr is None:
            print("  BAD      %-32s %10d bytes (not a GLA container -- truncated?)" % (name, size))
            ok = False
        elif name.endswith(".glza"):
            # a different container (its header begins "QL\x04\x05"; see
            # docs/analysis/GLA_FORMAT.md), so only its presence is checked
            print("  ok       %-32s %10d bytes (.glza sound archive)" % (name, size))
        else:
            print("  ok       %-32s %10d bytes, %4d entries" % (name, size, hdr[3]))
    return ok, total


def main():
    d = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_DIR
    print("data folder: %s" % d)
    if not os.path.isdir(d):
        print("  not a folder")
        return 1
    ok, total = check(d)
    missing = [n for n in LOOSE if not os.path.isfile(os.path.join(d, n))]
    if missing:
        print()
        print("  loose files the engine opens by name, not in this folder:")
        for n in missing:
            print("    %-28s" % n)
        print("  The engine runs without them until it reaches the menus, where it")
        print("  asks for the fonts; a complete OBB copy carries them beside the")
        print("  .gla archives. With them missing the menu's font module is NULL and")
        print("  CMenuSprite::GetHyperFrameFromFModule crashes on it.")
    if ok:
        print("\nOK: %.1f MiB of game data; every .gla parses as a GLA container." % (total / 1048576.0))
        return 0
    print("\nThe engine cannot start with what is here.\n"
          "Unpack the game's OBB/data copy into\n"
          "  <SD>/switch/nova2_nx/gameloft/games/GloftN2HP/\n"
          "so that the .gla files sit directly in it.")
    return 1


if __name__ == "__main__":
    sys.exit(main())

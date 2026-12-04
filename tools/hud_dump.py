#!/usr/bin/env python3
"""hud_dump.py -- the HUD control positions the port's touch mapping uses.

    python3 tools/hud_dump.py [data/menus/HUDs/HUD1.array ...]

The HUD layouts are Gameloft's own serialized arrays: a sequence of control
records, each one a 32-bit length-prefixed name followed by int32 fields. For
the button-like controls the record ends with the control's position in the
1024x600 design space:

    crouch            1 3 1 1 0 -1 -1 21 0 -1 -1 0 1  33 572 0
    iron_sight        1 26 1 1 0 -1 -1 47 0 -1 -1 0 1 990 566 0

so (x, y) = fields[13], fields[14] for a record of 16 fields. That is how
source/mc2_input.c's k_touch_buttons[] was filled in; this tool re-derives it
so the table can be checked against the data at any time, and against the
other HUD variants (a mission may use HUD2 or HUD3).

MIT.
"""
import struct
import sys
import os

DESIGN_W, DESIGN_H = 1024, 600

# The controls the port maps, with what they do.
WANTED = [
    "Fire", "fire", "iron_sight", "crouch", "Weapon0", "Weapon1",
    "GrenadeThrowback", "grenadeThrow", "skip_hints", "MeleeBack",
    "ExitTurret", "airstrike_selector", "show_mp_stats",
    "Thumbstick_move", "Thumbstick_move_base", "Thumbstick_move_tip",
    "Thumbstick_camera", "Thumbstick_camera_base", "move_dead_zone",
]


def records(data):
    """Every length-prefixed printable name with the int32s that follow it."""
    out = []
    i = 0
    n = len(data)
    while i + 8 < n:
        ln = struct.unpack_from("<I", data, i)[0]
        if 3 <= ln <= 40 and i + 4 + ln + 64 <= n:
            name = data[i + 4:i + 4 + ln]
            if all(0x20 <= c <= 0x7E for c in name):
                vals = list(struct.unpack_from("<16i", data, i + 4 + ln))
                out.append((name.decode("ascii"), vals))
                i += 4 + ln
                continue
        i += 1
    return out


def plausible(vals):
    """The tail of a button record: x in [0, W] and y in [0, H]."""
    x, y = vals[13], vals[14]
    return 0 <= x <= DESIGN_W and 0 <= y <= DESIGN_H and (x or y)


def main():
    files = sys.argv[1:] or ["gameloft/games/GloftBPHP/data/menus/HUDs/HUD1.array"]
    for path in files:
        if not os.path.exists(path):
            print(f"{path}: not found")
            continue
        data = open(path, "rb").read()
        print(f"== {os.path.basename(path)} ({len(data)} bytes) ==")
        seen = set()
        for name, vals in records(data):
            if name not in WANTED or (name, tuple(vals)) in seen:
                continue
            seen.add((name, tuple(vals)))
            mark = "  " if plausible(vals) else "??"
            print(f"  {mark} {name[-26:]:<26} {vals[13]},{vals[14]}   ({' '.join(map(str, vals))})")
        print()


if __name__ == "__main__":
    main()

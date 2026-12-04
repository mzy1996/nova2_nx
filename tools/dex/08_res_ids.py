#!/usr/bin/env python3
"""Resolve resource IDs referenced as immediates by classes.dex against
resources.arsc (names + string values), so the report can name them.

Run:  C:\\...\\python.exe 08_res_ids.py
"""
import logging
import sys

logging.disable(logging.CRITICAL)

# Windows consoles default to a legacy code page (GBK/cp1252); DEX string
# literals contain CJK/Korean text, so force UTF-8 on stdout.
try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
except Exception:
    pass

from androguard.core.axml import ARSCParser  # noqa: E402

ARSC = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx\work\apk\resources.arsc"

SEEN = [
    (0x7F030000, "GameInstaller: progress/check layout"),
    (0x7F030018, "GameInstaller.onCreate setContentView"),
    (0x7F03001A, "MyVideoView.onCreate setContentView"),
    (0x7F080005, "GameInstaller android:theme"),
    (0x7F080006, "SplashActivity android:theme"),
    (0x7F070156, "meta-data game_display_name"),
    (0x7F070158, "application label + GLGame/GameInstaller label"),
    (0x7F070159, "meta-data xperiaplayoptimized_content"),
    (0x7F020026, "application icon"),
    (0x7F020027, "meta-data game_icon"),
]


def main():
    with open(ARSC, "rb") as fh:
        a = ARSCParser(fh.read())
    for rid, why in SEEN:
        name = a.get_resource_xml_name(rid)
        val = ""
        try:
            v = a.get_string_res(rid)
            if v:
                val = "  value=%r" % (v,)
        except Exception:
            pass
        print("0x%08X  %-70s %s%s" % (rid, name, why, val))
    return 0


if __name__ == "__main__":
    sys.exit(main())

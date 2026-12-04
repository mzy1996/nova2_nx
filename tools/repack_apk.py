#!/usr/bin/env python3
"""repack_apk.py -- wrap a bare libsandstorm2.so in an APK the port accepts.

The runtime finds the game's APK by what is inside it: an APK that carries
lib/armeabi-v7a/libsandstorm2.so, plus a binary AndroidManifest.xml it can
read the package out of. That is useful when the only file you have is the
engine library itself -- a 1.2.7 build, or a library pulled off an old phone.

The manifest and the resource table are copied from an APK you already have
(the port only reads the package name and the version out of them), so this
does not fabricate any game content: the library you pass is the library that
ends up inside.

  python3 tools/repack_apk.py <libsandstorm2.so> <donor.apk> <out.apk>

Then drop <out.apk> in the port's folder like any other APK.
"""
import sys
import zipfile

MANIFEST = "AndroidManifest.xml"
ARSC = "resources.arsc"
LIB_ENTRY = "lib/armeabi-v7a/libsandstorm2.so"


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    lib_path, donor_path, out_path = sys.argv[1:4]

    with open(lib_path, "rb") as f:
        lib = f.read()
    if lib[:4] != b"\x7fELF" or lib[4:6] != b"\x01\x01":
        sys.exit(f"{lib_path}: not a 32-bit little-endian ELF")
    machine = int.from_bytes(lib[18:20], "little")
    if machine != 40:
        sys.exit(f"{lib_path}: not ARM (e_machine {machine})")

    with zipfile.ZipFile(donor_path) as donor:
        try:
            manifest = donor.read(MANIFEST)
        except KeyError:
            sys.exit(f"{donor_path}: no {MANIFEST}")
        try:
            arsc = donor.read(ARSC)
        except KeyError:
            arsc = None

    if manifest[:2] != b"\x03\x00":
        sys.exit(f"{donor_path}: {MANIFEST} is not binary XML")

    with zipfile.ZipFile(out_path, "w", zipfile.ZIP_DEFLATED) as out:
        out.writestr(MANIFEST, manifest)
        if arsc:
            out.writestr(ARSC, arsc)
        out.writestr("classes.dex", b"dex\n035\x00" + b"\x00" * 104)
        out.writestr(LIB_ENTRY, lib)

    print(f"{out_path}: {LIB_ENTRY} from {lib_path} ({len(lib)} bytes), "
          f"manifest from {donor_path}")


if __name__ == "__main__":
    main()

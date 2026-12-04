#!/usr/bin/env python3
"""check_npdm.py -- validate the 32-bit program the way the launcher installs it.

The launcher (runtime/source/dcr_exefs.h) takes the NSP, finds `main` and
`main.npdm` in it, checks that main.npdm is a 32-bit META with a well-formed
ACI0/ACID, then rewrites the program id to the forwarder's title id and writes
/atmosphere/contents/<tid>/exefs.nsp. If any of that does not hold, the icon
starts nothing at all -- no log, no screen. So this checks it here instead:

  python3 tools/check_npdm.py mc2bp_nx.nsp [expected-program-id]

Exit 0 when the NSP would be installed and retargeted.
"""
import struct
import sys

MAX_ACID_CHECK = 0x220


def pfs0(nsp):
    if nsp[:4] != b"PFS0":
        sys.exit("not a PFS0")
    n, strsz = struct.unpack_from("<II", nsp, 4)
    table = 0x10
    strtab = table + 24 * n
    data0 = strtab + strsz
    files = {}
    for i in range(n):
        off, sz, no = struct.unpack_from("<QQI", nsp, table + 24 * i)
        end = nsp.index(b"\0", strtab + no)
        name = nsp[strtab + no:end].decode()
        files[name] = nsp[data0 + off:data0 + off + sz]
    return files


def npdm_info(npdm):
    if len(npdm) < 0x80 or npdm[:4] != b"META":
        return None
    aci0, = struct.unpack_from("<I", npdm, 0x70)
    acid, = struct.unpack_from("<I", npdm, 0x78)
    if aci0 + 0x18 > len(npdm) or acid + MAX_ACID_CHECK > len(npdm):
        return None
    if npdm[aci0:aci0 + 4] != b"ACI0" or npdm[acid + 0x200:acid + 0x204] != b"ACID":
        return None
    pid, = struct.unpack_from("<Q", npdm, aci0 + 0x10)
    return {"pid": pid, "is64": npdm[0xC] & 1, "aci0": aci0, "acid": acid}


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    nsp = open(sys.argv[1], "rb").read()
    files = pfs0(nsp)
    print(f"{sys.argv[1]}: {len(files)} files: {', '.join(files)}")

    for want in ("main", "main.npdm"):
        if want not in files:
            sys.exit(f"missing {want} -- the launcher would refuse this NSP")
    main_nso = files["main"]
    if main_nso[:4] != b"NSO0":
        sys.exit("main is not an NSO")
    print(f"  main: NSO0, {len(main_nso)} bytes")

    info = npdm_info(files["main.npdm"])
    if not info:
        sys.exit("main.npdm is not the META/ACI0/ACID layout the launcher needs")
    print(f"  main.npdm: program id 0x{info['pid']:016X}, is_64_bit={info['is64']}")
    if info["is64"]:
        sys.exit("main.npdm says 64-bit: the launcher installs only the 32-bit program")
    if len(sys.argv) > 2:
        want = int(sys.argv[2], 0)
        if info["pid"] != want:
            sys.exit(f"program id 0x{info['pid']:016X} != expected 0x{want:016X}")

    # Retargeting: the launcher rewrites ACI0+0x10 and ACID+0x210/0x218.
    acid = info["acid"]
    rmin, rmax = struct.unpack_from("<QQ", files["main.npdm"], acid + 0x210)
    print(f"  ACID range: 0x{rmin:016X}..0x{rmax:016X} (rewritten to the forwarder's id)")
    print("OK: installable, 32-bit, retargetable")


if __name__ == "__main__":
    main()

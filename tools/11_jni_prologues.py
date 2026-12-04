#!/usr/bin/env python3
"""Disassemble the prologue of every Java_* export in libnova2.so to infer the
JNI argument count and what each does first."""
import os, re, subprocess, sys

ROOT = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx"
SO = os.path.join(ROOT, "work", "apk", "lib", "armeabi-v7a", "libnova2.so")
NM = r"C:\devkitPro\devkitARM\bin\arm-none-eabi-nm.exe"
OD = r"C:\devkitPro\devkitARM\bin\arm-none-eabi-objdump.exe"

syms = []
for line in subprocess.run([NM, "-D", "--defined-only", SO], capture_output=True, text=True).stdout.splitlines():
    p = line.split()
    if len(p) == 3 and p[2].startswith("Java_"):
        syms.append((int(p[0], 16), p[1], p[2]))

syms.sort()
targets = [s for s in syms if any(k in s[2] for k in (
    "GLGame_nativeInit", "GameRenderer_nativeInit", "GameRenderer_nativeRender",
    "GameRenderer_nativeResize", "GameRenderer_nativeDestroy", "GameGLSurfaceView_native",
    "GLMediaPlayer_nativeInit", "GLResLoader_nativeInit", "GLUtils_Device_nativeInit",
    "Musicplayer_nativeInitplayer", "GameInstaller_initNative", "GameInstaller_nativeStart",
    "GameInstaller_getPublicKey", "GameInstaller_nativeGetDevID", "GDRMPolicy_initNativeAP",
    "GLGame_nativeTouch", "GLGame_nativeSetOnKey"))]

for i, (addr, kind, name) in enumerate(targets):
    end = targets[i + 1][0] if i + 1 < len(targets) else addr + 0x200
    # only the first 0x60 bytes are enough for the prologue
    out = subprocess.run([OD, "-d", "--start-address=%d" % addr,
                          "--stop-address=%d" % min(end, addr + 0x60), SO],
                         capture_output=True, text=True).stdout
    print("=" * 78)
    print("%08x %s" % (addr, name))
    for line in out.splitlines():
        m = re.match(r"\s*([0-9a-f]+):\s+([0-9a-f]{8})\s+(.*)", line)
        if m:
            print("   %s  %s" % (m.group(1), m.group(2 + 1).strip()))

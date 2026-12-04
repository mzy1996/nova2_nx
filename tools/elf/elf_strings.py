#!/usr/bin/env python3
"""elf_strings.py -- section 5: the interesting string constants.

Scans the mapped (non-NOBITS) bytes of each library for printable ASCII runs and
reports them with BOTH the file offset and the virtual address, grouped by
category: data paths, file extensions, getprop / System.getProperty keys,
EGL/GL config attributes, log tags, URLs, third-party library banners and the
engine's own component names.

Also writes the complete string dump next to the report:
  docs/analysis/strings_<lib>.txt   (offset  vaddr  section  text)

  C:\\Users\\Administrator\\AppData\\Local\\Programs\\Python\\Python313\\python.exe elf_strings.py
"""
import os
import re
import sys

from elf_common import DOCS, LIBS, open_elf, section_of, off_to_vaddr

MINLEN = 4

CATS = [
    ("data paths", re.compile(
        r"(/sdcard|/storage|/mnt/|/data/data|/data/|/system/|/obb|/Android/|"
        r"gameloft|Gloft|/dcim|/cache|/files/|/shared_prefs)", re.I)),
    ("file extensions", re.compile(
        r"\.(gla|glza|glz|bar|pn|mp4|ogg|wav|mp3|aac|atc|pvr|pkm|ktx|dds|"
        r"tga|png|jpg|jpeg|bmp|zip|dat|pak|lua|txt|xml|cfg|ini|json|so|apk|"
        r"obb|ttf|fnt|bsp|smf|mid|m4a|amr|h264|3gp|flv|webm|mask|scn|ent)$", re.I)),
    ("android property keys", re.compile(
        r"^(ro\.|persist\.|gsm\.|net\.|dalvik\.|debug\.|wifi\.|sys\.|dev\.|"
        r"service\.|init\.|hw\.|media\.|log\.|vendor\.)[\w.\-]+$")),
    ("java properties", re.compile(
        r"^(java\.|os\.|user\.|file\.|line\.|path\.|sdk\.|android\.)[\w.\-]+$")),
    ("EGL / GL config", re.compile(
        r"^(EGL_|GL_|GLES|egl|gl)[A-Za-z0-9_]{2,}$")),
    ("urls / hosts", re.compile(
        r"^(https?://|www\.)|\.(com|net|org|fr|de|it|es)/?$")),
    ("log tags (short, no space, mixed case or caps)", re.compile(
        r"^[A-Za-z][A-Za-z0-9_.\-]{1,15}$")),
]


def extract(data, elf):
    """[(off, vaddr, section, text)] for every printable run >= MINLEN."""
    out = []
    n = len(data)
    i = 0
    isp = lambda b: 32 <= b < 127 or b == 9
    while i < n:
        if not isp(data[i]):
            i += 1
            continue
        j = i
        while j < n and isp(data[j]):
            j += 1
        if j - i >= MINLEN:
            v, _ = off_to_vaddr(elf, i)
            out.append((i, v if v is not None else 0, section_of(elf, i),
                        data[i:j].decode("latin-1")))
        i = j
    return out


def report(name, elf, data):
    strs = extract(data, elf)
    print("strings >= %d chars: %d" % (MINLEN, len(strs)))
    tag = name.replace(".so", "")
    outdir = DOCS
    os.makedirs(outdir, exist_ok=True)
    dump = os.path.join(outdir, "strings_%s.txt" % tag)
    with open(dump, "w", encoding="utf-8") as f:
        f.write("# %s: %d strings >= %d chars\n" % (name, len(strs), MINLEN))
        f.write("# file_off  vaddr     section          text\n")
        for off, va, sec, s in strs:
            f.write("%08x  %08x  %-16s %s\n" % (off, va, sec, s))
    print("wrote %s" % os.path.relpath(dump))

    # ---- category report -------------------------------------------------
    for label, rx in CATS:
        hits = [t for t in strs if rx.search(t[3])]
        # de-dup by text, keep the lowest offset
        seen = {}
        for off, va, sec, s in hits:
            seen.setdefault(s, (off, va, sec))
        print("\n-- %s (%d unique) --" % (label, len(seen)))
        for s in sorted(seen, key=lambda x: (len(x), x))[:80]:
            off, va, sec = seen[s]
            print("   %08x %08x %-14s %s" % (off, va, sec, s))

    # ---- targeted greps the port cares about -----------------------------
    TARGETS = [
        ("libnova2 / module names", r"libnova2|libStorm|GLOFT|libGLES|libEGL"),
        ("engine identity", r"Irrlicht|irrlicht|glitch|GLITCH|IrrXML|"
                            r"Lua|LUA|lua_|zlib|libpng|png_|jpeg|JPEG|Ogg|ogg|"
                            r"vorbis|Vorbis|boost|Boost|FMOD|fmod|OpenSL|"
                            r"OpenAL|libmad|ffmpeg|FFmpeg|h264|H264|"
                            r"FreeType|freetype|tinyxml|TinyXML|expat|"
                            r"Mesa|mesa|glsl|GLSL|ANGLE|Squish|squish|"
                            r"PVR|ETC1|ATC|Astc|astc"),
        ("audio", r"sound|Sound|audio|Audio|music|Music|mixer|Mixer|"
                  r"SLDataLocator|SLObjectItf|SLInterfaceID|opensl|"
                  r"AudioTrack|OpenSLES|AMediaCodec|sampleRate|channels"),
        ("video / media", r"mp4|MP4|H264|h264|avc|AVC|Video|video|"
                          r"MediaPlayer|MediaCodec|surface|Surface"),
        ("threading / sync", r"pthread|Thread|thread|Mutex|mutex|Semaphore|"
                             r"semaphore|atomic|Atomic"),
        ("storage / config",  r"\.cfg|\.ini|\.xml|config|Config|setting|Setting|"
                              r"properties|Preferences|save|Save|profile"),
        ("shader", r"gl_FragColor|gl_Position|attribute |uniform |varying |"
                   r"precision |#version|#define|void main|mediump|highp|lowp"),
        ("EGL attributes", r"EGL_|eglChooseConfig|eglCreateWindowSurface|"
                           r"eglSwapBuffers|eglGetDisplay"),
    ]
    for label, rx in TARGETS:
        rx = re.compile(rx)
        hits = {}
        for off, va, sec, s in strs:
            if rx.search(s):
                hits.setdefault(s, (off, va, sec))
        print("\n== %s: %d unique ==" % (label, len(hits)))
        for s in sorted(hits, key=lambda x: (len(x), x))[:120]:
            off, va, sec = hits[s]
            print("   %08x %08x %-14s %s" % (off, va, sec, s))
    return strs


def main():
    for nm in LIBS:
        img, path = open_elf(nm)
        print("=" * 78)
        print(nm)
        print("=" * 78)
        report(nm, img.elf, img.data)
        print()
    return 0


if __name__ == "__main__":
    sys.exit(main())

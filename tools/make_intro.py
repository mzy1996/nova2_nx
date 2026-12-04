#!/usr/bin/env python3
"""make_intro.py -- turn the game's intro video into the port's intro file.

    python3 tools/make_intro.py <intro.mp4> [intro.mjpeg] [--crop WxH+X+Y]
                                [--width N --height N] [--fps N] [--quality N]

A transfer that is letterboxed inside a 4:3 frame (the usual shape of a 2011
Gameloft trailer) should be cropped to its picture area first, or the player
will letterbox the bars too: --crop 1024:576:0:96 takes the 16:9 picture out of
a 1024x768 frame. The width/height written into the header are read back from
the JPEGs that were actually produced, so this cannot go out of step.

The engine has no video decoder of its own: on Android the intro was played by
the platform's MediaPlayer, and the PS Vita port used sceAvPlayer. This port
carries a small player instead (source/mc2_intro.c), and it reads one simple
file rather than MP4 + a video codec:

    "MJPG"  u32 version  u32 count  u32 width  u32 height
    u32 fps_num  u32 fps_den  u32 audio_offset  u32 audio_bytes
    count x (u32 offset, u32 size)          -- into the data section
    count x JPEG frame

so all that is needed on the console is a JPEG decoder (stb_image) and a
textured quad. The file is built here, from the copy of the video the player
already owns; nothing is redistributed.

MIT.
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile

def jpeg_size(b):
    """(width, height) from a JPEG's SOF marker."""
    i = 2
    while i + 9 < len(b):
        if b[i] != 0xFF:
            i += 1
            continue
        m = b[i + 1]
        if m in (0xC0, 0xC1, 0xC2, 0xC3, 0xC5, 0xC6, 0xC7, 0xC9, 0xCA, 0xCB,
                 0xCD, 0xCE, 0xCF):
            h = (b[i + 5] << 8) | b[i + 6]
            w = (b[i + 7] << 8) | b[i + 8]
            return w, h
        if m in (0xD8, 0xD9) or 0xD0 <= m <= 0xD7:
            i += 2
            continue
        seg = (b[i + 2] << 8) | b[i + 3]
        i += 2 + seg
    return None


MAGIC = b"MJPG"
VERSION = 2
DEFAULT_W, DEFAULT_H = 854, 480     # the intro video's own size
DEFAULT_FPS = 24                    # ... and its rate


def find_ffmpeg(path):
    if path:
        return path
    for name in ("ffmpeg.exe", "ffmpeg"):
        p = shutil.which(name)
        if p:
            return p
    for guess in (r"J:\ffmpeg\bin\ffmpeg.exe", r"J:\ffmpeg\ffmpeg.exe",
                  r"C:\ffmpeg\bin\ffmpeg.exe", "/usr/bin/ffmpeg"):
        if os.path.exists(guess):
            return guess
    sys.exit("make_intro.py: no ffmpeg found; pass --ffmpeg PATH")


def probe_streams(ffmpeg, path, want_w, want_h, want_fps):
    """(width, height, fps_num, fps_den): what the source really is."""
    d, base = os.path.split(ffmpeg)
    probe = os.path.join(d, base.replace("ffmpeg", "ffprobe"))
    if not os.path.exists(probe):
        probe = os.path.join(d, base.replace(".exe", "")).replace("ffmpeg", "ffprobe")
    if not os.path.exists(probe):
        probe = None
    w, h, num, den = want_w or DEFAULT_W, want_h or DEFAULT_H, want_fps or DEFAULT_FPS, 1
    if probe and not (want_w and want_h and want_fps):
        try:
            out = subprocess.check_output(
                [probe, "-v", "error", "-select_streams", "v:0", "-show_entries",
                 "stream=width,height,r_frame_rate", "-of", "csv=p=0", path],
                text=True).strip().splitlines()[0].split(",")
            if not (want_w and want_h):
                w, h = int(out[0]), int(out[1])
            if not want_fps and len(out) > 2 and "/" in out[2]:
                a, b = out[2].split("/")
                if int(b):
                    num, den = int(a), int(b)
        except Exception as e:
            print(f"warning: could not probe {path}: {e}")
    return w, h, num, den


def build_vf(w, h, fps, crop=None):
    """Only what was asked for: the player letterboxes any size, and forcing
    a frame-rate conversion would only make the motion worse."""
    parts = []
    if crop:
        parts.append(f"crop={crop}")
    if w and h:
        parts.append(f"scale={w}:{h}")
    if fps:
        parts.append(f"fps={fps}")
    return ",".join(parts) if parts else "null"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("source", help="the game intro video (logo.mp4 / intro.mp4)")
    ap.add_argument("output", nargs="?", default="logo.mjpeg")
    ap.add_argument("--ffmpeg")
    ap.add_argument("--width", type=int, default=0,
                    help="0 keeps the source size; the player letterboxes any aspect")
    ap.add_argument("--height", type=int, default=0)
    ap.add_argument("--fps", type=int, default=0,
                    help="0 keeps the source rate")
    ap.add_argument("--crop", default=None,
                    help="ffmpeg crop spec WxH+X+Y, e.g. 1024:576:0:96 to take a 16:9 "
                         "picture out of a letterboxed 4:3 transfer")
    ap.add_argument("--quality", type=int, default=5,
                    help="ffmpeg -q:v, 2 (best) .. 31 (worst)")
    args = ap.parse_args()

    ffmpeg = find_ffmpeg(args.ffmpeg)
    if not os.path.exists(args.source):
        sys.exit(f"make_intro.py: {args.source} not found")

    frames = []
    with tempfile.TemporaryDirectory() as tmp:
        print(f"decoding {args.source} with {ffmpeg}")
        cmd = [ffmpeg, "-v", "error", "-i", args.source,
               "-vf", build_vf(args.width, args.height, args.fps, args.crop),
               "-q:v", str(args.quality), "-an",
               os.path.join(tmp, "f%05d.jpg")]
        subprocess.run(cmd, check=True)
        names = sorted(os.listdir(tmp))
        print(f"{len(names)} frames at {args.width}x{args.height}, {args.fps} fps")
        for n in names:
            with open(os.path.join(tmp, n), "rb") as f:
                frames.append(f.read())
        audio_raw = os.path.join(tmp, "audio.raw")
        subprocess.run([ffmpeg, "-v", "error", "-i", args.source, "-vn",
                        "-ac", "2", "-ar", "48000", "-f", "s16le", audio_raw],
                       check=True)
        with open(audio_raw, "rb") as f:
            audio = f.read()

    w_src, h_src, fps_num, fps_den = probe_streams(ffmpeg, args.source,
                                                   args.width, args.height, args.fps)
    if not frames:
        sys.exit("make_intro.py: ffmpeg produced no frames")
    real = jpeg_size(frames[0])
    if real:
        if (real[0], real[1]) != (w_src, h_src):
            print(f"note: frames are really {real[0]}x{real[1]}, header says {w_src}x{h_src}"
                  f" -- using the frames")
        w_src, h_src = real
        bad = sum(1 for f in frames if jpeg_size(f) and jpeg_size(f) != real)
        if bad:
            sys.exit(f"make_intro.py: {bad} frames are not {real[0]}x{real[1]}; "
                     f"the player needs one size")

    # audio follows the frames, as raw s16le stereo at 48 kHz
    header_size = 4 + 8 * 4
    audio_offset = header_size + 8 * len(frames) + sum(len(f) for f in frames)
    header = struct.pack("<4s8I", MAGIC, VERSION, len(frames), w_src,
                         h_src, fps_num, fps_den, audio_offset, len(audio))
    index_size = 8 * len(frames)
    offset = len(header) + index_size
    index = bytearray()
    for f in frames:
        index += struct.pack("<II", offset, len(f))
        offset += len(f)

    with open(args.output, "wb") as f:
        f.write(header)
        f.write(index)
        for fr in frames:
            f.write(fr)
        f.write(audio)

    size = os.path.getsize(args.output)
    print(f"{args.output}: {len(frames)} frames, {size / 1048576.0:.1f} MB, "
          f"{w_src}x{h_src} at {fps_num / fps_den:.2f} fps, "
          f"audio {len(audio) / 1048576.0:.1f} MB")

if __name__ == "__main__":
    main()

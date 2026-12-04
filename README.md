# N.O.V.A. 2 HD — Nintendo Switch

**[中文](README.zh-CN.md) | English**

An unofficial port of Gameloft's *N.O.V.A. 2: Near Orbit Vanguard Alliance HD*
(Android **armeabi-v7a**, `com.gameloft.android.GAND.GloftN2HP`) to the
Nintendo Switch, running **the game's own 32-bit engine** — no emulator and no
Java VM.

```
64-bit launcher NRO  ──installs──▶  32-bit game program (ExeFS override)
      (libnx)                         libnx32 + Mesa 32-bit (nouveau)
```

`libnova2.so` runs as an **AArch32 process** on the console's own 32-bit
execution support, with libnx32 underneath and Mesa 20.1's nouveau driver for
graphics. The Java layer the engine expects is answered in C (`JNI` by name),
which is what makes its audio, resource loading and device queries work.

## Status

| | |
|---|---|
| 32-bit game program (NSO + NPDM + NSP) | **builds**; `tools/check_nso.py` and `tools/check_npdm.py` pass |
| 64-bit launcher NRO (carries the NSP in romfs) | **builds** |
| Import binding (213 imports, 95 GL entry points) | 213/213 bound, 0 missing |
| Boot sequence | reconstructed from `classes.dex` (`GameRenderer.onSurfaceCreated`) |
| Data format (`.gla`) | reversed and verified against all 14 archives, 618 MiB |
| **Run on hardware** | **not verified** — this tree has only been built and statically checked |

To be plain about it: the code is written, it compiles, and both artifacts pass
their checks, but **nothing here has been run on a console yet**.
`docs/FIRST_TEST.md` is the item-by-item triage for that first run and
`docs/PORT_STATUS.md` is the honest per-piece state, known unknowns included.

## What you need

* Your own N.O.V.A. 2 HD APK whose `lib/armeabi-v7a/libnova2.so` is **7530708
  bytes** (the HD release this port was developed against). Another build of
  the same engine usually boots too, and says so in `debug.log`.
* The game's data: 14 `.gla` archives, 618 MiB (the OBB contents).
* A Switch with Atmosphère (32-bit homebrew support) and a launcher that can
  install a forwarder for an NRO (sphaira or equivalent).

**Nothing of the game is in this repository.**

## SD card layout

```
sdmc:/switch/nova2_nx/
├── nova2_nx.nro                     ← the launcher (this repository's artifact)
├── your-nova-2.apk                  ← any file name
└── gameloft/games/GloftN2HP/        ← the data, files directly in here
    ├── actors.gla  effects.gla  levels.gla  menus.gla  strings.gla
    ├── sprites.gla  weapons.gla  particlesystems.gla
    └── location_001_DesertPlanet.gla … location_sandbox.gla
```

Verify the data before copying it:

```sh
python3 tools/check_data.py <your GloftN2HP folder>
```

## Building

Requires devkitPro (devkitA64 + devkitARM), MSYS2, libnx32 at
`$(DEVKITPRO)/libnx32`, and 32-bit Mesa in `portlibs32/`.

```sh
./build.sh              # the 32-bit game program → build/nova2_nx.nsp (+ checks)
./launcher/build.sh     # the 64-bit launcher    → launcher/nova2_nx.nro
./package.sh            # both, plus dist/nova2_nx_sd_v<version>.zip
```

`build.sh` ends with `tools/check_nso.py` and `tools/check_npdm.py`: wrong
segment addresses or hashes, or an NPDM that is not 32-bit and retargetable,
fails the build here — those are exactly what a console rejects silently.

## Controls

| Switch | Action |
|---|---|
| **ZR** | fire (hold) |
| **ZL** | aim down the sights (a tap) |
| **B** | crouch (hold) |
| **A** | melee |
| **Y** | reload |
| **R** | grenade |
| **L** | switch weapon |
| **X** | context action (the interaction prompt) |
| **+** | pause |
| **−** | Android MENU key |
| **D-pad** | Android key codes |
| **Left stick** | move |
| **Right stick** | look |
| **Touch screen** | menus and on-screen buttons (handheld), passed straight through |
| **R + L + −** | save a frame as `capture-NNN.bmp` |

The controller buttons are sent **as fingers on the game's own on-screen
controls**. N.O.V.A. 2's HUD has not been measured on hardware yet, so the
coordinates in `buttons.txt` are placeholders carried over from the same
engine's conventions: uncomment a line and set `NAME x y` (854×480 design
space) to where the game actually draws. The file is written, every line
commented out, on the first start.

## Intro movie

The engine has no video decoder: on Android the intro ran in a separate
activity (`MyVideoView` playing `GLVideo.mp4`). The port carries its own player
(same design as MC2BP_NX's: one GLES 2 shader, one quad, stb_image for the JPEG
decode), and it reads a file you build from your own copy of the video:

```sh
python3 tools/make_intro.py Intro.mp4 intro.mjpeg --quality 4
# copy intro.mjpeg to sdmc:/switch/nova2_nx/
```

The video is used **exactly as it is**: its own resolution (1024x768 for the
2011 trailer) and no cropping. That transfer is a 16:9 picture letterboxed
inside a 4:3 frame, so the bars are part of the picture; the player letterboxes
that 4:3 frame inside the 16:9 window, which is what a faithful presentation
looks like. `make_intro.py` reads the real frame size back out of the JPEGs it
produced, so the header cannot disagree with the frames, and it only rescales
or crops if you ask it to (`--width/--height/--crop`).

Any button or a touch skips the movie; without the file the game simply starts.

The 92-second trailer comes out at ~130 MB (2770 frames, 1024x768, 30 fps) plus
a 17 MB soundtrack.

## `config.ini`

```ini
[display]
resolution  = auto      ; 1080 docked / 720 handheld
frame_rate  = 60        ; 60 or 30
language    = en        ; en fr de es it jp pt zh
render_size = auto      ; or 1280x720 / 854x480 / 800x480 / 960x640

[controls]
look_speed  = 1.0
invert_y    = false
touch_screen = true

[debug]
gl_log      = false     ; very verbose GL diagnosis
```

**Language**: this engine carries a nine-entry table (`GLGame.<clinit>`) and
its data ships `font_chinese_big/sm.bsprite` and `font_korean_big.bsprite`, so
unlike the *Modern Combat* ports of the same family, **N.O.V.A. 2 does have
Chinese** — `language = zh`.

## Reverse-engineering notes

* `docs/analysis/GLA_FORMAT.md` — the `.gla` container (16-byte header, a
  fixed-size record table, an obfuscated name blob, then the payloads) and the
  four shapes inside it: ZIP (effects authoring `.dae`/`.bdae`), texture pages
  (`u16 width, u16 height, u32 format`, payload `W*H*2/3 + 25` — 4 bpp with a
  full mip chain), `.bsprite` UI sprites, and the encoded
  levels/strings/particles payloads.
* `docs/analysis/dex_report.md` — the Java layer: package identity, all 26
  native declarations, the engine's JNI name table resolved against the DEX,
  and the boot chain incl. the `SplashActivity` and the data-presence check.
* `docs/analysis/dex_disasm.txt` — full disassembly of the Java classes that
  drive the engine.
* `docs/analysis/native_methods.txt` — all 26 native method declarations.
* `docs/analysis/imports_needed_libnova2.txt` — every undefined symbol of the
  engine.

## Layout

| path | |
|---|---|
| `source/` | the port: boot sequence, JNI answers, EGL/GL, audio, input, paths, config |
| `source/imports.c` | the import table (generated by `runtime/tools/gen_imports.py`) |
| `launcher/` | the 64-bit NRO: checks the data, picks the APK, installs the 32-bit program |
| `runtime/` | the android32/dcr32 runtime this port is built on (vendored) |
| `portlibs32/` | Mesa 20.1's 32-bit libraries |
| `tools/` | build, packaging, checking and asset-analysis scripts |
| `docs/` | status, first-test triage, analysis notes |
| `intro.mjpeg` | **not in the repository**: built from your own video (see above) |

## Credits

* [android32 / dcr32](https://github.com/aks796/android32) — the shared 32-bit
  Android runtime these Switch ports are built on; vendored as `runtime/`.
* **MC2BP_NX** (*Modern Combat 2: Black Pegasus*) is the same engine
  generation: its runtime integration, JNI model and launcher conventions are
  this port's reference. **mc1_nx** (*Modern Combat: Sandstorm*) supplied the
  GL/audio/input skeleton.
* Mesa (nouveau), libnx, libnx32, devkitPro.
* `stb_vorbis` and `stb_image` (public domain).

*N.O.V.A. 2* and all of its assets are (c) Gameloft. This repository contains
none of them; the port's own code is MIT — see [LICENSE](LICENSE).

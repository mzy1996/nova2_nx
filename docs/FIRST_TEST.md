# First hardware test

The port builds, links and passes both artifact checks on the PC side. What has
**not** happened is a run on a console. This is the checklist for the first one,
in the order the failures are cheapest to tell apart.

## 0. Before the console

```
python3 tools/check_data.py <your GloftN2HP folder>     # 14 archives, all GLA containers
./build.sh && ./launcher/build.sh                        # both artifacts, checks included
```

`build/nova2_nx.nso` must be reported as three segments matching the ELF's
program headers, and `nova2_nx.nsp` as `is_64_bit=0` and retargetable. If those
two checks fail, the console would reject the program silently -- do not
continue.

## 1. The launcher (64-bit NRO)

Run `nova2_nx.nro` from the Homebrew Menu. It prints:

```
  game data: <folder> | installed: <none yet | 05xxxxxxxxxxxx>
  engine: libnova2.so 7530708 bytes -- 1.0.2
```

* `game data: MISSING` -- the folder layout is wrong. The `.gla` files must sit
  **directly** in `sdmc:/switch/nova2_nx/gameloft/games/GloftN2HP/`.
* `engine: no lib/armeabi-v7a/libnova2.so in this APK` -- the APK you copied is
  not this game (or is a split APK whose `lib/` is in another file).
* Any other size than 7530708 is a different build of the same engine; it
  usually boots, and `debug.log` says so. Report it if it does not.

Then the launcher installs the 32-bit program as the ExeFS override of its own
title and restarts. From then on the game starts from that icon.

## 2. The first start: `sdmc:/switch/nova2_nx/debug.log`

Read it top to bottom; the first line that is wrong is the answer. The expected
sequence:

```
nova2_nx: NOVA 2 HD
[egl] config: ES2 RGBA8888 D24S8
[egl] GLES 2 context, 1280x720, 60 fps
[nova2] libnova2.so (7530708 bytes) mapped at 0x...
[nova2] JNI classes ready (Musicplayer yes, GLLive yes, DRM yes, installer yes)
[nova2] running the engine's constructors
[nova2] constructors done
[nova2] JNI_OnLoad -> 0x10004 (JNI_VERSION_1_4)
[swp] 27 of 27 SWP instructions rewritten to 6 stub(s) in the text slack (192 bytes used of 1160)
[nova2] globals: mbAppRunning by name
[nova2] engine namespace Java_com_gameloft_android_GAND_GloftN2HP_
[nova2] data: gameloft/games/GloftN2HP (flat layout)
[nova2] engine surface 1280x720, window 1280x720 (config render_size 0)
[intro] intro.mjpeg: 2770 frames, 1024x768 at 30/1 fps     <- only if you built the file
[intro] GL ready, texture 1024x768
[intro] audio 4432896 frames
[intro] done
[nova2] GLResLoader.nativeInit
[nova2] GLMediaPlayer.nativeGetTotalSounds / OfSameInstance
[nova2] GLMediaPlayer.nativeInit
[nova2] GLGame.nativeInit (Java callback ids)
[nova2] GLUtils$Device.nativeInit
[nova2] GameRenderer.nativeInit(1280, 720, 1) [language 1]
[nova2] engine init done
[nova2] GameRenderer.nativeResize(1280, 720)
[nova2] GameGLSurfaceView.nativeResume
[nova2] resumed, frame loop
[nova2] frame 1: render ... us
[nova2] first frame presented
[nova2] the engine reports its app loop running at frame N
```

Where each of those comes from:

| line | what it proves |
|---|---|
| `[egl] config:` | the EGL config was found. `ES1 ... FALLBACK` means Mesa gave no ES 2 renderable and **the engine will not draw**: that is a driver/build problem, not a game problem. |
| `mapped at 0x...` | the loader mapped and relocated the engine. A `fatal_error` before this is the loader. |
| `JNI classes ready` | all five classes the natives belong to exist. A `no` on Musicplayer/GLLive/DRM/installer is tolerated. |
| `constructors done` | the engine's `init_array` ran without faulting -- first real code executed out of the game. |
| `engine namespace` | the library exports the J-strings this port drives. Anything else here means the wrong `.so`. |
| `data: ...` | the archive folder was found and has the five unconditional archives. |
| `GameRenderer.nativeInit` | `appInit` ran: this is where the Irrlicht device is created. A hang here is the engine waiting on something (see below). |
| `first frame presented` | a frame reached the screen. |
| `[intro] ... done` | the movie played through (or any button skipped it). No `[intro]` lines at all means the file is not in the game folder; `[intro] shader failed` / `program link failed` means the ES 2 context is not healthy, and the game carries on regardless. |
| `app loop running` | `mbAppRunning` was set by the engine itself. |

## 3. The frames

`[nova2] frame N: render X us`. On a 2010 engine on the console expect single
digits of milliseconds; anything over 100 ms at frame 1..5 is the first-frame
cost (shader compile, texture upload) and not a failure. A heartbeat every 10 s
carries the fps, whether the engine says it is running, and the mixer's state:
a log that stops getting heartbeats is **frozen**, one that keeps getting them
is merely slow.

## 4. If it hangs at `GameRenderer.nativeInit`

That is the step that builds the Irrlicht device and starts `Application`. The
three things it can be waiting on, in order of likelihood:

1. **A Java call this port answers badly.** Turn on `[debug] log_jni = true` in
   `config.ini`, run again, and look at the last `[jni]` line before the stop --
   that is the call to fix. This is what the log line is for.
2. **A texture it cannot upload.** `[debug] gl_log = true` logs every
   `glCompressedTexImage2D` with its format and size. A white or missing world
   with the engine still running points at the compressed-texture path
   (`NOVA2_TEX_COMPRESSION` in `source/port_config.h`).
3. **Its own asset streaming**: opening 222 MB of `location_002_Jungle.gla` over
   the SD card's FAT/exFAT is slower than the phone's flash. The heartbeat shows
   whether it is making progress.

## 5. What to report

`debug.log` from the failing run, plus: docked or handheld, the firmware and
Atmosphère version, the size of your `libnova2.so`, and whether the screen is
black / white / showing the Gameloft logo. Those five facts decide which of the
paths above is worth looking at next.

## 6. The three crashes so far (all fixed)

* **Build 202612020959** died at `Application::setCurrentDevice+0x4c` with a
  write translation fault, right after the `engine surface` line. That was the
  port's own call: the function is a member and the port passed the model string
  where `this` belongs, so the store landed in `.rodata`. The call is gone (the
  engine does this itself from `appInit`).
* **Build 202612021011** died at `nativeIsNativeDRM+0x18` with `far = 0`, right
  after `GLGame.nativeInit`, preceded by
  `[D/NVThread] Error - could not find JVM!`. The port never called the
  library's `JNI_OnLoad`, which is where this engine stores its JavaVM, so every
  thread's env lookup returned NULL. It is called now, after the constructors.

* **Build 202612021641** ran the engine's own frame loop, then died with
  `insn e1053096` — `swp r3, r6, [r5]` — at `CMemoryReadFile::~CMemoryReadFile`.
  SWP does not exist on ARMv8-A, so the engine's 27 SWP instructions are
  rewritten at load time to `bl` stubs that do the same with LDREX/STREX
  (`source/nova2_swp.c`). `debug.log` now says
  `[swp] 27 of 27 SWP instructions rewritten to 6 stub(s)`.

See `docs/PORT_STATUS.md` for all three analyses and for the list of what those
runs proved works.

If you still see a crash there, you are running an older build: the launcher
only installs a newer payload, so re-run `nova2_nx.nro` from the Homebrew Menu
and check that `[setup] build` in `debug.log` matches `nova2_nx.build`.

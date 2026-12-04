nova2_nx 1.0.5 -- N.O.V.A. 2 HD for the Nintendo Switch
=======================================================

WHAT THIS IS
------------
An unofficial port of Gameloft's N.O.V.A. 2 HD (Near Orbit Vanguard Alliance 2,
Android armeabi-v7a, package com.gameloft.android.GAND.GloftN2HP) to the
Nintendo Switch.

It runs the game's OWN 32-bit engine -- libnova2.so, an Irrlicht-derived engine
in the `glitch` namespace with Lua -- as an AArch32 process on the console,
with libnx32 underneath and 32-bit Mesa (nouveau) for graphics. There is no
emulator and no Java VM: the Java layer the engine expects is answered in C by
this port, JNI call by call.

None of the game is in this archive. You supply your own APK and your own data.

WHAT YOU NEED
-------------
  * A Switch with Atmosphère (32-bit homebrew support) on firmware 18.x or
    newer, and a launcher that can install a forwarder for an NRO (sphaira,
    or any equivalent).
  * Your own N.O.V.A. 2 HD APK whose lib/armeabi-v7a/libnova2.so is 7530708
    bytes (the HD release this port was developed against). Another build of
    the same engine boots with the same entry points and is reported as such
    in debug.log.
  * The game's data: 14 .gla archives, 618 MiB (the OBB contents).

SD CARD LAYOUT
--------------
  sdmc:/switch/nova2_nx/
    nova2_nx.nro                     <- the launcher (this archive)
    your-nova-2.apk                  <- any name
    gameloft/games/GloftN2HP/        <- the data, files directly in here
      actors.gla  effects.gla  levels.gla  menus.gla  strings.gla
      sprites.gla  weapons.gla  particlesystems.gla
      location_001_DesertPlanet.gla  location_002_Jungle.gla
      location_003_winter.gla  location_004_ship.gla
      location_005_SpaceCity.gla  location_sandbox.gla
    intro.mjpeg                      <- optional: build it from your own video (native size, no crop)
    config.ini                       <- written on the first start
    debug.log                        <- written on every start
    buttons.txt                      <- written on the first start

Check the data before you copy it:

  python3 tools/check_data.py <the GloftN2HP folder>

INTRO MOVIE
-----------
The engine has no video decoder (on Android a separate activity played
GLVideo.mp4). The port carries its own player and reads one file you build from
your own copy of the video:

  python3 tools/make_intro.py Intro.mp4 intro.mjpeg --quality 4

then copy intro.mjpeg next to the NRO. The video keeps its own resolution and
is not cropped: the 2011 trailer is a 16:9 picture inside a 4:3 frame, and the
player letterboxes that frame inside the window. ~130 MB for the 92-second
trailer. Any button or a touch skips it; with no file the game just starts.

FIRST START
-----------
1. Copy the files above to the SD card.
2. Run nova2_nx.nro from the Homebrew Menu once. The launcher checks the data,
   shows which engine build your APK carries, installs the 32-bit program as
   the ExeFS override of this title, and restarts into it.
3. The game then starts from the launcher's icon from now on.

If something goes wrong, sdmc:/switch/nova2_nx/debug.log says where; the first
lines are the EGL context, the engine's namespace, the data folder and the boot
step it reached.

CONTROLS
--------
  ZR fire (hold)        ZL aim down the sights
  B  crouch (hold)      A  melee
  X  context action     Y  reload
  R  grenade            L  switch weapon
  +  pause              -  Android MENU
  D-pad  Android key codes
  Left stick   move     Right stick  look
  Touch screen menus and on-screen buttons (handheld), passed straight through
  R + L + -    save a frame as capture-NNN.bmp

The controller buttons are sent as touches on the game's own on-screen
controls. N.O.V.A. 2's HUD has not been measured on hardware yet, so the
coordinates in buttons.txt are placeholders carried over from the same
engine's conventions: uncomment the lines and correct `NAME x y` (854x480
design space) against what the game draws.

CONFIG
------
config.ini is written next to the NRO on the first start:

  [display]
  resolution  = auto      1080 docked / 720 handheld
  frame_rate  = 60        60 or 30
  language    = en        en, fr, de, es, it, jp, pt, zh
  render_size = auto      the surface the engine lays out for

  [controls]
  look_speed  = 1.0       0.3 - 3.0
  invert_y    = false
  touch_screen = true

  [debug]
  gl_log      = false     very verbose GL diagnosis

CREDITS AND LICENCE
-------------------
  * android32 / dcr32 -- the shared 32-bit Android runtime these Switch ports
    are built on (MIT), vendored as runtime/.
  * Mesa (nouveau), libnx, libnx32, devkitPro.
  * The Modern Combat 2: Black Pegasus and Modern Combat: Sandstorm ports for
    the Switch -- the same engine family; their runtime integration, JNI model
    and launcher conventions are this port's reference.
  * stb_vorbis and stb_image (public domain).

N.O.V.A. 2 and all of its assets are (c) Gameloft. This archive contains none
of them; the port's own code is MIT.

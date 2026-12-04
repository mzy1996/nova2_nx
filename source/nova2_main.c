/* nova2_main.c -- N.O.V.A. 2 HD on android32: from the player's APK to the
 * engine's frame loop.
 *
 * What the game's own Java does on a phone, in the order this engine was built
 * to see it (read out of classes.dex -- GLGame's static initialiser,
 * GLGame.onCreate, and GameRenderer.onSurfaceCreated / onSurfaceChanged /
 * onDrawFrame):
 *
 *   GLGame.<clinit>                     System.loadLibrary("nova2")
 *                                       System.loadLibrary("StormGLOFT")
 *                                       -> the engine's constructors
 *   GLGame.onCreate                     GLUtils$Device.init()
 *                                       -> GLUtils$Device.nativeInit()
 *   GameRenderer.onSurfaceCreated       glGetString(GL_EXTENSIONS) ->
 *                                         "atc" / "dxt" / "pvrt" / "etc" / "raw"
 *                                       GLResLoader.init()
 *                                         -> GLResLoader.nativeInit()
 *                                       GLMediaPlayer.init()
 *                                         -> nativeGetTotalSounds()
 *                                            nativeGetTotalSoundsOfSameInstance()
 *                                            init(w, h) -> nativeInit()
 *                                       GLGame.nativeInit()
 *                                       GameRenderer.nativeInit(w, h, language)
 *   GameRenderer.onSurfaceChanged       nativeResize(w, h)  == glViewport(0,0,w,h)
 *   GameRenderer.onDrawFrame            nativeRender()      one engine frame
 *                                       (nativePause/nativeResume around it when
 *                                        the Java side asks)
 *   GLGame.Exit / onDestroy             GLResLoader.destroy(), nativeDestroy()
 *
 * The engine links no EGL: on Android the activity's GameGLSurfaceView gave it
 * a current OpenGL ES 2 context, and the port makes that context itself before
 * anything is loaded (nova2_gl.c). The engine is an ES 2 renderer: it imports
 * the shader/VBO/FBO set, so an ES 2 context is what it gets.
 *
 * libStormGLOFT.so is loaded by the Java side but is not part of the game: it
 * is Gameloft's injected overlay (its strings name libnova2.so, another game's
 * .so and /mnt/sdcard/gameloft/gameloft2zero; its only export is JNI_OnLoad).
 * The engine does not link against it and exports nothing the port needs, so
 * the port leaves it out and says so in the log.
 *
 * MIT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <switch.h>

#include "dcr_boost.h"
#include "dcr_path.h"
#include "dcr_setup.h"
#include "error.h"
#include "jni.h"
#include "port_config.h"
#include "rt_applet.h"
#include "rt_boot.h"
#include "rt_apkfind.h"
#include "rt_pad.h"
#include "rt_cfg.h"
#include "rt_window.h"
#include "so_util.h"
#include "util.h"

#include "nova2.h"

/* defined below: searches the module's data for the stale layout rectangle */
void scan_layout_rect(void);
void force_1024x768(void);

so_module g_nova2_mod;
static unsigned long g_lib_size;

/* ---------------------------------------------------------------- setup */
static const char *const k_libs[] = {NOVA2_LIB};

const RtSetupPlan port_setup_plan = {
    .libs = k_libs,
    .nlibs = 1,
    .apk_requirement = "N.O.V.A. 2 HD (armeabi-v7a)",
    .libs_p0 = 0,
    .libs_p1 = 150,
    .steps = NULL,
    .nsteps = 0,
};

const char *port_apk_help(void) {
  return "Copy an APK of your own N.O.V.A. 2 HD to /switch/" PORT_NAME "/\n"
         "(any name; it must contain " NOVA2_LIB " under lib/armeabi-v7a/),\n"
         "and the game's data to\n"
         "/switch/" PORT_NAME "/" NOVA2_DATA_DIR "/\n"
         "(actors.gla, effects.gla, levels.gla, menus.gla, strings.gla,\n"
         "sprites.gla, weapons.gla, particlesystems.gla, location_*.gla).";
}

const char *g_nova2_data_dir;
int g_nova2_screen_w = NOVA2_ENGINE_W, g_nova2_screen_h = NOVA2_ENGINE_H;

static int has_file(const char *dir, const char *name) {
  char path[DCR_PATH_MAX];
  snprintf(path, sizeof path, "%s/%s/%s", dcr_game_root(), dir, name);
  return rt_file_size(path) > 0;
}

/* Files the engine cannot start without: the archives it opens unconditionally
 * at Application::Init (the .so's own string table names them in this order:
 * sprites.gla, strings.gla, effects.gla, then menus.gla). */
static int data_dir_complete(const char *dir) {
  static const char *const need[] = {"sprites.gla", "strings.gla", "effects.gla",
                                     "menus.gla", "levels.gla"};
  for (unsigned i = 0; i < sizeof need / sizeof need[0]; i++)
    if (!has_file(dir, need[i]))
      return 0;
  return 1;
}

/* The data folder the engine reads. The APK's OBB unpacks to
 * gameloft/games/GloftN2HP/ and that is exactly the path the engine's own
 * absolute names point at (/sdcard/gameloft/games/GloftN2HP/<file>), which the
 * runtime maps into the game folder -- so the flat layout is the normal one.
 * The one-level-deeper layout some repacks produce
 * (gameloft/games/GloftN2HP/GloftN2HP/) is accepted too. */
static void pick_data_dir(void) {
  static const char *const dirs[] = {NOVA2_DATA_DIR,
                                     NOVA2_DATA_DIR "/GloftN2HP"};
  for (unsigned i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
    if (data_dir_complete(dirs[i])) {
      g_nova2_data_dir = dirs[i];
      debugPrintf("[nova2] data: %s (%s layout)\n", g_nova2_data_dir,
                  i == 0 ? "flat" : "one level deeper");
      return;
    }
  }
  fatal_error("The game's data is missing or incomplete. It needs at least\n"
              "sprites.gla, strings.gla, effects.gla, menus.gla and levels.gla in\n"
              "  %s/%s/\n\n%s",
              dcr_game_root(), dirs[0], port_apk_help());
}

int port_after_apk_find(void) { return 0; }

int port_load(const char *apk) {
  /* Whatever library an earlier run took out of a different APK goes first:
   * the setup below extracts the chosen APK's own copy. */
  dcr_setup_from_apk(apk);

  /* The GL context is made BEFORE the engine is loaded: the import binder asks
   * the GL layer for the engine's 95 gl* entry points, and a live ES 2 context
   * is what those are bound against. On Android the context belongs to the
   * Java GLSurfaceView, so the engine never depends on being loaded first. */
  /* Render the whole game into an offscreen framebuffer of the engine's own
   * size and put that on the screen as one quad -- the PS Vita port's layout.
   * It keeps the engine's drawing untouched, so nothing it does can be scaled
   * twice, and the scaling lives in exactly one place. */
  {
    extern int nova2_present_init(int w, int h);
    if (g_nova2_cfg.fbo_present)
      nova2_present_init(g_nova2_screen_w, g_nova2_screen_h);
  }
  if (nova2_gl_init() != 0)
    fatal_error("The graphics could not start:\n%s\n\n(debug.log has the EGL details.)",
                nova2_gl_error());

  char path[DCR_PATH_MAX];
  rt_root_path(path, sizeof path, NOVA2_LIB);
  if (so_load(&g_nova2_mod, path, NULL, PORT_SO_REGION_BYTES) != 0)
    fatal_error("Could not load %s.", path);
  so_relocate(&g_nova2_mod);
  so_resolve(&g_nova2_mod, NULL, 0, 1);
  so_fix_kuser_helpers(&g_nova2_mod);
  /* The image is writable at its final addresses between these two calls;
   * after so_finalize the text and .rodata are read-only. */
  so_map_writable(&g_nova2_mod);
  /* The one change the engine does need: its 31 `swp` instructions are an
   * ARMv8-A exception, not a swap (nova2_swp.c). */
  nova2_fix_swp(&g_nova2_mod);
  force_1024x768();
  /* Log what the archive readers hold (nova2_pak.c): the one question left is
   * why every texture and font name misses. */
  nova2_probe_pak(&g_nova2_mod);
  so_finalize(&g_nova2_mod);

  scan_layout_rect();
  g_lib_size = (unsigned long)rt_file_size(path);
  debugPrintf("[nova2] " PORT_NAME " " PORT_VERSION " (game " NOVA2_VERSION ")\n");
  debugPrintf("[nova2] %s (%lu bytes) mapped at %p\n", NOVA2_LIB, g_lib_size,
              g_nova2_mod.load_virtbase);
  if (g_lib_size != NOVA2_LIB_SIZE_102)
    debugPrintf("[nova2] note: this is an engine build this port was not developed "
                "against (%lu bytes); it boots with the same entry points.\n", g_lib_size);
  return 0;
}

/* ---------------------------------------------------------------- symbols */
typedef void (*fn_void)(void *, void *);
typedef void (*fn_int1)(void *, void *, int);
typedef void (*fn_int2)(void *, void *, int, int);
typedef void (*fn_int3)(void *, void *, int, int, int);

/* The engine's Java namespace: every Java_* it exports is under it, and finding
 * GameRenderer_nativeRender under it is also the check that this is a NOVA 2
 * engine library at all. */
static const char *s_pfx = NOVA2_PFX;
static const char *s_pkg = "com/gameloft/android/GAND/GloftN2HP";

static char s_name[192];

static void *lookup(const char *prefix, const char *name) {
  if (!prefix || !name)
    return NULL;
  snprintf(s_name, sizeof s_name, "%s%s", prefix, name);
  return (void *)so_try_find_addr_rx(&g_nova2_mod, s_name);
}

static void detect_prefix(void) {
  if (lookup(NOVA2_PFX, "GameRenderer_nativeRender") &&
      lookup(NOVA2_PFX, "GLGame_nativeInit")) {
    debugPrintf("[nova2] engine namespace %s\n", s_pfx);
    return;
  }
  fatal_error("%s has no GameRenderer_nativeRender under %s\n"
              "It is not a N.O.V.A. 2 build this port can run.",
              NOVA2_LIB, NOVA2_PFX);
}

static void *need(const char *name) {
  void *p = lookup(s_pfx, name);
  if (!p)
    fatal_error("%s has no %s%s: not a N.O.V.A. 2 build?", NOVA2_LIB, s_pfx, name);
  return p;
}

static void *try_(const char *name) {
  void *p = lookup(s_pfx, name);
  if (!p)
    debugPrintf("[nova2] no %s%s (optional)\n", s_pfx, name);
  return p;
}

/* What the engine exports of its own state. This build keeps the Irrlicht
 * internals private -- there is no Application::s_instance, no isEnableTouch --
 * so the port works through the JNI entry points only, which is the same road
 * the Java layer takes. mbAppRunning is exported and is the engine's own "the
 * app loop is up" flag, worth a log line. */
static volatile int *s_app_running;

static void resolve_engine_globals(void) {
  s_app_running = (volatile int *)so_try_find_addr_rx(&g_nova2_mod, "mbAppRunning");
  debugPrintf("[nova2] globals: mbAppRunning %s\n",
              s_app_running ? "by name" : "MISSING");
}

/* ------------------------------------------------------------- JNI side */
static JClass *jni_class_path(const char *pkg, const char *cls) {
  char name[192];
  snprintf(name, sizeof name, "%s/%s", pkg, cls);
  return jni_class(name);
}

static void *need_cls(JClass *c, const char *what) {
  if (!c || !c->obj)
    fatal_error("The JNI class %s for this game could not be created.", what);
  return c->obj;
}

/* ------------------------------------------------------------------- run */
static Nova2Engine g_eng;
static int g_ready_logged;

/* The language index the Java side computes (GLGame.<clinit>'s table, index 0
 * .. 8: default, en, fr, de, es, it, jp, pt, zh) and hands to
 * GameRenderer.nativeInit as its third argument. config.ini's [display]
 * language picks one. */
static int language_index(void) {
  switch (g_nova2_cfg.language) {
    case 0: return 1; /* en */
    case 1: return 2; /* fr */
    case 2: return 3; /* de */
    case 3: return 4; /* es */
    case 4: return 5; /* it */
    case 5: return 6; /* jp */
    case 6: return 7; /* pt */
    case 7: return 8; /* zh */
    default: return 0;
  }
}


/* ------------------------------------------------------- the layout rectangle
 * mc2bp_nx -- the same engine generation, OpenGL ES 2 like this one -- found
 * that its HUD rectangle is computed at run time as screen x 1.25 (1600x900 on
 * a 1280x720 screen) and lives in the module's writable data. It fixes it by
 * searching for that rectangle at run time and bringing it down to the screen
 * size (mc2_main.c:176).
 *
 * The same search here, for the opposite symptom: told 1280x720 this engine
 * still lays its 2D out for 854x480, so somewhere in its data there is a
 * rectangle pair that never picked up the surface size. This only reports what
 * it finds; setting it is the next step once the candidates are known. */
void scan_layout_rect(void) {
  const uintptr_t base = (uintptr_t)g_nova2_mod.load_virtbase;
  if (!base)
    return;
  const uint32_t lo = (uint32_t)base + 0x6EC000u, hi = (uint32_t)base + 0x737698u;
  int hits = 0;
  for (uint32_t a = lo; a + 8 <= hi; a += 4) {
    const uint32_t v0 = *(const uint32_t *)a, v1 = *(const uint32_t *)(a + 4);
    const int wh = (v0 == 854u && v1 == 480u) || (v0 == 480u && v1 == 854u);
    const float f0 = *(const float *)a, f1 = *(const float *)(a + 4);
    const int wf = (f0 == 854.0f && f1 == 480.0f) || (f0 == 480.0f && f1 == 854.0f);
    if (wh || wf) {
      if (hits < 12)
        debugPrintf("[layout] candidate at +0x%lx: %u x %u (%.1f x %.1f)\n",
                    (unsigned long)(a - base), (unsigned)v0, (unsigned)v1, (double)f0, (double)f1);
      hits++;
    }
  }
  debugPrintf("[layout] 854x480 rectangle pairs found in the module's data: %d\n", hits);
}


/* Force the engine's 1024x768 layout branch.
 *
 * libnova2.so exports Is1024x768Res() -- a resolution test the layout code
 * asks before choosing a design. The iPad build of this game is a 1024x768
 * single-target build (its binary has no device table at all, only "1024x768"
 * three times), and its menu is the composition being aimed at: the orbit ring
 * at the far left, the panel to its right. The Android build has the same
 * branch but never takes it, because its surface is always a phone size.
 *
 * Rewriting the function to "return 1" is the same edit the widescreen APK does
 * to other functions, and it is a two-instruction write into the module's own
 * text (mov r0, #1 / bx lr), done in the writable phase before the text is
 * sealed. */
void force_1024x768(void) {
  const uintptr_t fn = so_try_find_addr_rx(&g_nova2_mod, "_Z13Is1024x768Resv");
  if (!fn) {
    debugPrintf("[layout] Is1024x768Res not found: this engine has no 1024x768 branch\n");
    return;
  }
  uint32_t *p = (uint32_t *)fn;
  debugPrintf("[layout] Is1024x768Res at %p, was %08x %08x -> forcing true\n", (void *)fn, p[0],
              p[1]);
  p[0] = 0xE3A00001u; /* mov r0, #1 */
  p[1] = 0xE12FFF1Eu; /* bx lr */
}

void port_run(void) {
  jni_init();

  /* The classes the engine's natives belong to (the names are the JNI symbols'
   * own: Java_com_gameloft_android_GAND_GloftN2HP_<Class>_<method>). They are
   * real JNI class objects: the engine takes the jclass it is handed and caches
   * its static method ids from it. */
  void *glgame = need_cls(jni_class_path(s_pkg, "GLGame"), "GLGame");
  void *renderer = need_cls(jni_class_path(s_pkg, "GameRenderer"), "GameRenderer");
  void *view = need_cls(jni_class_path(s_pkg, "GameGLSurfaceView"), "GameGLSurfaceView");
  void *media = need_cls(jni_class_path(s_pkg, "GLMediaPlayer"), "GLMediaPlayer");
  void *res = need_cls(jni_class_path(s_pkg, "GLResLoader"), "GLResLoader");
  void *device = need_cls(jni_class_path(s_pkg, "GLUtils/Device"), "GLUtils/Device");
  /* Not fatal: the engine tolerates their absence (it only caches their ids). */
  JClass *music_cls = jni_class_path(s_pkg, "Musicplayer");
  JClass *live_cls = jni_class_path(s_pkg, "GLLive");
  JClass *drm_cls = jni_class_path(s_pkg, "installer/GDRMPolicy");
  JClass *inst_cls = jni_class_path(s_pkg, "installer/GameInstaller");
  debugPrintf("[nova2] JNI classes ready (Musicplayer %s, GLLive %s, DRM %s, installer %s)\n",
              music_cls->obj ? "yes" : "no", live_cls->obj ? "yes" : "no",
              drm_cls->obj ? "yes" : "no", inst_cls->obj ? "yes" : "no");

  /* System.loadLibrary("nova2"): the engine's own static constructors, before
   * any context exists -- exactly as on Android. */
  debugPrintf("[nova2] running the engine's constructors\n");
  so_execute_init_array(&g_nova2_mod);
  debugPrintf("[nova2] constructors done\n");

  /* System.loadLibrary is not just dlopen: right after the constructors,
   * Android's VM calls the library's own JNI_OnLoad, and this engine keeps its
   * JavaVM there. libnova2.so's JNI_OnLoad is
   *
   *     NVThreadInit(vm);        -> stores the JavaVM in NVThread's slot
   *     VoxSetJavaVMC(vm);       -> stores it for the vox audio module
   *     GetEnv(vm, &env, JNI_VERSION_1_4)
   *     ALicenseCheck_setJavaVM(env);  return JNI_VERSION_1_4;
   *
   * Without it, NVThreadGetCurrentJNIEnv() finds no JVM, logs
   *   [D/NVThread] Error - could not find JVM!
   * and returns NULL, and the first engine call that dereferences it dies --
   * which is exactly how the second hardware run went:
   *
   *   [crash] pc   libnova2.so+0x223584 (nativeIsNativeDRM+0x18)
   *   [crash] lr   libnova2.so+0x226208 (NVThreadGetCurrentJNIEnv+0x108)
   *   [crash] insn e5903000   ldr r3, [r0]      with r0 = 0
   *   [crash] far  00000000   esr 92000006 (read, translation fault)
   *
   * (0x226208 is the "could not find JVM" branch's log call; the caller then
   * takes r0 straight into a vtable load.) The other ports of this engine
   * family call it the same way -- mc3_nx: `onload(g_jni_vm, NULL)` after
   * so_execute_init_array(); nova3-nx: right after jni_init(). */
  {
    typedef int (*jni_onload_fn)(void *vm, void *reserved);
    jni_onload_fn onload = (jni_onload_fn)so_try_find_addr_rx(&g_nova2_mod, "JNI_OnLoad");
    if (!onload)
      fatal_error("%s exports no JNI_OnLoad, and this engine keeps its JavaVM there:\n"
                  "every thread's env lookup would return NULL. Not a NOVA 2 build?",
                  NOVA2_LIB);
    int v = onload(g_jni_vm, NULL);
    debugPrintf("[nova2] JNI_OnLoad -> 0x%x%s\n", v,
                v == 0x00010004 ? " (JNI_VERSION_1_4)" : "");
    if (v != 0x00010004)
      debugPrintf("[nova2] note: the engine's JNI_OnLoad did not report JNI 1.4; "
                  "carrying on, the env lookups will say if it took\n");
  }

  resolve_engine_globals();
  detect_prefix();
  pick_data_dir();

  /* The engine reads a few small loose files beside the archives and its
   * shader assembly depends on one of them: libnova2.so holds the strings
   * "glsl.config" and "error reading %s" right next to its GLITCH_* define
   * block, and the same run that lost the shaders also logged
   *   [io] fopen soundsInfo.dat rb -> MISSING
   * Say which of them are there, once, so a missing one is not a mystery. */
  {
    static const char *const loose[] = {"glsl.config", "soundsInfo.dat", "oconf.bar",
                                        "InsTime", "androidTrophy.dat"};
    char line[256];
    int n = 0;
    for (unsigned i = 0; i < sizeof loose / sizeof loose[0]; i++) {
      char path[DCR_PATH_MAX];
      snprintf(path, sizeof path, "%s/%s/%s", dcr_game_root(), g_nova2_data_dir, loose[i]);
      long sz = rt_file_size(path);
      n += snprintf(line + n, sizeof line - (size_t)n, " %s=%ld", loose[i], sz);
      if ((size_t)n >= sizeof line - 32)
        break;
    }
    debugPrintf("[nova2] loose files:%s\n", line);
  }

  /* The surface the engine is told about: the window by default, or one of its
   * own design sizes from config.ini. Everything the engine lays out -- the HUD,
   * the touch coordinates the port synthesises -- lives in this space. */
  {
    int ww = 0, wh = 0;
    dcr_window_size(&ww, &wh);
    if (ww <= 0)
      ww = NOVA2_ENGINE_W;
    if (wh <= 0)
      wh = NOVA2_ENGINE_H;
    /* LOCKED at 854x480.
     *
     * The engine lays its 2D out for its DEVICE PROFILE, not for the surface
     * size: wrap_glViewport can stretch the result, but it cannot change the
     * layout. The profile table in libnova2.so has six families and three
     * sizes only:
     *
     *   SAMSUNG / HUAWEI / HTC / LGE    800x480   (5:3)
     *   MOTOROLA                        854x480   (16:9)   <- reported and used
     *   SHARP                           960x640   (3:2)
     *
     * There is no 1280x720 entry, so the engine can never lay out at native
     * 720p; 854x480 is the only 16:9 profile and therefore the only one the GPU
     * can take to 1280x720 with no distortion (an exact 1.5x). Any other
     * surface size leaves the layout at its own size in a corner -- the
     * black-bordered screens. So the surface is fixed and display.render_size
     * is no longer a choice. */
    /* 854x480, and the SHAPE is what matters more than the size.
     *
     * The engine lays its 2D out for whatever surface it is given, but its
     * artwork is authored for 16:9. At a 3:2 surface (960x640) the title screen
     * is drawn twice -- once letterboxed at 960x480 and once stretched over
     * 960x640 -- and the two stand 160 design pixels apart, which is the split,
     * duplicated splash. All projections measured identical (960x640, y
     * flipped), so it is two quads in one space, not two passes.
     *
     * At a 16:9 surface both quads have the same shape and land on top of each
     * other, so nothing is visible. 854x480 is the engine's own MOTOROLA
     * profile, and the presenter scales it to the window by very nearly the
     * same factor in both axes (1280/854 = 1.499, 720/480 = 1.5). */
    /* The window's own size. Nothing is scaled, so nothing can be oversized
     * and nothing can be cut off: the engine's 2D space (960x640, measured)
     * is drawn 1:1 inside 1280x720, which leaves the menus smaller than the
     * screen but complete.
     *
     * The indexes below are the order of display.render_size's choice list in
     * nova2_config.c -- "1280x720,854x480,960x640". They have to be kept in step:
     * an earlier version still mapped 1 to 1280x720 after the list had been
     * reordered, so choosing 854x480 quietly ran at 720p. */
    switch (g_nova2_cfg.render_size) {
      case 1: /* 854x480: the engine's own 16:9 profile. The UI fills that
               * layout, and the presenter scales the whole frame up to the
               * window (1.5x), so the menus end up larger on screen. */
        g_nova2_screen_w = 854;
        g_nova2_screen_h = 480;
        break;
      case 2: /* 960x540: 16:9, and 1280/960 = 1.333. The engine's UI elements
               * keep their own pixel size whatever the surface, so at 1280x720
               * they cover 67% of the screen; at 960x540 the same elements
               * cover 89%, and scaling the frame up by 1.333 puts them at 89%
               * of the window -- a third larger, still 16:9, so the title
               * screen's quads still line up. */
        g_nova2_screen_w = 960;
        g_nova2_screen_h = 540;
        break;
      case 3: /* 920x518: the same 16:9 shape one step in from 960x540, so the
               * engine's fixed-size UI elements cover a little more of the
               * window (93% instead of 89%). */
        g_nova2_screen_w = 920;
        g_nova2_screen_h = 518;
        break;
      case 4: /* 890x501: one step further in, 96% of the window. */
        g_nova2_screen_w = 890;
        g_nova2_screen_h = 501;
        break;
      case 5: /* 960x640: 3:2. The title screen's two quads do not line up at
               * this shape and the splash comes out split in two. */
        g_nova2_screen_w = 960;
        g_nova2_screen_h = 640;
        break;
      case 8: /* 1024x768: the iPad build's own resolution, now that its layout
               * branch is forced open. */
        g_nova2_screen_w = 1024;
        g_nova2_screen_h = 768;
        break;
      case 6: /* 1708x960: the size the PC port of this engine uses by default
               * (nova2.exe, "window size when not fullscreen"). It is 16:9 and
               * larger than any phone profile, so the engine takes the HD
               * layout path -- the one the wide screenshot came from. */
        g_nova2_screen_w = 1708;
        g_nova2_screen_h = 960;
        break;
      case 7: /* 1920x1080: desktop 1080p, one more step past the phone profiles. */
        g_nova2_screen_w = 1920;
        g_nova2_screen_h = 1080;
        break;
      default: /* 1280x720, the window's own size: nothing is scaled, so
                * nothing can be oversized or cut off, but the menus are drawn
                * at their phone size inside a 720p space. */
        g_nova2_screen_w = 1280;
        g_nova2_screen_h = 720;
        break;
    }
    g_nova2_hud_w = g_nova2_screen_w;
    g_nova2_hud_h = g_nova2_screen_h;
    debugPrintf("[nova2] engine surface %dx%d, window %dx%d (config render_size %d)\n",
                g_nova2_screen_w, g_nova2_screen_h, ww, wh, g_nova2_cfg.render_size);
    /* The engine picks its own device profile: Application::appInit reads the
     * model string from the Java side (GLGame.getDeviceModel, answered in
     * nova2_jni.c) and calls Application::setCurrentDevice itself. The port
     * must NOT call it here.
     *
     * It did, in the first hardware build, and that was the crash:
     *   [crash] pc libnova2.so+0x22b728
     *           (_ZN11Application16setCurrentDeviceEPKc+0x4c)
     *           insn e5c62051  strb r2, [r6, #0x51]
     *           far 29bb13e5   esr 9200004f (write, translation fault)
     * -- the function is a *member* (this in r0), the port called it with one
     * argument, so `this` was the address of the model string in the port's
     * own .rodata and the first field it writes landed 0x51 bytes into
     * read-only memory. Two mistakes in one line; both are gone. */
  }

  /* The intro movie: on Android the separate MyVideoView activity played
   * /sdcard/gameloft/games/GloftN2HP/GLVideo.mp4 and the renderer drew nothing
   * until it finished (GameRenderer.onDrawFrame checks MyVideoView). The engine
   * has no MP4 decoder, so the port carries its own player over an MJPEG built
   * from the player's own video (tools/make_intro.py) and plays it here. */
  nova2_intro_play();

  /* The Java-side entry points, in GameRenderer.onSurfaceCreated's order. */
  fn_void res_init = (fn_void)need("GLResLoader_nativeInit");
  fn_void total_sounds = (fn_void)need("GLMediaPlayer_nativeGetTotalSounds");
  fn_void total_same = (fn_void)need("GLMediaPlayer_nativeGetTotalSoundsOfSameInstance");
  fn_void media_init = (fn_void)need("GLMediaPlayer_nativeInit");
  fn_int1 media_stop_on_music = (fn_int1)try_("GLMediaPlayer_nativeSetStopOnMusic");
  fn_void game_init = (fn_void)need("GLGame_nativeInit");
  fn_void device_init = (fn_void)try_("GLUtils_Device_nativeInit");
  fn_void music_init = (fn_void)try_("Musicplayer_nativeInitplayer");
  fn_int3 renderer_init = (fn_int3)need("GameRenderer_nativeInit");
  fn_int2 renderer_resize = (fn_int2)need("GameRenderer_nativeResize");
  fn_void render = (fn_void)need("GameRenderer_nativeRender");
  fn_void view_resume = (fn_void)try_("GameGLSurfaceView_nativeResume");
  fn_void view_pause = (fn_void)try_("GameGLSurfaceView_nativePause");

  debugPrintf("[nova2] GLResLoader.nativeInit\n");
  res_init(g_jni_env, res);
  if (music_init) {
    debugPrintf("[nova2] Musicplayer.nativeInitplayer\n");
    music_init(g_jni_env, music_cls->obj);
  }
  debugPrintf("[nova2] GLMediaPlayer.nativeGetTotalSounds / OfSameInstance\n");
  total_sounds(g_jni_env, media);
  total_same(g_jni_env, media);
  debugPrintf("[nova2] GLMediaPlayer.nativeInit\n");
  media_init(g_jni_env, media);
  if (media_stop_on_music) {
    debugPrintf("[nova2] GLMediaPlayer.nativeSetStopOnMusic(0)\n");
    media_stop_on_music(g_jni_env, media, 0);
  }
  debugPrintf("[nova2] GLGame.nativeInit (Java callback ids)\n");
  game_init(g_jni_env, glgame);
  if (device_init) {
    debugPrintf("[nova2] GLUtils$Device.nativeInit\n");
    device_init(g_jni_env, device);
  }

  /* GameRenderer.nativeInit(int, int, int):
   *   a0/a1 = the display's width and height (the surface the engine draws on),
   *   a2    = GLGame.a, the language index from GLGame.<clinit>'s table. */
  const int language = language_index();
  debugPrintf("[nova2] GameRenderer.nativeInit(%d, %d, %d) [language %d]\n",
              g_nova2_screen_w, g_nova2_screen_h, language, language);
  /* The device profile is chosen inside Application::appInit, which runs from
   * here and reads the model string off the Java side. Turn the JNI call log on
   * for exactly this window (a bounded number of calls) so the log names the
   * getter that decides it -- the engine has been falling back to its
   * "LOCALHOST" emulator entry, whose touch area is 854x854 and whose layout is
   * not the screen, and guessing which getter it reads has not worked. */
  extern int g_jni_log;
  g_jni_log = 1;
  renderer_init(g_jni_env, renderer, g_nova2_screen_w, g_nova2_screen_h, language);
  g_jni_log = 0;
  debugPrintf("[nova2] engine init done\n");

  /* onSurfaceChanged -> nativeResize(w, h), which is the engine's own
   * glViewport(0, 0, w, h). */
  debugPrintf("[nova2] GameRenderer.nativeResize(%d, %d)\n", g_nova2_screen_w,
              g_nova2_screen_h);
  renderer_resize(g_jni_env, renderer, g_nova2_screen_w, g_nova2_screen_h);
  if (view_resume) {
    debugPrintf("[nova2] GameGLSurfaceView.nativeResume\n");
    view_resume(g_jni_env, view);
  }
  debugPrintf("[nova2] resumed, frame loop\n");

  g_eng.env = g_jni_env;
  g_eng.cls = glgame;
  g_eng.touch_press = (void (*)(void *, void *, int, int, int))need("GLGame_nativeTouchPressed");
  g_eng.touch_move = (void (*)(void *, void *, int, int, int))need("GLGame_nativeTouchMoved");
  g_eng.touch_release =
      (void (*)(void *, void *, int, int, int))need("GLGame_nativeTouchReleased");
  g_eng.key_down = (void (*)(void *, void *, int))try_("GLGame_nativeSetOnKeyDown");
  g_eng.key_up = (void (*)(void *, void *, int))try_("GLGame_nativeSetOnKeyUp");
  g_eng.orient = (void (*)(void *, void *, float, float, float))try_("GLGame_nativeOrientation");
  g_eng.touch_enabled = NULL; /* not exported by this build */
  nova2_input_init();

  uint64_t frame = 0;
  while (!rt_exit_requested() && appletMainLoop()) {
    rt_applet_poll();
    if (!rt_focused()) {
      svcSleepThread(50000000LL);
      continue;
    }
    dcr_boost_frame_begin();
    nova2_input_poll(&g_eng);
    u64 t0 = armGetSystemTick();
    render(g_jni_env, renderer);
    u64 dt_us = armTicksToNs(armGetSystemTick() - t0) / 1000ull;
    nova2_gl_swap();
    dcr_boost_frame_end(++frame);
    if (frame <= 5 || dt_us > 2000000ull)
      debugPrintf("[nova2] frame %llu: render %llu us\n", (unsigned long long)frame,
                  (unsigned long long)dt_us);
    /* A heartbeat every 10 s of wall time: a log that stops getting these is
     * frozen, one that keeps getting them is merely slow. */
    static u64 hb_last;
    static u64 hb_frames;
    u64 now_ticks = armGetSystemTick();
    if (!hb_last) {
      hb_last = now_ticks;
      hb_frames = frame;
    } else if (armTicksToNs(now_ticks - hb_last) >= 10000000000ull) {
      double secs = (double)armTicksToNs(now_ticks - hb_last) / 1e9;
      u64 done = frame - hb_frames;
      debugPrintf("[nova2] %llu frames, %.1f fps, app %s\n", (unsigned long long)frame,
                  secs > 0.0 ? (double)done / secs : 0.0,
                  (s_app_running && *s_app_running) ? "running" : "not running yet");
      nova2_audio_stats();
      hb_last = now_ticks;
      hb_frames = frame;
    }
    if (s_app_running && *s_app_running && !g_ready_logged) {
      g_ready_logged = 1;
      debugPrintf("[nova2] the engine reports its app loop running at frame %llu\n",
                  (unsigned long long)frame);
    }
    if (frame == 1)
      debugPrintf("[nova2] first frame presented\n");
  }
  rt_applet_stop();
  /* surfaceDestroyed -> nativeDestroy: the engine's own teardown (it flushes
   * its save files there). */
  {
    fn_void destroy = (fn_void)lookup(s_pfx, "GameRenderer_nativeDestroy");
    if (destroy)
      destroy(g_jni_env, renderer);
  }
  debugPrintf("[nova2] exit after %llu frames\n", (unsigned long long)frame);
  log_flush_ring();
  (void)view_pause;
}

/* ---------------------------------------------------------------- focus */
void port_focus_lost(void) {
  if (!g_jni_env || !g_eng.cls)
    return;
  fn_void pause = (fn_void)lookup(s_pfx, "GameGLSurfaceView_nativePause");
  if (pause)
    pause(g_jni_env, g_eng.cls);
}

void port_focus_gained(void) {
  if (!g_jni_env || !g_eng.cls)
    return;
  fn_void resume = (fn_void)lookup(s_pfx, "GameGLSurfaceView_nativeResume");
  if (resume)
    resume(g_jni_env, g_eng.cls);
}

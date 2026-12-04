/* nova2.h -- what the port's files share. MIT. */
#ifndef NOVA2_H
#define NOVA2_H
#include <stddef.h>
#include <stdint.h>

#include "so_util.h"

extern so_module g_nova2_mod;

/* nova2_main.c: the data folder the engine reads, relative to the game root
 * ("gameloft/games/GloftN2HP"). NULL before port_run picks it. nova2_audio.c
 * and nova2_jni.c resolve file names against it. */
extern const char *g_nova2_data_dir;

/* The surface the ENGINE is told about. The build this port runs is the HD
 * release; the engine asks Java for the display size and lays its HUD out in
 * that space, and picks one of its own device profiles (800x480, 854x480,
 * 960x640) only to adjust a few layout constants. The port gives it the
 * window's own size by default; config.ini [display] render_size can pin it
 * to one of the engine's design sizes instead.
 *
 * Everything that talks to the engine -- touch coordinates, getWidth/
 * getHeight, nativeInit -- uses this space. */
#define NOVA2_ENGINE_W 1280
#define NOVA2_ENGINE_H 720

/* nova2_main.c: the size above (kept as variables for the log lines). */
extern int g_nova2_screen_w, g_nova2_screen_h;

/* The engine's own entry points, resolved from the module (nova2_main.c) and
 * used by the input layer. Pointers may be NULL: every use checks.
 *
 * The engine's touch/key entry points are the JNI natives the activity calls
 * (GLGame.nativeTouchPressed(int, int, int) and nativeSetOnKeyDown(int)), which
 * the port calls the same way.
 */
typedef struct Nova2Engine {
  void *app;                                  /* Application* (s_instance) */
  void (*touch_press)(void *env, void *cls, int x, int y, int id);
  void (*touch_move)(void *env, void *cls, int x, int y, int id);
  void (*touch_release)(void *env, void *cls, int x, int y, int id);
  void (*key_down)(void *env, void *cls, int code);
  void (*key_up)(void *env, void *cls, int code);
  void (*orient)(void *env, void *cls, float a, float b, float c);
  volatile int *touch_enabled;                /* isEnableTouch, if exported */
  void *env;                                  /* JNIEnv* and the jclass the */
  void *cls;                                  /* natives are called with */
} Nova2Engine;

/* nova2_scale.c: the engine's design-size frame lifted to the window on every
 * present, and the switch that steps aside while the intro draws the whole
 * window itself. */
void nova2_scale_present(void);
void nova2_scale_suspend(int on);

/* nova2_gl.c: the EGL window + GL context the game's GLSurfaceView would make
 * (libnova2.so links no EGL at all -- it draws through whatever context the
 * Java Activity gave it). */
int nova2_gl_init(void);
void nova2_gl_swap(void);
/* A bare present, for the intro player: it must not consume the engine's first
 * picture (dcr_boost_first_picture) or the launch ticks. */
void nova2_gl_present(void);
void nova2_gl_set_interval(int interval);
void nova2_gl_capture(void);
const char *nova2_gl_error(void);
void nova2_gl_size(int *w, int *h);
/* Frame boundary counter for the trace lines. */
void nova2_gl_frame_tick(void);
/* nova2_gl.c: locate a HUD marker by colour in the last frame (design
 * coordinates). 0: found, -1: not on screen. */
int nova2_gl_find_orange(int *ox, int *oy);
/* nova2_gl_oes.c: log the next N draws with their full state. */
void nova2_gl_trace(int draws);

/* nova2_intro.c: the intro movie, played before the engine starts (on Android
 * the separate MyVideoView activity played /sdcard/.../GLVideo.mp4; the port
 * has no MP4 decoder, so this is the port's own player over an MJPEG the player
 * converts with tools/make_intro.py). */
int nova2_intro_play(void);

/* nova2_input.c: controllers and the touch screen -> the engine. */
void nova2_input_init(void);
void nova2_input_poll(Nova2Engine *eng);

/* nova2_swp.c: the engine's SWP instructions rewritten for an ARMv8 CPU.
 * Call between so_map_writable() and so_finalize(). Returns the sites patched. */
int nova2_fix_swp(so_module *mod);
/* nova2_pak.c: log what the engine's archive readers hold (writable phase). */
int nova2_probe_pak(so_module *mod);

/* nova2_path.c: the data folder the engine expects vs. the one on the card. */
const char *nova2_fix_data_path(const char *real, char *out, size_t cap);
int nova2_data_files_present(const char *dir);

/* nova2_config.c: config.ini. */
typedef struct {
  int fps60;        /* 1: 60 fps, 0: 30 */
  float look_speed; /* right stick multiplier */
  int invert_y;     /* right stick Y inverted */
  int touch;        /* touch screen passed to the game */
  int upscale;      /* 1: engine at its design size lifted to the window */
  int render_size;  /* accepted and ignored: the surface is always 854x480 */
  int present;      /* 0 fill (stretched), 1 fit (aspect kept, bars) */
  int viewport_fix; /* 1: rewrite the engine's viewport to the window */
  int fbo_present;  /* 1: render into an offscreen FBO and present that */
  int no_scissor;   /* 1: ignore the engine's scissor rectangles (experiment) */
  float zoom;       /* enlarge the presented frame about its centre */
  int offset_x, offset_y; /* shift the presented frame, in pixels */
  int touch_native; /* 0: scaled into the surface (default), 1: panel pixels as-is */
  int stretch_ui;   /* 1: stretch the engine's 2D pass to the whole window */
  int touch_space;  /* 0: screen pixels, 1: the 2D projection's own space */
  float touch_x_scale, touch_y_scale;   /* calibration, identity by default */
  float touch_x_offset, touch_y_offset;
  int gl_log;       /* verbose GL draw/texture diagnostics (bring-up only) */
  int model_fix;    /* 1: single-texture fix for the 3D materials; 0: engine as-is */
  int tex_fix;      /* 1: compressed-texture workarounds; 0: engine as-is */
  int language;     /* 0 en, 1 fr, 2 de, 3 es, 4 it, 5 jp, 6 pt, 7 zh */
} Nova2Config;
extern Nova2Config g_nova2_cfg;
extern int g_nova2_hud_w, g_nova2_hud_h;

void nova2_audio_stats(void);

#endif /* NOVA2_H */

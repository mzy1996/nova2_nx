/* nova2_gl.c -- the GL context the game's Java side would have made.
 *
 * On Android the activity sets a GameGLSurfaceView; its GameRenderer
 * makes the EGL context (ES 1.1: onSurfaceCreated takes a GL10) and calls
 * GameRenderer.nativeInit/nativeRender from the render thread.
 * libnova2.so itself links no EGL: every gl* call it makes is
 * OpenGL ES 1.1 fixed function (glMatrixMode, glLight*, glTexEnv*,
 * glVertexPointer + glDrawArrays, the OES framebuffer extension).
 *
 * So this port makes the context ONCE, before the engine's init, and the
 * engine's own Irrlicht GL driver (irr::createDevice with its ES driver type)
 * draws into it. The context is created as ES 1.1: an ES 2 context has no
 * fixed-function pipeline at all, and the engine would render nothing.
 *
 * Through the runtime's b_egl* entry points, so this file builds with either
 * renderer: gl_mesa.c (Mesa/nouveau, the real one) or gl_null.c. MIT.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <switch.h>

#include "dcr_boost.h"
#include "dcr_path.h"
#include "gl_layer.h"
#include "rt_window.h"
#include "util.h"

#include "nova2.h"

typedef int32_t EGLint;
typedef uint32_t EGLBoolean;
#define EGL_SUCCESS                0x3000
#define EGL_ALPHA_SIZE             0x3021
#define EGL_BLUE_SIZE              0x3022
#define EGL_GREEN_SIZE             0x3023
#define EGL_RED_SIZE               0x3024
#define EGL_DEPTH_SIZE             0x3025
#define EGL_STENCIL_SIZE           0x3026
#define EGL_SURFACE_TYPE           0x3033
#define EGL_NONE                   0x3038
#define EGL_RENDERABLE_TYPE        0x3040
#define EGL_CONTEXT_CLIENT_VERSION 0x3098
#define EGL_WINDOW_BIT             0x0004
#define EGL_OPENGL_ES_BIT          0x0001
#define EGL_OPENGL_ES2_BIT         0x0004

void *b_eglGetDisplay(void *native);
EGLBoolean b_eglInitialize(void *dpy, EGLint *major, EGLint *minor);
EGLint b_eglGetError(void);
EGLBoolean b_eglChooseConfig(void *dpy, const EGLint *attrs, void **configs, EGLint cap,
                             EGLint *num);
void *b_eglCreateWindowSurface(void *dpy, void *cfg, void *win, const EGLint *attrs);
void *b_eglCreateContext(void *dpy, void *cfg, void *share, const EGLint *attrs);
EGLBoolean b_eglMakeCurrent(void *dpy, void *draw, void *read, void *ctx);
EGLBoolean b_eglSwapInterval(void *dpy, EGLint interval);
EGLBoolean b_eglSwapBuffers(void *dpy, void *surface);

static void *s_dpy, *s_surf, *s_ctx;
static int s_w, s_h;
static int s_es1;
static char s_err[96];

const char *nova2_gl_error(void) { return s_err[0] ? s_err : "unknown"; }

void nova2_gl_size(int *w, int *h) {
  if (w)
    *w = s_w;
  if (h)
    *h = s_h;
}

/* Mesa can cache what it compiles; the ES 1 path compiles no GLSL, but the
 * variable is harmless and keeps a future ES 2 fallback quick. */
static void set_shader_cache_dir(void) {
  static char dir[192];
  snprintf(dir, sizeof dir, "%s/mesa_cache", dcr_game_root());
  mkdir(dir, 0777);
  setenv("MESA_GLSL_CACHE_DISABLE", "0", 1);
  setenv("MESA_GLSL_CACHE_DIR", dir, 1);
}

/* Log what the driver says and what the layer hands out for the entry points
 * the engine cannot run without: glMatrixMode is the ES 1 fixed pipeline's
 * marker (NULL from an ES 2-only driver), the framebuffer OES pair is the
 * engine's render target. */
static void probe(const char *when) {
  typedef const unsigned char *(*get_str_fn)(unsigned);
  get_str_fn get_str = (get_str_fn)dcr_gl_lookup("glGetString");
  if (get_str) {
    const char *vendor = (const char *)get_str(0x1F00);
    const char *renderer = (const char *)get_str(0x1F01);
    const char *version = (const char *)get_str(0x1F02);
    debugPrintf("[egl] %s: vendor %s | renderer %s | version %s\n", when, vendor ? vendor : "?",
                renderer ? renderer : "?", version ? version : "?");
  } else {
    debugPrintf("[egl] %s: no glGetString\n", when);
  }
  debugPrintf("[egl] %s: glMatrixMode %p, glGenFramebuffersOES %p, glLightfv %p, glTexEnvx %p\n",
              when, (void *)dcr_gl_lookup("glMatrixMode"),
              (void *)dcr_gl_lookup("glGenFramebuffersOES"), (void *)dcr_gl_lookup("glLightfv"),
              (void *)dcr_gl_lookup("glTexEnvx"));
}

int nova2_gl_init(void) {
  set_shader_cache_dir();
  probe("before a context");

  s_dpy = b_eglGetDisplay(NULL);
  if (!s_dpy || !b_eglInitialize(s_dpy, NULL, NULL)) {
    snprintf(s_err, sizeof s_err, "no EGL display, error 0x%x", (unsigned)b_eglGetError());
    debugPrintf("[egl] %s\n", s_err);
    return -1;
  }

  /* N.O.V.A. 2's engine is an OpenGL ES **2.0** renderer: it imports the whole
   * shader/VBO/FBO set (glCreateProgram, glShaderSource, glLinkProgram,
   * glUseProgram, glUniformMatrix4fv, glBindFramebuffer, glGenBuffers, ...)
   * plus glCompressedTexImage2D, and only a handful of the fixed-function ES 1
   * calls it also links (glMatrixMode, glLoadIdentity, glShadeModel) survive in
   * a few untouched compatibility paths. So the config and the context the
   * game's own GLSurfaceView would have made are ES 2: RGBA8888 + D24S8, which
   * is the Adreno 205 it was built for.
   *
   * The ES 1.1 config is kept only as a last resort: if the driver offers no
   * ES 2 renderable the port still boots and says so in debug.log instead of
   * dying here. */
  static const EGLint cfg_es2[] = {
      EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
      EGL_RED_SIZE,        8,                  EGL_GREEN_SIZE,   8,
      EGL_BLUE_SIZE,       8,                  EGL_ALPHA_SIZE,   8,
      EGL_DEPTH_SIZE,      24,                 EGL_STENCIL_SIZE, 8,
      EGL_NONE};
  static const EGLint cfg_es2_d16[] = {
      EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
      EGL_RED_SIZE,        8,                  EGL_GREEN_SIZE,   8,
      EGL_BLUE_SIZE,       8,                  EGL_DEPTH_SIZE,   16,
      EGL_NONE};
  static const EGLint cfg_es1[] = {
      EGL_RENDERABLE_TYPE, EGL_OPENGL_ES_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
      EGL_RED_SIZE,        8,                 EGL_GREEN_SIZE,    8,
      EGL_BLUE_SIZE,       8,                 EGL_ALPHA_SIZE,    8,
      EGL_DEPTH_SIZE,      24,                EGL_STENCIL_SIZE,  8,
      EGL_NONE};

  void *cfg = NULL;
  EGLint n = 0;
  if (b_eglChooseConfig(s_dpy, cfg_es2, &cfg, 1, &n) && n >= 1) {
    s_es1 = 0;
    debugPrintf("[egl] config: ES2 RGBA8888 D24S8\n");
  } else if (b_eglChooseConfig(s_dpy, cfg_es2_d16, &cfg, 1, &n) && n >= 1) {
    s_es1 = 0;
    debugPrintf("[egl] config: ES2 RGB888 D16\n");
  } else if (b_eglChooseConfig(s_dpy, cfg_es1, &cfg, 1, &n) && n >= 1) {
    s_es1 = 1;
    debugPrintf("[egl] config: ES1 RGBA8888 D24S8 -- FALLBACK, the engine needs ES 2\n");
  }
  if (!cfg) {
    snprintf(s_err, sizeof s_err, "no usable window config (last error 0x%x)",
             (unsigned)b_eglGetError());
    debugPrintf("[egl] %s\n", s_err);
    return -1;
  }

  s_surf = b_eglCreateWindowSurface(s_dpy, cfg, nwindowGetDefault(), NULL);
  if (!s_surf) {
    snprintf(s_err, sizeof s_err, "no window surface, error 0x%x", (unsigned)b_eglGetError());
    debugPrintf("[egl] %s\n", s_err);
    return -1;
  }

  static const EGLint ctx1[] = {EGL_CONTEXT_CLIENT_VERSION, 1, EGL_NONE};
  static const EGLint ctx2[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
  if (!s_es1) {
    s_ctx = b_eglCreateContext(s_dpy, cfg, NULL, ctx2);
    if (!s_ctx || !b_eglMakeCurrent(s_dpy, s_surf, s_surf, s_ctx)) {
      debugPrintf("[egl] no GLES 2 context (error 0x%x)\n", (unsigned)b_eglGetError());
      s_ctx = NULL;
    }
  } else {
    s_ctx = b_eglCreateContext(s_dpy, cfg, NULL, ctx1);
    if (s_ctx && !b_eglMakeCurrent(s_dpy, s_surf, s_surf, s_ctx))
      s_ctx = NULL;
  }
  if (!s_ctx) {
    snprintf(s_err, sizeof s_err, "no GLES context, error 0x%x", (unsigned)b_eglGetError());
    debugPrintf("[egl] %s\n", s_err);
    return -1;
  }
  nova2_gl_set_interval(g_nova2_cfg.fps60 ? 1 : 2);
  probe("with the context");

  int w = 0, h = 0;
  dcr_window_size(&w, &h);
  s_w = w;
  s_h = h;
  debugPrintf("[egl] GLES %d context, %dx%d, %d fps%s\n", s_es1 ? 1 : 2, w, h,
              g_nova2_cfg.fps60 ? 60 : 30, DCR_GL_MESA ? "" : " (null renderer: nothing is drawn)");
  return 0;
}

void nova2_gl_set_interval(int interval) {
  if (s_dpy)
    b_eglSwapInterval(s_dpy, interval);
}

void nova2_gl_capture(void) {
  dcr_gl_request_capture();
  debugPrintf("[gl] capture requested\n");
}


/* The intro player's own present: a bare swap, so that the engine's first real
 * frame is still the one dcr_boost_first_picture() sees. MC2BP_NX splits it the
 * same way (mc2_gl_present vs mc2_gl_swap) and its intro calls the bare one. */
void nova2_gl_present(void) {
  if (s_dpy && s_surf)
    b_eglSwapBuffers(s_dpy, s_surf);
}

void nova2_gl_swap(void) {
  static int first = 1;
  if (first) {
    first = 0;
    dcr_boost_first_picture();
  }
  /* The engine drew into the bottom-left 854x480; lift it to the window before
   * the buffer is presented (suspended while the intro draws full-window). */
  /* The game's frame lives in the port's framebuffer; put it on the window as
   * one quad, scaled to fit (present = fit) or stretched (fill). */
  {
    extern int nova2_present_active(void);
    extern void nova2_present_frame(int win_w, int win_h, int fit);
    if (nova2_present_active()) {
      int ww = 0, wh = 0;
      dcr_window_size(&ww, &wh);
      nova2_present_frame(ww, wh, g_nova2_cfg.present == 1);
    } else {
      nova2_scale_present();
    }
  }
  nova2_gl_frame_tick();
  b_eglSwapBuffers(s_dpy, s_surf);
  dcr_boost_launch_tick();
}

/* The contextual-action prompt is drawn by the HUD wherever its object is, so
 * a fixed tap point cannot hit it. The icon is a saturated orange glyph on a
 * dark plate -- very different from the sand -- so the last frame is scanned
 * for it and its centre is returned in design coordinates. Called on the X
 * press, before the next frame is rendered. */
int nova2_gl_find_orange(int *ox, int *oy) {
  typedef void (*read_fn)(int, int, int, int, unsigned, unsigned, void *);
  static read_fn read_px;
  static int looked;
  if (!looked) {
    read_px = (read_fn)dcr_gl_lookup("glReadPixels");
    looked = 1;
  }
  if (!read_px || s_w <= 0 || s_h <= 0 || !ox || !oy)
    return -1;
  const int x0 = s_w * 26 / 100, x1 = s_w * 74 / 100;
  const int y0 = s_h * 6 / 100, y1 = s_h * 80 / 100;
  const int rw = x1 - x0, rh = y1 - y0;
  unsigned char *buf = malloc((size_t)rw * (size_t)rh * 4);
  if (!buf)
    return -1;
  read_px(x0, y0, rw, rh, 0x1908u, 0x1401u, buf);
  long sx = 0, sy = 0, n = 0;
  for (int y = 0; y < rh; y++) {
    const unsigned char *row = buf + (size_t)y * (size_t)rw * 4;
    for (int x = 0; x < rw; x++) {
      const int r = row[x * 4 + 0], g = row[x * 4 + 1], b = row[x * 4 + 2];
      if (r > 200 && g > 95 && g < 180 && b < 80 && (r - g) > 70 && (g - b) > 50) {
        sx += x, sy += y, n++;
      }
    }
  }
  free(buf);
  if (n < 250)
    return -1; /* no prompt on screen: the caller falls back */
  const int cx = x0 + (int)(sx / n);
  const int cy_gl = y0 + (int)(sy / n);
  const int cy = s_h - 1 - cy_gl; /* GL origin is bottom-left, design is top-down */
  *ox = (int)((float)cx * (float)NOVA2_ENGINE_W / (float)s_w);
  *oy = (int)((float)cy * (float)NOVA2_ENGINE_H / (float)s_h);
  debugPrintf("[input] interact icon at window %d,%d -> design %d,%d (%ld px)\n", cx, cy, *ox, *oy,
              n);
  return 0;
}

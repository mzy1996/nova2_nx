/* nova2_gl_oes.c -- the GL entry points the engine imports that Mesa's AArch32
 * build may not hand out by name, plus the port's GL-side workarounds for
 * this engine and the diagnostics the bring-up needs.
 *
 * libsandstorm.so imports 97 gl* entry points, all OpenGL ES 1.1: the fixed
 * pipeline, the client arrays, the OES framebuffer extension. Mesa's glapi
 * carries the ES 1 API and the OES aliases, so eglGetProcAddress is expected
 * to serve them; this file is the safety net for the ones it does not, and
 * the place where the fixes measured on hardware live:
 *
 *   - glXxxOES with a core equivalent is served by the core entry;
 *   - anything else the backend cannot name becomes a logging no-op;
 *   - mipmap min filters are forced to GL_LINEAR: the engine builds its own
 *     mip chains and on Mesa's ES 1 path they came out banded (the world was
 *     a mess of stripes until level 0 only was sampled);
 *   - RGBA4444 textures are expanded to RGBA8888 before they reach Mesa;
 *   - GL_COMBINE in the texture env is replaced by GL_MODULATE (ES 1 has
 *     COMBINE only as an extension; this is the multi-textured model path).
 *
 * The logging is bounded and only reports changes: viewport/scissor values,
 * one line per distinct draw state (with the bound texture's size and the
 * client array pointers), the first texture uploads with their average colour,
 * and the texture env settings the engine asks for.
 *
 * MIT.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/stat.h>

#include "dcr_path.h"
#include "gl_layer.h"
#include "nova2.h"
#include "util.h"

typedef struct {
  const char *oes;
  const char *core;
} Alias;

static const Alias k_aliases[] = {
    {"glBindFramebufferOES", "glBindFramebuffer"},
    {"glBindRenderbufferOES", "glBindRenderbuffer"},
    {"glCheckFramebufferStatusOES", "glCheckFramebufferStatus"},
    {"glDeleteFramebuffersOES", "glDeleteFramebuffers"},
    {"glDeleteRenderbuffersOES", "glDeleteRenderbuffers"},
    {"glFramebufferRenderbufferOES", "glFramebufferRenderbuffer"},
    {"glFramebufferTexture2DOES", "glFramebufferTexture2D"},
    {"glGenFramebuffersOES", "glGenFramebuffers"},
    {"glGenRenderbuffersOES", "glGenRenderbuffers"},
    {"glGetFramebufferAttachmentParameterivOES", "glGetFramebufferAttachmentParameteriv"},
    {"glRenderbufferStorageOES", "glRenderbufferStorage"},
    {"glGenerateMipmapOES", "glGenerateMipmap"},
    {"glBlendEquationOES", "glBlendEquation"},
    {"glBlendEquationSeparateOES", "glBlendEquationSeparate"},
    {"glBlendFuncSeparateOES", "glBlendFuncSeparate"},
    {"glTexImage3DOES", "glTexImage3D"},
    {"glTexSubImage3DOES", "glTexSubImage3D"},
    {"glCompressedTexImage3DOES", "glCompressedTexImage3D"},
    {"glCompressedTexSubImage3DOES", "glCompressedTexSubImage3D"},
    {"glMapBufferOES", "glMapBufferRange"},
    {"glUnmapBufferOES", "glUnmapBuffer"},
    {"glTexGenfOES", "glTexGenf"},
    {"glTexGenfvOES", "glTexGenfv"},
    {"glTexGeniOES", "glTexGeni"},
    {"glTexGenivOES", "glTexGeniv"},
    {"glGetTexGenfvOES", "glGetTexGenfv"},
    {"glGetTexGenivOES", "glGetTexGeniv"},
    {"glIsRenderbufferOES", "glIsRenderbuffer"},
    {"glIsFramebufferOES", "glIsFramebuffer"},
};
#define NALIASES (sizeof k_aliases / sizeof k_aliases[0])

/* ------------------------------------------------------------- constants */
#define GL_TEXTURE_2D            0x0DE1u
#define GL_RGBA                  0x1908u
#define GL_UNSIGNED_BYTE         0x1401u
#define GL_UNSIGNED_SHORT_4444   0x8033u
#define GL_TEXTURE_ENV           0x2300u
#define GL_TEXTURE_ENV_MODE      0x2200u
#define GL_MODULATE              0x2100u
#define GL_REPLACE               0x1E01u
#define GL_COMBINE               0x8570u
#define GL_TEXTURE_MIN_FILTER    0x2801u
#define GL_TEXTURE_BINDING_2D    0x8069u
#define GL_LIGHTING              0x0B50u
#define GL_LIGHT0                0x4000u
#define GL_COLOR_MATERIAL        0x0B57u
#define GL_DEPTH_TEST            0x0B71u
#define GL_BLEND                 0x0BE2u
#define GL_ALPHA_TEST            0x0BC0u
#define GL_CULL_FACE             0x0B44u
#define GL_FOG                   0x0C32u
#define GL_SCISSOR_TEST          0x0C11u
#define GL_STENCIL_TEST          0x0B90u
#define GL_TRIANGLE_STRIP        0x0005u
#define GL_VERTEX_ARRAY          0x8074u
#define GL_TEXTURE_COORD_ARRAY   0x8078u
#define GL_COLOR_ARRAY           0x8076u
#define GL_NORMAL_ARRAY          0x8075u

/* ---------------------------------------------------------------- helpers */
static int s_missing;
static void gl_missing(void) {
  if (s_missing < 64) {
    s_missing++;
    debugPrintf("[gl] an entry the GL backend does not have was called\n");
  }
}

static void (*s_real_getiv)(unsigned, int *);
static void (*s_real_getfv)(unsigned, float *);
static void getf(unsigned pname, float *out) {
  out[0] = out[1] = out[2] = out[3] = 0.0f;
  if (s_real_getfv)
    s_real_getfv(pname, out);
}
static int geti(unsigned pname) {
  int v = 0;
  if (s_real_getiv)
    s_real_getiv(pname, &v);
  return v;
}

/* ------------------------------------------------------- texture records */
typedef struct {
  unsigned id;
  int w, h;
  unsigned fmt, type;
} TexRec;
static TexRec s_texmap[128];
static int s_ntex;

static void texmap_note(unsigned id, int w, int h, unsigned fmt, unsigned type) {
  for (int i = 0; i < s_ntex; i++)
    if (s_texmap[i].id == id) {
      s_texmap[i].w = w, s_texmap[i].h = h, s_texmap[i].fmt = fmt, s_texmap[i].type = type;
      return;
    }
  if (s_ntex < (int)(sizeof s_texmap / sizeof s_texmap[0])) {
    s_texmap[s_ntex++] = (TexRec){id, w, h, fmt, type};
  }
}

/* ------------------------------------------------ viewport / scissor trace */
static void (*s_real_viewport)(int, int, int, int);
static int s_vp_logged;
/* the 2D pass: its ortho size and whether the window is bound */
static float s_ortho_w, s_ortho_h;
static float s_q_m0, s_q_m5, s_q_m13;
static int s_bound_fbo;
static int s_ui_stretch_logged;
/* where the engine's frame ended up on screen, for the input mapping */
static int s_frame_x, s_frame_y, s_frame_w, s_frame_h;
static int s_last_proj_ortho;

static void wrap_glViewport(int x, int y, int w, int h) {
  /* The engine asks for its own design surface; the window is bigger and the
   * GPU can do the stretch for free. Only that exact rectangle is rewritten --
   * the engine's render targets (1024x1024, 960x640) must stay as they are. */
  int win_w = 0, win_h = 0;
  nova2_gl_size(&win_w, &win_h);
  /* The 2D pass: the engine projects into its own ortho size (960x640 on a
   * 1280x720 surface, measured), and sets a viewport of exactly that size, so
   * the UI covers only that part of the window. Rewriting THAT rectangle to the
   * whole window makes the UI fill the screen. Only when the window is bound
   * and the rectangle equals the ortho we just observed -- the engine's render
   * targets are 960x640 and 1024x1024 too, and stretching those would break
   * everything downstream. */
  /* The 2D pass. The engine lays the UI out for its surface (g_nova2_screen,
   * 854x480) but projects it into a bigger ortho (measured: 960x640 on a
   * 1280x720 surface), so the UI covers only 854/960 of the width and 480/640
   * of the height of whatever viewport it gets.
   *
   * Giving the ortho a viewport that is larger than the window by exactly that
   * ratio makes the 854x480 part land on the whole window: the extra is clipped
   * by GL. With the ortho's y running downwards the visible slice is the top
   * one, which is where the UI is anchored -- so no offset is needed.
   *
   * Only when the window is bound and the LAST projection was an ortho: the 3D
   * passes have their own perspective projection and their own viewport, and
   * rewriting those would break the world.
   */
  if (g_nova2_cfg.stretch_ui && s_bound_fbo == 0 && s_last_proj_ortho && x == 0 && y == 0 &&
      win_w > 0 && win_h > 0 && s_ortho_w > 1.0f && s_ortho_h > 1.0f && g_nova2_screen_w > 0 &&
      g_nova2_screen_h > 0) {
    const int vw = (int)((float)win_w * s_ortho_w / (float)g_nova2_screen_w + 0.5f);
    const int vh = (int)((float)win_h * s_ortho_h / (float)g_nova2_screen_h + 0.5f);
    if (vw != w || vh != h) {
      if (!s_ui_stretch_logged) {
        s_ui_stretch_logged = 1;
        debugPrintf("[gl] 2D pass: viewport %dx%d -> %dx%d so the UI covers %dx%d "
                    "(ortho %.0fx%.0f, surface %dx%d)\n",
                    w, h, vw, vh, win_w, win_h, (double)s_ortho_w, (double)s_ortho_h,
                    g_nova2_screen_w, g_nova2_screen_h);
      }
      x = 0;
      y = 0;
      w = vw;
      h = vh;
    }
  } else if (win_w > 0 && win_h > 0 && x == 0 && y == 0 && w == g_nova2_screen_w &&
      h == g_nova2_screen_h) {
    /* No "win != w" guard here: when the surface already equals the window
     * that test was false and the whole branch -- including display.zoom --
     * was skipped, so a zoom of 1.33 changed nothing at all. */
    if (g_nova2_cfg.present == 1) {
      /* fit: scale the engine's frame up as far as it goes WITHOUT changing
       * its shape, and centre it. 960x640 into 1280x720 is 1.125x -> 1080x720
       * with a 100 px bar on each side: no distortion at all.
       *
       * (Stretching to the whole window instead is the default and is 18.5%
       * wider, which is why circles came out slightly oval and the text a
       * little wide.) */
      const float sx = (float)win_w / (float)w;
      const float sy = (float)win_h / (float)h;
      const float sc = sx < sy ? sx : sy;
      const int vw = (int)((float)w * sc + 0.5f);
      const int vh = (int)((float)h * sc + 0.5f);
      x = (win_w - vw) / 2;
      y = (win_h - vh) / 2;
      w = vw;
      h = vh;
    } else {
      /* zoom: enlarge the frame about its centre. The engine keeps the surface
       * where its anchors are correct, and the menus get bigger at the cost of
       * the outer few percent of the picture. */
      const float z = g_nova2_cfg.zoom > 0.05f ? g_nova2_cfg.zoom : 1.0f;
      const int vw = (int)((float)win_w * z + 0.5f);
      const int vh = (int)((float)win_h * z + 0.5f);
      {
        static int said;
        if (said < 3) {
          said++;
          debugPrintf("[gl] 2D zoom %.3f -> viewport %dx%d at %d,%d (window %dx%d, surface %dx%d)\n",
                      (double)z, vw, vh, (win_w - vw) / 2, (win_h - vh) / 2, win_w, win_h,
                      g_nova2_screen_w, g_nova2_screen_h);
        }
      }
      x = (win_w - vw) / 2;
      y = (win_h - vh) / 2;
      w = vw;
      h = vh;
    }
  }
  static int lx = -1, ly = -1, lw = -1, lh = -1;
  if (s_vp_logged < 48 && (x != lx || y != ly || w != lw || h != lh)) {
    s_vp_logged++;
    lx = x, ly = y, lw = w, lh = h;
    debugPrintf("[gl] glViewport(%d, %d, %d, %d)\n", x, y, w, h);
  }
  /* The PS Vita port compensates the engine's anchors with explicit offsets
   * (RX/BY/CX/CY in its main.c) for controls whose position moves with the
   * engine surface. The same idea applied to the frame: shift the whole
   * picture so the composition lands where it belongs. */
  x += g_nova2_cfg.offset_x;
  y += g_nova2_cfg.offset_y;
  if (w == g_nova2_screen_w || h == g_nova2_screen_h || w > g_nova2_screen_w) {
    s_frame_x = x;
    s_frame_y = y;
    s_frame_w = w;
    s_frame_h = h;
  }
  if (s_real_viewport)
    s_real_viewport(x, y, w, h);
}

static void (*s_real_scissor)(int, int, int, int);
static int s_sc_logged;
static void wrap_glScissor(int x, int y, int w, int h) {
  static int lx = -1, ly = -1, lw = -1, lh = -1;
  /* Every value, not just the distinct ones: a scissor that lands on the wrong
   * row is exactly how one image ends up sliced into two bands. */
  if (s_sc_logged < 24) {
    s_sc_logged++;
    debugPrintf("[gl] scissor(%d, %d, %d, %d) win %dx%d surface %dx%d\n", x, y, w, h, g_nova2_screen_w,
                g_nova2_screen_h, g_nova2_screen_w, g_nova2_screen_h);
  }
  if (g_nova2_cfg.no_scissor) {
    /* experiment: never clip. If the duplicated band disappears, the engine's
     * scissor is what was slicing the frame. */
    if (s_real_scissor)
      s_real_scissor(0, 0, 100000, 100000);
    return;
  }
  if (s_sc_logged < 32 && (x != lx || y != ly || w != lw || h != lh)) {
    s_sc_logged++;
    lx = x, ly = y, lw = w, lh = h;
    debugPrintf("[gl] glScissor(%d, %d, %d, %d)\n", x, y, w, h);
  }
  if (s_real_scissor)
    s_real_scissor(x, y, w, h);
}

/* ------------------------------------------------------ client array trace */
static void (*s_real_cptr)(int, unsigned, int, const void *);
static void *s_cptr;
static int s_csize, s_cstride;
static unsigned s_last_bind;
static void (*s_real_bindtex)(unsigned, unsigned);
static void wrap_glBindTexture(unsigned target, unsigned id) {
  s_last_bind = id;
  if (s_real_bindtex)
    s_real_bindtex(target, id);
}

static void (*s_real_vptr)(int, unsigned, int, const void *);
static void (*s_real_tptr)(int, unsigned, int, const void *);
static void *s_vptr, *s_tptr;
static int s_vsize, s_tstride, s_vstride, s_tsize;

static void wrap_glVertexPointer(int size, unsigned type, int stride, const void *ptr) {
  s_vptr = (void *)ptr, s_vsize = size, s_vstride = stride;
  if (s_real_vptr)
    s_real_vptr(size, type, stride, ptr);
}

static void wrap_glColorPointer(int size, unsigned type, int stride, const void *ptr) {
  s_cptr = (void *)ptr, s_csize = size, s_cstride = stride;
  if (s_real_cptr)
    s_real_cptr(size, type, stride, ptr);
}

static void wrap_glTexCoordPointer(int size, unsigned type, int stride, const void *ptr) {
  s_tptr = (void *)ptr, s_tsize = size, s_tstride = stride;
  if (s_real_tptr)
    s_real_tptr(size, type, stride, ptr);
}

/* ------------------------------------------------------------------ draws */
static void (*s_real_drawarrays)(unsigned, int, int);
static void (*s_real_drawelements)(unsigned, int, unsigned, const void *);
static int s_draw_logged;

typedef struct {
  int bind0, on0, env0, bind1, on1, env1, light, mode, unit;
} Seen;
static Seen s_seen[96];

static int s_forced;
static void (*s_act_tex)(unsigned);
static void (*s_enable)(unsigned);
static void (*s_disable)(unsigned);
static unsigned char (*s_isen)(unsigned);
static int s_force_ready;

static void force_init(void) {
  if (s_force_ready)
    return;
  s_act_tex = (void (*)(unsigned))dcr_gl_lookup("glActiveTexture");
  s_enable = (void (*)(unsigned))dcr_gl_lookup("glEnable");
  s_disable = (void (*)(unsigned))dcr_gl_lookup("glDisable");
  s_isen = (unsigned char (*)(unsigned))dcr_gl_lookup("glIsEnabled");
  s_force_ready = 1;
}


static int s_trace_left;
static unsigned s_frame_no;

void nova2_gl_trace(int draws) { s_trace_left = draws > 0 ? draws : 0; }

void nova2_gl_frame_tick(void) { s_frame_no++; }

static void draw_state(const char *what, int count) {
  /* Off by default: the state queries below cost about ten GL calls per draw,
   * which the game cannot spare at 60 fps. [debug] gl_log turns them back on. */
  if (!g_nova2_cfg.gl_log && !s_trace_left)
    return;
  if (!s_trace_left && s_draw_logged >= 96)
    return; /* the dedup table is full; tracing keeps going regardless */
  typedef unsigned char (*isen_fn)(unsigned);
  isen_fn isen = (isen_fn)dcr_gl_lookup("glIsEnabled");
  const int texon = isen ? isen(GL_TEXTURE_2D) : -1;
  const int bind = geti(GL_TEXTURE_BINDING_2D);
  const int unit = geti(0x84E0u /*GL_ACTIVE_TEXTURE*/);
  const int client = geti(0x84E1u /*GL_CLIENT_ACTIVE_TEXTURE*/);
  const int vtx = geti(GL_VERTEX_ARRAY), texc = geti(GL_TEXTURE_COORD_ARRAY);
  const int col = geti(GL_COLOR_ARRAY);
  const int light = isen ? isen(GL_LIGHTING) : -1;
  const int light0 = isen ? isen(GL_LIGHT0) : -1;
  const int colmat = isen ? isen(GL_COLOR_MATERIAL) : -1;
  int mode = -1;
  {
    typedef void (*gette_fn)(unsigned, unsigned, int *);
    gette_fn gte = (gette_fn)dcr_gl_lookup("glGetTexEnviv");
    if (gte)
      gte(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, &mode);
  }
  const int depth = isen ? isen(GL_DEPTH_TEST) : -1;
  const int blend = isen ? isen(GL_BLEND) : -1;
  float m[16];
  getf(0x0BA7u /*GL_PROJECTION_MATRIX*/, m);
  int w0 = 0, h0 = 0, w1 = 0, h1 = 0;
  int b0 = 0, on0 = 0, e0 = -1, b1 = 0, on1 = 0, e1 = -1;
  if (s_act_tex) {
    const int prev = geti(0x84E0u);
    s_act_tex(0x84C0u);
    b0 = geti(GL_TEXTURE_BINDING_2D);
    on0 = isen ? isen(GL_TEXTURE_2D) : 0;
    if (isen)
      e0 = 0;
    s_act_tex(0x84C1u);
    b1 = geti(GL_TEXTURE_BINDING_2D);
    on1 = isen ? isen(GL_TEXTURE_2D) : 0;
    s_act_tex((unsigned)prev);
  }
  for (int i = 0; i < s_ntex; i++) {
    if ((int)s_texmap[i].id == b0)
      w0 = s_texmap[i].w, h0 = s_texmap[i].h;
    if ((int)s_texmap[i].id == b1)
      w1 = s_texmap[i].w, h1 = s_texmap[i].h;
  }
  for (int i = 0; i < s_draw_logged; i++)
    if (s_seen[i].bind0 == b0 && s_seen[i].on0 == on0 && s_seen[i].bind1 == b1 &&
        s_seen[i].on1 == on1 && s_seen[i].light == light && s_seen[i].unit == unit)
      if (!s_trace_left)
        return;
  if (s_draw_logged < (int)(sizeof s_seen / sizeof s_seen[0]))
    s_seen[s_draw_logged++] = (Seen){b0, on0, e0, b1, on1, e1, light, mode, unit};
  if (g_nova2_cfg.gl_log) {
    const int tracing = s_trace_left > 0;
    /* the viewport and the framebuffer go in the line: whether a screen is drawn
     * in one pass or two is exactly what a duplicated image turns on */
    {
      int vp[4] = {0, 0, 0, 0};
      typedef void (*giv_fn)(unsigned, int *);
      giv_fn giv = (giv_fn)dcr_gl_lookup("glGetIntegerv");
      if (giv)
        giv(0x0BA2u /*GL_VIEWPORT*/, vp);
      debugPrintf("[gl] vp=%d,%d,%d,%d fbo=%d\n", vp[0], vp[1], vp[2], vp[3], s_bound_fbo);
    }
    debugPrintf("[gl] draw%s f=%u %s n=%d: u0 %d/%d(%dx%d) u1 %d/%d(%dx%d) active 0x%x cli 0x%x "
                "arrays vtx %d texc %d col %d light %d light0 %d cm %d depth %d blend %d proj11 "
                "%.2f; vptr %p (%d/%d) tptr %p (%d/%d) cptr %p (%d/%d)\n",
                tracing ? "(trace)" : "", s_frame_no, what, count, on0, b0, w0, h0, on1, b1, w1,
                h1, unit,
                client, vtx, texc, col, light, light0, colmat, depth, blend, m[11], s_vptr,
                s_vsize, s_vstride, s_tptr, s_tsize, s_tstride, s_cptr, s_csize, s_cstride);
    if (tracing)
      s_trace_left--;
  }
}

static unsigned s_gate_seen[24];
static int s_gate_n;
static int s_simp_unit1;
static int s_simp_env = 0x2100;
static int s_simp_color;

/* The engine draws its 3D materials through multi-texturing with GL_COMBINE,
 * an extension in ES 1 that Mesa's fixed pipeline does not reproduce: the
 * model and the first-person weapon came out white. Turning unit 1 off for
 * those draws makes them show unit 0's diffuse texture. The gate is the
 * geometry, not a state heuristic: the real 3D meshes are interleaved
 * (position + normal + uv + colour, stride 20..36) and sample an RGBA atlas;
 * the 2D layers are stride 12 and the glyph atlases are GL_ALPHA. */
static void material_simplify(int count) {
  force_init();
  if (!g_nova2_cfg.model_fix)
    return;
  if (count < 24)
    return;
  const int texc_on = geti(GL_TEXTURE_COORD_ARRAY);
  const int vsize = geti(0x807Au /*GL_VERTEX_ARRAY_SIZE*/);
  const int vstride = geti(0x807Cu /*GL_VERTEX_ARRAY_STRIDE*/);
  force_init();
  if (!s_act_tex || !s_isen)
    return;
  const int prev = geti(0x84E0u);
  s_act_tex(0x84C0u);
  const int b0 = geti(GL_TEXTURE_BINDING_2D);
  s_act_tex((unsigned)prev);
  unsigned fmt = 0;
  for (int i = 0; i < s_ntex; i++)
    if ((int)s_texmap[i].id == b0)
      fmt = s_texmap[i].fmt;
  const int blend_on = s_isen ? s_isen(GL_BLEND) : 0;
  const int alpha_on = s_isen ? s_isen(GL_ALPHA_TEST) : 0;
  /* Blended 3D draws are overlays (the ADS scope among them): REPLACE there
   * throws away the tint/blend they rely on, so they keep the engine's own
   * material. The opaque meshes (models, world) keep the fix. */
  const int ok = (texc_on && vsize == 3 && vstride >= 20 && b0 != 0 && fmt == GL_RGBA &&
                  !blend_on && !alpha_on);
  {
    int seen = 0;
    for (int i = 0; i < s_gate_n; i++)
      if (s_gate_seen[i] == (unsigned)b0)
        seen = 1;
    if (!seen && s_gate_n < (int)(sizeof s_gate_seen / sizeof s_gate_seen[0])) {
      s_gate_seen[s_gate_n++] = (unsigned)b0;
      if (g_nova2_cfg.gl_log) {
        typedef unsigned char (*isen_fn)(unsigned);
        isen_fn isen = (isen_fn)dcr_gl_lookup("glIsEnabled");
        debugPrintf("[gl] model gate: n=%d b0=%d fmt=0x%x texc=%d vsize=%d vstride=%d "
                    "blend=%d depth=%d alpha=%d -> %s\n",
                    count, b0, fmt, texc_on, vsize, vstride,
                    isen ? isen(GL_BLEND) : -1, isen ? isen(GL_DEPTH_TEST) : -1,
                    isen ? isen(GL_ALPHA_TEST) : -1, ok ? "apply" : "skip");
      }
    }
  }
  if (!ok)
    return;
  {
    typedef void (*gette_fn)(unsigned, unsigned, int *);
    typedef void (*env_fn)(unsigned, unsigned, int);
    typedef void (*flag_fn)(unsigned);
    gette_fn gte = (gette_fn)dcr_gl_lookup("glGetTexEnviv");
    env_fn env = (env_fn)dcr_gl_lookup("glTexEnvi");
    flag_fn en = (flag_fn)dcr_gl_lookup("glEnable");
    flag_fn dis = (flag_fn)dcr_gl_lookup("glDisable");
    s_act_tex(0x84C0u);
    if (gte)
      gte(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, &s_simp_env);
    s_act_tex(0x84C1u);
    if (s_isen(GL_TEXTURE_2D)) {
      if (dis)
        dis(GL_TEXTURE_2D);
      s_simp_unit1 = 1;
    }
    s_act_tex(0x84C0u);
    if (en)
      en(GL_TEXTURE_2D);
    if (env)
      env(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (int)GL_REPLACE);
    if (s_isen(GL_COLOR_ARRAY)) {
      if (dis)
        dis(GL_COLOR_ARRAY);
      s_simp_color = 1;
    }
    s_act_tex((unsigned)prev);
  }
}

static void material_restore(void) {
  /* Called after every draw, including ones material_simplify turned down;
   * the GL pointers are only resolved by force_init(), so check first. */
  if (!s_act_tex || !s_isen)
    return;
  if (!s_simp_unit1 && !s_simp_color)
    return;
  if (s_simp_color) {
    typedef void (*flag_fn)(unsigned);
    flag_fn en = (flag_fn)dcr_gl_lookup("glEnableClientState");
    if (en)
      en(GL_COLOR_ARRAY);
    s_simp_color = 0;
  }
  const int prev = geti(0x84E0u);
  s_act_tex(0x84C0u);
  {
    typedef void (*env_fn)(unsigned, unsigned, int);
    env_fn env = (env_fn)dcr_gl_lookup("glTexEnvi");
    if (env)
      env(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, s_simp_env);
  }
  if (s_simp_unit1) {
    s_act_tex(0x84C1u);
    {
      typedef void (*flag_fn)(unsigned);
      flag_fn en = (flag_fn)dcr_gl_lookup("glEnable");
      if (en)
        en(GL_TEXTURE_2D);
    }
    s_simp_unit1 = 0;
  }
  s_act_tex((unsigned)prev);
}

static void quad_note(const char *kind, int count);

static void wrap_glDrawArrays(unsigned mode, int first, int count) {
  quad_note("arrays", count);
  draw_state("arrays", count);
  material_simplify(count);
  if (s_real_drawarrays)
    s_real_drawarrays(mode, first, count);
  material_restore();
}

static void wrap_glDrawElements(unsigned mode, int count, unsigned type, const void *indices) {
  quad_note("elems", count);
  draw_state("elements", count);
  material_simplify(count);
  if (s_real_drawelements)
    s_real_drawelements(mode, count, type, indices);
  material_restore();
}

/* -------------------------------------------------------------- textures */
static void (*s_real_teximg)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
static void (*s_real_texsub)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
static int s_tex_logged, s_sub_logged, s_nomip_logged, s_combine_logged;

static void tex_stats(int w, int h, unsigned fmt, unsigned type, const void *px) {
  if (!px || w <= 0 || h <= 0 || w > 4096 || h > 4096)
    return;
  const long n = (long)w * h;
  const long step = n / 512 + 1;
  unsigned long r = 0, g = 0, b = 0, k = 0;
  for (long i = 0; i < n; i += step) {
    unsigned rr, gg, bb;
    if (type == GL_UNSIGNED_SHORT_4444) {
      unsigned v = ((const unsigned short *)px)[i];
      rr = ((v >> 12) & 0xF) * 17, gg = ((v >> 8) & 0xF) * 17, bb = ((v >> 4) & 0xF) * 17;
    } else if (fmt == GL_RGBA && type == GL_UNSIGNED_BYTE) {
      const unsigned char *p = (const unsigned char *)px + i * 4;
      rr = p[0], gg = p[1], bb = p[2];
    } else {
      return;
    }
    r += rr, g += gg, b += bb, k++;
  }
  if (k)
    debugPrintf("[gl] tex %dx%d type 0x%x avg RGB %lu,%lu,%lu\n", w, h, type, r / k, g / k, b / k);
}

/* RGBA4444 -> RGBA8888: Mesa's ES 1 path took the 4444 atlases wrong (the
 * world was stripes until this). */
static unsigned char *expand_4444(const void *px, int w, int h) {
  if (!px || w <= 0 || h <= 0 || w > 4096 || h > 4096)
    return NULL;
  const long n = (long)w * h;
  unsigned char *out = malloc((size_t)n * 4);
  if (!out)
    return NULL;
  const unsigned short *in = (const unsigned short *)px;
  for (long i = 0; i < n; i++) {
    unsigned v = in[i];
    out[i * 4 + 0] = (unsigned char)(((v >> 12) & 0xF) * 17);
    out[i * 4 + 1] = (unsigned char)(((v >> 8) & 0xF) * 17);
    out[i * 4 + 2] = (unsigned char)(((v >> 4) & 0xF) * 17);
    out[i * 4 + 3] = (unsigned char)((v & 0xF) * 17);
  }
  return out;
}

/* Write one decoded texture out as a 24-bit BMP (plus its alpha as grey) so
 * the textures the game actually samples can be looked at on a PC. Used to
 * find out why the iron-sight texture renders white. Bounded: only the
 * square sizes the HUD/weapons use, at most ten files. */
static int s_dumped;

static void dump_texture(int w, int h, unsigned fmt, unsigned type, const void *px) {
  static int n128, n256, n512;
  if (!px || w != h)
    return;
  /* The first ten square uploads were all 512x512 placeholders, so cap by
   * size: the sight/weapon atlases are the small ones. */
  if (w == 128 && n128 < 8)
    n128++;
  else if (w == 256 && n256 < 8)
    n256++;
  else if (w == 512 && n512 < 4)
    n512++;
  else
    return;
  const long n = (long)w * h;
  unsigned char *rgba = malloc((size_t)n * 4);
  if (!rgba)
    return;
  if (type == 0x8033u) { /* 4444 */
    const unsigned short *in = (const unsigned short *)px;
    for (long i = 0; i < n; i++) {
      const unsigned v = in[i];
      rgba[i * 4 + 0] = (unsigned char)(((v >> 12) & 0xF) * 17);
      rgba[i * 4 + 1] = (unsigned char)(((v >> 8) & 0xF) * 17);
      rgba[i * 4 + 2] = (unsigned char)(((v >> 4) & 0xF) * 17);
      rgba[i * 4 + 3] = (unsigned char)((v & 0xF) * 17);
    }
  } else if (fmt == 0x1908u && type == 0x1401u) { /* RGBA8888 */
    memcpy(rgba, px, (size_t)n * 4);
  } else if (fmt == 0x1906u && type == 0x1401u) { /* GL_ALPHA */
    const unsigned char *in = (const unsigned char *)px;
    for (long i = 0; i < n; i++) {
      rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = in[i];
      rgba[i * 4 + 3] = 255;
    }
  } else {
    free(rgba);
    return;
  }
  char dir[DCR_PATH_MAX];
  snprintf(dir, sizeof dir, "%s/texdump", dcr_game_root());
  mkdir(dir, 0777);
  char path[DCR_PATH_MAX];
  snprintf(path, sizeof path, "%s/tex%02d_%dx%d.bmp", dir, s_dumped, w, h);
  FILE *f = fopen(path, "wb");
  if (!f) {
    free(rgba);
    return;
  }
  const int stride = (w * 3 + 3) & ~3;
  const unsigned datasize = (unsigned)stride * (unsigned)h;
  unsigned char hdr[54] = {0};
  hdr[0] = 'B', hdr[1] = 'M';
  const unsigned filesize = 54 + datasize;
  memcpy(hdr + 2, &filesize, 4);
  const unsigned off = 54;
  memcpy(hdr + 10, &off, 4);
  const unsigned dib = 40;
  memcpy(hdr + 14, &dib, 4);
  memcpy(hdr + 18, &w, 4);
  memcpy(hdr + 22, &h, 4);
  hdr[26] = 1, hdr[28] = 24;
  memcpy(hdr + 34, &datasize, 4);
  fwrite(hdr, 1, 54, f);
  unsigned char *row = malloc((size_t)stride);
  if (row) {
    for (int y = 0; y < h; y++) {
      memset(row, 0, (size_t)stride);
      for (int x = 0; x < w; x++) {
        const unsigned char *p4 = rgba + ((size_t)y * w + x) * 4;
        row[x * 3 + 0] = p4[2];
        row[x * 3 + 1] = p4[1];
        row[x * 3 + 2] = p4[0];
      }
      fwrite(row, 1, (size_t)stride, f);
    }
    free(row);
  }
  fclose(f);
  free(rgba);
  s_dumped++;
  debugPrintf("[gl] texture dumped: %s (avg alpha row0 %d)\n", path, rgba ? 0 : 0);
}

static void wrap_glTexImage2D(unsigned target, int level, int ifmt, int w, int h, int border,
                              unsigned fmt, unsigned type, const void *px) {
  if (!s_real_teximg)
    return;
  if (level == 0 && px)
    dump_texture(w, h, fmt, type, px);
  if (level == 0) {
    int id = (int)s_last_bind;
    if (id <= 0)
      id = geti(GL_TEXTURE_BINDING_2D);
    if (id > 0)
      texmap_note((unsigned)id, w, h, fmt, type);
  }
  if (s_tex_logged < 24 && g_nova2_cfg.gl_log) {
    s_tex_logged++;
    debugPrintf("[gl] glTexImage2D(level %d, %dx%d, ifmt 0x%x, fmt 0x%x, type 0x%x, %s)\n", level,
                w, h, ifmt, fmt, type, px ? "pixels" : "null");
    tex_stats(w, h, fmt, type, px);
  }
  if (g_nova2_cfg.tex_fix && level == 0 && type == GL_UNSIGNED_SHORT_4444 && px) {
    unsigned char *wide = expand_4444(px, w, h);
    if (wide) {
      s_real_teximg(target, level, (int)GL_RGBA, w, h, border, GL_RGBA, GL_UNSIGNED_BYTE, wide);
      free(wide);
      return;
    }
  }
  s_real_teximg(target, level, ifmt, w, h, border, fmt, type, px);
}

static void wrap_glTexSubImage2D(unsigned target, int level, int x, int y, int w, int h,
                                 unsigned fmt, unsigned type, const void *px) {
  if (!s_real_texsub)
    return;
  if (s_sub_logged < 12) {
    s_sub_logged++;
    debugPrintf("[gl] glTexSubImage2D(level %d, %dx%d at %d,%d, fmt 0x%x, type 0x%x)\n", level, w, h,
                x, y, fmt, type);
  }
  if (g_nova2_cfg.tex_fix && type == GL_UNSIGNED_SHORT_4444 && px) {
    unsigned char *wide = expand_4444(px, w, h);
    if (wide) {
      s_real_texsub(target, level, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, wide);
      free(wide);
      return;
    }
  }
  s_real_texsub(target, level, x, y, w, h, fmt, type, px);
}

static void (*s_real_texparam)(unsigned, unsigned, int);
static void wrap_glTexParameteri(unsigned target, unsigned pname, int param) {
  if (g_nova2_cfg.tex_fix && pname == GL_TEXTURE_MIN_FILTER &&
      (param == 0x2700 || param == 0x2701 || param == 0x2702 || param == 0x2703)) {
    param = 0x2601; /* GL_LINEAR */
    if (!s_nomip_logged++) {
      s_nomip_logged++;
      debugPrintf("[gl] mipmap filtering replaced by GL_LINEAR (level 0 only)\n");
    }
  }
  if (s_real_texparam)
    s_real_texparam(target, pname, param);
}

/* ------------------------------------------------------------ PVRTC ----
 * The game's textures are PVRTC (BTEX files) and the engine's own software
 * decoder gets the 2 bpp ones wrong (white models, striped alpha). The
 * mcsandstorm_nx port solved it by advertising GL_IMG_texture_compression_pvrtc
 * so the engine uploads the compressed levels, which are decoded here. */
extern int nova2_pvrtc_decode(const uint8_t *src, size_t src_len, int w, int h, int two_bpp, uint8_t *dst);
/* nova2_atc.c: the Adreno ATC blocks this data set stores (0 = RGB,
 * 1 = explicit alpha, 2 = interpolated alpha). */
extern int nova2_atc_decode(const uint8_t *src, size_t src_len, int w, int h, int kind,
                            uint8_t *dst);
extern void nova2_atc_dump(const uint8_t *raw, int raw_len, const uint8_t *rgba, int w,
                           int h, int kind);
static unsigned long s_atc_count;
static int s_atc_big;
static unsigned long s_atc_uploaded;
static int s_atc_noupload;

static const unsigned char *(*s_real_getstring)(unsigned);
static unsigned long s_pvrtc_count;

static const unsigned char *wrap_glGetString(unsigned name) {
  const unsigned char *s = s_real_getstring ? s_real_getstring(name) : NULL;
  if (name == 0x1F03u /*GL_EXTENSIONS*/ && s) {
    static char *ext;
    if (!ext) {
      const size_t n = strlen((const char *)s);
      ext = malloc(n + 64);
      if (ext)
        snprintf(ext, n + 64, "%s%sGL_AMD_compressed_ATC_texture ", (const char *)s,
                 n && s[n - 1] != ' ' ? " " : "");
    }
    if (ext)
      s = (const unsigned char *)ext;
  }
  return s;
}

static void (*s_real_cti2d)(unsigned, int, unsigned, int, int, int, int, const void *);
static int s_pv_logged;

static void wrap_glCompressedTexImage2D(unsigned target, int level, unsigned ifmt, int w, int h,
                                        int border, int size, const void *data) {
  /* ATC (GL_AMD_compressed_ATC_texture): the format this data set is stored in,
   * which no Switch GPU has. Decoded here and uploaded uncompressed. */
  if (ifmt >= 0x8C92u && ifmt <= 0x8C94u && data && size > 0) {
    /* The enum is a hint, the byte count is the fact. This data set is ATCA
     * (8 bytes per 4x4 block: colour + explicit alpha), and an engine that
     * says ATC_RGB while handing over ATCA data would leave every block after
     * the first reading the wrong bytes -- which is exactly the scrambled text
     * the first ATC build showed. So the kind is taken from the size when the
     * two disagree, and both are logged until the pairs are known. */
    int kind = (int)(ifmt - 0x8C92u);
    const long px = (long)w * (long)h;
    const long at8 = px;      /* 8 bytes per 16 pixels */
    const long at4 = px / 2;  /* 4 bytes per 16 pixels */
    if (s_atc_count < 12 || (w >= 256 && s_atc_big < 20)) {
      if (w >= 256)
        s_atc_big++;
      debugPrintf("[gl] ATC upload: fmt 0x%x %dx%d level %d, %d bytes "
                  "(4bpp would be %ld, 8bpp %ld)\n",
                  ifmt, w, h, level, size, at4, at8);
    }
    /* The reference port's converter says this data set is ATCA and that its
     * ALPHA BLOCK IS DXT5's (interpolated), not ATC's explicit 4-bit form --
     * "the alpha half is bit-identical" -- so 8 bpp means kind 2 unless the
     * engine named the explicit variant itself. */
    if (size >= (int)at8 && size < (int)(at8 * 2))
      kind = (ifmt == 0x8C93u) ? 1 : 2;
    else if (size <= (int)at4 + 8)
      kind = 0; /* 4 bpp: colour only */
    /* If the payload still carries a DDS header ("DDS " + 124 more bytes),
     * skip it: nothing in a block decoder wants a header in front. */
    const uint8_t *src = (const uint8_t *)data;
    int len = size;
    if (len > 128 && src[0] == 'D' && src[1] == 'D' && src[2] == 'S' && src[3] == ' ') {
      src += 128;
      len -= 128;
    }
    /* Pin the unpack state: rows of a decoded texture are tightly packed RGBA,
     * so anything else here shifts every row. */
    {
      typedef void (*fn_psi)(unsigned, int);
      fn_psi psi = (fn_psi)dcr_gl_lookup("glPixelStorei");
      if (psi) {
        psi(0x0CF5u /*GL_UNPACK_ALIGNMENT*/, 4);
        psi(0x0CF2u /*GL_UNPACK_ROW_LENGTH*/, 0);
        psi(0x0CF3u /*GL_UNPACK_SKIP_ROWS*/, 0);
        psi(0x0CF4u /*GL_UNPACK_SKIP_PIXELS*/, 0);
      }
    }
    const size_t bytes = (size_t)w * (size_t)h * 4u;
    uint8_t *rgba = malloc(bytes);
    if (rgba && nova2_atc_decode(src, (size_t)len, w, h, kind, rgba) == 0) {
      if (!s_atc_count++)
        debugPrintf("[gl] ATC textures: decoded here (format 0x%x, %dx%d level %d)\n", ifmt, w, h,
                    level);
      /* One texture, written out: my decode against the reference converter. */
      if (level == 0)
        nova2_atc_dump(src, len, rgba, w, h, kind);
      if (!s_real_teximg)
        s_real_teximg =
            (void (*)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *))
                dcr_gl_lookup("glTexImage2D");
      if (s_real_teximg) {
        s_real_teximg(target, level, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        if (!s_atc_uploaded++)
          debugPrintf("[gl] ATC -> RGBA upload started (target 0x%x level %d %dx%d)\n", target,
                      level, w, h);
      } else if (s_atc_noupload++ < 4) {
        /* Silent failure here would leave the texture with whatever it had while
         * the decode itself was perfect -- a very confusing symptom. */
        debugPrintf("[gl] ATC: no glTexImage2D available, texture NOT uploaded\n");
      }
    } else if (s_atc_count < 8) {
      s_atc_count++;
      debugPrintf("[gl] ATC decode failed (format 0x%x, %dx%d, %d bytes)\n", ifmt, w, h, size);
    }
    free(rgba);
    return;
  }
  if (ifmt < 0x8C00u || ifmt > 0x8C03u) {
    if (s_real_cti2d)
      s_real_cti2d(target, level, ifmt, w, h, border, size, data);
    return;
  }
  if (!s_real_teximg)
    s_real_teximg = (void (*)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *))
        dcr_gl_lookup("glTexImage2D");
  /* 2 or 4 bpp by the data size: the engine names this game's 2 bpp levels
   * with the 4 bpp formats. */
  int two = ifmt == 0x8C01u || ifmt == 0x8C03u;
  {
    const int nb2 = (w / 8 > 2 ? w / 8 : 2) * (h / 4 > 2 ? h / 4 : 2) * 8;
    const int nb4 = (w / 4 > 2 ? w / 4 : 2) * (h / 4 > 2 ? h / 4 : 2) * 8;
    if (size == nb2 && size != nb4)
      two = 1;
    else if (size == nb4 && size != nb2)
      two = 0;
    if (s_pv_logged < 12) {
      s_pv_logged++;
      debugPrintf("[gl] PVRTC %dx%d level %d format 0x%x, %d bytes: as %d bpp\n", w, h, level, ifmt,
                  size, two ? 2 : 4);
    }
  }
  unsigned char *rgba = (w > 0 && h > 0) ? malloc((size_t)w * (size_t)h * 4) : NULL;
  if (!rgba || !data ||
      nova2_pvrtc_decode((const uint8_t *)data, size > 0 ? (size_t)size : 0, w, h, two, rgba) != 0) {
    debugPrintf("[gl] PVRTC %dx%d level %d (format 0x%x, %d bytes): not decoded\n", w, h, level, ifmt,
                size);
    free(rgba);
    return;
  }
  s_pvrtc_count++;
  if (s_real_teximg)
    s_real_teximg(target, level, (int)0x1908u, w, h, border, 0x1908u, 0x1401u, rgba);
  free(rgba);
}

/* ---------------------------------------------------------------- lights
 * The engine hands its lights colours far above 1 (a colour multiplied by an
 * intensity: 50, 45.5, 41...). The phones' ES 1 drivers clamped light colours
 * to 0..1; Mesa does not, so every lit surface -- characters, weapons, and the
 * iron sight when aiming down it -- was drawn blown-out white. Clamp AMBIENT,
 * DIFFUSE and SPECULAR here, exactly as the phones did. (This is the same fix
 * the mcsandstorm_nx port documents for its white models.) */
static void (*s_real_lightfv)(unsigned, unsigned, const float *);
static int s_light_logged;

static void wrap_glLightfv(unsigned light, unsigned pname, const float *params) {
  if (params && pname >= 0x1200u && pname <= 0x1202u) {
    float c[4];
    for (int i = 0; i < 4; i++) {
      const float v = params[i];
      c[i] = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
    }
    if (g_nova2_cfg.gl_log && s_light_logged < 8) {
      s_light_logged++;
      debugPrintf("[gl] glLightfv clamped (0x%x, 0x%x): %g %g %g -> %g %g %g\n", light, pname,
                  (double)params[0], (double)params[1], (double)params[2], (double)c[0],
                  (double)c[1], (double)c[2]);
    }
    if (s_real_lightfv)
      s_real_lightfv(light, pname, c);
    return;
  }
  if (s_real_lightfv)
    s_real_lightfv(light, pname, params);
}

/* ---------------------------------------------------------- texture env */
static void (*s_real_texenvi)(unsigned, unsigned, int);
static void (*s_real_texenvf)(unsigned, unsigned, float);
static int s_env_logged;

static int env_param(unsigned pname, int param) {
  if (pname == GL_TEXTURE_ENV_MODE && param == (int)GL_COMBINE) {
    if (!s_combine_logged++) {
      s_combine_logged++;
      debugPrintf("[gl] GL_COMBINE replaced by GL_MODULATE (ES 1 combine experiment)\n");
    }
    return (int)GL_MODULATE;
  }
  return param;
}

static void wrap_glTexEnvi(unsigned target, unsigned pname, int param) {
  if (s_env_logged < 24) {
    s_env_logged++;
    debugPrintf("[gl] glTexEnvi(target 0x%x, pname 0x%x, param 0x%x)\n", target, pname,
                (unsigned)param);
  }
  if (s_real_texenvi)
    s_real_texenvi(target, pname, env_param(pname, param));
}

static void wrap_glTexEnvf(unsigned target, unsigned pname, float param) {
  if (s_env_logged < 24) {
    s_env_logged++;
    debugPrintf("[gl] glTexEnvf(target 0x%x, pname 0x%x, param %d)\n", target, pname, (int)param);
  }
  if (s_real_texenvf)
    s_real_texenvf(target, pname, (float)env_param(pname, (int)param));
}

/* -------------------------------------------------------------- the hook */
/* glShaderSource: the engine assembles its GLSL at run time (libnova2.so holds
 * only the "#define GLITCH_OPENGLES_2 / GLITCH_USE_HIGHP ..." preamble and two
 * fallback programs; the real ones come out of effects.gla). When Mesa refuses
 * one -- the third hardware run's
 *   "0:15(7): preprocessor error: syntax error, unexpected ']', expecting NEWLINE"
 * -- the only way to see what it refused is to log the text. The first three
 * shaders are logged in full (capped), then it goes quiet, so this costs
 * nothing after the menu has built its materials. */
static void (*s_real_shadersource)(unsigned, int, const char *const *, const int *) = NULL;
static int s_shader_logged;
/* the last few sources, kept so a failed compile can be shown again */
static struct { unsigned id; int len; char text[2048]; } s_shaders[24];
#define SHADER_KEEP 8
static int s_shader_keep;
static void wrap_glShaderSource(unsigned sh, int count, const char *const *str,
                                const int *len) {
  if (!s_real_shadersource)
    return;
  if (count <= 0 || !str) {
    s_real_shadersource(sh, count, str, len);
    return;
  }

  /* Join the parts exactly as Mesa will. len[i] may be -1 ("NUL-terminated"),
   * which is how the engine passes "{" and "}" -- skipping those made the text
   * look like a main() with no braces. */
  char joined[4096];
  int used = 0, total = 0;
  for (int i = 0; i < count; i++) {
    const int n = (len && len[i] >= 0) ? len[i] : (int)(str[i] ? strlen(str[i]) : 0);
    total += n;
    if (n > 0 && str[i] && used + n < (int)sizeof joined) {
      memcpy(joined + used, str[i], (size_t)n);
      used += n;
    }
  }
  joined[used] = 0;

  /* Repair the engine's own glitch. Its preamble ends a conditional block with
   *  23 65 6e 64 69 66 5d 0d 0a   = "#endif]" CRLF
   * (hex-dumped from the joined source; Mesa then says "0:15(7): preprocessor
   * error: syntax error, unexpected ']'"). A "]" glued to a directive name is
   * never valid GLSL, so it is dropped: no correct shader can contain it, and
   * without this every material shader fails and the screen stays black. Only
   * that shape is touched, and every repair is logged. */
  static const char *const k_dirs[] = {"endif", "else",   "if",     "define", "undef",
                                       "ifdef", "ifndef", "extension", "error", "version",
                                       "line",  "pragma"};
  char fixed[4096];
  int f = 0, repairs = 0;
  for (int i = 0; i < used && f < (int)sizeof fixed - 2;) {
    if (joined[i] == '#') {
      int j = i + 1;
      while (j < used && (joined[j] == ' ' || joined[j] == '\t'))
        j++;
      int k = j;
      while (k < used && joined[k] >= 'a' && joined[k] <= 'z')
        k++;
      const int wl = k - j;
      int is_dir = 0;
      for (unsigned d = 0; d < sizeof k_dirs / sizeof k_dirs[0]; d++)
        if ((int)strlen(k_dirs[d]) == wl && !strncmp(joined + j, k_dirs[d], (size_t)wl))
          is_dir = 1;
      if (is_dir && k < used && joined[k] == ']') {
        for (int c = i; c < k && f < (int)sizeof fixed - 2; c++)
          fixed[f++] = joined[c];
        i = k + 1;
        repairs++;
        continue;
      }
    }
    fixed[f++] = joined[i++];
  }
  fixed[f] = 0;
  if (repairs) {
    memcpy(joined, fixed, (size_t)f + 1);
    used = f;
  }

  /* Bring-up logging: the first 24 programs in full, then quiet. */
  if (s_shader_logged < 24) {
    s_shader_logged++;
    {
      /* Ring: the shaders that matter are the ones that fail, and they can be
       * any number into the run (193 here, after a whole level's worth of
       * programs had compiled), so the most recent few are always kept. */
      const int slot = s_shader_keep++ % SHADER_KEEP;
      s_shaders[slot].id = sh;
      s_shaders[slot].len =
          used < (int)sizeof s_shaders[0].text - 1 ? used : (int)sizeof s_shaders[0].text - 1;
      memcpy(s_shaders[slot].text, joined, (size_t)s_shaders[slot].len);
      s_shaders[slot].text[s_shaders[slot].len] = 0;
    }
    debugPrintf("[glsl] shader %u: %d part(s), %d bytes%s:\n<<<\n%s\n>>>\n", sh, count, total,
                repairs ? " (repaired)" : "", joined);
    if (repairs)
      debugPrintf("[glsl] repaired %d stray ']' after a directive (the engine emits \"#endif]\")\n",
                  repairs);
    for (int i = 0; i < count && i < 12; i++) {
      const int n = (len && len[i] >= 0) ? len[i] : (int)(str[i] ? strlen(str[i]) : 0);
      if (n <= 0 || n > 12 || !str[i])
        continue;
      char hx[3 * 16 + 1];
      int h = 0;
      for (int k = 0; k < n; k++)
        h += snprintf(hx + h, sizeof hx - (size_t)h, "%02x ", (unsigned char)str[i][k]);
      hx[h] = 0;
      debugPrintf("[glsl]  shader %u part %d: %d byte(s): %s\n", sh, i, n, hx);
    }
    {
      int line = 1;
      const char *p = joined;
      for (const char *q = joined;; q++) {
        if (*q == '\n' || *q == 0) {
          if (line == 15) {
            debugPrintf("[glsl] line 15: [%.*s]\n", (int)(q - p), p);
            int from = (int)(p - joined) - 16;
            if (from < 0)
              from = 0;
            const int to = (int)(q - joined) + 24 < used ? (int)(q - joined) + 24 : used;
            char hex[3 * 160 + 1];
            int h = 0;
            for (int k = from; k < to && h < (int)sizeof hex - 4; k++)
              h += snprintf(hex + h, sizeof hex - (size_t)h, "%02x ", (unsigned char)joined[k]);
            hex[h] = 0;
            debugPrintf("[glsl] line 15 bytes %d..%d: %s\n", from, to, hex);
          }
          if (*q == 0)
            break;
          line++;
          p = q + 1;
        }
      }
    }
  }

  /* A repaired source goes to Mesa as one string; otherwise the engine's parts
   * are passed through untouched. */
  if (repairs) {
    const char *one = joined;
    s_real_shadersource(sh, 1, &one, NULL);
  } else {
    s_real_shadersource(sh, count, str, len);
  }
}

/* glGetShaderiv(shader, GL_COMPILE_STATUS, &ok): the one place the result of a
 * compile is visible. Printing it next to the id is what ties "UnlitTexturedFP
 * failed" to one of the sources above; the source is repeated when it failed,
 * because the interesting one is usually past the logging cap. */
static void (*s_real_shader_iv)(unsigned, unsigned, int *) = NULL;
static void wrap_glGetShaderiv(unsigned sh, unsigned pname, int *out) {
  if (!s_real_shader_iv)
    return;
  s_real_shader_iv(sh, pname, out);
  if (pname == 0x8B81u /*GL_COMPILE_STATUS*/ && out) {
    debugPrintf("[glsl] shader %u compile status %d\n", sh, *out);
    if (*out == 0) {
      for (int i = 0; i < SHADER_KEEP; i++)
        if (s_shaders[i].id == sh)
          debugPrintf("[glsl] FAILED shader %u source was:\n<<<\n%s\n>>>\n", sh, s_shaders[i].text);
    }
  }
}

/* glUniformMatrix4fv: the engine is an ES 2 renderer, so its 2D projection is
 * a matrix it uploads, not glOrtho. Reading m[0] and m[5] off the first few
 * matrices says exactly how wide the engine thinks its ortho space is
 * (m[0] = 2/width for an ortho 0..width), which is the number the "does not
 * fill the screen" question turns on. */
static void (*s_real_unim4)(int, int, unsigned char, const float *) = NULL;
static int s_mat_logged;
static void wrap_glUniformMatrix4fv(int loc, int count, unsigned char transpose, const float *v) {
  if (s_real_unim4) {
    if (s_mat_logged < 12 && v && count >= 1) {
      const float m0 = v[0], m5 = v[5];
      /* Log the first few whatever shape they are: guessing which ones are
       * projections (m[11] == 0) found nothing at all on hardware once, so the
       * log says what is actually uploaded instead of filtering it away. */
      s_q_m0 = v[0];
      s_q_m5 = v[5];
      s_q_m13 = v[13];
      s_mat_logged++;
      debugPrintf("[gl] matrix %d: m0=%.6f m5=%.6f m11=%.3f -> %.0fx%.0f%s\n", s_mat_logged,
                  (double)m0, (double)m5, (double)v[11],
                  m0 != 0.0f ? (double)(2.0f / m0) : 0.0, m5 != 0.0f ? (double)(2.0f / m5) : 0.0,
                  (m0 > 0.0f && m5 > 0.0f && v[11] == 0.0f) ? "  <- ortho" : "");
      if (m0 > 0.0f && m5 > 0.0f && v[11] == 0.0f) {
        s_ortho_w = 2.0f / m0;
        s_ortho_h = 2.0f / m5;
        s_last_proj_ortho = 1;
      }
    }
    s_real_unim4(loc, count, transpose, v);
  }
}

/* glPixelStorei: an ES 2 engine should not touch these, but if anything left
 * GL_UNPACK_ROW_LENGTH or a non-4 alignment set, the RGBA upload of a decoded
 * ATC texture would be read with the wrong stride and every row would shift --
 * which is exactly the horizontal banding on the splash. Logged, and pinned
 * back to the defaults before this port uploads anything. */
static void (*s_real_pixelstore)(unsigned, int) = NULL;
static int s_pixel_logged;
static void wrap_glPixelStorei(unsigned pname, int param) {
  if (s_real_pixelstore) {
    if (s_pixel_logged < 8) {
      s_pixel_logged++;
      debugPrintf("[gl] glPixelStorei(0x%x, %d)\n", pname, param);
    }
    s_real_pixelstore(pname, param);
  }
}

extern int nova2_present_active(void);
extern unsigned nova2_present_fbo(void);

static void (*s_real_bindfbo)(unsigned, unsigned) = NULL;
static void wrap_glBindFramebuffer(unsigned target, unsigned fbo) {
  s_bound_fbo = (int)fbo;
  /* The engine's "0" means "the window". While the port presents through its
   * own framebuffer, 0 means that framebuffer instead, so the whole frame is
   * drawn offscreen and put on the screen in one quad at swap time (the PS Vita
   * port's arrangement). The engine's own render targets are passed through. */
  if (fbo == 0 && nova2_present_active())
    fbo = nova2_present_fbo();
  if (s_real_bindfbo)
    s_real_bindfbo(target, fbo);
}

/* The 2D pass's ortho size, for the input layer: it is the space the UI is
 * laid out in, and the candidate space its hit rectangles live in. */
/* The engine's frame on screen, as the presenter left it. */
void nova2_gl_frame_rect(int *x, int *y, int *w, int *h) {
  if (x)
    *x = s_frame_x;
  if (y)
    *y = s_frame_y;
  if (w)
    *w = s_frame_w;
  if (h)
    *h = s_frame_h;
}

void nova2_gl_ortho(float *w, float *h) {
  if (w)
    *w = s_ortho_w;
  if (h)
    *h = s_ortho_h;
}

/* Which quad is which: for the first draws of the run, the vertex count and the
 * projection's scale/offset. Two quads that end up stacked on the title screen
 * differ in one of these, and the numbers say which. */
static int s_q_logged;

static void quad_note(const char *kind, int count) {
  if (s_q_logged >= 18)
    return;
  s_q_logged++;
  debugPrintf("[gl] q%d %s n=%d  proj m0=%.6f m5=%.6f m13=%.4f  ortho %.0fx%.0f\n", s_q_logged,
              kind, count, (double)s_q_m0, (double)s_q_m5, (double)s_q_m13,
              s_q_m0 != 0.0f ? (double)(2.0f / s_q_m0) : 0.0,
              s_q_m5 != 0.0f ? (double)(2.0f / s_q_m5) : 0.0);
}

uintptr_t port_gl_wrap(const char *name, uintptr_t real) {
  if (!name)
    return 0;
  if (real) {
    if (!strcmp(name, "glGetIntegerv")) {
      s_real_getiv = (void (*)(unsigned, int *))real;
      return 0;
    }
    if (!strcmp(name, "glGetFloatv")) {
      s_real_getfv = (void (*)(unsigned, float *))real;
      return 0;
    }
    if (!strcmp(name, "glViewport")) {
      s_real_viewport = (void (*)(int, int, int, int))real;
      return (uintptr_t)wrap_glViewport;
    }
    if (!strcmp(name, "glScissor")) {
      s_real_scissor = (void (*)(int, int, int, int))real;
      return (uintptr_t)wrap_glScissor;
    }
    if (!strcmp(name, "glBindFramebuffer") || !strcmp(name, "glBindFramebufferOES")) {
      s_real_bindfbo = (void (*)(unsigned, unsigned))real;
      return (uintptr_t)wrap_glBindFramebuffer;
    }
    if (!strcmp(name, "glPixelStorei")) {
      s_real_pixelstore = (void (*)(unsigned, int))real;
      return (uintptr_t)wrap_glPixelStorei;
    }
    if (!strcmp(name, "glUniformMatrix4fv")) {
      s_real_unim4 = (void (*)(int, int, unsigned char, const float *))real;
      return (uintptr_t)wrap_glUniformMatrix4fv;
    }
    if (!strcmp(name, "glGetShaderiv")) {
      s_real_shader_iv = (void (*)(unsigned, unsigned, int *))real;
      return (uintptr_t)wrap_glGetShaderiv;
    }
    if (!strcmp(name, "glShaderSource")) {
      s_real_shadersource = (void (*)(unsigned, int, const char *const *, const int *))real;
      return (uintptr_t)wrap_glShaderSource;
    }
    if (!strcmp(name, "glGetString")) {
      s_real_getstring = (const unsigned char *(*)(unsigned))real;
      return (uintptr_t)wrap_glGetString;
    }
    if (!strcmp(name, "glCompressedTexImage2D")) {
      s_real_cti2d =
          (void (*)(unsigned, int, unsigned, int, int, int, int, const void *))real;
      return (uintptr_t)wrap_glCompressedTexImage2D;
    }
    if (!strcmp(name, "glLightfv")) {
      s_real_lightfv = (void (*)(unsigned, unsigned, const float *))real;
      return (uintptr_t)wrap_glLightfv;
    }
    if (!strcmp(name, "glBindTexture")) {
      s_real_bindtex = (void (*)(unsigned, unsigned))real;
      return (uintptr_t)wrap_glBindTexture;
    }
    if (!strcmp(name, "glVertexPointer")) {
      s_real_vptr = (void (*)(int, unsigned, int, const void *))real;
      return (uintptr_t)wrap_glVertexPointer;
    }
    if (!strcmp(name, "glColorPointer")) {
      s_real_cptr = (void (*)(int, unsigned, int, const void *))real;
      return (uintptr_t)wrap_glColorPointer;
    }
    if (!strcmp(name, "glTexCoordPointer")) {
      s_real_tptr = (void (*)(int, unsigned, int, const void *))real;
      return (uintptr_t)wrap_glTexCoordPointer;
    }
    if (!strcmp(name, "glDrawArrays")) {
      s_real_drawarrays = (void (*)(unsigned, int, int))real;
      return (uintptr_t)wrap_glDrawArrays;
    }
    if (!strcmp(name, "glDrawElements")) {
      s_real_drawelements = (void (*)(unsigned, int, unsigned, const void *))real;
      return (uintptr_t)wrap_glDrawElements;
    }
    if (!strcmp(name, "glTexImage2D")) {
      s_real_teximg =
          (void (*)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *))real;
      return (uintptr_t)wrap_glTexImage2D;
    }
    if (!strcmp(name, "glTexSubImage2D")) {
      s_real_texsub = (void (*)(unsigned, int, int, int, int, int, unsigned, unsigned,
                                const void *))real;
      return (uintptr_t)wrap_glTexSubImage2D;
    }
    if (!strcmp(name, "glTexParameteri")) {
      s_real_texparam = (void (*)(unsigned, unsigned, int))real;
      return (uintptr_t)wrap_glTexParameteri;
    }
    if (!strcmp(name, "glTexEnvi")) {
      s_real_texenvi = (void (*)(unsigned, unsigned, int))real;
      return (uintptr_t)wrap_glTexEnvi;
    }
    if (!strcmp(name, "glTexEnvf")) {
      s_real_texenvf = (void (*)(unsigned, unsigned, float))real;
      return (uintptr_t)wrap_glTexEnvf;
    }
    return 0; /* the backend has it: leave it alone */
  }
  for (unsigned i = 0; i < NALIASES; i++)
    if (!strcmp(name, k_aliases[i].oes)) {
      uintptr_t core = dcr_gl_lookup(k_aliases[i].core);
      if (core) {
        if (s_missing < 40) {
          s_missing++;
          debugPrintf("[gl] %s -> %s (OES alias)\n", name, k_aliases[i].core);
        }
        return core;
      }
      break;
    }
  if (s_missing < 40) {
    s_missing++;
    debugPrintf("[gl] %s is not in the GL backend: a no-op stands in\n", name);
  }
  return (uintptr_t)gl_missing;
}

/* nova2_scale.c -- the engine renders at its own 854x480, the window is 720p.
 *
 * The engine was written for FWVGA (854x480) phones and parts of its 2D layout
 * are not resolution independent: on a 1280x720 surface its HUD layer scaled Y
 * by 720/480 = 1.5 but left X in design units, so the full-width cutscene bars
 * came out 854 px wide instead of 1280 and at the wrong height (measured on
 * hardware: bars 57 px tall = 38*1.5, 854 px wide = design width * 1.0).
 * Instead of hunting every such assumption, the port hands the engine exactly
 * its design surface -- SandstormRenderer.nativeInit(..., 854, 480) -- and
 * lifts the result to the window here: one copy of the 854x480 corner the
 * engine drew into, then one textured quad over the whole window.
 *
 * Every engine coordinate then lives in the space the game was written for,
 * which is also why the touch coordinates are design coordinates again
 * (nova2_input.c) and why the engine's own reported viewport is 854x480.
 *
 * The pass saves and restores the fixed-function state it borrows: that state
 * persists across frames and the engine's next frame expects its own.
 *
 * MIT.
 */
#include <stdint.h>
#include <string.h>
#include <switch.h>

#include "dcr_path.h"
#include "gl_layer.h"
#include "rt_window.h"
#include "util.h"

#include "nova2.h"

typedef void (*fn_viewport)(int, int, int, int);
typedef void (*fn_flag)(unsigned);
typedef void (*fn_colormask)(unsigned char, unsigned char, unsigned char, unsigned char);
typedef void (*fn_depthmask)(unsigned char);
typedef void (*fn_gen)(int, unsigned *);
typedef void (*fn_bind)(unsigned, unsigned);
typedef void (*fn_param)(unsigned, unsigned, int);
typedef void (*fn_teximg)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
typedef void (*fn_copytex)(unsigned, int, int, int, int, int, int, int);
typedef void (*fn_matrixmode)(unsigned);
typedef void (*fn_void)(void);
typedef void (*fn_ortho)(float, float, float, float, float, float);
typedef void (*fn_color4f)(float, float, float, float);
typedef void (*fn_ptr2f)(int, unsigned, int, const void *);
typedef void (*fn_draw)(unsigned, int, int);
typedef void (*fn_getiv)(unsigned, int *);
typedef unsigned char (*fn_isen)(unsigned);
typedef void (*fn_texenv)(unsigned, unsigned, int);
typedef void (*fn_activetex)(unsigned);
typedef void (*fn_bindbuffer)(unsigned, unsigned);
typedef void (*fn_bindframebuffer)(unsigned, unsigned);

#define GL_TEXTURE_2D          0x0DE1u
#define GL_RGBA                0x1908u
#define GL_UNSIGNED_BYTE       0x1401u
#define GL_TEXTURE_MIN_FILTER  0x2801u
#define GL_TEXTURE_MAG_FILTER  0x2800u
#define GL_TEXTURE_WRAP_S      0x2802u
#define GL_TEXTURE_WRAP_T      0x2803u
#define GL_LINEAR              0x2601u
#define GL_CLAMP_TO_EDGE       0x812Fu
#define GL_TEXTURE_ENV         0x2300u
#define GL_TEXTURE_ENV_MODE    0x2200u
#define GL_MODULATE            0x2100u
#define GL_REPLACE             0x1E01u
#define GL_PROJECTION          0x1701u
#define GL_MODELVIEW           0x1700u
#define GL_DEPTH_TEST          0x0B71u
#define GL_BLEND               0x0BE2u
#define GL_ALPHA_TEST          0x0BC0u
#define GL_CULL_FACE           0x0B44u
#define GL_LIGHTING            0x0B50u
#define GL_FOG                 0x0C32u
#define GL_SCISSOR_TEST        0x0C11u
#define GL_STENCIL_TEST        0x0B90u
#define GL_DEPTH_WRITEMASK     0x0B72u
#define GL_COLOR_WRITEMASK     0x0C23u
#define GL_VIEWPORT            0x0BA2u
#define GL_FRAMEBUFFER_OES     0x8D40u
#define GL_FRAMEBUFFER_BINDING_OES 0x8CA6u
#define GL_ARRAY_BUFFER        0x8892u
#define GL_ARRAY_BUFFER_BINDING 0x8894u
#define GL_VERTEX_ARRAY        0x8074u
#define GL_TEXTURE_COORD_ARRAY 0x8078u
#define GL_COLOR_ARRAY         0x8076u
#define GL_NORMAL_ARRAY        0x8075u
#define GL_TRIANGLE_STRIP      0x0005u
#define GL_FLOAT               0x1406u

static int s_suspend;
static int s_ready;
static int s_probe;
static unsigned s_frames;
static unsigned s_tex;

static struct {
  fn_viewport viewport;
  fn_flag enable, disable, enable_client, disable_client;
  fn_colormask colormask;
  fn_depthmask depthmask;
  fn_gen gen;
  fn_bind bind;
  fn_param param;
  fn_teximg teximg;
  fn_copytex copytex;
  fn_matrixmode matrixmode;
  fn_void loadidentity;
  fn_ortho ortho;
  fn_color4f color4f;
  fn_ptr2f vertexptr, texcoordptr;
  fn_draw draw;
  fn_getiv getiv;
  fn_isen isen;
  fn_texenv texenv;
  fn_activetex active_tex;
  fn_bindbuffer bindbuffer;
  fn_bindframebuffer bindframebuffer;
} gl;

static int lookup_all(void) {
  gl.viewport = (fn_viewport)dcr_gl_lookup("glViewport");
  gl.enable = (fn_flag)dcr_gl_lookup("glEnable");
  gl.disable = (fn_flag)dcr_gl_lookup("glDisable");
  gl.enable_client = (fn_flag)dcr_gl_lookup("glEnableClientState");
  gl.disable_client = (fn_flag)dcr_gl_lookup("glDisableClientState");
  gl.colormask = (fn_colormask)dcr_gl_lookup("glColorMask");
  gl.depthmask = (fn_depthmask)dcr_gl_lookup("glDepthMask");
  gl.gen = (fn_gen)dcr_gl_lookup("glGenTextures");
  gl.bind = (fn_bind)dcr_gl_lookup("glBindTexture");
  gl.param = (fn_param)dcr_gl_lookup("glTexParameteri");
  gl.teximg = (fn_teximg)dcr_gl_lookup("glTexImage2D");
  gl.copytex = (fn_copytex)dcr_gl_lookup("glCopyTexSubImage2D");
  gl.matrixmode = (fn_matrixmode)dcr_gl_lookup("glMatrixMode");
  gl.loadidentity = (fn_void)dcr_gl_lookup("glLoadIdentity");
  gl.ortho = (fn_ortho)dcr_gl_lookup("glOrthof");
  gl.color4f = (fn_color4f)dcr_gl_lookup("glColor4f");
  gl.vertexptr = (fn_ptr2f)dcr_gl_lookup("glVertexPointer");
  gl.texcoordptr = (fn_ptr2f)dcr_gl_lookup("glTexCoordPointer");
  gl.draw = (fn_draw)dcr_gl_lookup("glDrawArrays");
  gl.getiv = (fn_getiv)dcr_gl_lookup("glGetIntegerv");
  gl.isen = (fn_isen)dcr_gl_lookup("glIsEnabled");
  gl.texenv = (fn_texenv)dcr_gl_lookup("glTexEnvi");
  gl.active_tex = (fn_activetex)dcr_gl_lookup("glActiveTexture");
  gl.bindbuffer = (fn_bindbuffer)dcr_gl_lookup("glBindBuffer");
  /* Through the OES alias (port_gl_wrap maps it to the core entry). */
  gl.bindframebuffer = (fn_bindframebuffer)dcr_gl_lookup("glBindFramebufferOES");
  return (gl.viewport && gl.enable && gl.disable && gl.enable_client && gl.disable_client &&
          gl.colormask && gl.depthmask && gl.gen && gl.bind && gl.param && gl.teximg &&
          gl.copytex && gl.matrixmode && gl.loadidentity && gl.ortho && gl.color4f &&
          gl.vertexptr && gl.texcoordptr && gl.draw && gl.getiv && gl.isen && gl.texenv)
             ? 0
             : -1;
}

static int get_unit(void) {
  int u = 0;
  if (gl.getiv)
    gl.getiv(0x84E0u /*GL_ACTIVE_TEXTURE*/, &u);
  return u;
}

void nova2_scale_suspend(int on) { s_suspend = on; }

/* Called by nova2_gl_swap() before the buffer is presented. */
void nova2_scale_present(void) {
  /* DISABLED. This pass is the Modern Combat 1 port's: it lifts an 854x480
   * corner to the window with OpenGL ES 1 fixed-function calls (glVertexPointer,
   * glEnableClientState, glTexEnvi, glIsEnabled(GL_LIGHTING)...). This engine is
   * an ES 2 renderer, so every one of those is an error on Mesa -- the fourth
   * hardware log is nothing but GL_INVALID_ENUM from here -- and the "restore
   * the state it found" half fails too, so it corrupts the engine's state every
   * frame. The picture no longer needs it either: the GPU stretches the
   * engine's 854x480 viewport to the window in wrap_glViewport.
   *
   * Kept compiled (the ES2 replacement would live here if a real offscreen
   * scale is ever wanted) but never run. */
  static int said;
  if (!said) {
    said = 1;
    debugPrintf("[scale] pass disabled: the engine is ES 2 and the GPU scales the viewport\n");
  }
  return;
}

void nova2_scale_present_old(void) {
  if (s_suspend)
    return;
  if (!s_ready) {
    if (lookup_all() != 0) {
      debugPrintf("[scale] GL entry points missing: the engine's frame stays at 854x480\n");
      s_suspend = 1;
      return;
    }
    gl.gen(1, &s_tex);
    gl.bind(GL_TEXTURE_2D, s_tex);
    gl.param(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (int)GL_LINEAR);
    gl.param(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (int)GL_LINEAR);
    gl.param(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (int)GL_CLAMP_TO_EDGE);
    gl.param(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (int)GL_CLAMP_TO_EDGE);
    gl.teximg(GL_TEXTURE_2D, 0, (int)GL_RGBA, NOVA2_ENGINE_W, NOVA2_ENGINE_H, 0, GL_RGBA,
              GL_UNSIGNED_BYTE, NULL);
    int ww = 0, wh = 0;
    dcr_window_size(&ww, &wh);
    debugPrintf("[scale] engine surface %dx%d -> window %dx%d\n", NOVA2_ENGINE_W, NOVA2_ENGINE_H, ww, wh);
    s_ready = 1;
  }

  /* Save the state this pass has to change (it persists across frames). */
  const int en_depth = gl.isen(GL_DEPTH_TEST), en_blend = gl.isen(GL_BLEND);
  const int en_alpha = gl.isen(GL_ALPHA_TEST), en_cull = gl.isen(GL_CULL_FACE);
  const int en_light = gl.isen(GL_LIGHTING), en_fog = gl.isen(GL_FOG);
  const int en_scissor = gl.isen(GL_SCISSOR_TEST), en_stencil = gl.isen(GL_STENCIL_TEST);
  const int en_tex2d = gl.isen(GL_TEXTURE_2D);
  int depth_mask = 1, color_mask[4] = {1, 1, 1, 1}, viewport[4] = {0, 0, 0, 0};
  /* The engine renders some passes into FBOs; if one is still bound when the
   * frame ends, the copy would read it and the quad would be drawn into it --
   * the window would stay black (the black screen seen on hardware). Work on
   * the window's framebuffer, then put the engine's binding back. */
  int fbo = 0;
  /* The engine enables these once and draws through them every frame; the
   * pass must put them back exactly as it found them. */
  int ca[4] = {0, 0, 0, 0};
  gl.getiv(GL_VERTEX_ARRAY, &ca[0]);
  gl.getiv(GL_TEXTURE_COORD_ARRAY, &ca[1]);
  gl.getiv(GL_COLOR_ARRAY, &ca[2]);
  gl.getiv(GL_NORMAL_ARRAY, &ca[3]);
  gl.getiv(GL_FRAMEBUFFER_BINDING_OES, &fbo);
  if (fbo && gl.bindframebuffer) {
    if (s_probe == 0)
      debugPrintf("[scale] engine left framebuffer %d bound: drawing on the window\n", fbo);
    gl.bindframebuffer(GL_FRAMEBUFFER_OES, 0);
  }
  int texenv_mode = (int)GL_MODULATE;
  {
    typedef void (*fn_gette)(unsigned, unsigned, int *);
    fn_gette gte = (fn_gette)dcr_gl_lookup("glGetTexEnviv");
    if (gte)
      gte(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, &texenv_mode);
  }
  gl.getiv(GL_DEPTH_WRITEMASK, &depth_mask);
  gl.getiv(GL_COLOR_WRITEMASK, color_mask);
  gl.getiv(GL_VIEWPORT, viewport);
  /* The engine binds a VBO for its own draws; while one is bound a client
   * array pointer is an offset into it, not an address, and the quad came out
   * degenerate (the black screen). Unbind, restore after. */
  int vbo = 0;
  if (gl.getiv)
    gl.getiv(GL_ARRAY_BUFFER_BINDING, &vbo);
  if (gl.bindbuffer)
    gl.bindbuffer(GL_ARRAY_BUFFER, 0);

  const int prev_unit = gl.getiv ? get_unit() : 0;
  if (gl.active_tex)
    gl.active_tex(0x84C0u /*GL_TEXTURE0*/);
  gl.bind(GL_TEXTURE_2D, s_tex);
  gl.copytex(GL_TEXTURE_2D, 0, 0, 0, 0, 0, NOVA2_ENGINE_W, NOVA2_ENGINE_H);

  int ww = 1280, wh = 720;
  dcr_window_size(&ww, &wh);
  gl.viewport(0, 0, ww, wh);
  gl.disable(GL_DEPTH_TEST);
  gl.disable(GL_BLEND);
  gl.disable(GL_ALPHA_TEST);
  gl.disable(GL_CULL_FACE);
  gl.disable(GL_LIGHTING);
  gl.disable(GL_FOG);
  gl.disable(GL_SCISSOR_TEST);
  gl.disable(GL_STENCIL_TEST);
  gl.colormask(1, 1, 1, 1);
  gl.depthmask(0);
  gl.matrixmode(GL_PROJECTION);
  gl.loadidentity();
  gl.ortho(0.0f, 1.0f, 0.0f, 1.0f, -1.0f, 1.0f);
  gl.matrixmode(GL_MODELVIEW);
  gl.loadidentity();
  gl.enable(GL_TEXTURE_2D);
  gl.texenv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (int)GL_REPLACE);
  gl.color4f(1.0f, 1.0f, 1.0f, 1.0f);
  static const float quad[] = {0, 0, 1, 0, 0, 1, 1, 1};
  /* glCopyTexSubImage2D's row 0 is the bottom of the region, and texture v=0
   * is its bottom row too -- so v must not be flipped here (the picture came
   * out upside down with the flipped set). */
  static const float uv[] = {0, 0, 1, 0, 0, 1, 1, 1};
  gl.enable_client(GL_VERTEX_ARRAY);
  gl.enable_client(GL_TEXTURE_COORD_ARRAY);
  gl.vertexptr(2, GL_FLOAT, 0, quad);
  gl.texcoordptr(2, GL_FLOAT, 0, uv);
  gl.draw(GL_TRIANGLE_STRIP, 0, 4);
  /* The first frames say whether the lift produced a picture at all: a black
   * centre pixel means the engine drew nothing there or the copy failed. */
  s_frames++;
  if (s_probe < 6 && (s_frames == 1 || s_frames == 30 || s_frames == 60 || s_frames == 120 ||
                      s_frames == 240 || s_frames == 900)) {
    s_probe++;
    typedef void (*fn_readpixels)(int, int, int, int, unsigned, unsigned, void *);
    fn_readpixels rp = (fn_readpixels)dcr_gl_lookup("glReadPixels");
    if (rp) {
      unsigned char px[16];
      rp(ww / 2, wh / 2, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, px);
      debugPrintf("[scale] frame %u centre pixel %02x%02x%02x%02x\n", s_frames, px[0], px[1],
                  px[2], px[3]);
    }
  }
  if (ca[0]) gl.enable_client(GL_VERTEX_ARRAY); else gl.disable_client(GL_VERTEX_ARRAY);
  if (ca[1]) gl.enable_client(GL_TEXTURE_COORD_ARRAY); else gl.disable_client(GL_TEXTURE_COORD_ARRAY);
  if (ca[2]) gl.enable_client(GL_COLOR_ARRAY); else gl.disable_client(GL_COLOR_ARRAY);
  if (ca[3]) gl.enable_client(GL_NORMAL_ARRAY); else gl.disable_client(GL_NORMAL_ARRAY);

  /* What the engine expects to find at the start of its next frame. */
  gl.colormask((unsigned char)color_mask[0], (unsigned char)color_mask[1],
               (unsigned char)color_mask[2], (unsigned char)color_mask[3]);
  gl.depthmask((unsigned char)depth_mask);
  gl.viewport(viewport[0], viewport[1], viewport[2], viewport[3]);
  if (en_depth) gl.enable(GL_DEPTH_TEST); else gl.disable(GL_DEPTH_TEST);
  if (en_blend) gl.enable(GL_BLEND); else gl.disable(GL_BLEND);
  if (en_alpha) gl.enable(GL_ALPHA_TEST); else gl.disable(GL_ALPHA_TEST);
  if (en_cull) gl.enable(GL_CULL_FACE); else gl.disable(GL_CULL_FACE);
  if (en_light) gl.enable(GL_LIGHTING); else gl.disable(GL_LIGHTING);
  if (en_fog) gl.enable(GL_FOG); else gl.disable(GL_FOG);
  if (en_scissor) gl.enable(GL_SCISSOR_TEST); else gl.disable(GL_SCISSOR_TEST);
  if (en_stencil) gl.enable(GL_STENCIL_TEST); else gl.disable(GL_STENCIL_TEST);
  if (fbo && gl.bindframebuffer)
    gl.bindframebuffer(GL_FRAMEBUFFER_OES, (unsigned)fbo);
  gl.texenv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, texenv_mode);
  if (gl.active_tex)
    gl.active_tex((unsigned)prev_unit);
  if (gl.bindbuffer)
    gl.bindbuffer(GL_ARRAY_BUFFER, (unsigned)vbo);
  if (en_tex2d) gl.enable(GL_TEXTURE_2D); else gl.disable(GL_TEXTURE_2D);
}

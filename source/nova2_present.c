/* nova2_present.c -- the engine renders into an FBO, the port puts that FBO on
 * the screen.
 *
 * This is the PS Vita port's arrangement (MetalSyntax/N.O.V.A-2-vita main.c
 * renders the whole game into gl_game_fbo_init(g_eng_w, g_eng_h) and presents
 * that), and it is what this port should have done from the start. The engine's
 * drawing space and the window are then unrelated:
 *
 *   - the engine draws at its own 960x640 with its own viewport, untouched;
 *   - one ES 2 quad at the end scales/centres that frame into 1280x720;
 *   - nothing the engine does can be "stretched twice", which is what produced
 *     the duplicated title screen when the port rewrote glViewport under it.
 *
 * The FBO is installed by making the engine's "0" mean this FBO: the port wraps
 * glBindFramebuffer and substitutes, so the engine's own render-target switches
 * (1024x1024, 960x640) still work and only the default framebuffer is diverted.
 *
 * MIT.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "util.h"

#define GL_TEXTURE_2D 0x0DE1u
#define GL_TEXTURE0 0x84C0u
#define GL_TRIANGLE_STRIP 0x0005u
#define GL_FRAMEBUFFER 0x8D40u
#define GL_COLOR_ATTACHMENT0 0x8CE0u
#define GL_TEXTURE_MIN_FILTER 0x2801u
#define GL_TEXTURE_MAG_FILTER 0x2800u
#define GL_TEXTURE_WRAP_S 0x2802u
#define GL_TEXTURE_WRAP_T 0x2803u
#define GL_LINEAR 0x2601u
#define GL_CLAMP_TO_EDGE 0x812Fu
#define GL_RGBA 0x1908u
#define GL_UNSIGNED_BYTE 0x1401u
#define GL_RGBA8 0x8058u
#define GL_VERTEX_SHADER 0x8B31u
#define GL_FRAGMENT_SHADER 0x8B30u
#define GL_COMPILE_STATUS 0x8B81u
#define GL_LINK_STATUS 0x8B82u
#define GL_ARRAY_BUFFER 0x8892u
#define GL_FLOAT 0x1406u
#define GL_STATIC_DRAW 0x88E4u
#define GL_BLEND 0x0BE2u
#define GL_DEPTH_TEST 0x0B71u
#define GL_SCISSOR_TEST 0x0C11u
#define GL_CULL_FACE 0x0B44u
#define GL_DITHER 0x0BD0u
#define GL_TEXTURE_2D_ENABLE 0x0DE1u

/* the presentation settings, owned by nova2_config.c */
extern float g_nova2_cfg_zoom;
extern int g_nova2_cfg_offset_x, g_nova2_cfg_offset_y;
static float nova2_present_zoom(void) { return g_nova2_cfg_zoom; }
static int nova2_present_offset_x(void) { return g_nova2_cfg_offset_x; }
static int nova2_present_offset_y(void) { return g_nova2_cfg_offset_y; }

typedef unsigned GLenum;
typedef int GLint;
typedef int GLsizei;
typedef unsigned GLuint;
typedef unsigned GLbitfield;
typedef float GLfloat;

typedef struct {
  void (*GenTextures)(GLsizei, GLuint *);
  void (*BindTexture)(GLenum, GLuint);
  void (*TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
  void (*CopyTexSubImage2D)(GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei);
  void (*TexParameteri)(GLenum, GLenum, GLint);
  void (*GenFramebuffers)(GLsizei, GLuint *);
  void (*BindFramebuffer)(GLenum, GLuint);
  void (*FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
  GLenum (*CheckFramebufferStatus)(GLenum);
  void (*DeleteFramebuffers)(GLsizei, const GLuint *);
  void (*Viewport)(GLint, GLint, GLsizei, GLsizei);
  void (*ClearColor)(GLfloat, GLfloat, GLfloat, GLfloat);
  void (*Clear)(GLbitfield);
  void (*Disable)(GLenum);
  void (*Enable)(GLenum);
  void (*UseProgram)(GLuint);
  GLuint (*CreateShader)(GLenum);
  void (*ShaderSource)(GLuint, GLsizei, const char *const *, const GLint *);
  void (*CompileShader)(GLuint);
  void (*GetShaderiv)(GLuint, GLenum, GLint *);
  GLuint (*CreateProgram)(void);
  void (*AttachShader)(GLuint, GLuint);
  void (*LinkProgram)(GLuint);
  void (*GetProgramiv)(GLuint, GLenum, GLint *);
  GLint (*GetUniformLocation)(GLuint, const char *);
  GLint (*GetAttribLocation)(GLuint, const char *);
  void (*Uniform1i)(GLint, GLint);
  void (*Uniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
  void (*GenBuffers)(GLsizei, GLuint *);
  void (*BindBuffer)(GLenum, GLuint);
  void (*BufferData)(GLenum, long, const void *, GLenum);
  void (*EnableVertexAttribArray)(GLuint);
  void (*VertexAttribPointer)(GLuint, GLint, GLenum, unsigned char, GLsizei, const void *);
  void (*DrawArrays)(GLenum, GLint, GLsizei);
  void (*ActiveTexture)(GLenum);
  void (*PixelStorei)(GLenum, GLint);
  void (*Finish)(void);
} Api;

extern void *dcr_gl_lookup(const char *name);

static Api s_gl;
static int s_ready, s_tried;
static GLuint s_fbo, s_tex, s_prog, s_vbo;
static GLint s_u_rect, s_u_win;
static int s_w, s_h; /* the FBO's size = the engine's surface */

static int load_api(void) {
#define G(f) s_gl.f = (void *)dcr_gl_lookup("gl" #f)
  G(GenTextures);
  G(BindTexture);
  G(TexImage2D);
  G(CopyTexSubImage2D);
  G(TexParameteri);
  G(GenFramebuffers);
  G(BindFramebuffer);
  G(FramebufferTexture2D);
  G(CheckFramebufferStatus);
  G(Viewport);
  G(ClearColor);
  G(Clear);
  G(Disable);
  G(Enable);
  G(UseProgram);
  G(CreateShader);
  G(ShaderSource);
  G(CompileShader);
  G(GetShaderiv);
  G(CreateProgram);
  G(AttachShader);
  G(LinkProgram);
  G(GetProgramiv);
  G(GetUniformLocation);
  G(GetAttribLocation);
  G(Uniform1i);
  G(Uniform4f);
  G(GenBuffers);
  G(BindBuffer);
  G(BufferData);
  G(EnableVertexAttribArray);
  G(VertexAttribPointer);
  G(DrawArrays);
  G(ActiveTexture);
  G(PixelStorei);
#undef G
  return (s_gl.CopyTexSubImage2D && s_gl.CreateShader &&
          s_gl.BufferData && s_gl.DrawArrays)
             ? 0
             : -1;
}

static GLuint compile(GLenum type, const char *src) {
  GLuint sh = s_gl.CreateShader(type);
  if (!sh)
    return 0;
  s_gl.ShaderSource(sh, 1, &src, NULL);
  s_gl.CompileShader(sh);
  GLint ok = 0;
  s_gl.GetShaderiv(sh, GL_COMPILE_STATUS, &ok);
  return ok ? sh : 0;
}

static const char *k_vs =
    "attribute vec2 a_pos;\n"
    "uniform vec4 u_rect;\n" /* x, y, w, h in pixels */
    "uniform vec2 u_win;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "  vec2 p = u_rect.xy + a_pos * u_rect.zw;\n"
    "  vec2 ndc = vec2(p.x / u_win.x, p.y / u_win.y) * 2.0 - 1.0;\n"
    "  gl_Position = vec4(ndc, 0.0, 1.0);\n"
    "  v_uv = a_pos;\n"
    "}\n";

static const char *k_fs =
    "precision mediump float;\n"
    "uniform sampler2D u_tex;\n"
    "varying vec2 v_uv;\n"
    "void main() { gl_FragColor = texture2D(u_tex, v_uv); }\n";

int nova2_present_init(int w, int h) {
  if (s_tried)
    return s_ready ? 0 : -1;
  s_tried = 1;
  if (load_api() != 0) {
    debugPrintf("[present] GL entry points missing; the engine draws to the window\n");
    return -1;
  }
  debugPrintf("[present] entry points: genfb %d fbtex %d check %d shader %d\n",
              s_gl.GenFramebuffers != NULL, s_gl.FramebufferTexture2D != NULL,
              s_gl.CheckFramebufferStatus != NULL, s_gl.CreateShader != NULL);
  s_w = w;
  s_h = h;

  s_gl.GenTextures(1, &s_tex);
  s_gl.BindTexture(GL_TEXTURE_2D, s_tex);
  s_gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  s_gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  s_gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  s_gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  /* ES 2 requires internalformat == format here; GL_RGBA8 is an ES 3
   * sized format and raised GL_INVALID_ENUM, which left the texture
   * with no storage and the framebuffer incomplete. */
  s_gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);

  /* No framebuffer object: the engine draws straight to the window at its own
   * 854x480, and each frame the port copies that region into this texture
   * (glCopyTexSubImage2D, the same lift the nova_nx port uses on this engine
   * family). The FBO route was tried first and this driver never reported one
   * complete. */
  const GLuint vs = compile(GL_VERTEX_SHADER, k_vs);
  const GLuint fs = compile(GL_FRAGMENT_SHADER, k_fs);
  s_prog = s_gl.CreateProgram();
  if (vs && fs && s_prog) {
    s_gl.AttachShader(s_prog, vs);
    s_gl.AttachShader(s_prog, fs);
    s_gl.LinkProgram(s_prog);
    GLint ok = 0;
    s_gl.GetProgramiv(s_prog, GL_LINK_STATUS, &ok);
    if (!ok) {
      debugPrintf("[present] quad program failed to link\n");
      return -1;
    }
  } else {
    debugPrintf("[present] quad program failed to build\n");
    return -1;
  }

  static const float verts[8] = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f};
  s_gl.GenBuffers(1, &s_vbo);
  s_gl.BindBuffer(GL_ARRAY_BUFFER, s_vbo);
  s_gl.BufferData(GL_ARRAY_BUFFER, (long)sizeof verts, verts, GL_STATIC_DRAW);

  s_u_rect = s_gl.GetUniformLocation(s_prog, "u_rect");
  s_u_win = s_gl.GetUniformLocation(s_prog, "u_win");
  s_gl.UseProgram(s_prog);
  s_gl.Uniform1i(s_gl.GetUniformLocation(s_prog, "u_tex"), 0);
  s_ready = 1;
  debugPrintf("[present] rendering into a %dx%d framebuffer, presented as one quad\n", w, h);
  return 0;
}

int nova2_present_active(void) { return s_ready; }
unsigned nova2_present_fbo(void) { return s_fbo; }

/* Draw the FBO onto the window. fit: keep the frame's shape and centre it.
 * fill: stretch it to the window. */
void nova2_present_frame(int win_w, int win_h, int fit) {
  if (!s_ready || win_w <= 0 || win_h <= 0)
    return;
  s_gl.Disable(GL_SCISSOR_TEST);
  s_gl.Disable(GL_BLEND);
  s_gl.Disable(GL_DEPTH_TEST);
  s_gl.Disable(GL_CULL_FACE);
  s_gl.Viewport(0, 0, win_w, win_h);
  s_gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
  s_gl.Clear(0x00004000u /*GL_COLOR_BUFFER_BIT*/);

  /* display.zoom / offset apply here too: with the copy-based lift this is the
   * code that actually decides how big the engine's frame is drawn, so leaving
   * it out made zoom do nothing at all. */
  float x = 0, y = 0, w = (float)win_w, h = (float)win_h;
  if (fit) {
    const float sx = (float)win_w / (float)s_w, sy = (float)win_h / (float)s_h;
    const float sc = sx < sy ? sx : sy;
    w = (float)s_w * sc;
    h = (float)s_h * sc;
    x = ((float)win_w - w) * 0.5f;
    y = ((float)win_h - h) * 0.5f;
  }

  /* grab the engine's picture out of the window before anything is drawn over
   * it: this is the whole lift */
  s_gl.ActiveTexture(GL_TEXTURE0);
  s_gl.BindTexture(GL_TEXTURE_2D, s_tex);
  s_gl.CopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, s_w, s_h);

  {
    const float z = nova2_present_zoom();
    if (z != 1.0f) {
      w *= z;
      h *= z;
      x = ((float)win_w - w) * 0.5f;
      y = ((float)win_h - h) * 0.5f;
    }
    x += (float)nova2_present_offset_x();
    y += (float)nova2_present_offset_y();
  }

  s_gl.UseProgram(s_prog);
  s_gl.Uniform4f(s_u_win, (GLfloat)win_w, (GLfloat)win_h, 0.0f, 0.0f);
  s_gl.Uniform4f(s_u_rect, x, y, w, h);
  s_gl.ActiveTexture(GL_TEXTURE0);
  s_gl.BindTexture(GL_TEXTURE_2D, s_tex);
  s_gl.BindBuffer(GL_ARRAY_BUFFER, s_vbo);
  const GLint a = s_gl.GetAttribLocation(s_prog, "a_pos");
  if (a >= 0) {
    s_gl.EnableVertexAttribArray((GLuint)a);
    s_gl.VertexAttribPointer((GLuint)a, 2, GL_FLOAT, 0, 0, NULL);
  }
  s_gl.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

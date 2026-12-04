/* nova2_pvrtc.c -- a PVRTC 1 decoder (2 and 4 bits a pixel) to RGBA8.
 *
 * The game's textures are PVRTC (PowerVR) compressed, which the Switch's GPU
 * cannot sample. The engine has a software decoder for phones without
 * PowerVR, but its 2 bpp output is wrong (white models, striped alpha). So
 * the driver is said to have GL_IMG_texture_compression_pvrtc (nova2_gl_oes.c), the
 * engine hands the compressed data to glCompressedTexImage2D, and it is
 * decoded here.
 *
 * The format, as Imagination documents it: the image is a grid of 64-bit
 * blocks (4x4 pixels at 4 bpp, 8x4 at 2 bpp) in Morton order. Each block has
 * two colours (A and B) and a modulation value per pixel. A pixel's A and B
 * are the bilinear blend of the four nearest blocks' colours (the blocks'
 * centres being their sample points); the modulation mixes A and B in
 * eighths. Written from the format's description. MIT.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* a block's A or B colour in 8-bit RGBA */
typedef struct {
  int r, g, b, a;
} Col;

static int x5(int v) { return (v << 3) | (v >> 2); }
static int x4(int v) { return (v << 4) | v; }
static int x3(int v) { return (v << 5) | (v << 2) | (v >> 1); }

static Col colour_b(uint32_t w) {
  const uint32_t c = w >> 16;
  Col o;
  if (c & 0x8000) { /* opaque: RGB 555 */
    o.r = x5((c >> 10) & 31), o.g = x5((c >> 5) & 31), o.b = x5(c & 31), o.a = 255;
  } else { /* ARGB 3444 */
    o.a = x3((c >> 12) & 7), o.r = x4((c >> 8) & 15), o.g = x4((c >> 4) & 15), o.b = x4(c & 15);
  }
  return o;
}

static Col colour_a(uint32_t w) {
  const uint32_t c = w & 0xffff;
  Col o;
  if (c & 0x8000) { /* opaque: RGB 554 */
    o.r = x5((c >> 10) & 31), o.g = x5((c >> 5) & 31), o.b = x4((c >> 1) & 15), o.a = 255;
  } else { /* ARGB 3443 */
    o.a = x3((c >> 12) & 7), o.r = x4((c >> 8) & 15), o.g = x4((c >> 4) & 15), o.b = x3((c >> 1) & 7);
  }
  return o;
}

/* the block at (bx, by) in Morton order: y's bit below x's, while both
 * dimensions have bits; the larger one's rest above */
static uint32_t morton(uint32_t bx, uint32_t by, uint32_t nbx, uint32_t nby) {
  const uint32_t mn = nbx < nby ? nbx : nby;
  uint32_t out = 0, src = 1, dst = 1, shift = 0;
  while (src < mn) {
    if (by & src)
      out |= dst;
    if (bx & src)
      out |= dst << 1;
    src <<= 1, dst <<= 2, shift++;
  }
  const uint32_t rest = (nby < nbx ? bx : by) >> shift;
  return out | (rest << (2 * shift));
}

static const int k_mod4[4] = {0, 3, 5, 8};

/* src: the level's data; w, h: its size in pixels; dst: w*h RGBA8 */
int nova2_pvrtc_decode(const uint8_t *src, size_t src_len, int w, int h, int two_bpp, uint8_t *dst) {
  if (w <= 0 || h <= 0)
    return -1;
  const int bw = two_bpp ? 8 : 4, bh = 4;
  int nbx = (w + bw - 1) / bw, nby = (h + bh - 1) / bh;
  if (nbx < 2)
    nbx = 2;
  if (nby < 2)
    nby = 2;
  if (src_len < (size_t)nbx * nby * 8)
    return -1;
  const int W = nbx * bw, H = nby * bh; /* the decoded grid (at least 2x2 blocks) */
  /* per block: its two colours and its mode bit */
  Col *ca = malloc(sizeof(Col) * nbx * nby), *cb = malloc(sizeof(Col) * nbx * nby);
  /* per pixel of the grid: the modulation (0..8), -1 to interpolate, -2
   * punch-through (4 bpp: transparent); and the 2 bpp interpolation mode */
  int8_t *mod = malloc((size_t)W * H), *mmode = malloc((size_t)W * H);
  if (!ca || !cb || !mod || !mmode) {
    free(ca), free(cb), free(mod), free(mmode);
    return -1;
  }
  for (int by = 0; by < nby; by++)
    for (int bx = 0; bx < nbx; bx++) {
      const uint8_t *b = src + (size_t)morton((uint32_t)bx, (uint32_t)by, (uint32_t)nbx, (uint32_t)nby) * 8;
      uint32_t mw = (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
      const uint32_t cw = (uint32_t)b[4] | (uint32_t)b[5] << 8 | (uint32_t)b[6] << 16 | (uint32_t)b[7] << 24;
      ca[by * nbx + bx] = colour_a(cw);
      cb[by * nbx + bx] = colour_b(cw);
      const int flag = cw & 1;
      const int ox = bx * bw, oy = by * bh;
      if (!two_bpp) {
        for (int y = 0; y < 4; y++)
          for (int x = 0; x < 4; x++) {
            const int v = (mw >> (2 * (y * 4 + x))) & 3;
            int m;
            if (flag) /* punch-through: 0, 1/2, transparent, 1 */
              m = v == 0 ? 0 : v == 1 ? 4 : v == 2 ? -2 : 8;
            else
              m = k_mod4[v];
            mod[(oy + y) * W + ox + x] = (int8_t)m;
            mmode[(oy + y) * W + ox + x] = 0;
          }
      } else if (!flag) { /* 1 bit a pixel: A or B */
        for (int y = 0; y < 4; y++)
          for (int x = 0; x < 8; x++) {
            mod[(oy + y) * W + ox + x] = (int8_t)(((mw >> (y * 8 + x)) & 1) ? 8 : 0);
            mmode[(oy + y) * W + ox + x] = 0;
          }
      } else { /* 2 bits for every other pixel (a checkerboard), the rest interpolated */
        int mode = 1; /* from all four neighbours */
        if (mw & 1) {
          mode = (mw & (1u << 20)) ? 3 /* vertical */ : 2 /* horizontal */;
          if (mw & (1u << 21))
            mw |= 1u << 20;
          else
            mw &= ~(1u << 20);
        }
        if (mw & 2)
          mw |= 1;
        else
          mw &= ~1u;
        for (int y = 0; y < 4; y++)
          for (int x = 0; x < 8; x++) {
            int8_t *p = &mod[(oy + y) * W + ox + x];
            mmode[(oy + y) * W + ox + x] = (int8_t)mode;
            if (((x ^ y) & 1) == 0) {
              *p = (int8_t)k_mod4[mw & 3];
              mw >>= 2;
            } else {
              *p = -1;
            }
          }
      }
    }
  /* the interpolated modulations (2 bpp), from the stored neighbours (the
   * image wraps around) */
  if (two_bpp)
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++) {
        int8_t *p = &mod[y * W + x];
        if (*p != -1)
          continue;
        const int l = mod[y * W + (x + W - 1) % W], r = mod[y * W + (x + 1) % W];
        const int u = mod[((y + H - 1) % H) * W + x], d = mod[((y + 1) % H) * W + x];
        const int md = mmode[y * W + x];
        if (md == 2)
          *p = (int8_t)((l + r + 1) / 2);
        else if (md == 3)
          *p = (int8_t)((u + d + 1) / 2);
        else
          *p = (int8_t)((l + r + u + d + 2) / 4);
      }
  /* the pixels: the colours blended from the four nearest block centres */
  const int tot = bw * bh;
  for (int y = 0; y < h; y++) {
    const int ys = (y - bh / 2 + H) % H, by0 = ys / bh, v = ys % bh, by1 = (by0 + 1) % nby;
    for (int x = 0; x < w; x++) {
      const int xs = (x - bw / 2 + W) % W, bx0 = xs / bw, u = xs % bw, bx1 = (bx0 + 1) % nbx;
      const int wp = (bw - u) * (bh - v), wq = u * (bh - v), wr = (bw - u) * v, ws = u * v;
      const int ip = by0 * nbx + bx0, iq = by0 * nbx + bx1, ir = by1 * nbx + bx0, is = by1 * nbx + bx1;
#define BL(c, f) ((c[ip].f * wp + c[iq].f * wq + c[ir].f * wr + c[is].f * ws + tot / 2) / tot)
      const int ar = BL(ca, r), ag = BL(ca, g), ab = BL(ca, b), aa = BL(ca, a);
      const int br = BL(cb, r), bg = BL(cb, g), bb = BL(cb, b), ba = BL(cb, a);
#undef BL
      int m = mod[y * W + x];
      uint8_t *o = dst + ((size_t)y * w + x) * 4;
      if (m == -2) { /* punch-through: the mid colour, no alpha */
        o[0] = (uint8_t)((ar + br) / 2), o[1] = (uint8_t)((ag + bg) / 2), o[2] = (uint8_t)((ab + bb) / 2), o[3] = 0;
        continue;
      }
      o[0] = (uint8_t)((ar * (8 - m) + br * m) / 8);
      o[1] = (uint8_t)((ag * (8 - m) + bg * m) / 8);
      o[2] = (uint8_t)((ab * (8 - m) + bb * m) / 8);
      o[3] = (uint8_t)((aa * (8 - m) + ba * m) / 8);
    }
  }
  free(ca), free(cb), free(mod), free(mmode);
  return 0;
}

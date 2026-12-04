/* nova2_atc.c -- the Adreno ATC texture blocks, decoded to RGBA.
 *
 * The third hardware run's archive dump settled what the data is:
 *
 *   [pak] findFile("gameloft.bsprite") on 437 entries -> 248      <- hit
 *   [pak] findFile("gameloft.tga") on 437 entries -> -1  <-- MISS
 *
 * and the reader's own entry names say why:
 *
 *   [pak]   [0] 2d_menu_elements.atc
 *   [pak]   [1] 2d_menu_elements.bsprite
 *   [pak]   [2] 2d_menu_elements_highres.atc
 *
 * The Android data set stores its textures as **ATC** (Adreno's format, the
 * `ATCA` DDS fourCC), and the engine only asks for those when the device says
 * it has ATC -- which is what `getTextureCompression()` answers. The port
 * answered "raw", so the engine asked for `.tga`, which no archive contains:
 * every texture missed, the menu's font module stayed NULL, the screen stayed
 * black.
 *
 * A Switch GPU has no ATC either, so the blocks are decoded here and uploaded
 * uncompressed -- the same shape as the port's PVRTC path.
 *
 * The decode is ATC's, from the reference port's tools/convert_atc_to_dxt.py
 * (which converted the same data set's ATCA DDS files to DXT5):
 *
 *   colour: RGB555 endpoint + RGB565 endpoint, 2-bit indices, four
 *           colours, mode picked by bit 15 of the first endpoint
 *           c0 > c1 -> 5/8 a + 3/8 b and 3/8 a + 5/8 b
 *           c0 <= c1 -> (a+b)/2 and opaque black
 *   alpha:  ATC_RGBA_EXPLICIT_ALPHA  4 bits per pixel, 8 bytes after the colour
 *           ATC_RGBA_INTERPOLATED    a0, a1 + 3-bit indices (DXT5's scheme)
 *   ATC_RGB is the colour block alone.
 *
 * MIT.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "dcr_path.h"
#include "util.h"

static inline uint8_t expand5(uint32_t v) { return (uint8_t)((v << 3) | (v >> 2)); }
static inline uint8_t expand6(uint32_t v) { return (uint8_t)((v << 2) | (v >> 4)); }

/* One 8-byte ATC colour block -> 16 RGB triples, row major.
 *
 * The layout is Qualcomm's, not DXT's, and it is easy to get wrong: the FIRST
 * endpoint is RGB555 with bit 15 as a mode flag, the SECOND is RGB565, and the
 * palette order differs from DXT's. (An earlier version of this file used 555
 * for both endpoints and picked the mode with `c0 > c1`; it still produced a
 * recognisable Gameloft logo, which is exactly what made the mistake survive --
 * but it turned every real texture into the banded noise on screen.)
 *
 * Cross-checked against the PS Vita port of this same game,
 * MetalSyntax/N.O.V.A-2-vita source/reimpl/atc.c, which documents the same
 * three points and fixes a black screen with them.
 *
 *   mode (c0 & 0x8000) == 0:  { c0, (5*c0+3*c1)/8, (3*c0+5*c1)/8, c1 }
 *   mode (c0 & 0x8000) != 0:  { 0,  c0 - c1/4,      c0,             c1 }
 */
static void atc_colour(const uint8_t *blk, uint8_t px[16][3]) {
  const uint32_t c0 = (uint32_t)blk[0] | ((uint32_t)blk[1] << 8);
  const uint32_t c1 = (uint32_t)blk[2] | ((uint32_t)blk[3] << 8);
  const uint32_t idx = (uint32_t)blk[4] | ((uint32_t)blk[5] << 8) | ((uint32_t)blk[6] << 16) |
                       ((uint32_t)blk[7] << 24);

  const int e0[3] = {expand5((c0 >> 10) & 0x1F), expand5((c0 >> 5) & 0x1F), expand5(c0 & 0x1F)};
  const int e1[3] = {expand5((c1 >> 11) & 0x1F), expand6((c1 >> 5) & 0x3F), expand5(c1 & 0x1F)};

  int pal[4][3];
  for (int ch = 0; ch < 3; ch++) {
    if (c0 & 0x8000u) {
      const int v = e0[ch] - e1[ch] / 4;
      pal[0][ch] = 0;
      pal[1][ch] = v < 0 ? 0 : v;
      pal[2][ch] = e0[ch];
      pal[3][ch] = e1[ch];
    } else {
      pal[0][ch] = e0[ch];
      pal[1][ch] = (5 * e0[ch] + 3 * e1[ch]) / 8;
      pal[2][ch] = (3 * e0[ch] + 5 * e1[ch]) / 8;
      pal[3][ch] = e1[ch];
    }
  }
  for (int i = 0; i < 16; i++) {
    const int k = (int)((idx >> (2 * i)) & 3u);
    px[i][0] = (uint8_t)pal[k][0];
    px[i][1] = (uint8_t)pal[k][1];
    px[i][2] = (uint8_t)pal[k][2];
  }
}

/* ATC_RGBA_EXPLICIT_ALPHA: 4 bits per pixel, 8 bytes. */
static void atc_alpha_explicit(const uint8_t *blk, uint8_t a[16]) {
  for (int i = 0; i < 16; i++) {
    const uint8_t byte = blk[i >> 1];
    const int nib = (i & 1) ? (byte >> 4) : (byte & 0xF);
    a[i] = (uint8_t)((nib << 4) | nib);
  }
}

/* ATC_RGBA_INTERPOLATED_ALPHA: a0, a1 + 3-bit indices (DXT5's alpha block). */
static void atc_alpha_interp(const uint8_t *blk, uint8_t a[16]) {
  const int a0 = blk[0], a1 = blk[1];
  uint8_t pal[8];
  pal[0] = (uint8_t)a0;
  pal[1] = (uint8_t)a1;
  if (a0 > a1) {
    for (int k = 0; k < 6; k++)
      pal[2 + k] = (uint8_t)(((6 - k) * a0 + (1 + k) * a1) / 7);
  } else {
    for (int k = 0; k < 4; k++)
      pal[2 + k] = (uint8_t)(((4 - k) * a0 + (1 + k) * a1) / 5);
    pal[6] = 0;
    pal[7] = 255;
  }
  uint64_t bits = 0;
  for (int i = 0; i < 6; i++)
    bits |= (uint64_t)blk[2 + i] << (8 * i);
  for (int i = 0; i < 16; i++)
    a[i] = pal[(int)((bits >> (3 * i)) & 7u)];
}

/* kind: 0 = ATC_RGB, 1 = explicit alpha, 2 = interpolated alpha. */
int nova2_atc_decode(const uint8_t *src, size_t src_len, int w, int h, int kind, uint8_t *dst) {
  if (!src || !dst || w <= 0 || h <= 0)
    return -1;
  const int bw = (w + 3) / 4, bh = (h + 3) / 4;
  const size_t block = kind == 0 ? 8u : 16u;
  if (src_len < (size_t)bw * (size_t)bh * block)
    return -1;
  const uint8_t *s = src;
  for (int by = 0; by < bh; by++) {
    for (int bx = 0; bx < bw; bx++) {
      uint8_t px[16][3];
      uint8_t al[16];
      /* ATC_RGB is the colour block alone (8 bytes, proven against the
       * reference converter byte for byte). The RGBA variants put the ALPHA
       * block FIRST and the colour block second -- found by dumping the game's
       * own font atlas (1024x64, format 0x8c93) and decoding it all four ways:
       * colour-first is noise, alpha-first is a clean glyph sheet
       * ("ABCDEFGHIJKLMNOPQRSTUVWXYZ@abc..."). */
      if (kind == 0) {
        atc_colour(s, px);
        for (int i = 0; i < 16; i++)
          al[i] = 255;
      } else {
        atc_colour(s + 8, px);
        if (kind == 1)
          atc_alpha_explicit(s, al);
        else
          atc_alpha_interp(s, al);
      }
      for (int i = 0; i < 16; i++) {
        const int x = bx * 4 + (i & 3), y = by * 4 + (i >> 2);
        if (x >= w || y >= h)
          continue;
        uint8_t *d = dst + ((size_t)y * (size_t)w + (size_t)x) * 4u;
        d[0] = px[i][0];
        d[1] = px[i][1];
        d[2] = px[i][2];
        d[3] = al[i];
      }
      s += block;
    }
  }
  return 0;
}


/* ---------------------------------------------------------------- dump
 * One texture's compressed bytes and the decode, written next to the game so
 * the decode can be checked off-console against the reference converter: if
 * the two disagree, the block maths is wrong; if they agree and the screen is
 * still wrong, the problem is after the decode. */
static int s_dumped;
static int s_dumped8;

static void bmp_write(const char *path, const uint8_t *rgba, int w, int h) {
  FILE *f = fopen(path, "wb");
  if (!f)
    return;
  const int row = (w * 3 + 3) & ~3;
  const int data = row * h;
  uint8_t hdr[54] = {0};
  hdr[0] = 'B';
  hdr[1] = 'M';
  const uint32_t total = 54u + (uint32_t)data;
  memcpy(hdr + 2, &total, 4);
  const uint32_t off = 54;
  memcpy(hdr + 10, &off, 4);
  const uint32_t hs = 40;
  memcpy(hdr + 14, &hs, 4);
  const int32_t ww = w, hh = h;
  memcpy(hdr + 18, &ww, 4);
  memcpy(hdr + 22, &hh, 4);
  const uint16_t planes = 1, bpp = 24;
  memcpy(hdr + 26, &planes, 2);
  memcpy(hdr + 28, &bpp, 2);
  const uint32_t ds = (uint32_t)data;
  memcpy(hdr + 34, &ds, 4);
  fwrite(hdr, 1, 54, f);
  uint8_t line[3 * 4096];
  for (int y = h - 1; y >= 0; y--) {
    const uint8_t *src = rgba + (size_t)y * (size_t)w * 4u;
    for (int x = 0; x < w; x++) {
      line[x * 3 + 0] = src[x * 4 + 2];
      line[x * 3 + 1] = src[x * 4 + 1];
      line[x * 3 + 2] = src[x * 4 + 0];
    }
    memset(line + w * 3, 0, (size_t)(row - w * 3));
    fwrite(line, 1, (size_t)row, f);
  }
  fclose(f);
}

/* Up to four distinct textures, so the big ones (the splash artwork, which is
 * what still shows the banding) are certainly among them. */
static int s_dump_used;
static struct { int w, h, kind; } s_dump_done[4];

static int dump_slot(int w, int h, int kind) {
  for (int i = 0; i < s_dump_used; i++)
    if (s_dump_done[i].w == w && s_dump_done[i].h == h && s_dump_done[i].kind == kind)
      return -1;
  if (s_dump_used >= 4)
    return -1;
  s_dump_done[s_dump_used].w = w;
  s_dump_done[s_dump_used].h = h;
  s_dump_done[s_dump_used].kind = kind;
  return s_dump_used++;
}

void nova2_atc_dump(const uint8_t *raw, int raw_len, const uint8_t *rgba, int w, int h, int kind) {
  if (w > 4096 || h > 4096 || w <= 0 || h <= 0)
    return;
  /* big textures only past the first two slots: the small ones are already
   * proven, and the banding is on the large artwork */
  if (s_dump_used >= 2 && (w < 512 || h < 512))
    return;
  const int slot = dump_slot(w, h, kind);
  if (slot < 0)
    return;
  char path[DCR_PATH_MAX];
  if (slot == 0)
    snprintf(path, sizeof path, "%s/atc-raw.bin", dcr_game_root());
  else
    snprintf(path, sizeof path, "%s/atc-raw%d.bin", dcr_game_root(), slot);
  FILE *f = fopen(path, "wb");
  if (f) {
    fwrite(raw, 1, (size_t)(raw_len > 0 ? raw_len : 0), f);
    fclose(f);
  }
  if (slot == 0)
    snprintf(path, sizeof path, "%s/atc-dec.bmp", dcr_game_root());
  else
    snprintf(path, sizeof path, "%s/atc-dec%d.bmp", dcr_game_root(), slot);
  bmp_write(path, rgba, w, h);
  debugPrintf("[atc] dumped %dx%d kind %d: %d bytes -> atc-raw%s.bin + atc-dec%s.bmp\n", w, h, kind,
              raw_len, slot ? (slot == 1 ? "1" : slot == 2 ? "2" : "3") : "",
              slot ? (slot == 1 ? "1" : slot == 2 ? "2" : "3") : "");
}


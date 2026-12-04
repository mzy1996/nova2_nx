/* nova2_pak.c -- what the engine's archive readers hold, and what it asks them.
 *
 * The one symptom left after the shaders started compiling is that every
 * texture and font lookup misses:
 *
 *   Texture not found menu_font_big.tga !!!   (no fopen, no Java call)
 *   Can not load font interface.bsprite       -> the menu's font module is NULL
 *
 * while the archives themselves are read fine (the 1396-byte shader programs
 * are assembled from `.bdae` members of effects.gla, read by name). So the
 * lookup itself is the suspect, and it is CCustomPakReader::findFile
 * (0x2bfa6c) -- NOT glitch::io::CPakReader, which the first attempt hooked and
 * which the engine never calls.
 *
 * The disassembly of CCustomPakReader::findFile:
 *
 *   if (!name) return -1;
 *   if (this->[0x2c]) { lowercase a copy of the name; use that }
 *   if (this->[0x2d]) { strip everything up to the last '\' or '/' }
 *   begin = this->[0x20]; end = this->[0x24];
 *   entries are 16 bytes; count = (end - begin) / 16
 *   BINARY SEARCH: entry = begin + mid*16;
 *                  cmp = strcmp(*(char **)(entry + 8), query);
 *   return the index, or -1
 *
 * A binary search needs the vector sorted and the names readable: one bad name
 * and everything after it misses. That is the shape of the symptom, and this
 * hook answers it directly -- it reimplements the same search (so the engine's
 * behaviour is kept) and prints the entry names, which cannot be seen from
 * outside.
 *
 * MIT.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "so_util.h"
#include "util.h"

#include "nova2.h"

/* CCustomPakReader (the .gla reader) */
#define C_STRIDE     0x10u
#define C_OFF_BEGIN  0x20u
#define C_OFF_END    0x24u
#define C_OFF_NAME   0x08u
#define C_OFF_FOLD   0x2Cu
#define C_OFF_STRIP  0x2Du

static int s_calls;
static int s_dumped;

static const char *entry_name(uint32_t begin, int i) {
  const uint8_t *e = (const uint8_t *)(begin + (uint32_t)i * C_STRIDE);
  return (const char *)*(const uint32_t *)(e + C_OFF_NAME);
}

static int hook_findfile(void *self, const char *name) {
  if (!self || !name)
    return -1;
  const uint8_t *p = (const uint8_t *)self;
  const uint32_t begin = *(const uint32_t *)(p + C_OFF_BEGIN);
  const uint32_t end = *(const uint32_t *)(p + C_OFF_END);
  const int count = end > begin ? (int)((end - begin) / C_STRIDE) : 0;

  /* The query as the engine builds it (see the disassembly). */
  char folded[256];
  const char *q = name;
  if (p[C_OFF_FOLD]) {
    int n = 0;
    for (const char *c = name; *c && n < (int)sizeof folded - 1; c++) {
      char ch = *c;
      if (ch >= 'A' && ch <= 'Z')
        ch = (char)(ch + 32);
      folded[n++] = ch;
    }
    folded[n] = 0;
    q = folded;
  }
  if (p[C_OFF_STRIP]) {
    const char *cut = NULL;
    for (const char *c = q; *c; c++)
      if (*c == '\\' || *c == '/')
        cut = c;
    if (cut)
      q = cut + 1;
  }

  if (!s_dumped) {
    s_dumped = 1;
    debugPrintf("[pak] first findFile on reader %p: %d entries, fold=%d strip=%d\n", self, count,
                p[C_OFF_FOLD] != 0, p[C_OFF_STRIP] != 0);
    for (int i = 0; i < count && i < 32; i++) {
      const char *n = entry_name(begin, i);
      if (!n)
        continue;
      char clean[80];
      int k = 0;
      for (; n[k] && k < 64; k++)
        clean[k] = (n[k] >= 32 && n[k] < 127) ? n[k] : '.';
      clean[k] = 0;
      debugPrintf("[pak]   [%d] %s\n", i, clean);
    }
  }

  /* The engine's own binary search, reproduced. */
  int lo = 0, hi = count;
  while (lo < hi) {
    const int mid = (lo + hi) >> 1;
    const char *n = entry_name(begin, mid);
    const int c = n ? strcmp(n, q) : -1;
    if (c < 0)
      lo = mid + 1;
    else
      hi = mid;
  }
  int found = -1;
  if (lo < count) {
    const char *n = entry_name(begin, lo);
    if (n && strcmp(n, q) == 0)
      found = lo;
  }
  if (s_calls < 64) {
    s_calls++;
    debugPrintf("[pak] findFile(\"%s\") on %d entries -> %d%s\n", name, count, found,
                found < 0 ? "  <-- MISS" : "");
  }
  return found;
}

/* Called from port_load() during the writable phase. */
int nova2_probe_pak(so_module *mod) {
  const uintptr_t custom =
      so_try_find_addr_rx(mod, "_ZN16CCustomPakReader8findFileEPKc");
  if (custom) {
    hook_arm(custom, (uintptr_t)hook_findfile);
    debugPrintf("[pak] hooked CCustomPakReader::findFile at %p\n", (void *)custom);
  } else {
    debugPrintf("[pak] no CCustomPakReader::findFile in this build\n");
  }
  return custom ? 0 : -1;
}

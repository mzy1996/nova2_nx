/* nova2_trace.c -- where the engine's own messages come from.
 *
 * The engine prints through `printf` (the runtime captures stdout into
 * debug.log), and the interesting lines are the ones that say something it
 * needed was missing:
 *
 *   0x69f26c  "Texture not found %s !!!\n"
 *   0x69f23c  "Texture not found !!!\n"            (the name was empty)
 *   0x69bed4  "Can not load font interface.bsprite\n"
 *   0x6b4918  "- Error - File not found   -\n"
 *
 * A message alone says what failed, not which code path failed: the same
 * "Texture not found" is printed by the loose-file loader, by the archive
 * reader and by the resource manager. The CALL SITE does say, and
 * port_imports[] (imports.h) lets the port see every import the engine binds
 * before the runtime's table is consulted -- so `printf` is wrapped here and
 * its return address recorded.
 *
 * Each interesting message logs `<call site offset in libnova2.so>`; a few
 * dozen ordinary ones are logged as well, capped, so the shape of the engine's
 * output path is visible too. MIT.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "imports.h"
#include "so_util.h"
#include "util.h"

#include "nova2.h"

/* The engine's .so-relative addresses of the strings above. */
#define MSG_TEXTURE_NAMED   0x69f26cu
#define MSG_TEXTURE_ANON    0x69f23cu
#define MSG_FONT_INTERFACE  0x69bed4u
#define MSG_FILE_NOT_FOUND  0x6b4918u

int b_vprintf(const char *fmt, va_list ap);

static int s_printf_logged;
static int s_interesting;

static int trace_printf(const char *fmt, ...) {
  /* __builtin_return_address(0) is the engine's `bl printf` site: the module is
   * a PIE mapped at load_virtbase, so the offset identifies the function. */
  const uintptr_t base = (uintptr_t)g_nova2_mod.load_virtbase;
  const uintptr_t ra = (uintptr_t)__builtin_return_address(0);
  const int ours = base && ra >= base && ra < base + g_nova2_mod.load_size;
  const uintptr_t off = ours ? ra - base : 0;

  /* The engine funnels its output through one wrapper (the same call site,
   * libnova2.so+0x22854c, for every line), so matching the format string is
   * useless: format it and look at the text. */
  char text[384];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(text, sizeof text, fmt, ap);
  va_end(ap);

  const char *what = NULL;
  if (strstr(text, "Texture not found"))
    what = "texture-not-found";
  else if (strstr(text, "Can not load font"))
    what = "font";
  else if (strstr(text, "File not found"))
    what = "file-not-found";
  else if (strstr(text, "Error - ") && strstr(text, " -"))
    what = "glitch-error";
  if (what && ours) {
    s_interesting++;
    debugPrintf("[trace] %s (call site libnova2.so+0x%lx): %s",
                what, (unsigned long)off, text[0] ? text : "\n");
    if (text[0] && text[strlen(text) - 1] != '\n')
      debugPrintf("\n");
  } else if (s_printf_logged < 12 && ours) {
    s_printf_logged++;
    debugPrintf("[trace] printf from libnova2.so+0x%lx: %s", (unsigned long)off,
                text[0] ? text : "\n");
    if (text[0] && text[strlen(text) - 1] != '\n')
      debugPrintf("\n");
  }

  va_list ap2;
  va_start(ap2, fmt);
  int r = b_vprintf(fmt, ap2);
  va_end(ap2);
  return r;
}

/* Searched before the runtime's own table for every import of every module. */
const DynLibFunction port_imports[] = {
    {"printf", (uintptr_t)trace_printf},
};
const int port_imports_count = 1;

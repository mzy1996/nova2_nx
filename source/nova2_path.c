/* nova2_path.c -- where the engine looks for its data vs. where a player's
 * copy of it may put it.
 *
 * The engine opens absolute Android paths, by the names compiled into
 * libnova2.so:
 *
 *   /sdcard/gameloft/games/GloftN2HP/sprites.gla
 *   /sdcard/gameloft/games/GloftN2HP/location_002_Jungle.gla
 *
 * The runtime maps that prefix into the game folder (dcr_path.c):
 *
 *   <game folder>/gameloft/games/GloftN2HP/sprites.gla
 *
 * which is the layout the OBB unpacks to, and the one the port recommends.
 * Some repacks put the files one level deeper instead:
 *
 *   <game folder>/gameloft/games/GloftN2HP/GloftN2HP/sprites.gla
 *
 * This hook is the last step of the runtime's translation: when the translated
 * path is not there but the same file one level deeper is, the deeper one is
 * used. It runs for every open, stat and opendir, so both layouts work, and the
 * launcher's check accepts both too (nova2_main.c's pick_data_dir).
 *
 * MIT.
 */
#include <stdio.h>
#include <string.h>

#include "dcr_path.h"
#include "dcr_setup.h"
#include "rt_settings.h"

#include "nova2.h"

/* The engine's own folder, and the one extra level some repacks add. */
#define ENGINE_DIR "gameloft/games/" "GloftN2HP" "/"
#define DEEP_DIR   "GloftN2HP/"

static int exists(const char *p) { return rt_file_size(p) > 0; }

/* The runtime hands this hook the path it translated AND the same buffer as
 * `out` when it had to build the translation itself (dcr_path.h: "real may be
 * `out` itself"). Writing the result into `out` while reading `real` then
 * overlaps, and a strcpy that follows reads back what it just wrote and runs
 * off the end of the buffer. Build the candidate in a private buffer, then copy
 * it out -- that is the fix the Modern Combat: Sandstorm port needed after its
 * first hardware data abort, and it applies here unchanged. */
const char *nova2_fix_data_path(const char *real, char *out, size_t cap) {
  if (!real)
    return real;
  /* Only the game's own folder is a candidate: a stray GloftN2HP level under
   * anything else is none of the port's business. */
  const char *mark = strstr(real, ENGINE_DIR);
  if (!mark || exists(real))
    return real;
  const char *rest = mark + strlen(ENGINE_DIR);
  if (!strncmp(rest, DEEP_DIR, strlen(DEEP_DIR)))
    return real; /* already the deep layout */
  const size_t depth = strlen(DEEP_DIR);
  const size_t head = (size_t)(rest - real);
  const size_t tail = strlen(rest);
  char tmp[DCR_PATH_MAX];
  if (head + depth + tail + 1 > sizeof tmp || cap < head + depth + tail + 1)
    return real;
  memcpy(tmp, real, head);
  memcpy(tmp + head, DEEP_DIR, depth);
  memcpy(tmp + head + depth, rest, tail + 1);
  if (!exists(tmp))
    return real;
  memcpy(out, tmp, head + depth + tail + 1);
  return out;
}

/* The engine's data is complete enough to start when these are there: its
 * Application::Init opens the sprites, string and effect archives before
 * anything else, and a level adds levels.gla and its location archive. */
int nova2_data_files_present(const char *dir) {
  static const char *const need[] = {"sprites.gla", "strings.gla", "effects.gla",
                                     "menus.gla", "levels.gla"};
  char path[DCR_PATH_MAX];
  for (unsigned i = 0; i < sizeof need / sizeof need[0]; i++) {
    snprintf(path, sizeof path, "%s/%s/%s", dcr_game_root(), dir, need[i]);
    if (!exists(path))
      return 0;
  }
  return 1;
}

/* The runtime's callback (dcr_path.h). */
const char *port_path_fixup(const char *real, char *out, size_t cap) {
  return nova2_fix_data_path(real, out, cap);
}

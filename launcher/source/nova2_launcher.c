/* nova2_launcher.c -- the launcher's pre-flight check for N.O.V.A. 2 HD, and
 * the build chooser.
 *
 * The launcher (64-bit) runs before the game program is installed, so it is
 * the only place a player can read what is wrong before anything is written to
 * the SD card. It answers these hooks:
 *
 *   port_launcher_prepare     when more than one game APK is present, ask which
 *                             one to run and record the answer (build.txt);
 *   port_launcher_check       the game data is where the engine will look;
 *   port_launcher_apk_note    which engine build the APK carries, by the size
 *                             of lib/armeabi-v7a/libnova2.so.
 *
 * The 32-bit program reads build.txt and loads that APK, so the choice survives
 * into the arm32 side. Nothing is unpacked here: the game program already takes
 * the library out of the APK it is told to use.
 *
 * MIT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>

#include <switch.h>

#include "launcher.h"
#include "port_config.h"
#include "rt_apkfind.h"

#define NOVA2_LIB_ENTRY  "lib/armeabi-v7a/" NOVA2_LIB
#define NOVA2_CHOICE_FILE "/switch/" PORT_NAME "/build.txt"
#define NOVA2_MAX_APKS 8

static int in_game_dir(const char *rel, unsigned long *size) {
  char path[512];
  snprintf(path, sizeof path, "/switch/" PORT_NAME "/%s", rel);
  struct stat st;
  if (stat(path, &st) != 0 || st.st_size <= 0)
    return 0;
  if (size)
    *size = (unsigned long)st.st_size;
  return 1;
}

/* The layouts this port reads (the same folders nova2_main.c accepts). */
static const char *const k_data_dirs[] = {
    NOVA2_DATA_DIR,                /* gameloft/games/GloftN2HP */
    NOVA2_DATA_DIR "/GloftN2HP",   /* the repack that unpacks one level deeper */
};

/* The archives the engine cannot start without. */
static const char *const k_data_files[] = {"sprites.gla", "strings.gla", "effects.gla",
                                           "menus.gla", "levels.gla", NULL};

/* Any installed override (a forwarder id folder with an exefs.nsp): its
 * presence is the one piece of evidence a failed start cannot fake -- the
 * 32-bit program writes debug.log, but the launcher does not, so before the
 * first successful install there is no log to look at anywhere. */
static int find_override(char *out, size_t cap) {
  DIR *d = opendir("/atmosphere/contents");
  if (!d)
    return 0;
  int n = 0;
  struct dirent *e;
  while ((e = readdir(d))) {
    if (strncmp(e->d_name, "05", 2))
      continue;
    char path[512];
    snprintf(path, sizeof path, "/atmosphere/contents/%s/exefs.nsp", e->d_name);
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size > 0) {
      n++;
      if (out && cap)
        snprintf(out, cap, "%s", e->d_name);
    }
  }
  closedir(d);
  return n;
}

/* =========================================================== build chooser
 * Only when there is a real choice: one APK starts as it always did. */
typedef struct {
  char name[256];    /* file name, as the game program will see it */
  unsigned long lib; /* size of the engine library inside it */
  const char *build;
} Nova2Apk;

static int lib_probe(const RtZipEntry *e, void *ctx) {
  if (!strcmp(e->name, NOVA2_LIB_ENTRY)) {
    *(unsigned long *)ctx = e->size;
    return 1; /* stop */
  }
  return 0;
}

/* Labelled by the library's size: the only build this port was developed
 * against is the HD release the 7530708-byte libnova2.so belongs to. */
static const char *build_of(unsigned long lib) {
  if (lib == NOVA2_LIB_SIZE_102)
    return NOVA2_VERSION;
  return "unknown";
}

/* The APKs in the game folder that carry the engine library. */
static int scan_apks(Nova2Apk *out, int cap) {
  DIR *d = opendir("/switch/" PORT_NAME);
  if (!d)
    return 0;
  int n = 0;
  struct dirent *e;
  while ((e = readdir(d)) && n < cap) {
    size_t len = strlen(e->d_name);
    if (len < 5 || strcasecmp(e->d_name + len - 4, ".apk"))
      continue;
    char path[512];
    snprintf(path, sizeof path, "/switch/" PORT_NAME "/%s", e->d_name);
    unsigned long lib = 0;
    if (rt_zip_walk_path(path, lib_probe, &lib) != 0 || !lib)
      continue;
    snprintf(out[n].name, sizeof out[n].name, "%s", e->d_name);
    out[n].lib = lib;
    out[n].build = build_of(lib);
    n++;
  }
  closedir(d);
  return n;
}

static void save_choice(const char *name) {
  FILE *f = fopen(NOVA2_CHOICE_FILE, "wb");
  if (!f) {
    printf("  (could not write %s; the first APK found will be used)\n", NOVA2_CHOICE_FILE);
    return;
  }
  fprintf(f, "%s\n", name);
  fclose(f);
}

/* Draws the list and returns the chosen index, or -1 if the player asked to
 * stop. Plain text on the console, English, one line per build. */
static int choose_apk(const Nova2Apk *apks, int n) {
  PadState pad;
  padConfigureInput(8, HidNpadStyleSet_NpadStandard);
  padInitializeAny(&pad);
  int sel = 0;
  int redraw = 1;
  for (;;) {
    if (redraw) {
      consoleClear();
      printf("\x1b[1;1HN.O.V.A. 2 HD -- choose the APK to run\n\n");
      for (int i = 0; i < n; i++)
        printf("  %s %-8s  %s\n", i == sel ? ">" : " ", apks[i].build, apks[i].name);
      printf("\n  D-Pad: select    A: run    +: exit\n");
      consoleUpdate(NULL);
      redraw = 0;
    }
    padUpdate(&pad);
    u64 down = padGetButtonsDown(&pad);
    if (down & HidNpadButton_Plus)
      return -1;
    if (down & HidNpadButton_A)
      return sel;
    if (down & HidNpadButton_Down) {
      sel = (sel + 1) % n;
      redraw = 1;
    }
    if (down & HidNpadButton_Up) {
      sel = (sel + n - 1) % n;
      redraw = 1;
    }
    svcSleepThread(16000000ULL); /* 60 Hz */
  }
}

int port_launcher_prepare(void) {
  static Nova2Apk apks[NOVA2_MAX_APKS];
  int n = scan_apks(apks, NOVA2_MAX_APKS);
  if (n <= 1) {
    if (n == 1)
      save_choice(apks[0].name); /* keep build.txt honest when one is left */
    return 0;
  }
  int sel = choose_apk(apks, n);
  if (sel < 0)
    return 1; /* the player asked to stop: the launcher exits */
  save_choice(apks[sel].name);
  printf("\n  Starting %s (%s)\n", apks[sel].name, apks[sel].build);
  consoleUpdate(NULL);
  svcSleepThread(400000000ULL);
  consoleClear();
  return 0;
}

int port_launcher_check(char *status, size_t scap, char *help, size_t hcap) {
  const char *dir = NULL;
  for (unsigned i = 0; i < sizeof k_data_dirs / sizeof k_data_dirs[0] && !dir; i++) {
    char rel[256];
    int have = 1;
    for (const char *const *f = k_data_files; *f && have; f++) {
      snprintf(rel, sizeof rel, "%s/%s", k_data_dirs[i], *f);
      have = in_game_dir(rel, NULL);
    }
    if (have)
      dir = k_data_dirs[i];
  }
  if (dir) {
    char ov[256] = "";
    int n = find_override(ov, sizeof ov);
    if (n)
      snprintf(status, scap, "game data: %s | installed: %s", dir, ov);
    else
      snprintf(status, scap, "game data: %s | installed: none yet", dir);
    return 0;
  }
  snprintf(status, scap, "game data: MISSING");
  snprintf(help, hcap,
           "Copy the game's data folder to one of:\n"
           "  sdmc:/switch/" PORT_NAME "/" NOVA2_DATA_DIR "/\n"
           "  sdmc:/switch/" PORT_NAME "/" NOVA2_DATA_DIR "/GloftN2HP/\n"
           "    (actors.gla, effects.gla, levels.gla, menus.gla, strings.gla,\n"
           "     sprites.gla, weapons.gla, particlesystems.gla, location_*.gla)");
  return -1;
}

static int find_lib_entry(const RtZipEntry *e, void *ctx) {
  if (!strcmp(e->name, NOVA2_LIB_ENTRY)) {
    *(unsigned long *)ctx = e->size;
    return 1; /* stop */
  }
  return 0;
}

void port_launcher_apk_note(const char *apk_path) {
  if (launcher_bar_on() || !apk_path || !apk_path[0])
    return;
  unsigned long size = 0;
  if (rt_zip_walk_path(apk_path, find_lib_entry, &size) != 0 || !size) {
    printf("  engine: no " NOVA2_LIB_ENTRY " in this APK\n");
    return;
  }
  printf("  engine: " NOVA2_LIB " %lu bytes -- %s\n", size, build_of(size));
}

/* The stock text names one package and reads as a requirement; this port takes
 * any N.O.V.A. 2 APK that carries the engine library. The launcher does not
 * check packages at all, so say what is actually true. */
void port_launcher_instructions(void) {
  printf("  1. put your N.O.V.A. 2 HD APK in /switch/" PORT_NAME "\n"
         "     (any file name; it just has to contain\n"
         "     lib/armeabi-v7a/" NOVA2_LIB "; if the screen above shows\n"
         "     an \"engine:\" line, this step is already done)\n"
         "     several APKs are fine: the launcher then asks which to run\n");
}

void port_launcher_apk_help(void) {
  printf("\nNo APK with lib/armeabi-v7a/" NOVA2_LIB " in /switch/" PORT_NAME ".\n"
         "Copy your N.O.V.A. 2 HD APK there (any name), or wrap a bare\n"
         NOVA2_LIB " into one with tools/repack_apk.py.\n");
}

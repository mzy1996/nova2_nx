/* nova2_jni.c -- the Java side of N.O.V.A. 2 HD, answered in C.
 *
 * The engine walks the Java calls it makes through method IDs it caches at
 * load: it never calls FindClass (its library holds no class-name string), so
 * the jclass handed to each native is what it takes its GetStaticMethodIDs
 * from. This file answers those calls by NAME through the runtime's
 * port_jni_invoke hook, which sees every call before the handler tables --
 * the same approach as the Modern Combat 2 port, whose engine is the same
 * Gameloft generation, and as the Vita ports' FalsoJNI tables.
 *
 * The names and signatures are the engine's own: the string block at file
 * offset 0x69a2e8 of libnova2.so holds them all, class by class:
 *
 *   GLLive            sendAppToBackground IsWifiEnabled isCheatEnable
 *                     isUseNativeDRM IsNetworkTypeValid launchGetGames
 *                     OpenBrowser getVersion getTextureCompression getHostName
 *                     OpenGLive OpenIGP NotifyTrophy getWifiIP
 *   GLGame            getKeyboardText setKeyboard isKeyboardVisible
 *                     swapEGLBuffers getResourceFull getResourceBytes
 *                     getResourceLength getSoundRaw getResourceLengthSoundRaw
 *   GLMediaPlayer     audio by id (see the audio sections below)
 *   Musicplayer       GetNumPlaylists GetPlayListName SetPlaylist PlayBGMusic
 *                     ChangeMusic ResumeMusicBG PauseMusicBG StopMusicBG
 *                     GetNumSongs GetSongName
 *   installer.*       GDRMPolicy UpdatePreferences / UpdatePreferences2
 *
 * MIT.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dcr_path.h"
#include "rt_audout.h"
#include "dcr_setup.h"
#include "dcr_time.h"
#include "jni.h"
#include "nova2_jni_args.h"
#include "port_config.h"
#include "util.h"

/* nova2_main.c: the rendering size and the size the engine lays its HUD out
 * in (the same space here: the engine is told the surface it draws on). */
extern int g_nova2_screen_w, g_nova2_screen_h;
extern int g_nova2_hud_w, g_nova2_hud_h;
/* nova2_main.c: the data folder the port picked, relative to the game root. */
extern const char *g_nova2_data_dir;

/* The device the engine is told it runs on -- and this decides the SIZE of its
 * 2D layout space, which is not negotiable at run time. The engine keeps a
 * table of phone families (strings at 0x69bc00.. in libnova2.so):
 *
 *   HTCDevice_800x480 / LGDevice_800x480 / SAMSUNG_*   800x480   (5:3)
 *   MOTOROLA_CDMA_SHADOW / MOTOROLA_UMTS_BEGONIA       854x480   (16:9)
 *   (and the SHARP family, 960x640 -- 3:2)
 *
 * With "unknown" it fell back to 960x640, which is 3:2: telling it 960x540 did
 * nothing, the projection stayed 960x640 (measured: m0=0.002083, m5=0.003125)
 * and the picture could not fill a 16:9 window without a 18% stretch.
 *
 * MOTOROLA is the family whose design surface is 16:9, the same shape as the
 * console's screen, so it is the one reported: its 854x480 layout scaled to
 * 1280x720 is an exact 1.5x with no distortion at all. */
#define NOVA2_DEVICE_MODEL "MOTOROLA_CDMA_SHADOW"
#define NOVA2_ANDROID_RELEASE "2.3.4"
#define NOVA2_BUILD_ID "GL_00"
#define NOVA2_COUNTRY "US"
/* GLGame.getHostName(): despite the name this is the DEVICE identifier, not a
 * network name. The engine uppercases it and passes it to
 * Application::setCurrentDevice, which matches it against its table of phone
 * families:
 *
 *   SAMSUNG / HUAWEI / HTC / LGE -> 800x480,  SHARP -> 960x640,
 *   MOTOROLA                     -> 854x480
 *
 * It was "localhost", i.e. the engine's emulator entry: the 2D layout came out
 * 960x640 (3:2) whatever surface the port asked for, and the touch screen's own
 * rectangle came out 854x854 -- a square, so every touch landed at the wrong
 * height and the menus could not be pressed. Naming a real MOTOROLA device
 * gives the 854x480 (16:9) layout, which is also the only profile whose shape
 * matches the console's screen. */
#define NOVA2_HOST_NAME "MOTOROLA_CDMA_SHADOW"

/* ============================================================== strings
 * Strings handed to the game must outlive the call: the engine does
 *   chars = GetStringUTFChars(s); DeleteLocalRef(s); ... use chars ...
 * which is fine on Android (the chars are a copy), but here the runtime's
 * GetStringUTFChars returns the string's own buffer and DeleteLocalRef frees
 * it. Every answer is one of a handful of fixed strings, so they are kept. */
static volatile int g_str_lock;

static void lock_strs(void) {
  while (__atomic_exchange_n(&g_str_lock, 1, __ATOMIC_ACQUIRE)) {
  }
}

static void unlock_strs(void) { __atomic_store_n(&g_str_lock, 0, __ATOMIC_RELEASE); }

static jvalue ret_str(const char *s) {
  static struct {
    char *val;
    JObj *o;
  } cache[32];
  static int n;
  if (!s)
    return jv_l(NULL);
  lock_strs();
  for (int i = 0; i < n; i++)
    if (!strcmp(cache[i].val, s)) {
      JObj *o = cache[i].o;
      unlock_strs();
      return jv_l(o);
    }
  JObj *o = jni_str(s);
  if (o) {
    o->immortal = 1;
    if (n < (int)(sizeof cache / sizeof cache[0])) {
      char *copy = strdup(s);
      if (copy) {
        cache[n].val = copy;
        cache[n].o = o;
        n++;
      }
    }
  }
  unlock_strs();
  return jv_l(o);
}

/* A byte[] the engine may keep: the same immortality rules as strings (it
 * reads the bytes after DeleteLocalRef). */
static JObj *bytes_of(const void *p, int n) {
  if (n < 0)
    n = 0;
  JObj *o = jni_array('B', n);
  if (!o)
    return NULL;
  if (n > 0 && p)
    memcpy(o->a.data, p, (size_t)n);
  return o;
}

static jvalue ret_bytes(const void *p, int n) { return jv_l(bytes_of(p, n)); }

/* ============================================================== arguments
 * The runtime marshals arguments by signature, so a handler that reads a[3]
 * of a two-argument call would read past the array. These helpers count the
 * signature's parameters first and answer a default when the engine called
 * the method with fewer arguments than expected. */
static jint arg_i(const jvalue *a, const JMethod *m, int i, jint dflt) {
  if (!a || i < 0 || i >= sig_argc(m->sig))
    return dflt;
  char t = arg_type_at(m->sig, i);
  if (t != 'I' && t != 'S' && t != 'B' && t != 'Z' && t != 'C')
    return dflt;
  return a[i].i;
}

static jdouble arg_d(const jvalue *a, const JMethod *m, int i, jdouble dflt) {
  if (!a || i < 0 || i >= sig_argc(m->sig))
    return dflt;
  char t = arg_type_at(m->sig, i);
  if (t != 'F' && t != 'D')
    return dflt;
  return t == 'D' ? a[i].d : (jdouble)a[i].f;
}

static const char *arg_s(const jvalue *a, const JMethod *m, int i) {
  if (!a || i < 0 || i >= sig_argc(m->sig))
    return "";
  if (arg_type_at(m->sig, i) != 'L')
    return "";
  return jni_utf(a[i].l);
}

/* A placeholder object of the method's own return class, else of its class. */
static jvalue ret_obj_of(const JMethod *m, const char *fallback_cls) {
  const char *r = strchr(m->sig, ')');
  if (r && r[1] == 'L') {
    char cls[112];
    const char *b = r + 2, *e = strchr(b, ';');
    size_t n = e ? (size_t)(e - b) : strlen(b);
    if (n >= sizeof cls)
      n = sizeof cls - 1;
    memcpy(cls, b, n);
    cls[n] = 0;
    if (!strcmp(cls, "java/lang/String"))
      return ret_str("");
    if (!strcmp(cls, "java/lang/Object") && fallback_cls)
      return jv_l(jni_singleton(fallback_cls));
    return jv_l(jni_singleton(cls));
  }
  if (r && r[1] == '[')
    return ret_bytes(NULL, 0);
  return jv_l(jni_singleton(fallback_cls ? fallback_cls : m->cls->name));
}

/* ============================================================ resources
 * GLResLoader's Java side reads a resource the engine names (from the APK's
 * assets on a phone, from the data folder here) and hands back the bytes.
 * Names arrive both as "data/Res.array" and as absolute Android paths. */
static int resource_path(const char *name, char *out, size_t cap) {
  if (!name || !name[0])
    return -1;

  if (name[0] == '/') {
    char tmp[DCR_PATH_MAX];
    const char *t = dcr_translate_path(name, tmp, sizeof tmp);
    if (rt_file_size(t) > 0) {
      snprintf(out, cap, "%s", t);
      return 0;
    }
  }

  static const char *const forms[] = {
      "%s/%s/%s",            /* <root>/<data dir>/<name> */
      "%s/%s/GloftN2HP/%s",  /* the repack that unpacks one level deeper */
      "%s/%s/assets/%s",     /* a copy with the files under assets/ */
      "%s/%s",               /* <root>/<name> */
  };
  static char buf[DCR_PATH_MAX];
  for (unsigned i = 0; i < sizeof forms / sizeof forms[0]; i++) {
    if (i == 3)
      snprintf(buf, sizeof buf, forms[i], dcr_game_root(), name);
    else
      snprintf(buf, sizeof buf, forms[i], dcr_game_root(),
               g_nova2_data_dir ? g_nova2_data_dir : NOVA2_DATA_DIR, name);
    if (rt_file_size(buf) > 0) {
      snprintf(out, cap, "%s", buf);
      return 0;
    }
  }
  return -1;
}

/* The engine's resource requests are the one place a missing asset shows up
 * by name on the Java side, and whether it comes here at all decides where to
 * look next: this port answers by reading the data folder, so a name that is
 * neither there nor in an archive shows up as an empty array. Logged once per
 * distinct name, forty of them, so a log stays readable. */
#define RES_LOG_MAX 40
static struct { char name[64]; int ok, size; } s_res_log[RES_LOG_MAX];
static int s_res_log_n;

static void log_resource(const char *name, int ok, long size) {
  if (!name || s_res_log_n >= RES_LOG_MAX)
    return;
  for (int i = 0; i < s_res_log_n; i++)
    if (!strcmp(s_res_log[i].name, name))
      return;
  snprintf(s_res_log[s_res_log_n].name, sizeof s_res_log[0].name, "%s", name);
  s_res_log[s_res_log_n].ok = ok;
  s_res_log[s_res_log_n].size = (int)size;
  s_res_log_n++;
  debugPrintf("[res] %-40s -> %s (%ld bytes)\n", name, ok ? "the data folder" : "NOT FOUND", size);
}

/* The whole file (or its [off, off+len) slice) as a new byte[]. */
static JObj *read_resource(const char *name, int off, int len) {
  char path[DCR_PATH_MAX];
  if (resource_path(name, path, sizeof path) != 0) {
    log_resource(name, 0, 0);
    if (g_jni_log)
      debugPrintf("[jni] resource %s: not found\n", name ? name : "(null)");
    return bytes_of(NULL, 0);
  }
  long size = rt_file_size(path);
  if (size <= 0) {
    log_resource(name, 0, 0);
    return bytes_of(NULL, 0);
  }
  log_resource(name, 1, size);
  if (off < 0)
    off = 0;
  if (len < 0 || (long)off + len > size)
    len = (int)(size - off);
  if (len < 0)
    len = 0;
  FILE *f = fopen(path, "rb");
  if (!f)
    return bytes_of(NULL, 0);
  unsigned char *buf = malloc((size_t)len ? (size_t)len : 1);
  if (!buf) {
    fclose(f);
    return bytes_of(NULL, 0);
  }
  if (fseek(f, off, SEEK_SET) != 0 || fread(buf, 1, (size_t)len, f) != (size_t)len) {
    free(buf);
    fclose(f);
    return bytes_of(NULL, 0);
  }
  fclose(f);
  JObj *o = bytes_of(buf, len);
  free(buf);
  if (g_jni_log)
    debugPrintf("[jni] resource %s: %s [%d, %d) -> %d bytes\n", name, path, off, off + len, len);
  return o;
}

/* ============================================================== audio
 * The engine's audio is the GLMediaPlayer Java API: load/play/stop by id.
 * Those calls land here; the mixer behind them is a set of WEAK hooks, so
 * this file links and behaves sensibly before nova2_audio.c exists. */
#define NOVA2_AUDIO_IDS 2048

extern void nova2_audio_load_music(int id, const char *name) __attribute__((weak));
extern void nova2_audio_load_sound(int id, const char *name) __attribute__((weak));
extern void nova2_audio_play_music(int id, int loop) __attribute__((weak));
extern void nova2_audio_play_sound(int id, int loop, const char *fallback_name,
                                 float volume) __attribute__((weak));
extern void nova2_audio_pause_music(int id) __attribute__((weak));
extern void nova2_audio_resume_music(int id) __attribute__((weak));
extern void nova2_audio_stop_music(int id) __attribute__((weak));
extern void nova2_audio_pause_sound(int id) __attribute__((weak));
extern void nova2_audio_resume_sound(int id) __attribute__((weak));
extern void nova2_audio_stop_sound(int id) __attribute__((weak));
extern void nova2_audio_pause_all(void) __attribute__((weak));
extern void nova2_audio_resume_all(void) __attribute__((weak));
extern void nova2_audio_stop_all(void) __attribute__((weak));
extern void nova2_audio_set_volume(int id, float volume) __attribute__((weak));
extern void nova2_audio_unload_music(int id) __attribute__((weak));
extern void nova2_audio_unload_sound(int id) __attribute__((weak));
extern void nova2_audio_reset_sound(int id) __attribute__((weak));
extern int nova2_audio_is_sound_loaded(int id) __attribute__((weak));
extern int nova2_audio_is_music_playing(int id) __attribute__((weak));
extern int nova2_audio_is_sound_playing(int id) __attribute__((weak));
extern int nova2_audio_get_music_duration(int id) __attribute__((weak));
extern int nova2_audio_get_sound_duration(int id) __attribute__((weak));
/* registerSoundFile only records the path; the mixer decodes on first use. */
extern void nova2_audio_register_name(int id, const char *name) __attribute__((weak));

static uint8_t g_loaded[NOVA2_AUDIO_IDS / 8];
static uint8_t g_snd_playing[NOVA2_AUDIO_IDS / 8];
static int g_music_id = -1;
static int g_music_playing;
static int g_music_paused;

static int id_ok(int id) { return id >= 0 && id < NOVA2_AUDIO_IDS; }
static int bit_get(const uint8_t *m, int id) { return (m[id >> 3] >> (id & 7)) & 1; }
static void bit_set(uint8_t *m, int id, int v) {
  if (v)
    m[id >> 3] |= (uint8_t)(1u << (id & 7));
  else
    m[id >> 3] &= (uint8_t)~(1u << (id & 7));
}
static int bits_any(const uint8_t *m) {
  for (unsigned i = 0; i < NOVA2_AUDIO_IDS / 8; i++)
    if (m[i])
      return 1;
  return 0;
}
static void bits_clear(uint8_t *m) { memset(m, 0, NOVA2_AUDIO_IDS / 8); }

static int music_playing(int id) {
  if (nova2_audio_is_music_playing && nova2_audio_is_music_playing(id))
    return 1;
  if (!g_music_playing || g_music_paused)
    return 0;
  return id_ok(id) ? g_music_id == id : 1;
}

static int sound_playing(int id) {
  if (nova2_audio_is_sound_playing && nova2_audio_is_sound_playing(id))
    return 1;
  return id_ok(id) ? bit_get(g_snd_playing, id) : bits_any(g_snd_playing);
}

static int sound_loaded(int id) {
  if (nova2_audio_is_sound_loaded && nova2_audio_is_sound_loaded(id))
    return 1;
  return id_ok(id) ? bit_get(g_loaded, id) : bits_any(g_loaded);
}

/* ============================================================== handlers
 * Every handler is a JNI_H_DECL, i.e. (JObj *self, const jvalue *a,
 * const JMethod *m). */

/* ---- strings ---------------------------------------------------------- */
static JNI_H_DECL(h_sd_path) { return ret_str(NOVA2_SD_PATH); }
static JNI_H_DECL(h_package) { return ret_str(PORT_PACKAGE); }
static JNI_H_DECL(h_country) { return ret_str(NOVA2_COUNTRY); }
static JNI_H_DECL(h_empty_str) { return ret_str(""); }
static JNI_H_DECL(h_device_model) { return ret_str(NOVA2_DEVICE_MODEL); }
static JNI_H_DECL(h_android_release) { return ret_str(NOVA2_ANDROID_RELEASE); }
static JNI_H_DECL(h_host_name) { return ret_bytes(NOVA2_HOST_NAME, (int)strlen(NOVA2_HOST_NAME) + 1); }

/* ---- objects ---------------------------------------------------------- */
static JNI_H_DECL(h_object) { return ret_obj_of(m, NULL); }

/* ---- values ----------------------------------------------------------- */
/* The Flash HUD lays itself out from these. The screen size keeps the
 * engine's own scaling in one step; the values are the same ones the engine
 * is given in GameRenderer.nativeInit(). */
static JNI_H_DECL(h_width) { return jv_i(g_nova2_hud_w); }
static JNI_H_DECL(h_height) { return jv_i(g_nova2_hud_h); }
static JNI_H_DECL(h_manufacture) { return jv_i(4); }

/* Wall clock for the engine's timers (a Java System.currentTimeMillis()
 * stand-in): the monotonic clock leaves out suspensions. */
static JNI_H_DECL(h_current_time) { return jv_j((jlong)(dcr_monotonic_ns() / 1000000ULL)); }

/* ---- saving ----------------------------------------------------------- */
static JNI_H_DECL(h_write_file) {
  if (g_jni_log)
    debugPrintf("[jni] WriteFile(\"%s\") -> true (not written)\n", arg_s(a, m, 0));
  return jv_z(1);
}

/* ---- the activity ----------------------------------------------------- */
static JNI_H_DECL(h_exit) {
  debugPrintf("[jni] %s: the game asked to leave (kept running, as the Vita port)\n", m->name);
  return jv_none();
}

/* useAtc(): "does this device have Adreno's ATC texture compression?". Mesa
 * has no ATC (and the engine has its own decoder for the Adreno data set), so
 * the answer is no. */
static JNI_H_DECL(h_use_atc) { return jv_i(0); }

/* ---- resources -------------------------------------------------------- */
/* getResourceFull(String) / getResourceFull(int) / getRawResource(int, Context):
 * the byte[] the Java side would have read out of the APK's assets. The
 * by-id forms are answered empty: this engine names the resource it wants. */
static JNI_H_DECL(h_resource_full) {
  if (arg_type_at(m->sig, 0) == 'L')
    return jv_l(read_resource(arg_s(a, m, 0), 0, -1));
  return jv_l(bytes_of(NULL, 0));
}

static JNI_H_DECL(h_resource_bytes) {
  const char *name = arg_s(a, m, 0);
  const int off = arg_i(a, m, 1, 0);
  const int len = arg_i(a, m, 2, -1);
  return jv_l(read_resource(name, off, len));
}

static JNI_H_DECL(h_resource_length) {
  char path[DCR_PATH_MAX];
  if (arg_type_at(m->sig, 0) == 'L' && resource_path(arg_s(a, m, 0), path, sizeof path) == 0) {
    long n = rt_file_size(path);
    if (n > 0) {
      log_resource(arg_s(a, m, 0), 1, n);
      return jv_i((jint)n);
    }
  }
  log_resource(arg_s(a, m, 0), 0, 0);
  return jv_i(0);
}

/* getSoundRaw(int): the raw sound pool data for an id. The engine names its
 * files through loadSound/registerSoundFile instead, so an empty array. */
static JNI_H_DECL(h_sound_raw) { return jv_l(bytes_of(NULL, 0)); }

/* ---- audio: loading --------------------------------------------------- */
/* The engine's audio signatures (classes.dex, GLMediaPlayer):
 *   loadSound(I)V  loadMusic(I)V  registerSoundFile(I, String)V
 *   playSound(I F F)V  playSoundAsync(I F)V  playMusic(I F I)V
 *   setVolume(F)V  setVolumeMusic(F)V  setPitch(I I F)V
 *   isSoundLoaded(I I)I  isMusicLoaded(I)I  (both -1 = loaded, 0 = not)
 * The file name comes from registerSoundFile, as in the Java class. */
static int arg_first_i(const jvalue *a, const JMethod *m) {
  int i = arg_index_of(m->sig, 'I');
  return (a && i >= 0) ? (int)a[i].i : -1;
}

static const char *arg_first_s(const jvalue *a, const JMethod *m) {
  int i = arg_index_of(m->sig, 'L');
  return (a && i >= 0) ? jni_utf(a[i].l) : "";
}

static JNI_H_DECL(h_register_sound) {
  const int id = arg_i(a, m, 0, -1);
  const char *name = arg_s(a, m, 1);
  if (nova2_audio_register_name)
    nova2_audio_register_name(id, name); /* decode on the first load/play */
  if (id_ok(id))
    bit_set(g_loaded, id, 1);
  if (g_jni_log)
    debugPrintf("[jni] registerSoundFile(%d, \"%s\")\n", id, name);
  return jv_none();
}

static JNI_H_DECL(h_load_music) {
  const int id = arg_first_i(a, m);
  const char *name = arg_first_s(a, m);
  if (nova2_audio_load_music)
    nova2_audio_load_music(id, name);
  if (g_jni_log)
    debugPrintf("[jni] loadMusic(%d)\n", id);
  return jv_none();
}

static JNI_H_DECL(h_load_sound) {
  const int id = arg_first_i(a, m);
  if (nova2_audio_load_sound)
    nova2_audio_load_sound(id, NULL);
  if (id_ok(id))
    bit_set(g_loaded, id, 1);
  if (g_jni_log)
    debugPrintf("[jni] loadSound(%d)\n", id);
  return jv_none();
}

/* ---- audio: playing --------------------------------------------------- */
static JNI_H_DECL(h_play_music) {
  const int id = arg_i(a, m, 0, -1);
  const jdouble vol = arg_d(a, m, 1, 1.0);
  const int loop = arg_i(a, m, 2, 0);
  if (nova2_audio_play_music)
    nova2_audio_play_music(id, loop);
  if (nova2_audio_set_volume)
    nova2_audio_set_volume(id, (float)vol);
  if (id_ok(id)) {
    g_music_id = id;
    g_music_playing = 1;
    g_music_paused = 0;
  }
  if (g_jni_log)
    debugPrintf("[jni] playMusic(%d, vol %.2f, loop %d)\n", id, vol, loop);
  return jv_none();
}

static JNI_H_DECL(h_play_sound) {
  const int id = arg_i(a, m, 0, -1);
  const jdouble vol = arg_d(a, m, 1, 1.0);
  if (nova2_audio_play_sound)
    nova2_audio_play_sound(id, 0, NULL, (float)vol);
  if (id_ok(id))
    bit_set(g_snd_playing, id, 1);
  if (g_jni_log)
    debugPrintf("[jni] playSound(%d, vol %.2f)\n", id, vol);
  return jv_none();
}

/* ---- audio: transport ------------------------------------------------- */
static JNI_H_DECL(h_pause_music) {
  const int id = arg_i(a, m, 0, -1);
  if (nova2_audio_pause_music)
    nova2_audio_pause_music(id);
  g_music_paused = 1;
  return jv_none();
}

static JNI_H_DECL(h_resume_music) {
  const int id = arg_i(a, m, 0, -1);
  if (nova2_audio_resume_music)
    nova2_audio_resume_music(id);
  g_music_paused = 0;
  return jv_none();
}

static JNI_H_DECL(h_stop_music) {
  const int id = arg_i(a, m, 0, -1);
  if (nova2_audio_stop_music)
    nova2_audio_stop_music(id);
  if (id_ok(id) && g_music_id == id)
    g_music_playing = 0;
  else if (!id_ok(id)) {
    g_music_playing = 0;
    g_music_id = -1;
  }
  return jv_none();
}

static JNI_H_DECL(h_pause_sound) {
  const int id = arg_i(a, m, 0, -1);
  if (nova2_audio_pause_sound)
    nova2_audio_pause_sound(id);
  return jv_none();
}

static JNI_H_DECL(h_resume_sound) {
  const int id = arg_i(a, m, 0, -1);
  if (nova2_audio_resume_sound)
    nova2_audio_resume_sound(id);
  return jv_none();
}

static JNI_H_DECL(h_stop_sound) {
  const int id = arg_i(a, m, 0, -1);
  if (nova2_audio_stop_sound)
    nova2_audio_stop_sound(id);
  if (id_ok(id))
    bit_set(g_snd_playing, id, 0);
  else
    bits_clear(g_snd_playing);
  return jv_none();
}

static JNI_H_DECL(h_reset_sound) {
  const int id = arg_i(a, m, 0, -1);
  if (nova2_audio_reset_sound)
    nova2_audio_reset_sound(id);
  if (id_ok(id))
    bit_set(g_snd_playing, id, 0);
  else
    bits_clear(g_snd_playing);
  return jv_none();
}

static JNI_H_DECL(h_stop_all_sounds) {
  (void)arg_i(a, m, 0, -1);
  if (nova2_audio_stop_sound)
    nova2_audio_stop_sound(-1);
  bits_clear(g_snd_playing);
  return jv_none();
}

static JNI_H_DECL(h_pause_all) {
  if (nova2_audio_pause_all)
    nova2_audio_pause_all();
  g_music_paused = 1;
  return jv_none();
}

static JNI_H_DECL(h_resume_all) {
  if (nova2_audio_resume_all)
    nova2_audio_resume_all();
  g_music_paused = 0;
  return jv_none();
}

static JNI_H_DECL(h_stop_all) {
  if (nova2_audio_stop_all)
    nova2_audio_stop_all();
  g_music_playing = 0;
  g_music_id = -1;
  bits_clear(g_snd_playing);
  return jv_none();
}

static JNI_H_DECL(h_set_volume) {
  /* setVolume(F)V (every sound) and setVolumeMusic(F)V (the music player). */
  const jdouble vol = arg_d(a, m, 0, 1.0);
  const int is_music = !strcmp(m->name, "setVolumeMusic") || !strcmp(m->name, "setVolumeMusicBG");
  const int id = is_music ? g_music_id : -1;
  if (nova2_audio_set_volume)
    nova2_audio_set_volume(id, (float)vol);
  return jv_none();
}

static JNI_H_DECL(h_set_pitch) {
  const int id = arg_i(a, m, 0, -1);
  const jdouble pitch = arg_d(a, m, 2, 1.0);
  (void)pitch; /* the mixer has no resampler yet: pitch is accepted and ignored */
  (void)id;
  return jv_none();
}

static JNI_H_DECL(h_unload_music) {
  const int id = arg_i(a, m, 0, -1);
  if (nova2_audio_unload_music)
    nova2_audio_unload_music(id);
  if (id_ok(id) && g_music_id == id)
    g_music_playing = 0;
  return jv_none();
}

static JNI_H_DECL(h_unload_sound) {
  const int id = arg_i(a, m, 0, -1);
  if (nova2_audio_unload_sound)
    nova2_audio_unload_sound(id);
  if (id_ok(id)) {
    bit_set(g_loaded, id, 0);
    bit_set(g_snd_playing, id, 0);
  }
  return jv_none();
}

/* ---- audio: state ----------------------------------------------------- */
/* isSoundLoaded(I I)I and isMusicLoaded(I)I answer -1 for loaded and 0 for
 * not, as the Java class does; the engine tests the sign. */
static JNI_H_DECL(h_is_sound_loaded) {
  return jv_i(sound_loaded(arg_i(a, m, 0, -1)) ? -1 : 0);
}
static JNI_H_DECL(h_is_music_playing) { return jv_i(music_playing(arg_i(a, m, 0, -1))); }
static JNI_H_DECL(h_is_sound_playing) { return jv_i(sound_playing(arg_i(a, m, 0, -1))); }

static JNI_H_DECL(h_is_media_playing) {
  const int id = arg_i(a, m, 0, -1);
  return jv_i(music_playing(id) || sound_playing(id));
}

static JNI_H_DECL(h_music_duration) {
  const int id = arg_i(a, m, 0, -1);
  return jv_i(nova2_audio_get_music_duration ? nova2_audio_get_music_duration(id) : 0);
}

static JNI_H_DECL(h_sound_duration) {
  const int id = arg_i(a, m, 0, -1);
  return jv_i(nova2_audio_get_sound_duration ? nova2_audio_get_sound_duration(id) : 0);
}

static JNI_H_DECL(h_sound_status) { return jv_i(sound_playing(arg_i(a, m, 0, -1))); }

/* getSoundReady(I)I: the Java class hands out sound instances round-robin; the
 * engine only needs a valid index. */
static JNI_H_DECL(h_sound_ready) { return jv_i(0); }

/* ---- empty byte[] (GetDoubleOptionText*, getSoundRaw) ------------------ */
static JNI_H_DECL(h_empty_bytes) { return jv_l(bytes_of(NULL, 0)); }

/* ---- android.media.AudioTrack -----------------------------------------
 * The engine does not only go through GLMediaPlayer: it mixes its own sound
 * and streams the result to an AudioTrack, which is what the third hardware
 * run's log showed as four unhandled calls:
 *
 *   [jni] unhandled static android/media/AudioTrack.getMinBufferSize(III)I
 *   [jni] unhandled android/media/AudioTrack.<init>(IIIIII)V
 *   [jni] unhandled android/media/AudioTrack.play()V
 *   [jni] unhandled android/media/AudioTrack.write([BII)I
 *
 * So this is the port's real sound output: a single ring of stereo s16 frames
 * that write() appends to and an audout pump drains (rt_audout_pump_start, the
 * same device path the intro uses). The engine's own mixer runs at 48 kHz --
 * the rate the device wants -- and a stream at any other rate is resampled
 * linearly here rather than being played at the wrong speed. */
#define AT_RING_FRAMES 16384u           /* power of two, ~341 ms at 48 kHz */
#define AT_RING_MASK   (AT_RING_FRAMES - 1u)

static int16_t s_at_ring[AT_RING_FRAMES * 2];
static volatile uint32_t s_at_head, s_at_tail; /* free-running frame counters */
static int s_at_rate = 48000;
static volatile int s_at_playing;
static int s_at_pump_running;
static double s_at_phase;                      /* resampler position, in source frames */

static void at_fill(int16_t *out, int frames, void *ud) {
  (void)ud;
  const uint32_t head = __atomic_load_n(&s_at_head, __ATOMIC_ACQUIRE);
  uint32_t tail = s_at_tail;
  uint32_t avail = head - tail;
  if (avail > AT_RING_FRAMES) { /* the writer overran: drop the oldest */
    tail = head - AT_RING_FRAMES;
    avail = AT_RING_FRAMES;
    s_at_phase = 0.0;
  }
  const int playing = s_at_playing;
  if (!playing || avail == 0) {
    memset(out, 0, (size_t)frames * 4);
    s_at_tail = tail;
    return;
  }
  if (s_at_rate == 48000) {
    unsigned n = (unsigned)frames < avail ? (unsigned)frames : avail;
    for (unsigned i = 0; i < n; i++) {
      const uint32_t idx = (tail + i) & AT_RING_MASK;
      out[i * 2] = s_at_ring[idx * 2];
      out[i * 2 + 1] = s_at_ring[idx * 2 + 1];
    }
    if (n < (unsigned)frames)
      memset(out + n * 2, 0, ((size_t)frames - n) * 4);
    s_at_tail = tail + n;
    return;
  }
  /* Linear resample from s_at_rate to the device's 48 kHz. */
  const double step = (double)s_at_rate / 48000.0;
  for (int i = 0; i < frames; i++) {
    uint32_t whole = (uint32_t)s_at_phase;
    const double frac = s_at_phase - (double)whole;
    if (whole + 1 >= avail) {
      memset(out + i * 2, 0, ((size_t)frames - (size_t)i) * 4);
      s_at_tail = head;
      s_at_phase = 0.0;
      return;
    }
    const uint32_t a = (tail + whole) & AT_RING_MASK;
    const uint32_t b = (tail + whole + 1) & AT_RING_MASK;
    out[i * 2] = (int16_t)((double)s_at_ring[a * 2] * (1.0 - frac) +
                           (double)s_at_ring[b * 2] * frac);
    out[i * 2 + 1] = (int16_t)((double)s_at_ring[a * 2 + 1] * (1.0 - frac) +
                               (double)s_at_ring[b * 2 + 1] * frac);
    s_at_phase += step;
  }
  s_at_tail = tail + (uint32_t)s_at_phase;
  s_at_phase -= (double)(uint32_t)s_at_phase;
}

static int at_start(void) {
  if (s_at_pump_running)
    return 0;
  if (rt_audout_open() != 0)
    return -1;
  if (rt_audout_pump_start(at_fill, NULL, 0x2A, -2) != 0)
    return -1;
  s_at_pump_running = 1;
  debugPrintf("[audio] AudioTrack stream started (%d Hz -> %u Hz device)\n", s_at_rate,
              rt_audout_rate());
  return 0;
}

/* getMinBufferSize(int sampleRate, int channelConfig, int audioFormat): bytes.
 * The engine sizes its write buffer with it; 4096 is 21 ms of stereo s16. */
static JNI_H_DECL(h_at_min_buffer) { return jv_i(4096); }

/* <init>(int streamType, int sampleRate, int channelConfig, int audioFormat,
 *        int bufferSizeInBytes, int mode). */
static JNI_H_DECL(h_at_init) {
  const jint rate = arg_i(a, m, 1, 48000);
  s_at_rate = rate > 8000 && rate <= 192000 ? (int)rate : 48000;
  s_at_head = s_at_tail = 0;
  s_at_phase = 0.0;
  s_at_playing = 0;
  if (self) {
    self->v[0] = s_at_rate;
    self->v[1] = 2; /* stereo */
  }
  /* channelConfig 12 = CHANNEL_OUT_STEREO, 4 = MONO; audioFormat 2 = PCM_16BIT,
   * 3 = PCM_8BIT. The write path below assumes stereo 16-bit, so these must be
   * confirmed rather than assumed. */
  debugPrintf("[at] init %d Hz, channelConfig %d, audioFormat %d, buffer %d, mode %d\n", s_at_rate,
              arg_i(a, m, 2, -1), arg_i(a, m, 3, -1), arg_i(a, m, 4, -1), arg_i(a, m, 5, -1));
  return jv_none();
}

static JNI_H_DECL(h_at_play) {
  s_at_playing = 1;
  at_start();
  return jv_none();
}

static JNI_H_DECL(h_at_pause) {
  s_at_playing = 0;
  return jv_none();
}

static JNI_H_DECL(h_at_stop) {
  s_at_playing = 0;
  s_at_head = s_at_tail = 0;
  return jv_none();
}

static JNI_H_DECL(h_at_flush) {
  s_at_head = s_at_tail = 0;
  s_at_phase = 0.0;
  return jv_none();
}

/* write(byte[] audioData, int offsetInBytes, int sizeInBytes): the number of
 * bytes taken. A short ring drops the oldest frames rather than blocking the
 * engine's mixer on the audio device. */
static JNI_H_DECL(h_at_write) {
  const jint size = arg_i(a, m, 2, 0);
  /* First few calls only: the signature says whether the engine uses the
   * byte[] or the short[] overload (or a ByteBuffer, which this port cannot
   * take yet -- if the sig shows 'L' the engine is writing through one and
   * that is why the ring stays empty and the game is silent). */
  {
    static int shown;
    if (shown < 6) {
      shown++;
      debugPrintf("[at] write sig=%s arg0=%c size=%d\n", m->sig ? m->sig : "(none)",
                  a && a[0].l && ((JObj *)a[0].l)->kind == JK_ARRAY ? ((JObj *)a[0].l)->a.elem : '?',
                  (int)size);
    }
  }
  if (!a || size <= 0 || arg_type_at(m->sig, 0) != '[' || !a[0].l)
    return jv_i(0);
  JObj *arr = (JObj *)a[0].l;
  const jint off = arg_i(a, m, 1, 0);
  if (arr->kind != JK_ARRAY || off < 0 || off > arr->a.len)
    return jv_i(0);
  /* AudioTrack has two write() overloads and the engine may use either:
   *   write(byte[] audioData, int offsetInBytes, int sizeInBytes)
   *   write(short[] audioData, int offsetInShorts, int sizeInShorts)
   * Requiring a byte[] made the short[] call return 0 without writing, so the
   * ring stayed empty, the pump submitted zeros and the game was silent while
   * everything else looked healthy. Both are accepted now, with the element
   * type deciding how the offset and the count are read. */
  const int elem = arr->a.elem;
  const int16_t *pcm;
  uint32_t nframes;
  if (elem == 'S') {
    if (off + size > arr->a.len)
      return jv_i(0);
    pcm = (const int16_t *)((const uint8_t *)arr->a.data) + off;
    nframes = (uint32_t)size / 2u; /* stereo s16: two shorts a frame */
  } else if (elem == 'B') {
    if (off + size > arr->a.len)
      return jv_i(0);
    pcm = (const int16_t *)((const uint8_t *)arr->a.data + off);
    nframes = (uint32_t)size / 4u;
  } else {
    return jv_i(0);
  }
  uint32_t head = s_at_head;
  for (uint32_t i = 0; i < nframes; i++) {
    const uint32_t idx = (head + i) & AT_RING_MASK;
    s_at_ring[idx * 2] = pcm[i * 2];
    s_at_ring[idx * 2 + 1] = pcm[i * 2 + 1];
  }
  __atomic_store_n(&s_at_head, head + nframes, __ATOMIC_RELEASE);
  /* Peak meter: it separates "the engine sends silence" (a source problem) from
   * "the signal never reaches the speaker" (a sink problem) without guessing. */
  {
    static int writes;
    static int peak_seen;
    int peak = 0;
    const uint32_t n = nframes * 2u;
    for (uint32_t i = 0; i < n; i++) {
      int v = (int)pcm[i];
      if (v < 0)
        v = -v;
      if (v > peak)
        peak = v;
    }
    if (peak > peak_seen)
      peak_seen = peak;
    if ((++writes % 256) == 0)
      debugPrintf("[at] write %d: last peak %d, loudest so far %d%s\n", writes, peak, peak_seen,
                  peak_seen == 0 ? "   <-- the engine is sending SILENCE" : "");
  }
  return jv_i(size);
}

/* getPlayState(): 3 = PLAYSTATE_PLAYING. */
static JNI_H_DECL(h_at_state) { return jv_i(s_at_playing ? 3 : 2); }
static JNI_H_DECL(h_at_head_pos) { return jv_i((jint)s_at_tail); }

/* ---- N.O.V.A. 2's own platform answers -------------------------------- */

/* A clock the engine can subtract: SystemClock.uptimeMillis() is the one it
 * uses for its frame timing, and it must not jump when the console sleeps. */
static JNI_H_DECL(h_uptime) { return jv_j((jlong)(dcr_monotonic_ns() / 1000000ULL)); }

/* getVersion() and getTextureCompression() are [B in the engine's own table
 * (GLGame.getVersion()[B, GLGame.getTextureCompression()[B), i.e. C strings in
 * a byte[] with the NUL included; the engine hands them straight to its string
 * code. Answering a java.lang.String here instead would hand it an object of
 * the wrong kind the first time it takes the bytes out, so both go through
 * ret_bytes and keep the terminator. */
static JNI_H_DECL(h_version_bytes) {
  return ret_bytes(NOVA2_VERSION, (int)strlen(NOVA2_VERSION) + 1);
}

/* "atc"/"dxt"/"pvrt"/"etc"/"raw": on a phone the Java side picks it from
 * GL_EXTENSIONS; here it is the port's decision, because the console's driver
 * is not any of the phones this data set was built for (port_config.h,
 * NOVA2_TEX_COMPRESSION). */
static JNI_H_DECL(h_tex_compression) {
  return ret_bytes(NOVA2_TEX_COMPRESSION, (int)strlen(NOVA2_TEX_COMPRESSION) + 1);
}

/* A String that says "0": GLUtils$Device hands its unique code back as text. */
static JNI_H_DECL(h_zero_string) { return ret_str("0"); }

/* Build.VERSION.SDK_INT as a method (the field form is in jni_field_defs). */
static JNI_H_DECL(h_sdk_version) { return jv_i(10); }

/* installer.GDRMPolicy.UpdatePreferences(String, String, int) and
 * UpdatePreferences2(String, long, int): the license bookkeeping. Accepted and
 * dropped -- the port's license answers are fixed (see the table). */
static JNI_H_DECL(h_update_prefs) {
  if (g_jni_log)
    debugPrintf("[jni] %s: accepted, not stored\n", m->name);
  return jv_none();
}

/* GLMediaPlayer's master volume: the engine's own setting, held here so get and
 * set agree; the mixer scales by it (nova2_audio.c). */
static float g_master_volume = 1.0f;
static JNI_H_DECL(h_set_master_volume) {
  const jdouble v = arg_d(a, m, 0, 1.0);
  g_master_volume = (float)(v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v);
  if (nova2_audio_set_volume)
    nova2_audio_set_volume(-1, g_master_volume);
  return jv_none();
}
static JNI_H_DECL(h_get_master_volume) { return jv_f(g_master_volume); }

/* isFinishBackground()Z: the music player's background track is "done" as soon
 * as it is asked -- nothing is streamed in the port's mixer. */
static JNI_H_DECL(h_true) { return jv_z(1); }

/* ============================================================== the table
 * name, the class it must be on (NULL: any -- the engine's Java names are
 * unique, so name-only matching keeps the Vita ports' coverage without
 * knowing which class declares what), the handler. */
typedef struct {
  const char *name;
  const char *cls;
  JMethodFn fn;
} Nova2Method;

static const Nova2Method k_methods[] = {
    /* ---- the data folder, the package, the device -------------------- */
    {"getPath", NULL, h_sd_path},
    {"getAbsolutePath", NULL, h_sd_path},
    {"getSDFolder", NULL, h_sd_path},
    {"getExternalStorageDirectory", NULL, h_sd_path},
    {"getFilesDir", NULL, h_sd_path},
    {"getExternalFilesDir", NULL, h_sd_path},
    {"getCacheDir", NULL, h_sd_path},
    {"getPackageName", NULL, h_package},
    {"getCountry", NULL, h_country},
    {"getDeviceModel", NULL, h_device_model},
    {"getAndroidRelease", NULL, h_android_release},
    {"getBuildId", NULL, h_android_release},

    /* ---- context / resource handles ---------------------------------- */
    {"getContext", NULL, h_object},
    {"getResources", NULL, h_object},
    {"getAssets", NULL, h_object},
    {"getDefault", NULL, h_object},
    {"getByName", NULL, h_object},
    {"getParent", NULL, h_object},
    {"getSource", NULL, h_object},
    {"getInstance", NULL, h_object},
    {"getSystemService", NULL, h_object},
    {"getWindow", NULL, h_object},
    {"getWindowManager", NULL, h_object},
    {"getDefaultDisplay", NULL, h_object},
    {"getConfiguration", NULL, h_object},
    {"getContentResolver", NULL, h_object},
    {"getTelephonyManager", NULL, h_object},

    /* ---- the display ------------------------------------------------- */
    {"getWidth", NULL, h_width},
    {"getHeight", NULL, h_height},
    {"getDisplayWidth", NULL, h_width},
    {"getDisplayHeight", NULL, h_height},
    {"getManufacture", NULL, h_manufacture},

    /* ---- time -------------------------------------------------------- */
    {"GetCurrentTime", NULL, h_current_time},
    {"currentTimeMillis", NULL, h_current_time},
    {"uptimeMillis", NULL, h_uptime},

    /* ---- the activity ------------------------------------------------ */
    {"Exit", NULL, h_exit},
    {"sendAppToBackground", NULL, h_exit},
    {"finish", NULL, jni_h_void},

    /* ---- Gameloft Live / IGP / store / browser: nothing to reach ----- */
    {"IsWifiEnabled", NULL, jni_h_zero},
    {"isWifiEnabled", NULL, jni_h_zero},
    {"IsNetworkTypeValid", NULL, jni_h_zero},
    {"isCheatEnable", NULL, jni_h_zero},
    {"isUseNativeDRM", NULL, jni_h_zero},
    {"hasHardwareKeyboard", NULL, jni_h_false},
    {"launchGetGames", NULL, jni_h_void},
    {"OpenBrowser", NULL, jni_h_void},
    {"openBrowser", NULL, jni_h_void},
    {"OpenGLive", NULL, jni_h_void},
    {"launchGLLive", NULL, jni_h_void},
    {"OpenIGP", NULL, jni_h_void},
    {"launchIGP", NULL, jni_h_void},
    {"NotifyTrophy", NULL, jni_h_void},
    {"initialize_Trophy", NULL, jni_h_void},
    {"LaunchBilling", NULL, jni_h_void},
    {"ReleaseBillingContext", NULL, jni_h_void},
    {"sendSMS", NULL, jni_h_void},
    {"SendSMS", NULL, jni_h_void},
    {"sendUnlockMessage", NULL, jni_h_void},
    {"nativeSmsUnlockerEnd", NULL, jni_h_void},
    {"createNomedia", NULL, jni_h_void},
    {"OpenYouTube", NULL, jni_h_void},
    {"showAd", NULL, jni_h_void},
    {"hideAd", NULL, jni_h_void},

    /* ---- what the engine asks about this device ---------------------- */
    /* getVersion(): the []byte form the engine reads its version string out
     * of; getTextureCompression(): "atc"/"dxt"/"pvrt"/"etc"/"raw", answered
     * NOVA2_TEX_COMPRESSION (see port_config.h: Mesa on the console has no
     * Adreno ATC, so the engine is told "raw" and its own decode path is the
     * one to bring up). */
    {"getVersion", NULL, h_version_bytes},
    {"getTextureCompression", NULL, h_tex_compression},
    {"getHostName", NULL, h_host_name},
    {"getWifiIP", NULL, jni_h_zero}, /* I, not a string: the engine tests it for 0 */
    {"getIMEI", NULL, h_empty_str},
    {"getDeviceId", NULL, h_empty_str},
    {"getUniqueCode", NULL, h_zero_string},
    {"getSDKVersion", NULL, h_sdk_version},
    {"isTablet", NULL, jni_h_false},
    {"isEmulator", NULL, jni_h_false},

    /* ---- android.media.AudioTrack: the engine's own sound output ------ */
    {"getMinBufferSize", NULL, h_at_min_buffer},
    {"<init>", "android/media/AudioTrack", h_at_init},
    {"play", "android/media/AudioTrack", h_at_play},
    {"pause", "android/media/AudioTrack", h_at_pause},
    {"stop", "android/media/AudioTrack", h_at_stop},
    {"flush", "android/media/AudioTrack", h_at_flush},
    {"release", "android/media/AudioTrack", h_at_stop},
    {"write", "android/media/AudioTrack", h_at_write},
    {"getPlayState", "android/media/AudioTrack", h_at_state},
    {"getPlaybackHeadPosition", "android/media/AudioTrack", h_at_head_pos},
    {"setStereoVolume", "android/media/AudioTrack", jni_h_void},
    {"setVolume", "android/media/AudioTrack", jni_h_void},

    /* ---- DRM (installer.GDRMPolicy / GameInstaller) ------------------- */
    /* The engine's own license check runs through these. Every answer says
     * "the license is valid": the port runs the player's own copy on the
     * player's own console, and there is no server left to ask. */
    {"UpdatePreferences", NULL, h_update_prefs},
    {"UpdatePreferences2", NULL, h_update_prefs},
    {"nativeAllow", NULL, jni_h_true},
    {"nativeStart", NULL, jni_h_void},
    {"getPublicKey", NULL, h_empty_bytes},
    {"nativeGetDevID", NULL, h_empty_bytes},
    {"nativeGDrmGetDevID", NULL, h_empty_bytes},
    {"initNative", NULL, jni_h_void},
    {"initNativeAP", NULL, jni_h_void},
    {"processServer", NULL, jni_h_zero},

    /* ---- keyboard ---------------------------------------------------- */
    {"getKeyboardText", NULL, h_empty_bytes},
    {"setKeyboard", NULL, jni_h_void},
    {"isKeyboardVisible", NULL, jni_h_zero},
    {"onKeyboardFinish", NULL, jni_h_void},
    {"swapEGLBuffers", NULL, jni_h_void},

    /* ---- resources (GLResLoader) ------------------------------------- */
    {"getResourceFull", NULL, h_resource_full},
    {"getRawResource", NULL, h_resource_full},
    {"getResourceBytes", NULL, h_resource_bytes},
    {"getResourceLength", NULL, h_resource_length},
    {"getSoundRaw", NULL, h_sound_raw},
    {"getResourceLengthSoundRaw", NULL, jni_h_zero},
    {"GetDoubleOptionText1", NULL, h_empty_bytes},
    {"GetDoubleOptionText2", NULL, h_empty_bytes},
    {"GetDoubleOptionText3", NULL, h_empty_bytes},

    /* ---- audio: loading ---------------------------------------------- */
    {"registerSoundFile", NULL, h_register_sound},
    {"loadMusic", NULL, h_load_music},
    {"loadSound", NULL, h_load_sound},
    {"loadSoundPool", NULL, h_load_sound},
    {"loadSoundGroup", NULL, h_load_sound},
    {"loadBackground", NULL, h_load_sound},
    {"unloadMusic", NULL, h_unload_music},
    {"unloadSound", NULL, h_unload_sound},
    {"resetSound", NULL, h_reset_sound},

    /* ---- audio: playing ---------------------------------------------- */
    {"playMusic", NULL, h_play_music},
    {"playSound", NULL, h_play_sound},
    {"playSoundAsync", NULL, h_play_sound},
    {"pauseMusic", NULL, h_pause_music},
    {"resumeMusic", NULL, h_resume_music},
    {"stopMusic", NULL, h_stop_music},
    {"pauseSound", NULL, h_pause_sound},
    {"resumeSound", NULL, h_resume_sound},
    {"stopSound", NULL, h_stop_sound},
    {"pauseEmitter", NULL, h_pause_sound},
    {"resumeEmitter", NULL, h_resume_sound},
    {"stopEmitter", NULL, h_stop_sound},

    /* ---- audio: transport -------------------------------------------- */
    {"Pause", NULL, h_pause_all},
    {"PauseMusicBG", NULL, h_pause_all},
    {"pauseAllMusic", NULL, h_pause_all},
    {"pauseAllSound", NULL, h_pause_all},
    {"pauseAllSounds", NULL, h_pause_all},
    {"PauseAll", NULL, h_pause_all},
    {"suspend", NULL, h_pause_all},
    {"pauseAllSFX", NULL, h_pause_all},
    {"PlayBGMusic", NULL, h_resume_all},
    {"ResumeMusicBG", NULL, h_resume_all},
    {"resumeAllSound", NULL, h_resume_all},
    {"resumeAllMusic", NULL, h_resume_all},
    {"ResumeAll", NULL, h_resume_all},
    {"resume", NULL, h_resume_all},
    {"resumeAllSFX", NULL, h_resume_all},
    {"resumeSoundEngine", NULL, h_resume_all},
    {"onRecoverAudio", NULL, h_resume_all},
    {"recoverAudio", NULL, h_resume_all},
    {"reinit", NULL, jni_h_void},
    {"StopMusicBG", NULL, h_stop_all},
    {"stopAllMusic", NULL, h_stop_all},
    {"stopAll", NULL, h_stop_all},
    {"stopAllSounds", NULL, h_stop_all_sounds},
    {"stopAllSFX", NULL, h_stop_all_sounds},
    {"destroySoundPool", NULL, h_stop_all},
    {"initSoundPoolArray", NULL, jni_h_void},
    {"updateSoundEngine", NULL, jni_h_void},
    {"update", NULL, jni_h_void},

    /* ---- audio: volume / pitch / state ------------------------------- */
    {"setVolume", NULL, h_set_volume},
    {"setVolumeMusic", NULL, h_set_volume},
    {"setVolumeOneMusic", NULL, h_set_volume},
    {"setMasterVolume", NULL, h_set_master_volume},
    {"getMasterVolume", NULL, h_get_master_volume},
    {"getVolumeMusic", NULL, h_get_master_volume},
    {"setPitch", NULL, h_set_pitch},
    {"setEmitterVolume", NULL, jni_h_void},
    {"setEmitterPitch", NULL, jni_h_void},
    {"isSoundLoaded", NULL, h_is_sound_loaded},
    {"isSoundPlaying", NULL, h_is_sound_playing},
    {"isMusicPlaying", NULL, h_is_music_playing},
    {"isMusicLoaded", NULL, h_is_sound_loaded},
    {"isMediaPlaying", NULL, h_is_media_playing},
    {"isEmitterPlaying", NULL, h_is_media_playing},
    {"isFinishBackground", NULL, h_true},
    {"getSoundStatus", NULL, h_sound_status},
    {"getMusicDuration", NULL, h_music_duration},
    {"getSoundDuration", NULL, h_sound_duration},
    {"getSoundReady", NULL, h_sound_ready},
    {"getEmitter", NULL, h_sound_ready},
    {"getEmitterReady", NULL, h_sound_ready},

    /* ---- playlists (the music player the engine drives) -------------- */
    {"GetNumPlaylists", NULL, jni_h_zero},
    {"GetPlayListName", NULL, h_empty_str},
    {"GetNumSongs", NULL, jni_h_zero},
    {"GetSongName", NULL, h_empty_bytes},
    {"DisablePlaylist", NULL, jni_h_void},
    {"SetPlaylist", NULL, jni_h_void},
    {"ChangeMusic", NULL, jni_h_void},

    /* ---- saving ------------------------------------------------------ */
    {"WriteFile", NULL, h_write_file},
};


#define NMETHODS (sizeof k_methods / sizeof k_methods[0])

static int is_class(const JMethod *m, const JObj *self, const char *cls) {
  if (!strcmp(m->cls->name, cls))
    return 1;
  return self && self->cls && jni_is(self, cls);
}

int port_jni_invoke(JObj *self, JMethod *m, const jvalue *args, jvalue *out) {
  if (!m || !m->cls)
    return 0;
  for (unsigned i = 0; i < NMETHODS; i++) {
    const Nova2Method *e = &k_methods[i];
    if (strcmp(e->name, m->name))
      continue;
    if (e->cls && !is_class(m, self, e->cls))
      continue;
    if (g_jni_log)
      debugPrintf("[jni] %s%s.%s%s\n", m->is_static ? "static " : "", m->cls->name, m->name, m->sig);
    *out = e->fn(self, args, m);
    return 1;
  }
  /* An unhandled String getter: the runtime's fresh "" would be freed under
   * the engine (see ret_str); answer the immortal one and log it once. */
  const char *r = strchr(m->sig, ')');
  if (r && !strcmp(r + 1, "Ljava/lang/String;")) {
    if (!m->warned) {
      ((JMethod *)m)->warned = 1;
      debugPrintf("[jni] unhandled %s%s.%s%s: \"\"\n", m->is_static ? "static " : "",
                  m->cls->name, m->name, m->sig);
    }
    *out = ret_str("");
    return 1;
  }
  /* An unhandled method that returns an object: a real placeholder rather
   * than nothing (the engine stores these handles and dereferences them). */
  if (r && (r[1] == 'L' || r[1] == '[')) {
    if (!m->warned) {
      ((JMethod *)m)->warned = 1;
      debugPrintf("[jni] unhandled %s%s.%s%s: placeholder object\n",
                  m->is_static ? "static " : "", m->cls->name, m->name, m->sig);
    }
    *out = ret_obj_of(m, NULL);
    return 1;
  }
  return 0;
}

/* ============================================================== the tables
 * Everything is answered through port_jni_invoke above; these stay as the
 * runtime expects them (a NULL-first-row sentinel each). */
const JMethodDef jni_method_defs[] = {{NULL, NULL, NULL, NULL}};

/* Build.VERSION.SDK_INT: Android 2.3.4 is API 10, the release the engine's
 * build targeted; Context.WINDOW_SERVICE is the int field id holding the
 * string the engine passes to getSystemService.
 *
 * The installer.GDRMPolicy fields are the license state the engine reads
 * through GetStaticXxxField rather than through a method. They say "the
 * license is valid, checked now, never retried": there is no Gameloft server
 * left to ask, and the port is running the player's own copy. */
const JFieldDef jni_field_defs[] = {
    {"android/os/Build$VERSION", "SDK_INT", NULL, 10, NULL},
    {"android/os/Build", "SDK_INT", NULL, 10, NULL},
    /* android.os.Build's string fields: the engine builds its device name out
     * of these (UPPER(MANUFACTURER + "_" + MODEL)) and looks it up in its own
     * table of phone profiles. They were all missing, so it fell back to
     * "LOCALHOST" -- the emulator entry -- and that is where the 960x640 2D
     * projection came from no matter what surface size the port asked for.
     *
     * MOTOROLA_CDMA_SHADOW is the 854x480 (16:9) profile: the same shape as
     * the console's screen, so its layout scales to 1280x720 exactly. */
    {"android/os/Build", "MANUFACTURER", NULL, 0, "motorola"},
    {"android/os/Build", "MODEL", NULL, 0, "CDMA_SHADOW"},
    {"android/os/Build", "BRAND", NULL, 0, "motorola"},
    {"android/os/Build", "DEVICE", NULL, 0, "shadow"},
    {"android/os/Build", "PRODUCT", NULL, 0, "shadow"},
    {"android/content/Context", "WINDOW_SERVICE", NULL, 0, "window"},
    {"android/content/Context", "CONNECTIVITY_SERVICE", NULL, 0, "connectivity"},
    {"android/content/Context", "TELEPHONY_SERVICE", NULL, 0, "phone"},
    {"com/gameloft/android/GAND/GloftN2HP/installer/GDRMPolicy", "lastResponse", NULL, 1, NULL},
    {"com/gameloft/android/GAND/GloftN2HP/installer/GDRMPolicy", "validityTimestamp", NULL, 0x7fffffff,
     NULL},
    {"com/gameloft/android/GAND/GloftN2HP/installer/GDRMPolicy", "retryUntil", NULL, 0x7fffffff, NULL},
    {"com/gameloft/android/GAND/GloftN2HP/installer/GDRMPolicy", "maxRetries", NULL, 0, NULL},
    {"com/gameloft/android/GAND/GloftN2HP/installer/GDRMPolicy", "retryCount", NULL, 0, NULL},
    {NULL, NULL, NULL, 0, NULL},
};

/* The class hierarchy the engine can be asked about by name. GLGame is the
 * activity (it extends android.app.Activity), GameGLSurfaceView the
 * GLSurfaceView, and the engine's own callbacks reach Context methods through
 * them -- so a getPackageName() call made on the activity has to find
 * Context's answer. */
const char *const jni_class_supers[][2] = {
    {"com/gameloft/android/GAND/GloftN2HP/GLGame", "android/app/Activity"},
    {"com/gameloft/android/GAND/GloftN2HP/GameGLSurfaceView", "android/opengl/GLSurfaceView"},
    {"com/gameloft/android/GAND/GloftN2HP/installer/GameInstaller", "android/app/Activity"},
    {"com/gameloft/android/GAND/GloftN2HP/IGPActivity", "android/app/Activity"},
    {"com/gameloft/android/GAND/GloftN2HP/GLiveMain", "android/app/Activity"},
    {"com/gameloft/android/GAND/GloftN2HP/MyVideoView", "android/app/Activity"},
    {"android/app/Activity", "android/content/Context"},
    {"android/app/Application", "android/content/Context"},
    {"android/content/ContextWrapper", "android/content/Context"},
    {"android/view/SurfaceView", "android/view/View"},
    {"android/opengl/GLSurfaceView", "android/view/SurfaceView"},
    {NULL, NULL},
};

/* Classes the engine may ask about that must look absent. Empty: the Vita
 * ports' FindClass always succeeded, so the engine must see the same Java
 * world it saw there. */
const char *const jni_missing_classes[] = {NULL};


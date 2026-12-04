/* nova2_audio.c -- the engine's Java sound calls, answered.
 *
 * On Android the game does not mix: it asks the Java side to load, play and
 * stop Ogg Vorbis files by id (GLMediaPlayer.nativeInit + the load/play/stop
 * methods, answered in nova2_jni.c). Those answers are weak hooks, and this
 * file is what makes them do something: every file is decoded with
 * stb_vorbis, and the runtime's audout pump (rt_audout.h) mixes one music
 * stream and a few sound voices into the console's 48 kHz stereo output.
 *
 * The paths come straight from the engine ("audio/mus_action.ogg" or an
 * Android absolute path); each is resolved against the data folder the port
 * picked (g_nova2_data_dir) and through dcr_translate_path. MIT.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "dcr_path.h"
#include "dcr_setup.h"
#include "rt_audout.h"
#include "rt_boot.h"
#include "util.h"

#include "nova2_mix.h"
#include "nova2.h"

extern int stb_vorbis_decode_filename(const char *filename, int *channels, int *sample_rate,
                                      short **output);

#define NOVA2_AUDIO_IDS   2048
#define NOVA2_SOUND_VOICES 24

typedef struct {
  short *pcm;      /* interleaved s16, from stb_vorbis_decode_filename */
  unsigned frames; /* per channel */
  unsigned rate;
  int channels;
} Sample;

typedef struct {
  int id;
  const Sample *s;
  double pos;    /* in source frames */
  float volume;
  int loop, playing, paused;
} Voice;

static Sample *s_cache[NOVA2_AUDIO_IDS]; /* by id; NULL until loaded */
static char *s_names[NOVA2_AUDIO_IDS];   /* the path registerSoundFile gave, by id */
static uint8_t s_failed[NOVA2_AUDIO_IDS]; /* resolve() failed: don't retry per frame */
static Voice s_music;
static Voice s_sounds[NOVA2_SOUND_VOICES];
static Mutex s_lock;
static int s_inited, s_pump, s_paused;
static float s_master = 1.0f;

/* The engine calls these from its own threads and may reach a transport call
 * before anything was loaded, so the lock has to exist before the first use
 * (a Mutex is zeroed but not usable until mutexInit). */
static void ensure_lock(void) {
  static volatile int busy;
  if (s_inited || busy)
    return;
  busy = 1;
  if (!s_inited) {
    mutexInit(&s_lock);
    s_inited = 1;
  }
  busy = 0;
}

/* ---------------------------------------------------------------- files */
/* One candidate name -> a real path on the card. 0 when it exists. */
static int try_file(const char *cand, char *out, size_t cap) {
  if (!cand || !cand[0])
    return -1;
  if (cand[0] == '/') {
    char tmp[DCR_PATH_MAX];
    const char *t = dcr_translate_path(cand, tmp, sizeof tmp);
    if (rt_file_size(t) > 0) {
      snprintf(out, cap, "%s", t);
      return 0;
    }
    if (rt_file_size(cand) > 0) {
      snprintf(out, cap, "%s", cand);
      return 0;
    }
    return -1;
  }
  if (!g_nova2_data_dir)
    return -1;
  static const char *const forms[] = {"%s/%s", "%s/sfx/%s", "%s/audio/%s", "%s/data/audio/sfx/%s"};
  for (unsigned i = 0; i < sizeof forms / sizeof forms[0]; i++) {
    char rel[DCR_PATH_MAX], full[DCR_PATH_MAX];
    snprintf(rel, sizeof rel, forms[i], g_nova2_data_dir, cand);
    snprintf(full, sizeof full, "%s/%s", dcr_game_root(), rel);
    if (rt_file_size(full) > 0) {
      snprintf(out, cap, "%s", full);
      return 0;
    }
  }
  return -1;
}

/* The engine's name -> a path on the card. 0 and *out set if it exists.
 *
 * The engine asks for its sounds as ".wav" names
 * ("/sdcard/gameloft/games/sandstorm/sfx/cin_MCdeath.wav") while the data pack
 * carries Vorbis ".ogg" files. The Java side this port replaces never opened
 * that name: GLMediaPlayer stored the path cut at the first '.' and appended
 * ".ogg" when it played it. So the same spellings are tried here, in order:
 * the name itself, its extension replaced by .ogg, Java's first-dot cut plus
 * .ogg, and finally the bare name plus .ogg. */
static int resolve(const char *name, char *out, size_t cap) {
  if (!name || !name[0])
    return -1;
  if (try_file(name, out, cap) == 0)
    return 0;

  const char *slash = strrchr(name, '/');
  const char *dot = strrchr(name, '.');
  if (dot && (!slash || dot > slash)) {
    char cand[DCR_PATH_MAX];
    snprintf(cand, sizeof cand, "%.*s.ogg", (int)(dot - name), name);
    if (try_file(cand, out, cap) == 0)
      return 0;
  }
  dot = strchr(name, '.');
  if (dot && (!slash || dot > slash)) {
    char cand[DCR_PATH_MAX];
    snprintf(cand, sizeof cand, "%.*s.ogg", (int)(dot - name), name);
    if (try_file(cand, out, cap) == 0)
      return 0;
  }
  {
    char cand[DCR_PATH_MAX];
    snprintf(cand, sizeof cand, "%s.ogg", name);
    return try_file(cand, out, cap);
  }
}

static Sample *decode(const char *path) {
  int ch = 0, rate = 0;
  short *pcm = NULL;
  int frames = stb_vorbis_decode_filename(path, &ch, &rate, &pcm);
  if (frames <= 0 || !pcm || ch < 1 || rate < 4000) {
    if (pcm)
      free(pcm);
    debugPrintf("[audio] cannot decode %s\n", path);
    return NULL;
  }
  Sample *s = calloc(1, sizeof *s);
  if (!s) {
    free(pcm);
    return NULL;
  }
  s->pcm = pcm;
  s->frames = (unsigned)frames;
  s->rate = (unsigned)rate;
  s->channels = ch;
  debugPrintf("[audio] %s: %u frames at %u Hz, %d ch\n", strrchr(path, '/') ? strrchr(path, '/') + 1 : path,
              s->frames, s->rate, ch);
  return s;
}

/* The cached sample for an id, decoding it from `name` when missing. */
static const Sample *sample_load(int id, const char *name) {
  if (id < 0 || id >= NOVA2_AUDIO_IDS)
    return NULL;
  if (s_cache[id])
    return s_cache[id];
  /* The engine registers a path per id first (registerSoundFile) and then
   * loads/plays by id alone; decoding happens here, on the first real use, so
   * registering hundreds of sounds at level start costs nothing. */
  if ((!name || !name[0]) && s_names[id])
    name = s_names[id];
  if (s_failed[id] && (!name || !name[0] || !s_names[id]))
    return NULL; /* logged once; the engine asks again every frame otherwise */
  char path[DCR_PATH_MAX];
  if (resolve(name, path, sizeof path) != 0) {
    s_failed[id] = 1;
    debugPrintf("[audio] load %d: %s not found\n", id, name ? name : "(null)");
    return NULL;
  }
  Sample *s = decode(path);
  if (!s)
    return NULL;
  mutexLock(&s_lock);
  if (s_cache[id]) {
    /* Another thread decoded the same id while this one did: keep the one in
     * the cache (a voice may already point at it) and drop the duplicate --
     * music is megabytes, and the engine reloads on every level start. */
    Sample *have = s_cache[id];
    mutexUnlock(&s_lock);
    free(s->pcm);
    free(s);
    return have;
  }
  s_cache[id] = s;
  mutexUnlock(&s_lock);
  return s;
}

/* ---------------------------------------------------------------- mixer */
/* One voice through the shared mixer (nova2_mix.h, tested on the PC). */
static void mix_voice(Voice *v, int32_t *acc, int frames, unsigned out_rate) {
  if (!v->playing || v->paused || !v->s)
    return;
  MixSample s = {v->s->pcm, v->s->frames, v->s->rate, v->s->channels};
  if (!mix_voice_frames(&s, &v->pos, v->loop, v->volume * s_master, acc, frames, out_rate))
    v->playing = 0;
}

static void fill(int16_t *out, int frames, void *ud) {
  (void)ud;
  static int32_t acc[RT_AUDOUT_FRAMES * 2];
  if (frames > RT_AUDOUT_FRAMES)
    frames = RT_AUDOUT_FRAMES;
  memset(acc, 0, (size_t)frames * 2 * sizeof acc[0]);

  const unsigned rate = rt_audout_rate();
  mutexLock(&s_lock);
  mix_voice(&s_music, acc, frames, rate);
  for (unsigned i = 0; i < NOVA2_SOUND_VOICES; i++)
    mix_voice(&s_sounds[i], acc, frames, rate);
  mutexUnlock(&s_lock);

  for (int i = 0; i < frames * 2; i++) {
    int32_t v = acc[i];
    if (v > 32767)
      v = 32767;
    else if (v < -32768)
      v = -32768;
    out[i] = (int16_t)v;
  }
}

static void ensure_pump(void) {
  /* The engine calls its Java audio methods from its own threads, so two of
   * them may arrive here at once: only one may open audout and start the
   * mixer thread. */
  static volatile int starting;
  if (s_pump || starting)
    return;
  starting = 1;
  ensure_lock();
  if (rt_audout_open() != 0) {
    debugPrintf("[audio] no audio output\n");
    starting = 0;
    return;
  }
  s_pump = rt_audout_pump_start(fill, NULL, 0x28, -2) == 0;
  debugPrintf("[audio] mixer %s at %u Hz\n", s_pump ? "started" : "failed", rt_audout_rate());
  starting = 0;
}

/* ---------------------------------------------------------------- voices */
static Voice *free_voice(int id) {
  Voice *oldest = NULL;
  for (unsigned i = 0; i < NOVA2_SOUND_VOICES; i++) {
    Voice *v = &s_sounds[i];
    if (!v->playing)
      return v;
    if (!oldest || v->pos > oldest->pos)
      oldest = v;
  }
  (void)id;
  return oldest; /* all busy: steal the one furthest along */
}

static int same_id(const Voice *v, int id) { return v->id == id; }

/* ---------------------------------------------------------------- API */
/* All of these are the weak hooks nova2_jni.c calls (its prototypes). */
/* registerSoundFile(id, path): keep the name only; decode on first use. */
void nova2_audio_register_name(int id, const char *name) {
  if (id < 0 || id >= NOVA2_AUDIO_IDS || !name || !name[0])
    return;
  ensure_lock();
  char *copy = strdup(name);
  if (!copy)
    return;
  mutexLock(&s_lock);
  char *old = s_names[id];
  s_names[id] = copy;
  s_failed[id] = 0; /* a (new) name: try again */
  mutexUnlock(&s_lock);
  free(old);
}

void nova2_audio_load_music(int id, const char *name) {
  ensure_lock();
  ensure_pump();
  sample_load(id, name);
}

void nova2_audio_load_sound(int id, const char *name) {
  ensure_lock();
  ensure_pump();
  sample_load(id, name);
}

void nova2_audio_play_music(int id, int loop) {
  ensure_lock();
  ensure_pump();
  if (!s_pump)
    return;
  const Sample *s = sample_load(id, NULL);
  if (!s)
    return;
  mutexLock(&s_lock);
  if (s_music.playing && s_music.id != id)
    debugPrintf("[audio] music %d replaces %d\n", id, s_music.id);
  s_music.id = id;
  s_music.s = s;
  s_music.pos = 0;
  s_music.loop = loop != 0;
  s_music.paused = 0;
  s_music.playing = 1;
  if (s_music.volume <= 0.0f)
    s_music.volume = 1.0f;
  mutexUnlock(&s_lock);
}

void nova2_audio_play_sound(int id, int loop, const char *fallback_name, float volume) {
  ensure_lock();
  ensure_pump();
  if (!s_pump)
    return;
  const Sample *s = sample_load(id, fallback_name);
  if (!s)
    return;
  mutexLock(&s_lock);
  Voice *v = free_voice(id);
  v->id = id;
  v->s = s;
  v->pos = 0;
  v->loop = loop != 0;
  v->volume = volume > 0.0f ? (volume > 1.0f ? 1.0f : volume) : 1.0f;
  v->paused = 0;
  v->playing = 1;
  mutexUnlock(&s_lock);
}

void nova2_audio_pause_music(int id) {
  ensure_lock();
  mutexLock(&s_lock);
  if (s_music.playing && (id < 0 || s_music.id == id))
    s_music.paused = 1;
  mutexUnlock(&s_lock);
}

void nova2_audio_resume_music(int id) {
  ensure_lock();
  mutexLock(&s_lock);
  if (s_music.playing && (id < 0 || s_music.id == id))
    s_music.paused = 0;
  mutexUnlock(&s_lock);
}

void nova2_audio_stop_music(int id) {
  ensure_lock();
  mutexLock(&s_lock);
  if (id < 0 || s_music.id == id)
    s_music.playing = 0;
  mutexUnlock(&s_lock);
}

void nova2_audio_pause_sound(int id) {
  ensure_lock();
  mutexLock(&s_lock);
  for (unsigned i = 0; i < NOVA2_SOUND_VOICES; i++)
    if (s_sounds[i].playing && (id < 0 || same_id(&s_sounds[i], id)))
      s_sounds[i].paused = 1;
  mutexUnlock(&s_lock);
}

void nova2_audio_resume_sound(int id) {
  ensure_lock();
  mutexLock(&s_lock);
  for (unsigned i = 0; i < NOVA2_SOUND_VOICES; i++)
    if (s_sounds[i].playing && (id < 0 || same_id(&s_sounds[i], id)))
      s_sounds[i].paused = 0;
  mutexUnlock(&s_lock);
}

void nova2_audio_stop_sound(int id) {
  ensure_lock();
  mutexLock(&s_lock);
  for (unsigned i = 0; i < NOVA2_SOUND_VOICES; i++)
    if (s_sounds[i].playing && (id < 0 || same_id(&s_sounds[i], id)))
      s_sounds[i].playing = 0;
  mutexUnlock(&s_lock);
}

void nova2_audio_pause_all(void) {
  ensure_lock();
  s_paused = 1;
  nova2_audio_pause_music(-1);
  nova2_audio_pause_sound(-1);
  if (s_pump)
    rt_audout_pause(1);
}

void nova2_audio_resume_all(void) {
  ensure_lock();
  s_paused = 0;
  nova2_audio_resume_music(-1);
  nova2_audio_resume_sound(-1);
  if (s_pump)
    rt_audout_pause(0);
}

void nova2_audio_stop_all(void) {
  ensure_lock();
  mutexLock(&s_lock);
  s_music.playing = 0;
  for (unsigned i = 0; i < NOVA2_SOUND_VOICES; i++)
    s_sounds[i].playing = 0;
  mutexUnlock(&s_lock);
}

void nova2_audio_set_volume(int id, float volume) {
  ensure_lock();
  if (volume < 0.0f)
    volume = 0.0f;
  if (volume > 1.0f)
    volume = 1.0f;
  mutexLock(&s_lock);
  if (s_music.playing && (id < 0 || s_music.id == id))
    s_music.volume = volume;
  for (unsigned i = 0; i < NOVA2_SOUND_VOICES; i++)
    if (s_sounds[i].playing && (id < 0 || same_id(&s_sounds[i], id)))
      s_sounds[i].volume = volume;
  mutexUnlock(&s_lock);
}

static void unload(int id) {
  ensure_lock();
  if (id < 0 || id >= NOVA2_AUDIO_IDS)
    return;
  mutexLock(&s_lock);
  Sample *s = s_cache[id];
  s_cache[id] = NULL;
  if (s_music.s == s)
    s_music.playing = 0, s_music.s = NULL;
  for (unsigned i = 0; i < NOVA2_SOUND_VOICES; i++)
    if (s_sounds[i].s == s)
      s_sounds[i].playing = 0, s_sounds[i].s = NULL;
  mutexUnlock(&s_lock);
  if (s) {
    free(s->pcm);
    free(s);
  }
}

void nova2_audio_unload_music(int id) { unload(id); }
void nova2_audio_unload_sound(int id) { unload(id); }

void nova2_audio_reset_sound(int id) {
  ensure_lock();
  mutexLock(&s_lock);
  for (unsigned i = 0; i < NOVA2_SOUND_VOICES; i++)
    if (s_sounds[i].playing && (id < 0 || same_id(&s_sounds[i], id)))
      s_sounds[i].pos = 0;
  mutexUnlock(&s_lock);
}

int nova2_audio_is_sound_loaded(int id) {
  return id >= 0 && id < NOVA2_AUDIO_IDS && s_cache[id] != NULL;
}

int nova2_audio_is_music_playing(int id) {
  mutexLock(&s_lock);
  int r = s_music.playing && !s_music.paused && (id < 0 || s_music.id == id);
  mutexUnlock(&s_lock);
  return r;
}

int nova2_audio_is_sound_playing(int id) {
  mutexLock(&s_lock);
  int r = 0;
  for (unsigned i = 0; i < NOVA2_SOUND_VOICES && !r; i++)
    if (s_sounds[i].playing && (id < 0 || same_id(&s_sounds[i], id)))
      r = 1;
  mutexUnlock(&s_lock);
  return r;
}

static int duration_ms(int id) {
  if (id < 0 || id >= NOVA2_AUDIO_IDS || !s_cache[id] || !s_cache[id]->rate)
    return 0;
  const Sample *s = s_cache[id];
  return (int)((unsigned long long)s->frames * 1000ull / s->rate);
}

int nova2_audio_get_music_duration(int id) { return duration_ms(id); }
int nova2_audio_get_sound_duration(int id) { return duration_ms(id); }

/* A line for the log once the game has been running a while: whether the
 * output is actually keeping up, and how many samples are cached. */
void nova2_audio_stats(void) {
  RtAudoutStats st;
  memset(&st, 0, sizeof st);
  rt_audout_stats(&st);
  unsigned cached = 0;
  for (unsigned i = 0; i < NOVA2_AUDIO_IDS; i++)
    if (s_cache[i])
      cached++;
  debugPrintf("[audio] submits %lu, underruns %lu, dropped %lu, %u samples cached\n",
              st.submits, st.underruns, st.dropped, cached);
}




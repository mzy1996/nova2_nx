/* nova2_mix.h -- one sound voice's arithmetic, apart from the audio device.
 *
 * NOVA2_audio.c drives this once per output buffer; keeping it here means the
 * resampling, the looping and the end-of-sample rule can be tested on a PC
 * (tools/test_mix.c), which is the only way to check them without a console.
 *
 * The output is stereo int16 as 32-bit accumulators: the caller mixes several
 * voices and clamps once. MIT.
 */
#ifndef nova2_mix_H
#define nova2_mix_H
#include <stdint.h>

typedef struct {
  const short *pcm;  /* interleaved */
  unsigned frames;   /* per channel */
  unsigned rate;
  int channels;      /* 1 or 2 */
} MixSample;

/* Adds `frames` output frames of one voice into acc (2 ints a frame) and
 * advances *pos by rate/out_rate a frame. Returns 0 when the voice reached
 * the end of its sample without looping (the caller stops it), 1 while it is
 * still producing sound. A zero output rate or an empty sample adds nothing
 * and returns 0. */
static inline int mix_voice_frames(const MixSample *s, double *pos, int loop, float gain,
                                   int32_t *acc, int frames, unsigned out_rate) {
  if (!s || !s->pcm || !s->frames || !s->rate || !out_rate || gain <= 0.0f)
    return 0;
  const int ch = s->channels >= 2 ? 2 : 1;
  const double step = (double)s->rate / (double)out_rate;

  for (int i = 0; i < frames; i++) {
    if (*pos >= (double)s->frames) {
      if (!loop)
        return 0;
      *pos -= (double)s->frames;
      if (*pos < 0.0)
        *pos = 0.0;
    }
    unsigned i0 = (unsigned)*pos;
    if (i0 >= s->frames)
      i0 = s->frames - 1;
    unsigned i1 = i0 + 1;
    if (i1 >= s->frames)
      i1 = loop ? 0 : i0;
    const double frac = *pos - (double)i0;
    float l, r;
    if (ch == 2) {
      l = (float)s->pcm[i0 * 2] + ((float)s->pcm[i1 * 2] - (float)s->pcm[i0 * 2]) * (float)frac;
      r = (float)s->pcm[i0 * 2 + 1] +
          ((float)s->pcm[i1 * 2 + 1] - (float)s->pcm[i0 * 2 + 1]) * (float)frac;
    } else {
      l = r = (float)s->pcm[i0] + ((float)s->pcm[i1] - (float)s->pcm[i0]) * (float)frac;
    }
    acc[i * 2] += (int32_t)(l * gain);
    acc[i * 2 + 1] += (int32_t)(r * gain);
    *pos += step;
  }
  return 1;
}

#endif /* nova2_mix_H */


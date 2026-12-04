/* test_mix.c -- host test for source/mc2_mix.h.
 *
 *   ./tools/run_tests.sh
 *
 * The mixer's arithmetic is the one part of the audio path that can be
 * checked without a console: resampling step, looping, the end-of-sample
 * rule, mono/stereo and the gain. MIT.
 */
#include <stdio.h>
#include <string.h>

#include "mc2_mix.h"

static int fails;

static void expect(const char *what, long got, long want) {
  if (got != want) {
    printf("FAIL %-52s got %ld want %ld\n", what, got, want);
    fails++;
  } else {
    printf("ok   %-52s %ld\n", what, got);
  }
}

int main(void) {
  /* 4 frames of a mono 48 kHz ramp */
  static const short mono48[] = {0, 1000, 2000, 3000};
  int32_t acc[16];

  /* 1. same rate, no interpolation: each output frame is one source frame */
  memset(acc, 0, sizeof acc);
  double pos = 0;
  MixSample s48 = {mono48, 4, 48000, 1};
  expect("48k->48k keeps playing", mix_voice_frames(&s48, &pos, 0, 1.0f, acc, 4, 48000), 1);
  expect("  out[0] left", acc[0], 0);
  expect("  out[1] left", acc[2], 1000);
  expect("  out[2] left", acc[4], 2000);
  expect("  out[3] left", acc[6], 3000);
  expect("  mono goes to the right channel too", acc[1], acc[0]);
  expect("  position after 4 frames", (long)(pos * 100.0), 400);

  /* 2. half rate in: 24 kHz into 48 kHz steps 0.5 a frame */
  memset(acc, 0, sizeof acc);
  pos = 0;
  MixSample s24 = {mono48, 4, 24000, 1};
  expect("24k->48k keeps playing", mix_voice_frames(&s24, &pos, 0, 1.0f, acc, 4, 48000), 1);
  expect("  position after 4 frames", (long)(pos * 100.0), 200);
  expect("  interpolated between 0 and 1000", acc[2], 500);

  /* 3. no loop: the voice ends and says so */
  memset(acc, 0, sizeof acc);
  pos = 3.5;
  expect("end without loop returns 0", mix_voice_frames(&s48, &pos, 0, 1.0f, acc, 4, 48000), 0);

  /* 4. loop: it wraps and keeps going */
  memset(acc, 0, sizeof acc);
  pos = 3.5;
  expect("end with loop returns 1", mix_voice_frames(&s48, &pos, 1, 1.0f, acc, 8, 48000), 1);
  expect("  position wrapped into the sample", pos >= 0.0 && pos < 4.0, 1);

  /* 5. stereo is kept apart */
  static const short st[] = {100, -100, 200, -200};
  memset(acc, 0, sizeof acc);
  pos = 0;
  MixSample ss = {st, 2, 48000, 2};
  mix_voice_frames(&ss, &pos, 0, 1.0f, acc, 2, 48000);
  expect("stereo frame 0 left", acc[0], 100);
  expect("stereo frame 0 right", acc[1], -100);
  expect("stereo frame 1 left", acc[2], 200);
  expect("stereo frame 1 right", acc[3], -200);

  /* 6. gain scales, and zero gain adds nothing */
  memset(acc, 0, sizeof acc);
  pos = 0;
  mix_voice_frames(&s48, &pos, 0, 0.5f, acc, 4, 48000);
  expect("gain 0.5 halves the sample", acc[6], 1500);

  memset(acc, 0, sizeof acc);
  pos = 0;
  expect("gain 0 reports nothing to play", mix_voice_frames(&s48, &pos, 0, 0.0f, acc, 4, 48000), 0);
  expect("  and adds nothing", acc[0] + acc[2] + acc[4] + acc[6], 0);

  /* 7. degenerate inputs do not touch the buffer */
  memset(acc, 0, sizeof acc);
  pos = 0;
  expect("out_rate 0 is refused", mix_voice_frames(&s48, &pos, 0, 1.0f, acc, 4, 0), 0);
  MixSample empty = {mono48, 0, 48000, 1};
  expect("empty sample is refused", mix_voice_frames(&empty, &pos, 0, 1.0f, acc, 4, 48000), 0);
  expect("  buffer untouched", acc[0] + acc[2] + acc[4] + acc[6], 0);

  /* 8. two voices add into the same buffer */
  memset(acc, 0, sizeof acc);
  double p1 = 0, p2 = 0;
  mix_voice_frames(&s48, &p1, 0, 1.0f, acc, 4, 48000);
  mix_voice_frames(&s48, &p2, 0, 1.0f, acc, 4, 48000);
  expect("two voices sum", acc[6], 6000);

  printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
  return fails != 0;
}

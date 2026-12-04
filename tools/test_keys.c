/* test_keys.c -- host test for source/mc2_keys.h.
 *
 *   ./tools/run_tests.sh
 *
 * The cases are the ones that decide whether a key ever gets stuck: two
 * buttons on one code, a release without a press, an ignored code. MIT.
 */
#include <stdio.h>

#include "mc2_keys.h"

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
  KeyRefs k;

  /* one button, press and release */
  {
    KeyRefs z = {{0}};
    k = z;
    expect("press 103 -> send down", key_ref_update(&k, 103, 1), KEY_ACT_DOWN);
    expect("press again -> nothing", key_ref_update(&k, 103, 1), KEY_ACT_NONE);
    expect("release once -> still held", key_ref_update(&k, 103, 0), KEY_ACT_NONE);
    expect("release twice -> send up", key_ref_update(&k, 103, 0), KEY_ACT_UP);
    expect("release again -> nothing", key_ref_update(&k, 103, 0), KEY_ACT_NONE);
    expect("count is back to zero", k.refs[103], 0);
  }

  /* two buttons sharing a code (ZL and L both send L1 = 102) */
  {
    KeyRefs z = {{0}};
    k = z;
    expect("ZL down -> send down", key_ref_update(&k, 102, 1), KEY_ACT_DOWN);
    expect("L down -> nothing (same code)", key_ref_update(&k, 102, 1), KEY_ACT_NONE);
    expect("L up -> still held by ZL", key_ref_update(&k, 102, 0), KEY_ACT_NONE);
    expect("ZL up -> send up", key_ref_update(&k, 102, 0), KEY_ACT_UP);
  }

  /* out-of-range codes are ignored and never touch a neighbour */
  {
    KeyRefs z = {{0}};
    k = z;
    expect("code 0 is ignored", key_ref_update(&k, 0, 1), KEY_ACT_NONE);
    expect("code -5 is ignored", key_ref_update(&k, -5, 1), KEY_ACT_NONE);
    expect("code 256 is ignored", key_ref_update(&k, 256, 1), KEY_ACT_NONE);
    expect("  nothing changed at 255", k.refs[255], 0);
    expect("  a real code still works", key_ref_update(&k, 255, 1), KEY_ACT_DOWN);
  }

  /* saturation: 255 holds of one code do not wrap the counter */
  {
    KeyRefs z = {{0}};
    k = z;
    int downs = 0;
    for (int i = 0; i < 300; i++)
      if (key_ref_update(&k, 19, 1) == KEY_ACT_DOWN)
        downs++;
    expect("exactly one down for 300 presses", downs, 1);
    expect("count saturated at 255", k.refs[19], 255);
    /* the matching releases: the key stays down until all are undone */
    int ups = 0;
    for (int i = 0; i < 300; i++)
      if (key_ref_update(&k, 19, 0) == KEY_ACT_UP)
        ups++;
    expect("exactly one up for 300 releases", ups, 1);
  }

  printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
  return fails != 0;
}

/* NOVA2_keys.h -- the key reference counts, apart from the controller.
 *
 * Several buttons may hold the same Android key code (ZL and L both send
 * L1, for instance), so a code is pressed when its count goes 0 -> 1 and
 * released when it goes 1 -> 0; that way letting go of one of the two does
 * not release the key the other still holds. A bug here shows up as a key
 * stuck down (the character keeps walking) or as one press arriving twice.
 *
 * Kept out of NOVA2_input.c so it can be tested on a PC (tools/test_keys.c).
 * MIT.
 */
#ifndef NOVA2_KEYS_H
#define NOVA2_KEYS_H

#define NOVA2_KEY_CODES 256

typedef struct {
  unsigned char refs[NOVA2_KEY_CODES];
} KeyRefs;

/* What the caller should do: nothing, send a key-down, or send a key-up. */
enum { KEY_ACT_NONE = 0, KEY_ACT_DOWN = 1, KEY_ACT_UP = 2 };

/* `on` = 1 when a button holding `code` goes down, 0 when it comes up.
 * Out-of-range codes (and 0, which Android does not use) are ignored. */
static inline int key_ref_update(KeyRefs *k, int code, int on) {
  if (!k || code <= 0 || code >= NOVA2_KEY_CODES)
    return KEY_ACT_NONE;
  if (on) {
    if (k->refs[code] < 255 && k->refs[code]++ == 0)
      return KEY_ACT_DOWN;
    return KEY_ACT_NONE;
  }
  if (k->refs[code] > 0 && --k->refs[code] == 0)
    return KEY_ACT_UP;
  return KEY_ACT_NONE;
}

#endif /* NOVA2_KEYS_H */


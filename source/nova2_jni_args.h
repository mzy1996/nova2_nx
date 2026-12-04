/* nova2_jni_args.h -- reading a JNI method's signature.
 *
 * Kept out of nova2_jni.c so the rules can be tested on a PC (tools/test_jni_args.c):
 * what they decide guards every accessor against a build that ordered a
 * method's parameters differently, and reading an argument of the wrong type
 * is how a port crashes instead of misbehaving.
 *
 * MIT.
 */
#ifndef NOVA2_JNI_ARGS_H
#define NOVA2_JNI_ARGS_H
#include <stddef.h>
#include <string.h>

/* Number of arguments in "…(sig)ret". */
static inline int sig_argc(const char *sig) {
  int n = 0;
  const char *p = sig ? strchr(sig, '(') : NULL;
  if (!p)
    return 0;
  for (p++; *p && *p != ')';) {
    if (*p == '[') {
      p++;
      continue;
    }
    if (*p == 'L') {
      while (*p && *p != ';')
        p++;
      if (*p)
        p++;
      n++;
      continue;
    }
    p++;
    n++;
  }
  return n;
}

/* The JNI type character of argument `index`: 'L' for an object or an array,
 * otherwise the primitive's own letter ('I', 'F', 'Z'...). 0 when there is no
 * such argument. */
static inline char arg_type_at(const char *sig, int index) {
  const char *p = sig ? strchr(sig, '(') : NULL;
  if (!p || index < 0)
    return 0;
  int i = 0;
  for (p++; *p && *p != ')'; i++) {
    char c = 'L';
    if (*p != '[')
      c = *p;
    while (*p == '[')
      p++;
    if (*p == 'L') {
      while (*p && *p != ';')
        p++;
      if (*p)
        p++;
      c = 'L';
    } else if (*p) {
      p++;
    }
    if (i == index)
      return c;
  }
  return 0;
}

/* The position of the first argument whose type character is `kind` ('L' for
 * any object or array), or -1. */
static inline int arg_index_of(const char *sig, char kind) {
  int n = sig_argc(sig);
  for (int i = 0; i < n; i++) {
    char t = arg_type_at(sig, i);
    if (kind == 'L' ? (t == 'L') : (t == kind))
      return i;
  }
  return -1;
}

#endif /* NOVA2_JNI_ARGS_H */


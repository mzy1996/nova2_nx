/* nova2_libc.c -- the bionic answers the runtime's generic tables do not cover
 * for this engine.
 *
 * The ARM EABI helpers the engine imports (__aeabi_uidiv, __aeabi_uldivmod,
 * the EHABI personality routines) are libgcc's, linked in through the import
 * table's PASSTHROUGH entries (tools/imports.cfg); the doubles' conversion and
 * comparison helpers are libgcc's too.
 *
 * fpos_t is the one that needs a body: bionic's is a 64-bit offset, newlib's
 * is a struct, so the engine's fgetpos/fsetpos cannot be bound straight to
 * newlib's. MIT.
 */
#include <stdio.h>

int b_fgetpos(void *fp, long long *pos) {
  long p = ftell((FILE *)fp);
  if (p < 0)
    return -1;
  if (pos)
    *pos = p;
  return 0;
}

int b_fsetpos(void *fp, const long long *pos) {
  if (!pos)
    return -1;
  return fseek((FILE *)fp, (long)*pos, SEEK_SET);
}
